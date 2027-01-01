#pragma once
// Dynamic local-player treadmill reference, ground-roll/liftoff launch coordination,
// plane-local cabin/wing geometry, and seated-safe fall-teleport guard for APBU_AirbusCore.
// Shared directly by src/apbu_core.cpp and tests/test_airbus_core.cpp.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include "aero_bet_engine.hpp"

namespace apbu {

constexpr double kDefaultOtherPlaneHideDistM = 3000.0;
constexpr double kDefaultOtherPlaneShowDistM = 2900.0;
constexpr double kDefaultFallDropThresholdCm = 260.0;
constexpr double kDefaultFallTeleportCooldownSec = 1.0;

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct TreadmillPose {
    double worldX = 0.0;
    double worldY = 0.0;
    double worldZ = 0.0;
    double relYawDeg = 0.0;
    double distM = 0.0;
    bool shouldHide = false;
    bool isLocalPlane = false;
};

inline double WrapAngleDeg180(double deg) {
    while (deg > 180.0) deg -= 360.0;
    while (deg < -180.0) deg += 360.0;
    return deg;
}

// Computes UE5 world position for targetPlaneIdx in the dynamic local-player treadmill frame:
// - The local player's active plane (localPlaneIdx) ALWAYS stays stationary at parkedOriginsCm[localPlaneIdx]
//   with ZERO world-space displacement (0 cm jumping during ground roll or airborne flight!).
// - ONLY the other plane shifts smoothly by (geoOther - geoLocal) rotated into localPlane's heading frame,
//   clamped & marked hidden beyond hideThresholdM (with hysteresis showThresholdM) to avoid floating-point
//   or distant collision glitches.
inline TreadmillPose ComputeTreadmillWorldPos(
    int localPlaneIdx,
    int targetPlaneIdx,
    const Vec3d parkedOriginsCm[2],
    const FlightState& flight0,
    const FlightState& flight1,
    bool prevOtherHidden = false,
    double hideThresholdM = kDefaultOtherPlaneHideDistM,
    double showThresholdM = kDefaultOtherPlaneShowDistM)
{
    const int L = (localPlaneIdx == 1) ? 1 : 0;
    const int T = (targetPlaneIdx == 1) ? 1 : 0;
    TreadmillPose out{};

    if (T == L) {
        out.worldX = parkedOriginsCm[L].x;
        out.worldY = parkedOriginsCm[L].y;
        out.worldZ = parkedOriginsCm[L].z;
        out.relYawDeg = 0.0;
        out.distM = 0.0;
        out.shouldHide = false;
        out.isLocalPlane = true;
        return out;
    }

    const FlightState& fL = (L == 0) ? flight0 : flight1;
    const FlightState& fT = (T == 0) ? flight0 : flight1;

    // True airport-fixed geographic coordinates (cm): each plane's FTJFlight is displacement from its own bay.
    const double geoLX = parkedOriginsCm[L].x + static_cast<double>(fL.X) * 100.0;
    const double geoLY = parkedOriginsCm[L].y + static_cast<double>(fL.Y) * 100.0;
    const double geoLZ = parkedOriginsCm[L].z + static_cast<double>(fL.Alt) * 100.0;

    const double geoTX = parkedOriginsCm[T].x + static_cast<double>(fT.X) * 100.0;
    const double geoTY = parkedOriginsCm[T].y + static_cast<double>(fT.Y) * 100.0;
    const double geoTZ = parkedOriginsCm[T].z + static_cast<double>(fT.Alt) * 100.0;

    const double dGeoX = geoTX - geoLX;
    const double dGeoY = geoTY - geoLY;
    const double dGeoZ = geoTZ - geoLZ;

    // Rotate horizontal offset into local plane's heading frame (identity when Heading == 0)
    constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;
    const double hdgRad = static_cast<double>(fL.Heading) * kDeg2Rad;
    const double c = std::cos(hdgRad);
    const double s = std::sin(hdgRad);

    double relX =  c * dGeoX + s * dGeoY;
    double relY = -s * dGeoX + c * dGeoY;
    double relZ = dGeoZ;

    const double distCm = std::sqrt(relX * relX + relY * relY + relZ * relZ);
    const double distM = distCm / 100.0;

    const bool hide = prevOtherHidden ? (distM > showThresholdM) : (distM > hideThresholdM);
    const double maxCm = hideThresholdM * 100.0;
    if (distCm > maxCm && distCm > 1e-3) {
        const double scale = maxCm / distCm;
        relX *= scale;
        relY *= scale;
        relZ *= scale;
    }

    out.worldX = parkedOriginsCm[L].x + relX;
    out.worldY = parkedOriginsCm[L].y + relY;
    out.worldZ = parkedOriginsCm[L].z + relZ;
    out.relYawDeg = WrapAngleDeg180(static_cast<double>(fT.Heading) - static_cast<double>(fL.Heading));
    out.distM = distM;
    out.shouldHide = hide;
    out.isLocalPlane = false;
    return out;
}

struct PlanePhaseSummary {
    bool valid = false;
    bool airborne = false;
    bool crashed = false;
    bool landed = false;
    float speed = 0.0f;
    float throttle = 0.0f;
    float alt = 0.0f;
};

inline bool IsPlaneActivelyDepartingOrFlying(const PlanePhaseSummary& p) {
    if (!p.valid || p.crashed) return false;
    return p.airborne || p.speed > 1.0f || p.throttle > 0.05f;
}

// Selects which plane ATJGameMode::Tick should observe for ATJGameState->Phase (1->2->3) transitions.
// Ensures:
//   - If the local player's plane is rolling or airborne, it drives Phase directly.
//   - If the other plane is rolling or airborne while the local plane is parked, the parked plane NEVER
//     resets ATJGameState->Phase back to 1.
//   - When both are parked, returns localPlaneIdx so readiness follows the local player.
inline int SelectGameModeActivePlaneIdx(
    const PlanePhaseSummary& p0,
    const PlanePhaseSummary& p1,
    int localPlaneIdx)
{
    const int L = (localPlaneIdx == 1) ? 1 : 0;
    const int O = 1 - L;
    const PlanePhaseSummary& sL = (L == 0) ? p0 : p1;
    const PlanePhaseSummary& sO = (O == 0) ? p0 : p1;

    if (IsPlaneActivelyDepartingOrFlying(sL)) return L;
    if (IsPlaneActivelyDepartingOrFlying(sO)) return O;
    if (sL.valid) return L;
    if (sO.valid) return O;
    return 0;
}

// BET aerodynamics MUST ONLY step once vanilla has cleanly lifted off (bAirborne == true)!
// Never fight vanilla's Phase=1/Phase=2 runway spool-up, ground acceleration, or S-key rotation!
inline bool ShouldStepBetAero(const FlightState& st) {
    return st.bAirborne && !st.bCrashed && !st.bLanded;
}

// Smooth runway rotation assist when holding full Shift past takeoff speed without pressing S.
// Lowered to match halved Vr (~25 m/s flaps / ~30 m/s clean); returns st.Pitch unchanged if doors open.
inline float ComputeRunwayAutoRotatePitchDeg(const FlightState& st, float dt) {
    if (st.bAirborne || st.bCrashed || st.bLanded || st.bDoorOpen) return st.Pitch;
    const float autoRotateSpeed = st.bFlaps ? 34.0f : 40.0f;
    if (st.Throttle > 0.85f && st.Speed >= autoRotateSpeed && st.Pitch < 7.0f) {
        const float clampedDt = std::clamp(dt, 0.001f, 0.05f);
        return std::min(7.0f, st.Pitch + 7.5f * clampedDt);
    }
    return st.Pitch;
}

struct GroundLiftoffAssistResult {
    float pitchDeg = 0.0f;
    bool liftedOff = false;
    float liftoffVsMps = 0.0f;
    float liftoffAltM = 0.0f;
};

// Ground-roll S-key rotation & lowered Vr (~25 m/s flaps / ~30 m/s clean) liftoff assist.
// Overrides vanilla ATJPlane::Tick (0x4a9fe2c..0x4aa044b) which otherwise pins nose to 0 deg below 35/42 m/s
// and blocks liftoff below 50/60 m/s!
inline GroundLiftoffAssistResult ComputeGroundRollLiftoffAssist(
    const FlightState& st,
    float prevGroundPitchDeg,
    double pitchPull01,
    float dt,
    const AeroConfig& cfg)
{
    GroundLiftoffAssistResult out{};
    if (st.bAirborne || st.bCrashed || st.bLanded || st.bDoorOpen) {
        out.pitchDeg = st.Pitch;
        return out;
    }
    const float clampedDt = std::clamp(dt, 0.001f, 0.05f);
    const float vr = static_cast<float>(st.bFlaps ? cfg.vrFlapsMps : cfg.vrCleanMps); // 25 flaps / 30 clean
    const float rotStartSpd = vr * 0.60f; // 15 flaps / 18 clean
    float curPitch = (st.Speed < 5.0f) ? 0.0f : std::max(0.0f, std::max(prevGroundPitchDeg, st.Pitch));

    const float pull = static_cast<float>(std::clamp(pitchPull01, 0.0, 1.0));
    if (pull > 0.05f && st.Speed >= rotStartSpd) {
        const float authority = std::clamp((st.Speed - rotStartSpd) / std::max(1.0f, vr - rotStartSpd), 0.0f, 1.0f);
        const float targetPitch = authority * pull * 14.0f;
        const float step = std::clamp(targetPitch - curPitch, -10.0f * clampedDt, 18.0f * clampedDt);
        curPitch = std::clamp(curPitch + step, 0.0f, 14.0f);
    } else {
        FlightState tmp = st;
        tmp.Pitch = curPitch;
        float autoPitch = ComputeRunwayAutoRotatePitchDeg(tmp, clampedDt);
        if (autoPitch > curPitch) {
            curPitch = autoPitch;
        } else {
            curPitch = std::max(0.0f, curPitch - 10.0f * clampedDt);
        }
    }

    out.pitchDeg = curPitch;
    if (st.Speed >= vr && st.Throttle > 0.25f && (curPitch >= 5.0f || (pull > 0.20f && st.Speed >= vr * 1.10f))) {
        out.liftedOff = true;
        out.pitchDeg = std::max(curPitch, 6.5f);
        constexpr float kDeg2RadF = 3.14159265358979323846f / 180.0f;
        out.liftoffVsMps = std::max(2.5f, st.Speed * std::sin(out.pitchDeg * kDeg2RadF) * 0.65f);
        out.liftoffAltM = std::max(st.Alt, 0.35f);
    }
    return out;
}

// Exact plane-local geometry matching TrashJet ATJPlane::IsPointInsideCabin (0x04a971b0).
inline bool IsLocalPointInsideCabin(double rx, double ry, double rz, bool rampOpen, double rampXConst = -1150.0) {
    if (rx < -1160.0) {
        if (!rampOpen) return false;
        const double zClamped = (rz > 0.0) ? rz : 0.0;
        const double rampMinX = rampXConst - zClamped * 0.8399999737739563 - 12.0;
        if (rx <= rampMinX) return false;
        if (std::abs(ry) >= 136.0) return false;
        return (rz > -12.0 && rz < 262.0);
    }
    if (rx > 1310.0) return false;
    if (rz < -12.0 || rz > 252.0) return false;
    double halfY = 190.0;
    if (rx > 1100.0) {
        halfY = static_cast<double>(static_cast<float>(190.0 - (rx - 1100.0) * 0.325));
    }
    return std::abs(ry) < halfY;
}

// Exact plane-local geometry matching TrashJet ATJPlane::IsPointOnWing (0x04a972a0).
inline bool IsLocalPointOnWing(double rx, double ry, double rz) {
    const double ay = std::abs(ry);
    return (ay > 205.0 && ay < 1010.0 && rx > -215.0 && rx < 290.0 && rz > -40.0 && rz < 320.0);
}

// Deterministic model mirroring lua/Scripts/main.lua's fall-teleport suppression & 1.0 s cooldown.
class CrewFallTeleportGuard {
public:
    double dropThresholdCm = kDefaultFallDropThresholdCm;
    double cooldownSec = kDefaultFallTeleportCooldownSec;

    void Reset() { lastTeleportSec_.clear(); }

    bool ShouldTeleportCrew(
        uintptr_t crewId,
        bool isSeated,
        bool inAnyAliveAirframe,
        bool bLost,
        bool homePlaneAirborne,
        double crewZCm,
        double homePlaneZCm,
        double nowSec)
    {
        // Rule 1: NEVER teleport a seated player (captain, copilot, cabin pilot, passenger, or toilet seat!)
        if (isSeated) return false;
        // Rule 2: NEVER teleport a player physically inside/on any surviving airframe!
        if (inAnyAliveAirframe) return false;
        // Rule 3: Only fire on genuine drop below cabin floor while airborne OR engine bLost flag!
        const bool droppedBelow = homePlaneAirborne && (crewZCm < (homePlaneZCm - dropThresholdCm));
        if (!bLost && !droppedBelow) return false;
        // Rule 4: Enforce 1.0 s per-crew cooldown to guarantee zero ping-pong spam!
        auto it = lastTeleportSec_.find(crewId);
        if (it != lastTeleportSec_.end() && (nowSec - it->second) < cooldownSec) {
            return false;
        }
        lastTeleportSec_[crewId] = nowSec;
        return true;
    }

private:
    std::unordered_map<uintptr_t, double> lastTeleportSec_;
};

} // namespace apbu
