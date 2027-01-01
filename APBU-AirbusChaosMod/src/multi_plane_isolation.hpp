#pragma once
// Pure, deterministic multi-plane isolation & gameplay rules for APBU-Fix4B.
// Shared directly by src/apbu_core.cpp and tests/test_airbus_core.cpp so every
// rule is 100% unit-tested with zero stubs or divergence.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include "treadmill_flight_sync.hpp"

namespace apbu {

// =========================================================================
// Deliverable 2: Plane-Local ATJCrew::StandUp Exit Position Math
//   Eliminates Plane #2 seat-exit teleportation / 100 ms blink to Plane #1.
// =========================================================================
// In a twin flight only the reference airframe has zero world yaw.
// All station exits, floor tests and rescue points use the same rigid frame.
struct CabinFrame {
    Vec3d origin;
    double co, si;
    CabinFrame(Vec3d p, double yaw) : origin(p),
        co(std::cos(yaw*0.017453292519943295)), si(std::sin(yaw*0.017453292519943295)) {}
    Vec3d local(Vec3d p) const {
        const double dx=p.x-origin.x, dy=p.y-origin.y;
        return {dx*co+dy*si, dy*co-dx*si, p.z-origin.z};
    }
    Vec3d world(Vec3d p) const {
        return {origin.x+p.x*co-p.y*si, origin.y+p.x*si+p.y*co, origin.z+p.z};
    }
};
inline Vec3d ComputeStandUpExitPos(
    const Vec3d& seatWorldPos,
    const Vec3d& planeWorldOrigin,
    uint8_t seatKind,
    bool isToilet, double yaw=0.0)
{
    const CabinFrame frame(planeWorldOrigin,yaw);
    const auto seat=frame.local(seatWorldPos);
    const double relX=seat.x, relY=seat.y;

    double exitRelX = relX;
    double exitRelY = 0.0;
    const double exitRelZ = 95.0;
    // A sideways stand-up from a roof seat misses the narrow walkway.
    // Step along its centreline on this plane, before the first replicated frame.
    if (!isToilet && (seatKind==18u || seatKind==1u || seatKind==2u) &&
        seat.z>230.0 && std::abs(relY)<=65.0 && relX>=-115.0 && relX<=915.0) {
        return frame.world({std::clamp(relX+(relX<0.0?80.0:-80.0),-95.0,895.0),0.0,398.0});
    }

    if (isToilet) {
        // Step straight forward inside the lavatory interior (never rear-left exterior!)
        exitRelX = std::clamp(relX + 60.0, -680.0, 680.0);
        exitRelY = std::clamp(relY, -165.0, 165.0);
    } else if (seatKind == 18u) {
        // Passenger seat: step cleanly into the center aisle in plane-local Y
        if (relY > 0.0) {
            exitRelY = std::max(0.0, relY - 68.0);
        } else {
            exitRelY = std::min(0.0, relY + 68.0);
        }
        exitRelX = std::clamp(relX, -1050.0, 1180.0);
    } else if (seatKind == 1u || seatKind == 2u) {
        // Pilot / Copilot seat:
        //   - Cockpit seat (relX >= 680 cm): step aft & center inside cockpit (plane-local Y * 0.4!)
        //   - Cabin pilot seat (relX < 680 cm): step directly into center aisle (relY = 0)
        if (relX >= 680.0) {
            exitRelX = relX - 75.0;
            exitRelY = std::clamp(relY * 0.4, -120.0, 120.0);
        } else {
            exitRelX = std::clamp(relX, -1050.0, 660.0);
            exitRelY = 0.0;
        }
    } else {
        exitRelX = std::clamp(relX, -1050.0, 1180.0);
        exitRelY = std::clamp(relY * 0.4, -150.0, 150.0);
    }

    return frame.world({exitRelX,exitRelY,exitRelZ});
}

// Plane-local version of ATJPlane::IsInCabinXY (0x04a97140)
inline bool IsLocalPointInCabinXY(double rx, double ry) {
    if (rx < -1160.0 || rx > 1310.0) return false;
    double halfY = 190.0;
    if (rx > 1100.0) {
        halfY = static_cast<double>(static_cast<float>(190.0 - (rx - 1100.0) * 0.325));
    }
    return std::abs(ry) < halfY;
}

// Plane-local version of ATJPlane::IsOutsideOnAirframe (0x04a99330)
inline bool IsLocalPointOutsideOnAirframe(double rx, double ry, double rz, bool rampOpen, double rampXConst = -1150.0) {
    if (IsLocalPointInsideCabin(rx, ry, rz, rampOpen, rampXConst)) return false;
    // Wing corridor
    if (rx > -260.0 && rx < 320.0 && std::abs(ry) < 1050.0 && rz > -50.0 && rz < 340.0) {
        return true;
    }
    // Roof / exterior top of fuselage
    if (IsLocalPointInCabinXY(rx, ry) && rz > 240.0 && rz < 480.0) {
        return true;
    }
    return false;
}

// =========================================================================
// Deliverable 3: Low-Vr Touchdown Latch & Smooth Takeoff Shake Isolation
// =========================================================================
inline bool ShouldSuppressVanillaTouchdownBelow60(
    bool lowVrAirborneLatched,
    bool bCrashed,
    bool bLanded,
    float speedMps,
    float altM,
    float vsMps,
    float pitchDeg,
    float xM,
    float destXM)
{
    if (!lowVrAirborneLatched || bCrashed || bLanded) return false;
    // Stop latching once vanilla's own 60 m/s threshold is cleared or well airborne (>40 m)
    if (speedMps >= 65.0f || altM > 40.0f) return false;
    // Never suppress real destination landing (>=85% of route) or genuine steep nose-dive impact
    if (destXM > 500.0f && xM >= destXM * 0.85f) return false;
    if (vsMps < -4.0f || pitchDeg < -3.0f) return false;
    return true;
}

// Smooth speed-proportional takeoff rumble: (Speed/60)^2 on runway roll,
// tapering smoothly to 0 across 0..45 m AGL after liftoff, and strictly 0 when parked!
inline float ComputeTakeoffShakeIntensity(float speedMps, float altM, bool bAirborne) {
    if (!std::isfinite(speedMps) || !std::isfinite(altM)) return 0.0f;
    if (speedMps <= 1.0f) return 0.0f;
    const float spdFrac = std::clamp(speedMps / 60.0f, 0.0f, 1.0f);
    const float quad = spdFrac * spdFrac; // (Speed / 60)^2
    constexpr float kMaxTakeoffShake = 0.35f;
    if (!bAirborne) {
        return quad * kMaxTakeoffShake;
    }
    const float clampedAlt = std::max(0.0f, altM);
    if (clampedAlt >= 45.0f) return 0.0f;
    const float taper = std::clamp(1.0f - (clampedAlt / 45.0f), 0.0f, 1.0f);
    return quad * kMaxTakeoffShake * taper;
}

// Shake isolation: only the local player's active plane may shake the local camera,
// and a stationary/parked plane NEVER shakes from another plane's movement!
inline bool ShouldApplyPlaneShakeToLocalPlayer(
    int sourcePlaneIdx,
    int localPlaneIdx,
    bool localPlaneAirborne,
    float localPlaneSpeedMps)
{
    if (sourcePlaneIdx != localPlaneIdx) return false;
    if (!localPlaneAirborne && localPlaneSpeedMps < 1.5f) return false;
    return true;
}

// =========================================================================
// Deliverable 4: Plane-Local HullLadder (ETJStation::Kind == 34) Translation
// =========================================================================
inline int SelectHullLadderPlaneIdx(
    const Vec3d& queryPos,
    const Vec3d planeOrigins[2],
    int planeCount)
{
    if (planeCount <= 1) return 0;
    const double dx0 = queryPos.x - planeOrigins[0].x;
    const double dy0 = queryPos.y - planeOrigins[0].y;
    const double dz0 = queryPos.z - planeOrigins[0].z;
    const double d0 = dx0 * dx0 + dy0 * dy0 + dz0 * dz0;

    const double dx1 = queryPos.x - planeOrigins[1].x;
    const double dy1 = queryPos.y - planeOrigins[1].y;
    const double dz1 = queryPos.z - planeOrigins[1].z;
    const double d1 = dx1 * dx1 + dy1 * dy1 + dz1 * dz1;

    return (d1 < d0) ? 1 : 0;
}

inline Vec3d WorldToHullLadderLocal(const Vec3d& worldPos, const Vec3d& planeOrigin) {
    return {
        worldPos.x - planeOrigin.x,
        worldPos.y - planeOrigin.y,
        worldPos.z - planeOrigin.z
    };
}

inline Vec3d HullLadderLocalToWorld(const Vec3d& localPos, const Vec3d& planeOrigin) {
    return {
        localPos.x + planeOrigin.x,
        localPos.y + planeOrigin.y,
        localPos.z + planeOrigin.z
    };
}

// =========================================================================
// Deliverable 5: Fixed Tool-Closet / Galley Equipment Whitelist & >25 m Stray Destroy
//   NEVER clones Kind=20..24 passenger luggage (esp. Kind=22 SuitcaseC)!
// =========================================================================
inline bool IsToolClosetWhitelistItem(uint8_t itemKind) {
    switch (itemKind) {
        case 1:  // Extinguisher (fire extinguisher)
        case 2:  // Hammer / wrench / repair tool
        case 3:  // Tape (duct tape)
        case 4:  // Mop
        case 8:  // Coffee pot
        case 9:  // Soda
        case 10: // BarfBag
        case 11: // Pillow
        case 12: // TrashCan
        case 35: // Trolley (galley service trolley)
        case 45: // Broom
        case 46: // Cork blaster
        case 47: // Magnet
        case 49: // DoorPatch (patch kit)
        case 50: // RoboVac
        case 51: // Blower
        case 52: // Lullaby darts
        case 53: // Megaphone
            return true;
        default:
            return false; // Excludes 20=SuitcaseA, 21=SuitcaseB, 22=SuitcaseC, 23=Duffel, 24=Backpack, cargo crates, etc.
    }
}

constexpr double kStrayAirborneItemDestroyDistM = 25.0;

inline bool ShouldDestroyStrayAirborneItem(
    double distToPlane1M,
    double distToPlane2M,
    bool isHeld,
    bool anyPlaneAirborne)
{
    if (isHeld || !anyPlaneAirborne) return false;
    return (distToPlane1M > kStrayAirborneItemDestroyDistM) &&
           (distToPlane2M > kStrayAirborneItemDestroyDistM);
}

// =========================================================================
// Deliverable 6: Apron Obstacles, Trees & Boarding Arch Pillars
// =========================================================================
inline std::string ToLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

inline bool IsApronTreeObstacle(const std::string& name, double rxCm, double ryCm) {
    if (rxCm < -4000.0 || rxCm > 4000.0 || ryCm < 900.0 || ryCm > 4600.0) return false;
    const std::string low = ToLowerAscii(name);
    return (low.find("tree") != std::string::npos)
        || (low.find("bush") != std::string::npos)
        || (low.find("sapling") != std::string::npos)
        || (low.find("foliage") != std::string::npos)
        || (low.find("pine") != std::string::npos)
        || (low.find("shrub") != std::string::npos);
}

inline bool IsApronGpuCartObstacle(const std::string& name, double rxCm, double ryCm) {
    if (rxCm < 300.0 || rxCm > 1400.0 || ryCm < 1200.0 || ryCm > 3200.0) return false;
    const std::string low = ToLowerAscii(name);
    return (low.find("groundpower") != std::string::npos)
        || (low.find("gpu") != std::string::npos)
        || (low.find("generator") != std::string::npos)
        || (low.find("powercart") != std::string::npos)
        || (low.find("powerunit") != std::string::npos);
}

inline bool IsBoardingArchMesh(const std::string& name) {
    const std::string low = ToLowerAscii(name);
    return low.find("boardingarch") != std::string::npos;
}

// =========================================================================
// Deliverable 8: Next-Day Phase Detection & Warning Silence Outside Flight
//   ETJPhase: 0=Lobby, 1=Boarding, 2=Takeoff, 3=Cruise, 4=Approach,
//             5=Landed, 6=Results, 7=GameOver
// =========================================================================
constexpr uint8_t kTJPhase_Lobby    = 0;
constexpr uint8_t kTJPhase_Boarding = 1;
constexpr uint8_t kTJPhase_Takeoff  = 2;
constexpr uint8_t kTJPhase_Cruise   = 3;
constexpr uint8_t kTJPhase_Approach = 4;
constexpr uint8_t kTJPhase_Landed   = 5;
constexpr uint8_t kTJPhase_Results  = 6;
constexpr uint8_t kTJPhase_GameOver = 7;

inline bool IsNextDayTransition(uint8_t prevPhase, uint8_t curPhase) {
    const bool wasEndPhase = (prevPhase == kTJPhase_Results || prevPhase == kTJPhase_GameOver || prevPhase == kTJPhase_Landed);
    return wasEndPhase && (curPhase == kTJPhase_Boarding || curPhase == kTJPhase_Lobby);
}

inline bool ShouldSilenceWarningsForPhase(uint8_t gamePhase, bool anyPlaneAirborne) {
    if (!anyPlaneAirborne) return true;
    switch (gamePhase) {
        case kTJPhase_Lobby:
        case kTJPhase_Boarding:
        case kTJPhase_Landed:
        case kTJPhase_Results:
        case kTJPhase_GameOver:
            return true;
        default:
            return false;
    }
}

// =========================================================================
// Deliverable 9: Exact IsValidSurvivor Crash Rule
//   Continue day, evacuate crashed players (regardless of distance), & switch
//   treadmill ONLY if another plane has:
//     !bCrashed && occupantCrewCount >= 1 && (bAirborne || Speed >= 4.0f)
// =========================================================================
inline bool IsValidSurvivorState(
    bool active,
    bool bCrashed,
    int occupantCrewCount,
    bool bAirborne,
    float speedMps)
{
    return active && !bCrashed && occupantCrewCount >= 1 && (bAirborne || speedMps >= 4.0f);
}

// =========================================================================
// Deliverable 11: Strict Per-Plane Decompression Suction & Wind Audio Isolation
// =========================================================================
inline bool IsPlaneDecompressed(
    bool bAirborne,
    bool bDoorOpen,
    uint16_t blownWindowsMask,
    int activeBreachHazardCount)
{
    if (!bAirborne) return false;
    return bDoorOpen || (blownWindowsMask != 0) || (activeBreachHazardCount > 0);
}

inline bool ShouldApplySuctionForce(
    int planeIdx,
    int targetActorPlaneIdx,
    bool targetInsideCabin,
    bool planeDecompressed)
{
    // Never apply suction or slipstream wind from Plane A onto an actor on Plane B!
    if (targetActorPlaneIdx != -1 && targetActorPlaneIdx != planeIdx) return false;
    // A sealed plane NEVER pulls interior occupants/items with decompression suction!
    if (targetInsideCabin && !planeDecompressed) return false;
    return true;
}

inline bool ShouldPlayDecompressionWindAudio(
    bool localPlaneDecompressed,
    bool localPlayerOutsideOnAirframe,
    bool localPlaneAirborne)
{
    if (!localPlaneAirborne) return false;
    return localPlaneDecompressed || localPlayerOutsideOnAirframe;
}

inline bool IsBreachOrWindSoundName(const std::wstring& soundName) {
    return (soundName.find(L"suction_loop") != std::wstring::npos)
        || (soundName.find(L"k_door_rush") != std::wstring::npos)
        || (soundName.find(L"c06_breach") != std::wstring::npos)
        || (soundName.find(L"wind_loop") != std::wstring::npos)
        || (soundName.find(L"door_open") != std::wstring::npos)
        || (soundName.find(L"hatch_open") != std::wstring::npos)
        || (soundName.find(L"hatch_close") != std::wstring::npos)
        || (soundName.find(L"glass_break") != std::wstring::npos);
}

// =========================================================================
// APBU-Fix4B Remediation Helpers (ATJItem Closet/Treadmill & Plane #1 AABB)
// =========================================================================
inline void ShiftClosetTranslation(Vec3d& closetTrans, const Vec3d& delta) {
    closetTrans.x += delta.x;
    closetTrans.y += delta.y;
    closetTrans.z += delta.z;
}

inline bool ShouldShiftItemWithTreadmill(bool isHeld, double dx, double dy, double dz) {
    if (isHeld) return false;
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz)) return false;
    return (dx * dx + dy * dy + dz * dz) > (0.01 * 0.01);
}

// Strict airframe-only AABB for Plane #1 native stations (excludes terminal/Gate 13 seats at Y < -780 cm!)
inline bool ShouldTrackPlane1AirframeStation(double rxCm, double ryCm, double rzCm, uint8_t kind) {
    switch (kind) {
        case 23: // Contract
        case 24: // StartBoarding
        case 25: // Shop
        case 26: // CargoOffer
        case 32: // Tug
        case 35: // FreightDesk
            return false;
        default:
            break;
    }
    if (ryCm < -780.0) return false;
    if (kind == 34u) { // HullLadder
        return (rxCm >= -1500.0 && rxCm <= 1450.0 && std::abs(ryCm) <= 450.0 && rzCm >= -220.0 && rzCm <= 320.0);
    }
    const bool inFuselage = (rxCm >= -1500.0 && rxCm <= 1450.0 && std::abs(ryCm) <= 260.0 && rzCm >= -80.0 && rzCm <= 380.0);
    const bool inWings    = (rxCm >= -650.0  && rxCm <= 650.0  && std::abs(ryCm) <= 780.0 && rzCm >= -120.0 && rzCm <= 260.0);
    return inFuselage || inWings;
}

// Covers BOTH OnRep_ClosetSlot branches in binary: Branch 1 (100..117) and Branch 2 (0..13)
inline bool IsValidClosetSlot(int32_t closetSlot) {
    return (closetSlot >= 0 && closetSlot <= 13) || (closetSlot >= 100 && closetSlot <= 117);
}

// Translates a Plane #2 hazard spawn coordinate cleanly whether vanilla passed (0,0,0)-local coords
// or parked-Plane-#1-world coords (NEVER subtracting a receded treadmill Plane #1 position!).
inline Vec3d TranslatePlane2HazardLoc(const Vec3d& loc, const Vec3d& p0Origin, const Vec3d& p1Origin) {
    if (std::abs(loc.x) < 2000.0 && std::abs(loc.y) < 900.0 && std::abs(loc.z) < 500.0) {
        return { loc.x + p1Origin.x, loc.y + p1Origin.y, loc.z + p1Origin.z };
    }
    if (std::abs(loc.x - p0Origin.x) < 2000.0 &&
        std::abs(loc.y - p0Origin.y) < 900.0 &&
        std::abs(loc.z - p0Origin.z) < 500.0) {
        return {
            loc.x + (p1Origin.x - p0Origin.x),
            loc.y + (p1Origin.y - p0Origin.y),
            loc.z + (p1Origin.z - p0Origin.z)
        };
    }
    return loc;
}

inline bool IsBreachNearPlaneOrigin(const Vec3d& breachPos, const Vec3d& planeOrigin) {
    return std::abs(breachPos.x - planeOrigin.x) <= 1800.0
        && std::abs(breachPos.y - planeOrigin.y) <= 1050.0
        && std::abs(breachPos.z - planeOrigin.z) <= 550.0;
}

} // namespace apbu
