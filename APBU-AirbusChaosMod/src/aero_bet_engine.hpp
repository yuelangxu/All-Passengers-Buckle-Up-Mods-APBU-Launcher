#pragma once
// X-Plane-style 16-strip Blade Element Theory (BET) solver backed by
// Flight Physics Lab's 2-D multi-foil polar LUT (polar.hpp) and per-strip
// Goman-Khrabrov dynamic stall memory (dynamic.hpp), calibrated by offline
// VLM + 1D Euler-Bernoulli FEA (trashjet_aero_params.hpp).

#include <cmath>
#include <algorithm>
#include <array>
#include "polar.hpp"
#include "dynamic.hpp"
#include "trashjet_aero_params.hpp"

namespace apbu {

struct FlightState {
    // Mirrors FTJFlight (offset +0x2cc inside ATJPlane)
    float X = 0.0f;
    float Y = 0.0f;
    float Alt = 0.0f;          // meters
    float Heading = 0.0f;      // degrees
    float APHeading = 0.0f;
    float APAltitude = 1500.0f;
    float Pitch = 0.0f;        // degrees
    float Roll = 0.0f;         // degrees
    float Speed = 0.0f;        // m/s (TAS/IAS proxy in TrashJet)
    float VS = 0.0f;           // m/s
    float Throttle = 0.0f;     // [0..1]
    float Fuel = 1.0f;         // [0..1]
    float Hull = 100.0f;       // [0..100]
    float Turb = 0.0f;
    float GLoad = 1.0f;
    float GFeel = 0.0f;
    float IceL = 0.0f;         // [0..1]
    float IceR = 0.0f;         // [0..1]
    float YokeX = 0.0f;        // [-1..1] roll right positive
    float YokeY = 0.0f;        // [-1..1] pitch up positive (or pull)
    float DestX = 12000.0f;    // meters
    uint8_t Weather = 0;
    float WeatherPower = 0.0f;
    float OffRoute = 0.0f;
    float APTripAt = 0.0f;

    // Flags
    bool bAirborne = false;
    bool bGear = true;
    bool bFlaps = false;
    bool bAP = false;
    bool bBelt = true;
    bool bPower = true;
    bool bEng0 = true;
    bool bEng1 = true;
    bool bStall = false;
    bool bCrashed = false;
    bool bLanded = false;
    bool bDoorOpen = false;
    bool bDitched = false;
    bool bBoost = false;
    bool bGpws = false;
    bool bVanillaGpws = false; // fresh vanilla Flags1 & 0x80 (never fed back from our own bTerrainAhead/bPullUp!)

    // Extended mod warning/telemetry outputs
    bool bOverspeed = false;
    bool bBankAngle = false;
    bool bEngineFireL = false;
    bool bEngineFireR = false;
    bool bCabinFire = false;   // ETJHazard::Fire anywhere on plane (engine or cabin)
    bool bTerrainAhead = false;
    bool bPullUp = false;
    bool bSinkRate = false;
    bool bTooLowGear = false;
    bool bTooLowFlaps = false;
    bool bDeepStall = false;
    bool bSpin = false;
    bool bSmartApActive = false;       // true when Enroute Smart AP is actively flying (>1.8 km from dest)
    int apClimbMode = 0;               // 0=Cruise/Off, 1=Gentle ridge climb, 2=Steep urgent climb
    bool bApAutoDisconnected = false;  // latched true on step when alarm auto-disconnects AP
    float ridgeX = 0.0f;               // meters along route (from active contract)
    float ridgeAlt = 0.0f;             // meters peak elevation (from active contract)
    float terrainAltM = 0.0f;          // live terrain height under plane (meters)
    float terrainAheadNearM = 0.0f;    // max sampled terrain height 2..10s ahead (meters)
    float terrainAheadFarM = 0.0f;     // max sampled terrain height 10..28s ahead (meters)

    // Real-time lightweight occupant CG inputs (updated from walking crew & passengers)
    double occupantMassKg = 0.0;
    double cgShiftXM = 0.0;    // +forward / -aft from neutral datum (meters)
    double cgShiftYM = 0.0;    // +right / -left from centerline (meters)
    int occupantCount = 0;

    // Manual pitch trim (no auto-trim by default)
    double manualPitchTrimDeg = 0.0; // clamped [-8.0, +8.0] deg

    // Hydraulic flap actuator position [0..1]
    double flapDeploy = 0.0;

    // Hard-landing oleo-pneumatic bounce & porpoising state
    int bounceCount = 0;
    bool bPorpoising = false;
    double lastTouchdownVsMps = 0.0;

    double alphaDeg = 0.0;
    double mach = 0.0;
    double liftN = 0.0;
    double dragN = 0.0;
    double stallFrac = 0.0;          // [0..1] fraction of strips detached
    double rollMomentNm = 0.0;
    double pitchMomentNm = 0.0;
    double yawMomentNm = 0.0;
    double tailPressureRatio = 1.0;  // wing-wake blanking ratio [0.14..1.0]
    double spinRateDegS = 0.0;       // body yaw spin rate r (deg/s)
};

struct AeroConfig {
    bool enabled = true;
    bool autoTrimEnabled = false;           // OFF by default per user requirement
    double cgShiftScale = 1.0;              // multiplier on occupant CG shift
    double tailStaticIncidenceDeg = -1.65;  // fixed physical H-stab rigging decalage (neutral cruise balance, no auto-trim)
    double thrustPitchArmM = 0.85;          // positive = under-wing engine thrust line (mild nose-up, no over-wing nose-down)
    double approachWarnDistNm = 3.0;        // GPWS Mode 4 activation distance from DestX (NM)
    double tooLowGearAltM = 245.0;          // ~800 ft AGL gear warning altitude
    double tooLowFlapsAltM = 150.0;         // ~500 ft AGL flaps warning altitude
    double vmoOverspeedMps = params::kVmoOverspeedMps;
    double vfeFlapsOverspeedMps = 85.0;     // flap-extended overspeed placard Vfe
    double bankAngleWarnDeg = params::kBankAngleWarnDeg; // 80.0 deg
    double stallSpeedCleanMps = 24.0;       // halved clean stall speed (real lift scaled to match)
    double stallSpeedFlapsMps = 19.0;       // halved flaps stall speed (real lift scaled to match)
    double vrCleanMps = 30.0;               // lowered clean takeoff rotation/liftoff speed
    double vrFlapsMps = 25.0;               // lowered flaps takeoff rotation/liftoff speed
    bool landingBounceEnabled = true;       // oleo-pneumatic hard-landing bounce & porpoising
    double hardLandingBounceVsMps = 2.4;    // touchdown |VS| threshold (m/s) triggering rebound
    double aeroBlend = 1.0; // 1.0 = full BET physics
};

class AeroBetEngine {
public:
    static constexpr int kTotalStrips = params::kHalfStrips * 2; // 8L + 8R
    static constexpr double kPi = 3.14159265358979323846;
    static constexpr double kDeg2Rad = kPi / 180.0;
    static constexpr double kRad2Deg = 180.0 / kPi;
    static constexpr double kG = 9.80665;
    // Real physical wing-lift calibration + Airbus A320 automatic low-speed leading-edge slat schedule:
    // TrashJet Speed is an IAS proxy; computing dynamic pressure with sea-level rho0 = 1.225 kg/m^3
    // keeps lift-weight equilibrium strictly altitude-invariant across 0..5000 m so calm steady upright
    // cruise (~65 m/s, pitch ~1.5 deg) holds nz ≈ 1.0 G and GFeel == 0.0f while preserving realistic
    // dive pull-ups, negative-G pushovers, inverted flight, and halved low-speed slat lift!
    static constexpr double kRhoSeaLevel       = 1.225;
    static constexpr double kBaseWingLiftScale = 1.82;
    static constexpr double kWingSlatBoostMax  = 3.15;
    static constexpr double kWingIncidenceDeg  = +0.55;
    static constexpr double kWingDragCalib     = 1.20;
    static constexpr double kWingCmCalib       = 1.05;
    static constexpr double kHTailLiftScale    = 2.15;
    static constexpr double kSmartApHandbackDistM = 1800.0;

    AeroBetEngine() { Reset(); }

    void Reset() {
        for (auto& s : stallStates_) {
            s.attachment = 1.0;
            s.ready = false;
        }
        p_ = 0.0; q_ = 0.0; r_ = 0.0;
        lastAlphaRad_ = 0.0;
        flapDeploy_ = 0.0;
        smoothedGFeel_ = 0.0;
        initialized_ = false;
    }

    // Wrap roll continuously across (-180, +180] deg (unrestricted 360-deg roll)
    static double WrapRollDeg180(double deg) {
        if (!std::isfinite(deg)) return 0.0;
        double r = std::remainder(deg, 360.0);
        if (r <= -180.0) r += 360.0;
        return r;
    }

    // Verified vanilla GFeel convention (+0x308 / +0x434):
    // 1G level flight -> 0.0f; negative-G / inverted -> positive (items float toward ceiling);
    // positive high-G -> negative (items pressed to floor). Softened scale 0.26, clamp [-0.75, +1.25].
    static double ComputeTargetGFeel(double nz) {
        if (!std::isfinite(nz)) return 0.0;
        const double deltaG = -(nz - 1.0);
        constexpr double kDeadzone = 0.12;
        double shaped = 0.0;
        if (deltaG > kDeadzone) {
            shaped = deltaG - kDeadzone;
        } else if (deltaG < -kDeadzone) {
            shaped = deltaG + kDeadzone;
        }
        return std::clamp(shaped * 0.26, -0.75, 1.25);
    }

    // Normalize TJContract RidgeX safely to meters whether caller passed meters, km, or fraction
    static double NormalizeRidgeXM(float ridgeX, float destX) {
        double rx = std::isfinite(ridgeX) ? static_cast<double>(ridgeX) : 0.0;
        double dx = std::isfinite(destX) ? static_cast<double>(destX) : 0.0;
        if (rx <= 0.0) return 0.0;
        if (rx <= 1.0 && dx > 500.0) return rx * dx;
        if (rx > 1.0 && rx < 100.0 && dx > 1000.0) return rx * 1000.0;
        return rx;
    }

    // ISA air density and speed of sound
    static void IsaAtmosphere(double altM, double& rho, double& speedOfSound) {
        double h = std::clamp(altM, 0.0, 20000.0);
        double T = (h <= 11000.0) ? (288.15 - 0.0065 * h) : 216.65;
        double P = (h <= 11000.0)
            ? (101325.0 * std::pow(T / 288.15, 5.25588))
            : (22632.06 * std::exp(-0.000157688 * (h - 11000.0)));
        rho = P / (287.05 * T);
        speedOfSound = std::sqrt(1.4 * 287.05 * T);
    }

    static double Sanitize(double v, double fallback, double lo, double hi) {
        if (!std::isfinite(v)) return fallback;
        return std::clamp(v, lo, hi);
    }

    void Step(FlightState& st, double dt, const AeroConfig& cfg) {
        if (!cfg.enabled || st.bCrashed || st.bLanded) return;
        dt = std::clamp(dt, 0.001, 0.05);

        double rho = kRhoSeaLevel, aSound = 340.29;
        IsaAtmosphere(st.Alt, rho, aSound);

        double V = std::max(0.0, Sanitize(st.Speed, 0.0, 0.0, 260.0));
        // TrashJet Speed is an IAS proxy: dynamic pressure uses sea-level rho0 so calm steady upright
        // flight holds nz ≈ 1.0 G across 0..5000 m, while Mach uses true airspeed V_tas = V * sqrt(rho0/rho).
        double tasRatio = std::sqrt(kRhoSeaLevel / std::max(0.25, rho));
        double mach = (V > 0.1) ? ((V * tasRatio) / aSound) : 0.0;
        st.mach = mach;

        double qDyn = 0.5 * kRhoSeaLevel * V * V;
        double pitchRad = Sanitize(st.Pitch, 0.0, -85.0, 85.0) * kDeg2Rad;
        double rollDegIn = WrapRollDeg180(st.Roll);
        double rollRad = rollDegIn * kDeg2Rad;
        double cosRoll = std::cos(rollRad);
        double sinRoll = std::sin(rollRad);
        double hdgRad = Sanitize(st.Heading, 0.0, -36000.0, 36000.0) * kDeg2Rad;

        // Flight path angle gamma from VS and TAS
        double gammaRad = 0.0;
        if (st.bAirborne && V > 5.0) {
            gammaRad = std::asin(std::clamp(static_cast<double>(st.VS) / V, -0.95, 0.95));
        }
        // Body-frame vertical angle of attack (projects through cos(roll) so inverted flight works naturally!)
        double worldAlphaRad = pitchRad - gammaRad;
        double alphaRad = std::clamp(worldAlphaRad * cosRoll, -35.0 * kDeg2Rad, 65.0 * kDeg2Rad);
        double alphaRate = (alphaRad - lastAlphaRad_) / dt;
        alphaRate = std::clamp(alphaRate, -3.5, 3.5);
        lastAlphaRad_ = alphaRad;
        double alphaDeg = alphaRad * kRad2Deg;
        st.alphaDeg = alphaDeg;

        // Real-time occupant mass & lightweight CG shift (+fwd/-aft, +right/-left)
        double occMassKg = std::clamp(Sanitize(st.occupantMassKg, 0.0, 0.0, 22000.0), 0.0, 22000.0);
        double totalMassKg = params::kMassKg + occMassKg;
        double cgX = std::clamp(Sanitize(st.cgShiftXM, 0.0, -5.0, 5.0) * cfg.cgShiftScale, -2.5, 2.5);
        double cgY = std::clamp(Sanitize(st.cgShiftYM, 0.0, -5.0, 5.0) * cfg.cgShiftScale, -1.8, 1.8);

        // Hydraulic inboard slotted/Fowler flap actuator slew (~2.0 s full transit)
        double flapTarget = st.bFlaps ? 1.0 : 0.0;
        if (!initialized_) {
            flapDeploy_ = flapTarget;
            initialized_ = true;
        } else {
            double maxStep = 0.50 * dt;
            flapDeploy_ += std::clamp(flapTarget - flapDeploy_, -maxStep, maxStep);
        }
        st.flapDeploy = flapDeploy_;

        // Alarm Auto-Disconnect check BEFORE applying AP control (immediate hardware/stall alarms;
        // PULL UP is evaluated fresh at the bottom of Step so active steep ridge climb never self-cancels)
        st.bApAutoDisconnected = false;
        const bool prevSmartClimb = st.bSmartApActive && (st.apClimbMode == 2);
        st.bSmartApActive = false;
        st.apClimbMode = 0;
        const bool anyFire = st.bEngineFireL || st.bEngineFireR || st.bCabinFire;
        auto hasImmediateApAlarm = [&]() {
            return anyFire || (st.Fuel <= 0.01f) || (!st.bEng0 || !st.bEng1) || st.bStall || st.bSpin;
        };
        if (st.bAP && (hasImmediateApAlarm() || (st.bPullUp && !prevSmartClimb))) {
            st.bAP = false;
            st.bApAutoDisconnected = true;
            st.YokeX = 0.0f;
            st.YokeY = 0.0f;
        }

        // Control inputs + Smart Terrain-Following Autopilot & Autothrottle
        double uRoll = Sanitize(st.YokeX, 0.0, -1.0, 1.0);
        double uPitch = Sanitize(st.YokeY, 0.0, -1.0, 1.0);
        double thr = Sanitize(st.Throttle, 0.0, 0.0, 1.0);
        const double distToDestM = std::max(0.0, static_cast<double>(st.DestX - st.X));
        const double effRidgeXM = NormalizeRidgeXM(st.ridgeX, st.DestX);
        const bool inApproachHandback = (st.DestX > 500.0f) && (distToDestM <= kSmartApHandbackDistM);

        if (st.bAP && st.bAirborne) {
            if (!inApproachHandback) {
                // Enroute Smart Terrain-Following AP + Autothrottle
                st.bSmartApActive = true;

                // 1. Waypoint tracking cleanly toward (DestX, Y=0) with smooth capped bank (+/-25 deg)
                double lookX = (st.DestX > 500.0f)
                    ? std::clamp(static_cast<double>(st.DestX - st.X), 600.0, 1400.0)
                    : 1200.0;
                double desiredHdgDeg = std::atan2(-static_cast<double>(st.Y), lookX) * kRad2Deg;
                st.APHeading = static_cast<float>(desiredHdgDeg);
                double hdgErr = std::remainder(desiredHdgDeg - static_cast<double>(st.Heading), 360.0);
                double targetRoll = std::clamp(hdgErr * 1.25, -25.0, 25.0);
                double rollErr = WrapRollDeg180(targetRoll - rollDegIn);
                uRoll = std::clamp(rollErr * 0.085 - (p_ * kRad2Deg) * 0.020, -0.85, 0.85);

                // 2. Terrain & ridge lookahead (cruise AGL ~340 m; early gentle climb +5..+10 deg; urgent steep climb +15..+22 deg)
                double baseTerrainM = std::max(0.0, static_cast<double>(st.terrainAltM));
                double cruiseAltM = baseTerrainM + 340.0;
                double distToRidge = effRidgeXM - static_cast<double>(st.X);
                double agl = static_cast<double>(st.Alt) - baseTerrainM;

                bool urgentRidge = (st.ridgeAlt > 0.0f) && (distToRidge > -150.0) &&
                                   (distToRidge < std::max(700.0, V * 12.0)) &&
                                   (static_cast<double>(st.Alt) < static_cast<double>(st.ridgeAlt) + 120.0);
                bool urgentLive = (st.terrainAheadNearM > 20.0f) &&
                                  (static_cast<double>(st.Alt) < static_cast<double>(st.terrainAheadNearM) + 120.0);
                bool urgentLowAlt = (agl < 180.0);
                bool urgentClimb = urgentRidge || urgentLive || urgentLowAlt;

                bool earlyRidge = (st.ridgeAlt > 0.0f) && (distToRidge > -250.0) &&
                                  (distToRidge < std::max(2000.0, V * 35.0)) &&
                                  (static_cast<double>(st.Alt) < static_cast<double>(st.ridgeAlt) + 180.0);
                bool earlyLive = (st.terrainAheadFarM > 20.0f) &&
                                 (static_cast<double>(st.Alt) < static_cast<double>(st.terrainAheadFarM) + 180.0);
                bool gentleClimb = !urgentClimb && (earlyRidge || earlyLive);

                double targetAltM = cruiseAltM;
                double targetPitchDeg = 0.5;
                if (urgentClimb) {
                    st.apClimbMode = 2;
                    targetAltM = std::max({cruiseAltM,
                                           static_cast<double>(st.ridgeAlt) + 180.0,
                                           static_cast<double>(st.terrainAheadNearM) + 180.0});
                    double deficit = std::max(0.0, targetAltM - static_cast<double>(st.Alt));
                    targetPitchDeg = std::clamp(15.0 + deficit * 0.035, 15.0, 22.0);
                } else if (gentleClimb) {
                    st.apClimbMode = 1;
                    targetAltM = std::max({cruiseAltM,
                                           static_cast<double>(st.ridgeAlt) + 180.0,
                                           static_cast<double>(st.terrainAheadFarM) + 180.0});
                    double deficit = std::max(0.0, targetAltM - static_cast<double>(st.Alt));
                    targetPitchDeg = std::clamp(5.0 + deficit * 0.015, 5.0, 10.0);
                } else {
                    st.apClimbMode = 0;
                    if (st.ridgeAlt > 0.0f && std::abs(distToRidge) < 400.0) {
                        targetAltM = std::max(cruiseAltM, static_cast<double>(st.ridgeAlt) + 180.0);
                    }
                    double altErr = targetAltM - static_cast<double>(st.Alt);
                    double targetVS = std::clamp(altErr * 0.08, -7.0, 7.0);
                    double targetGammaDeg = std::asin(std::clamp(targetVS / std::max(V, 25.0), -0.25, 0.25)) * kRad2Deg;
                    targetPitchDeg = std::clamp(targetGammaDeg + 0.8, -6.0, 9.0);
                }
                st.APAltitude = static_cast<float>(targetAltM);

                // Strict AoA stall protection: Smart AP NEVER exceeds alpha <= 11.5 deg clean / 10.0 deg flaps
                double maxSafeAlphaDeg = (flapDeploy_ > 0.25) ? 10.0 : 11.5;
                double maxSafePitchDeg = gammaRad * kRad2Deg + maxSafeAlphaDeg;
                double minSafeV = (st.bFlaps ? cfg.stallSpeedFlapsMps : cfg.stallSpeedCleanMps) + 8.0;
                if (V < minSafeV) {
                    double spdFactor = std::clamp((V - (minSafeV - 6.0)) / 6.0, 0.0, 1.0);
                    maxSafePitchDeg = std::min(maxSafePitchDeg, -2.0 + 10.0 * spdFactor);
                }
                targetPitchDeg = std::min(targetPitchDeg, maxSafePitchDeg);

                double pitchGain = (st.apClimbMode == 2) ? 0.22 : 0.14;
                double pitchCtrl = (targetPitchDeg - static_cast<double>(st.Pitch)) * pitchGain - (q_ * kRad2Deg) * 0.035;
                double uprightSign = (cosRoll >= 0.0) ? 1.0 : -1.0;
                uPitch = std::clamp(pitchCtrl * uprightSign, -0.85, 1.0);

                // 3. Smart Autothrottle [0.25..1.0]: 65 m/s clean (62-68 m/s), capped < Vfe - 8 m/s when flaps extended
                if (st.Fuel > 0.0f) {
                    if (urgentClimb) {
                        thr = 1.0;
                    } else {
                        double maxFlapSpd = std::max(32.0, cfg.vfeFlapsOverspeedMps - 12.0);
                        double targetSpd = (st.bFlaps || flapDeploy_ >= 0.25) ? std::min(58.0, maxFlapSpd) : 65.0;
                        double spdErr = targetSpd - V;
                        double climbFeed = gentleClimb ? 0.24 : 0.0;
                        double targetThr = std::clamp(0.32 + spdErr * 0.045 + climbFeed, 0.25, 1.0);
                        thr = std::clamp(thr + std::clamp(targetThr - thr, -0.65 * dt, 0.85 * dt), 0.25, 1.0);
                    }
                    st.Throttle = static_cast<float>(thr);
                }
            } else {
                // Approach Handback (<= 1.8 km from destination): disengage Smart AP & autothrottle override;
                // simple flat AP attitude hold lets vanilla approach/landing take over cleanly!
                double hdgErr = std::remainder(static_cast<double>(st.APHeading) - static_cast<double>(st.Heading), 360.0);
                double targetRoll = std::clamp(hdgErr * 0.8, -20.0, 20.0);
                uRoll = std::clamp(WrapRollDeg180(targetRoll - rollDegIn) * 0.055, -0.65, 0.65);
                double altErr = static_cast<double>(st.APAltitude) - static_cast<double>(st.Alt);
                double targetPitch = std::clamp(altErr * 0.04, -6.0, 8.0);
                uPitch = std::clamp((targetPitch - static_cast<double>(st.Pitch)) * 0.10, -0.55, 0.55);
            }
        }

        // Engine thrust (supports asymmetric engine-out & boost)
        if (st.Fuel <= 0.0f) thr = 0.0;
        double engMult = st.bBoost ? params::kBoostMult : 1.0;
        double tL = (st.bEng0 && !st.bEngineFireL) ? (thr * params::kThrustPerEngN * engMult) : 0.0;
        double tR = (st.bEng1 && !st.bEngineFireR) ? (thr * params::kThrustPerEngN * engMult) : 0.0;
        double thrustTotal = tL + tR;
        // Yaw asymmetry from engine out (engine offset ~ 3.2m from centerline)
        double yawMomEng = (tL - tR) * 3.2;

        // 16-Strip X-Plane Blade Element Theory Integration (8 Left + 8 Right)
        const double halfSpan = params::kWingSpanM * 0.5;
        const double dy = halfSpan / params::kHalfStrips;
        const double mu = 1.789e-5; // air dynamic viscosity proxy
        const double nzPrev = std::clamp(static_cast<double>(st.GLoad), -1.5, 4.0);

        double totalLift = 0.0;
        double totalDrag = 0.0;
        double rollMoment = 0.0;
        double pitchMoment = 0.0;
        double yawMomentAero = 0.0;
        int stalledStrips = 0;

        // Airbus A320 automatic low-speed leading-edge slat factor (0 at cruise >=56 m/s, 1 at <=26 m/s)
        double slatT = std::clamp((56.0 - V) / 30.0, 0.0, 1.0);
        double slatDeploy = slatT * slatT * (3.0 - 2.0 * slatT);
        double wingLiftFactor = kBaseWingLiftScale * (1.0 + kWingSlatBoostMax * slatDeploy);

        for (int side = 0; side < 2; ++side) {
            double sideSign = (side == 0) ? -1.0 : +1.0; // 0 = Left (-y), 1 = Right (+y)
            double ice = std::clamp(static_cast<double>(side == 0 ? st.IceL : st.IceR), 0.0, 1.0);
            for (int k = 0; k < params::kHalfStrips; ++k) {
                int idx = side * params::kHalfStrips + k;
                double y = sideSign * (k + 0.5) * dy;
                double chord = params::kStripChordM[k];
                double area = chord * dy;

                // Local yaw-induced airspeed gradient across wingspan (right wing slows down when yawing right r > 0)
                double vLocal = std::max(8.0, V - r_ * y);
                double qLocal = 0.5 * kRhoSeaLevel * vLocal * vLocal;
                double machLocal = (vLocal > 0.1) ? ((vLocal * tasRatio) / aSound) : 0.0;

                // Geometric twist + wing rigging incidence + FEA aeroelastic washout twist (from 1D Euler-Bernoulli FEA)
                double twistDeg = params::kStripTwist0Deg[k] + kWingIncidenceDeg + params::kStripFeaTwistDegPerG[k] * nzPrev;
                // Spanwise partitioning: inboard strips (k <= 4) carry Fowler flaps, outboard (k >= 4) carry ailerons
                double flapShare = (k <= 4) ? 1.0 : 0.0;
                double flapFrac = flapDeploy_ * flapShare;
                double chordEff = chord * (1.0 + 0.14 * flapFrac);
                double areaEff = chordEff * dy;
                double flapStripRad = flapFrac * (7.0 * kDeg2Rad);
                double aileronRad = 0.0;
                if (k >= 4) {
                    aileronRad = -sideSign * uRoll * (17.0 * kDeg2Rad);
                }
                // Roll-rate induced local alpha change (dalpha = p * y / vLocal)
                double dAlphaRoll = (vLocal > 5.0) ? (p_ * y / vLocal) : 0.0;
                // VLM downwash reduction factor (finite wing effective angle of attack)
                double eOswald = params::kOswaldE;
                double alphaLocal = alphaRad + twistDeg * kDeg2Rad + dAlphaRoll;
                alphaLocal *= (params::kVlmCLAlpha / (2.0 * kPi)); // finite-wing slope scaling

                // Extra flow separation from wing icing
                double extraSep = std::clamp(ice * 0.55, 0.0, 0.85);
                double Re = std::max(2.5e5, (rho * std::max(10.0, vLocal) * chordEff) / mu);

                // Flight Physics Lab 2-D polar LUT evaluation (SC20714 supercritical wing section)
                double totalDefl = std::clamp(flapStripRad + aileronRad * 0.6, -28.0 * kDeg2Rad, 28.0 * kDeg2Rad);
                aero::Quality qual{};
                aero::Coeff c2d = aero::evaluate(
                    aero::Foil::SC20714,
                    alphaLocal,
                    machLocal,
                    totalDefl,
                    extraSep,
                    Re,
                    &qual
                );

                // Per-strip Goman-Khrabrov dynamic stall memory (from Flight Physics Lab dynamic.hpp)
                // SC20714 is a cambered supercritical section (alpha_0L ~ -2.4 deg; shifts negative with Fowler flaps).
                double alphaZeroLiftRad = (-2.4 - 6.5 * flapFrac) * kDeg2Rad;
                double alphaEff = alphaLocal - alphaZeroLiftRad;
                auto steadyFn = [this, alphaZeroLiftRad, machLocal, totalDefl, extraSep, Re](double aTest) {
                    return aero::evaluate(aero::Foil::SC20714, aTest + alphaZeroLiftRad, machLocal,
                        totalDefl, extraSep, Re, nullptr).cl;
                };
                aero::stall::Result gk = aero::stall::advance(
                    stallStates_[idx],
                    alphaEff,
                    alphaRate,
                    dt,
                    chordEff,
                    std::max(10.0, vLocal),
                    params::kVlmCLAlpha,
                    steadyFn,
                    nullptr
                );

                // Use attached static curve below 10.5 deg; engage Goman-Khrabrov post-stall drop above 10.5 deg
                double absAlphaLocDeg = std::abs(alphaLocal * kRad2Deg);
                double cl = ((gk.flags & aero::stall::Invalid) || absAlphaLocDeg < 10.5)
                    ? c2d.cl
                    : gk.value;

                // Slotted Fowler flap increments (grounded in Flight-Physics-Lab NACA Report 664 slot.hpp)
                double cmStrip = c2d.cm;
                double cdFlap = 0.0;
                if (flapFrac > 0.01) {
                    double postFade = std::clamp((absAlphaLocDeg - 11.5) / 8.0, 0.0, 1.0);
                    cl += 0.16 * flapFrac * (1.0 - 0.55 * postFade);
                    cdFlap = (0.032 * flapDeploy_ + 0.075 * flapDeploy_ * flapDeploy_) * flapShare;
                    cmStrip -= 0.16 * flapFrac; // aft Cp shift -> nose-down pitching moment
                }

                // Icing penalizes lift and adds parasitic drag
                cl *= (1.0 - 0.30 * ice);
                double cdInduced = (cl * cl) / (kPi * params::kAspectRatio * eOswald);
                double cdWave = (machLocal > 0.72) ? (20.0 * std::pow(machLocal - 0.72, 4.0)) : 0.0;
                double cd = c2d.cd + cdFlap + cdInduced + cdWave + 0.045 * ice;

                double dL = qLocal * areaEff * cl * wingLiftFactor;
                double dD = qLocal * areaEff * cd * kWingDragCalib;
                double dM = qLocal * areaEff * chordEff * cmStrip * kWingCmCalib;

                totalLift += dL;
                totalDrag += dD;
                rollMoment += -sideSign * dL * std::abs(y);
                pitchMoment += dM;
                yawMomentAero += sideSign * dD * std::abs(y); // differential drag yaws into stalled wing

                // Flaps give higher CLmax (lower stall speed) at a slightly lower critical alpha
                double stripStallDeg = (flapFrac > 0.5) ? 13.5 : 15.0;
                bool stripDetached = (absAlphaLocDeg > stripStallDeg && vLocal > 10.0) ||
                                     (absAlphaLocDeg >= 10.5 && gk.attachment < 0.62);
                if (stripDetached) {
                    stalledStrips++;
                }
            }
        }

        // Fuselage parasitic + landing gear + flap-track interference drag
        double cdFus = 0.022 + (st.bGear ? 0.028 : 0.0) + (st.bDoorOpen ? 0.014 : 0.0) + 0.035 * flapDeploy_;
        double dragFus = qDyn * params::kWingAreaM2 * cdFus * kWingDragCalib;
        totalDrag += dragFus;

        // Effective aircraft mass & rigid-body moment shift from walking occupants (deltaM = -deltaR_cg x F)
        double weightN = totalMassKg * kG;
        double stallFracNow = static_cast<double>(stalledStrips) / kTotalStrips;
        st.stallFrac = stallFracNow;

        double cgPitchMoment = -cgX * totalLift;          // aft CG (cgX < 0) -> positive nose-up moment
        double cgRollMoment  = +cgY * weightN * cosRoll;  // occupants walking right (cgY > 0) -> right-wing-down
        pitchMoment += cgPitchMoment;
        rollMoment += cgRollMoment;

        // Deep Stall wing-wake blanking of the horizontal stabilizer (mirrors Flight-Physics-Lab air.hpp)
        double shadow = std::exp(-0.5 * std::pow((alphaDeg - 30.0) / 10.5, 2.0));
        double tailPressureRatio = std::clamp(1.0 - 0.82 * shadow, 0.14, 1.0);
        st.tailPressureRatio = tailPressureRatio;

        // High-alpha swept-wing / aft-CG pitch-up coupling (deep-stall lock-in)
        if (alphaDeg > 17.5) {
            double highAlphaFrac = std::clamp((alphaDeg - 17.5) / 18.0, 0.0, 1.0);
            double deepStallPitchUp = highAlphaFrac * (0.25 + std::max(0.0, -cgX) * 0.65) *
                                      qDyn * params::kWingAreaM2 * params::kMAC_M * 0.22 * kWingCmCalib;
            pitchMoment += deepStallPitchUp;
        }

        // Horizontal tail lift & pitch moment (Flight Physics Lab NACA0012)
        // NO auto-trim by default: uses fixed stabilizer rigging + manual trim offset.
        // Enhanced S-key pitch-up authority & low-speed jet-wash floor for crisp liftoff/maneuvering.
        double flapDownwash = 0.12 * flapDeploy_ * std::clamp(1.0 - std::max(0.0, (std::abs(alphaDeg) - 16.0) / 25.0), 0.15, 1.0);
        double downwash = 0.45 * alphaRad * std::clamp(1.0 - std::max(0.0, (std::abs(alphaDeg) - 18.0) / 30.0), 0.15, 1.0) + flapDownwash;
        double tailArmEff = std::max(4.5, params::kTailArmM + cgX); // aft CG shortens tail arm & degrades stability
        double pitchCmdEff = (uPitch > 0.0) ? std::min(1.25, uPitch * 1.25) : uPitch;
        double elevRad = std::clamp(-pitchCmdEff * (24.0 * kDeg2Rad), -28.0 * kDeg2Rad, 28.0 * kDeg2Rad);
        double stabIncDeg = cfg.tailStaticIncidenceDeg + std::clamp(st.manualPitchTrimDeg, -8.0, 8.0);
        // Include real Airbus elevator-camber / trimmable-stabilizer incidence authority so S-key & push-down feel crisp
        double tailAlpha = (alphaRad - downwash) + (stabIncDeg - pitchCmdEff * 11.5) * kDeg2Rad + (q_ * tailArmEff / std::max(15.0, V));
        aero::Coeff cTail = aero::evaluate(aero::Foil::NACA0012, tailAlpha, mach, elevRad, 0.0, 2e6, nullptr);
        double tailQ = std::max(qDyn, 320.0 + 360.0 * thr) * tailPressureRatio;
        double tailLift = tailQ * params::kHTailAreaM2 * kHTailLiftScale * cTail.cl;

        if (cfg.autoTrimEnabled) {
            double wingCmTrim = -pitchMoment;
            pitchMoment += wingCmTrim * 0.90;
        }
        // Under-wing engine thrust line (ignores TrashJet's visual over-wing mount -> mild nose-up pitch moment)
        double thrustPitchMoment = thrustTotal * cfg.thrustPitchArmM;
        pitchMoment += thrustPitchMoment - tailLift * tailArmEff;
        totalLift += tailLift * 0.35;

        // Post-stall spin autorotation & yaw-roll coupling (NASA TP-2644 / Flight-Physics-Lab principles)
        bool spinRegime = (st.bAirborne && stallFracNow >= 0.35 && alphaDeg > 15.0 && V > 12.0);
        if (spinRegime) {
            double iceAsym = static_cast<double>(st.IceR - st.IceL); // right ice drops right wing -> +r/+p
            double asymDrive = std::clamp(
                0.75 * cgY + 1.40 * iceAsym + 0.55 * (uRoll) + 0.35 * std::sin(rollRad) + 0.95 * r_,
                -2.0, 2.0
            );
            // If tiny asymmetry exists or already spinning, sustain autorotation; opposite control arrests it
            if (std::abs(asymDrive) > 0.08) {
                double spinScale = std::clamp((stallFracNow - 0.30) / 0.45, 0.0, 1.0) *
                                   std::clamp((alphaDeg - 14.0) / 12.0, 0.0, 1.0);
                double spinGain = std::max(qDyn, 550.0) * params::kWingAreaM2 * params::kWingSpanM * 0.095 * spinScale;
                rollMoment += asymDrive * spinGain * 0.65;
                yawMomentAero += asymDrive * spinGain * 1.95;
            }
            // Gyroscopic inertia coupling flattens spin pitch attitude at high spin rates
            pitchMoment += (params::kIzz - params::kIxx) * p_ * r_ * 0.25;
        }

        // Ground vs Airborne integration
        st.liftN = totalLift;
        st.dragN = totalDrag;
        st.rollMomentNm = rollMoment;
        st.pitchMomentNm = pitchMoment;
        st.yawMomentNm = yawMomentAero + yawMomEng;

        if (!st.bAirborne) {
            // Takeoff roll acceleration (GFeel strictly 0.0, GLoad 1.0, Turb 0.0 on ground!)
            double rollingMu = 0.025;
            double normalOnGear = std::max(0.0, weightN - totalLift);
            double ax = (thrustTotal - totalDrag - rollingMu * normalOnGear) / totalMassKg;
            V = std::clamp(V + ax * dt, 0.0, 200.0);
            st.Speed = static_cast<float>(V);
            st.X += static_cast<float>(V * std::cos(hdgRad) * dt);
            st.Y += static_cast<float>(V * std::sin(hdgRad) * dt);
            st.Alt = std::max(0.0f, st.Alt);
            st.GLoad = 1.0f;
            st.GFeel = 0.0f;
            st.Turb = 0.0f;
            smoothedGFeel_ = 0.0;
            st.VS = 0.0f;
            st.bStall = false;
            st.bDeepStall = false;
            st.bSpin = false;
            st.bOverspeed = false;
            st.bBankAngle = false;
            st.bTerrainAhead = false;
            st.bPullUp = false;
            st.bSinkRate = false;
            st.spinRateDegS = 0.0;

            // Responsive ground-roll pitch rotation (S key lifts nose smoothly above 0.6*Vr)
            const double vr = st.bFlaps ? cfg.vrFlapsMps : cfg.vrCleanMps;
            if (uPitch > 0.05 && V >= vr * 0.60) {
                double rotFrac = std::clamp((V - vr * 0.60) / std::max(1.0, vr * 0.40), 0.0, 1.0);
                double targetRotPitch = rotFrac * uPitch * 14.0;
                st.Pitch = static_cast<float>(st.Pitch + std::clamp(targetRotPitch - static_cast<double>(st.Pitch), -10.0 * dt, 18.0 * dt));
            } else if (st.Pitch > 0.0f) {
                st.Pitch = static_cast<float>(std::max(0.0, static_cast<double>(st.Pitch) - 10.0 * dt));
            }

            // Liftoff condition at lowered Vr (~25 m/s flaps / ~30 m/s clean)
            if (V >= vr && (totalLift > weightN * 0.98 || st.Pitch >= 5.0f || (uPitch > 0.20 && V >= vr))) {
                st.bAirborne = true;
                st.Pitch = static_cast<float>(std::max(static_cast<double>(st.Pitch), 6.5));
                st.VS = static_cast<float>(std::max(3.0, V * std::sin(st.Pitch * kDeg2Rad) * 0.65));
            }
            return;
        }

        // Airborne rotational dynamics (physical tail-damped Euler integration, NO artificial pitch spring)
        double attachDampScale = std::max(0.0, 1.0 - 1.35 * stallFracNow);
        double rollDamp = params::kVlmClp * attachDampScale * qDyn * params::kWingAreaM2 * params::kWingSpanM *
                          0.72 * (p_ * params::kWingSpanM / std::max(10.0, 2.0 * V));
        // Vertical fin yaw damping degrades strongly at high alpha (immersed in wing/fuselage wake)
        double finEff = std::clamp(1.0 - 0.85 * std::max(0.0, (alphaDeg - 15.0) / 22.0), 0.14, 1.0);
        // PARE recovery authority: opposite roll/yaw + nose-down pitch break helps arrest spin cleanly
        double antiSpinCtrl = 0.0;
        if (std::abs(r_) > 0.10 && (uRoll * r_ < -0.05)) {
            antiSpinCtrl = std::abs(uRoll) * (uPitch < -0.2 ? 3.0 : 1.2);
        }
        double yawDamp = (0.75 * finEff + antiSpinCtrl * 2.2) * r_ * params::kIzz;

        double pDot = (rollMoment + rollDamp - (0.85 * attachDampScale + 0.15) * p_ * params::kIxx) / params::kIxx;
        double qDot = (pitchMoment - 2.2 * q_ * params::kIyy * tailPressureRatio) / params::kIyy;
        double rDot = (yawMomEng + yawMomentAero - yawDamp) / params::kIzz;

        p_ = std::clamp(p_ + pDot * dt, -3.2, 3.2);
        q_ = std::clamp(q_ + qDot * dt, -1.8, 1.8);
        r_ = std::clamp(r_ + rDot * dt, -2.2, 2.2);

        // Full 360-deg unrestricted roll wrapped continuously across (-180, +180]
        double newRoll = WrapRollDeg180(rollDegIn + p_ * kRad2Deg * dt);
        double newRollRad = newRoll * kDeg2Rad;
        double newCosRoll = std::cos(newRollRad);
        double newSinRoll = std::sin(newRollRad);

        // Stall nose drop (moderated when deep-stall wake lock-in holds nose high)
        // Project body pitch rate q_ through cos(roll) so pushing forward while inverted raises nose!
        double stallDrop = (stallFracNow > 0.35 && !st.bDeepStall) ? (stallFracNow * 6.0 * kDeg2Rad) : 0.0;
        double pitchRateWorldDeg = q_ * newCosRoll * kRad2Deg - stallDrop * newCosRoll * kRad2Deg * 0.35;
        double newPitch = Sanitize(st.Pitch + pitchRateWorldDeg * dt, 0.0, -75.0, 65.0);

        // Smooth lateral centripetal turn rate (NO tan(roll) singularity at +/-90 deg!) + body pitch-in-bank + yaw spin
        double turnRateRad = (totalLift * newSinRoll) / (totalMassKg * std::max(V, 15.0)) + q_ * newSinRoll;
        double turnRateDeg = std::clamp(turnRateRad * kRad2Deg, -90.0, 90.0);
        double newHeading = std::remainder(st.Heading + (turnRateDeg + r_ * kRad2Deg) * dt, 360.0);

        // Translational energy equation
        double ax = (thrustTotal - totalDrag - weightN * std::sin(gammaRad)) / totalMassKg;
        V = std::clamp(V + ax * dt, 12.0, 210.0);

        // Load factor & vertical speed update (supports negative-G & inverted flight cleanly!)
        double nz = std::clamp(totalLift / weightN, -2.5, 4.5);
        double ayZ = (totalLift * newCosRoll - weightN) / totalMassKg;
        double newVS = std::clamp(st.VS + ayZ * dt, -65.0, 45.0);
        // Gentle blend toward pitch-implied vertical velocity ONLY in calm upright attached flight
        if (stallFracNow < 0.3 && newCosRoll > 0.45 && nz > 0.65) {
            double kinVS = V * std::sin(std::clamp(newPitch * kDeg2Rad * 0.85, -0.7, 0.6));
            newVS += (kinVS - newVS) * std::min(1.0, dt * 1.4);
        }

        // Clean go-around clears landing bounce / porpoising state
        if (st.Alt > 25.0f) {
            st.bounceCount = 0;
            st.bPorpoising = false;
        }

        double newAlt = st.Alt + newVS * dt;
        // Clean departure liftoff guard: on initial rotation off the departure runway (Alt ~ 0, positive pitch & thrust),
        // prevent 1-frame aerodynamic settle from snapping back onto ground contact before climb establishes.
        if (newAlt <= 0.0 && st.bAirborne && st.X < 1500.0f && st.Throttle > 0.4f && newPitch > 2.0 && V > 22.0) {
            newVS = std::max(newVS, 1.5);
            newAlt = std::max(0.05, newVS * dt);
        }
        // Ground contact check (4 regimes: crash, gear-up belly scrape, oleo-pneumatic bounce/porpoising, soft landing)
        if (newAlt <= 0.0) {
            if (newVS < -14.0 || std::abs(newRoll) > 25.0 || st.Pitch < -18.0 || (!st.bGear && newVS < -6.0)) {
                // 1. Catastrophic crash
                st.bCrashed = true;
                st.Hull = 0.0f;
                newAlt = 0.0;
                newVS = 0.0;
            } else if (!st.bGear) {
                // 2. Gear-up soft belly scrape (no oleo-pneumatic bounce)
                newAlt = 0.0;
                if (newVS < -1.0) {
                    st.Hull = std::max(0.0f, st.Hull - static_cast<float>((-newVS - 1.0) * 3.5));
                    if (st.Hull <= 0.0f) st.bCrashed = true;
                }
                newVS = 0.0;
                V = std::max(0.0, V - 18.0 * dt);
                st.bPorpoising = false;
                if (!st.bCrashed && st.X >= st.DestX * 0.90f) {
                    st.bLanded = true;
                    st.bAirborne = false;
                }
            } else if (cfg.landingBounceEnabled && st.bGear && st.bAirborne && newVS <= -cfg.hardLandingBounceVsMps) {
                // 3. Hard-landing oleo-pneumatic bounce & porpoising
                double impactVs = -newVS;
                double liftRatio = std::clamp(totalLift / weightN, 0.0, 1.35);
                bool noseFirst = (newPitch < 0.0) || (st.bounceCount >= 1 && newPitch < 1.5);
                double eBase = std::clamp(0.30 + 0.030 * (impactVs - cfg.hardLandingBounceVsMps), 0.30, 0.56);
                double eLift = 0.12 * std::max(0.0, liftRatio - 0.65);
                double eEff = noseFirst
                    ? std::clamp(eBase + eLift + 0.14, 0.38, 0.72)
                    : std::clamp((eBase + eLift) * std::pow(0.84, st.bounceCount), 0.24, 0.62);
                double reboundVS = std::clamp(impactVs * eEff, 1.2, 9.5);

                if (noseFirst) {
                    // NLG (+8.8 m ahead of CG) kicks nose UP sharply -> porpoising oscillation
                    q_ = std::clamp(q_ + std::clamp(0.075 * impactVs, 0.20, 0.95), -1.5, 1.5);
                    newPitch = std::clamp(newPitch + 0.65 * impactVs, -15.0, 22.0);
                    st.bPorpoising = true;
                } else {
                    // MLG (-1.35 m behind CG) kicks nose DOWN (derotation moment)
                    q_ = std::clamp(q_ - std::clamp(0.045 * impactVs, 0.12, 0.55), -1.5, 1.5);
                    newPitch = std::clamp(newPitch - 0.35 * impactVs, -15.0, 22.0);
                }

                newAlt = std::max(0.12, reboundVS * dt);
                newVS = reboundVS;
                st.bounceCount++;
                st.lastTouchdownVsMps = impactVs;
                nz = std::clamp(1.0 + impactVs * 0.42, 1.0, 4.5);
                V = std::max(18.0, V * (1.0 - 0.025 * std::min(1.0, impactVs / 10.0)));
                if (impactVs > 4.5) {
                    float dmg = static_cast<float>((impactVs - 4.5) * (noseFirst ? 4.6 : 3.2));
                    st.Hull = std::max(0.0f, st.Hull - dmg);
                    if (st.Hull <= 0.0f) {
                        st.bCrashed = true;
                        newAlt = 0.0;
                        newVS = 0.0;
                    }
                }
                if (!st.bCrashed) {
                    st.bLanded = false;
                    st.bAirborne = true;
                }
            } else {
                // 4. Soft / settled landing (preserve bounceCount for post-landing telemetry; cleared on go-around >25m)
                newAlt = 0.0;
                newVS = 0.0;
                st.bPorpoising = false;
                if (st.X >= st.DestX * 0.90f) {
                    st.bLanded = true;
                    st.bAirborne = false;
                }
            }
        }

        st.Roll = static_cast<float>(newRoll);
        st.Pitch = static_cast<float>(newPitch);
        st.Heading = static_cast<float>(newHeading);
        st.Speed = static_cast<float>(V);
        st.VS = static_cast<float>(newVS);
        st.Alt = static_cast<float>(std::max(0.0, newAlt));
        st.GLoad = static_cast<float>(nz);
        {
            const double targetGFeel = ComputeTargetGFeel(nz);
            smoothedGFeel_ += (targetGFeel - smoothedGFeel_) * std::min(1.0, dt * 5.0);
            if (targetGFeel == 0.0 && std::abs(smoothedGFeel_) < 1e-4) {
                smoothedGFeel_ = 0.0;
            }
            st.GFeel = static_cast<float>(smoothedGFeel_);
        }
        st.YokeX = static_cast<float>(uRoll);
        st.YokeY = static_cast<float>(uPitch);
        st.X += static_cast<float>(V * std::cos(newHeading * kDeg2Rad) * dt);
        st.Y += static_cast<float>(V * std::sin(newHeading * kDeg2Rad) * dt);

        // Fuel consumption
        double burn = (thr * 0.00045 + (st.bBoost ? 0.0020 : 0.0)) * dt;
        st.Fuel = static_cast<float>(std::max(0.0, st.Fuel - burn));

        // Airbus/Boeing FWC + EGPWS/GPWS Warning Flags
        double vStall = st.bFlaps ? cfg.stallSpeedFlapsMps : cfg.stallSpeedCleanMps;
        double alphaStallWarnDeg = 15.0 - 1.5 * flapDeploy_;
        st.bStall = (V < vStall) || (st.stallFrac >= 0.38) || (std::abs(st.alphaDeg) > alphaStallWarnDeg);
        st.bDeepStall = (st.bAirborne && st.alphaDeg >= 24.0 && st.tailPressureRatio < 0.55);
        st.spinRateDegS = r_ * kRad2Deg;
        st.bSpin = (st.bAirborne && st.bStall && (std::abs(r_) > 0.32 || (st.stallFrac >= 0.45 && std::abs(p_) > 0.55)));
        double vLim = (flapDeploy_ > 0.25) ? cfg.vfeFlapsOverspeedMps : cfg.vmoOverspeedMps;
        st.bOverspeed = (V >= vLim);
        st.bBankAngle = (std::abs(newRoll) > cfg.bankAngleWarnDeg);

        // GPWS Mode 1: Sink Rate (2.5x less sensitive than legacy thresholds)
        st.bSinkRate = (newVS < -26.25) || (newAlt < 750.0 && newVS < -18.75);
        bool sinkPullUp = (newAlt < 350.0 && newVS < -37.5);

        // GPWS Mode 4: Too Low Gear / Too Low Flaps when approaching destination airport
        double postDistToDestM = std::max(0.0, static_cast<double>(st.DestX - st.X));
        bool nearDest = (st.DestX > 500.0f) && (postDistToDestM <= cfg.approachWarnDistNm * 1852.0);
        st.bTooLowGear = st.bAirborne && nearDest && (!st.bGear) && (newAlt < cfg.tooLowGearAltM);
        st.bTooLowFlaps = st.bAirborne && nearDest && (!st.bFlaps && flapDeploy_ < 0.25) && (newAlt < cfg.tooLowFlapsAltM);

        // EGPWS Mode 2 / FLTA: Reliable TERRAIN AHEAD & PULL UP regardless of gear state,
        // suppressed ONLY inside destination airport's final landing corridor (<1.8 km, gear down, gentle descent).
        // Use bVanillaGpws (NEVER our own latched st.bGpws) so TERRAIN AHEAD caution never self-escalates into PULL UP!
        const bool vanillaGpws = st.bVanillaGpws;
        const bool inFinalLandingCorridor = (st.DestX > 500.0f) && (postDistToDestM < kSmartApHandbackDistM) &&
                                            st.bGear && (newVS > -12.0);
        const double distToRidge = effRidgeXM - static_cast<double>(st.X);
        const double aglNow = std::max(0.0, newAlt - static_cast<double>(st.terrainAltM));

        bool steepRidgeAhead = (st.ridgeAlt > 0.0f) && (distToRidge > -150.0) &&
                               (distToRidge < std::max(1200.0, V * 22.0)) && (newAlt < static_cast<double>(st.ridgeAlt) + 160.0);
        bool steepRidgeCritical = (st.ridgeAlt > 0.0f) && (distToRidge > -100.0) &&
                                  (distToRidge < std::max(450.0, V * 7.5)) && (newAlt < static_cast<double>(st.ridgeAlt) + 85.0) &&
                                  (newVS < 4.5 && newPitch < 10.0);
        bool liveTerrainAhead = (st.terrainAheadFarM > 20.0f) &&
                                (newAlt + std::min(newVS, 6.0) * 12.0 < static_cast<double>(st.terrainAheadFarM) + 120.0);
        bool liveTerrainCritical = (st.terrainAheadNearM > 20.0f) &&
                                   (newAlt + std::min(newVS, 6.0) * 6.0 < static_cast<double>(st.terrainAheadNearM) + 75.0) &&
                                   (newVS < 4.5 && newPitch < 10.0);
        bool lowAltClosure = (aglNow < 220.0 && newPitch < -6.0);
        bool lowAltPullUp = (aglNow < 140.0 && newVS < -8.0);

        st.bTerrainAhead = (!inFinalLandingCorridor) && (vanillaGpws || steepRidgeAhead || liveTerrainAhead || lowAltClosure);
        st.bPullUp = sinkPullUp || ((!inFinalLandingCorridor) && (vanillaGpws || steepRidgeCritical || liveTerrainCritical || lowAltPullUp));
        st.bGpws = st.bTerrainAhead || st.bPullUp;

        // Post-warning Alarm Auto-Disconnect: clear bAP immediately if any serious alarm triggered this step
        // (neutralizing AP's commanded yoke so stick never stays frozen!).
        // Note: while Smart AP is actively executing a steep ridge climb (apClimbMode == 2),
        // let Smart AP finish clearing the ridge unless truly diving/critical (lowAltPullUp / sinkPullUp)!
        bool apPullUpDisconnect = st.bPullUp && !(st.bSmartApActive && st.apClimbMode == 2 && !lowAltPullUp && !sinkPullUp);
        bool postApAlarm = anyFire || (st.Fuel <= 0.01f) || (!st.bEng0 || !st.bEng1) || st.bStall || st.bSpin || apPullUpDisconnect;
        if (st.bAP && postApAlarm) {
            st.bAP = false;
            st.bApAutoDisconnected = true;
            st.bSmartApActive = false;
            st.apClimbMode = 0;
            st.YokeX = 0.0f;
            st.YokeY = 0.0f;
        }
    }

private:
    std::array<aero::stall::State, kTotalStrips> stallStates_{};
    double p_ = 0.0;
    double q_ = 0.0;
    double r_ = 0.0;
    double lastAlphaRad_ = 0.0;
    double flapDeploy_ = 0.0;
    double smoothedGFeel_ = 0.0;
    bool initialized_ = false;
};

} // namespace apbu
