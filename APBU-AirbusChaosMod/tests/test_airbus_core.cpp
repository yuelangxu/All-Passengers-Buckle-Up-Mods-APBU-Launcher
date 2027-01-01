// Standalone unit test suite verifying every core module of APBU_AirbusCore
#include <cassert>
#include <cmath>
#include <iostream>
#include <vector>
#include <string>
#include "../src/aero_bet_engine.hpp"
#include "../src/yoke_mixer.hpp"
#include "../src/fleet_manager.hpp"
#include "../src/pa_mixer.hpp"
#include "../src/airbus_audio.hpp"
#include "../src/tab_player_overlay.hpp"
#include "../src/tug_trailer_physics.hpp"
#include "../src/ipc_protocol.hpp"
#include "../src/plane_door_sync.hpp"
#include "../src/treadmill_flight_sync.hpp"
#include "../src/cabin_gauge_overlay.hpp"
#include "../src/world_weather_events.hpp"
#include "../src/multi_plane_isolation.hpp"
#include <cstdio>
#include <unordered_set>

using namespace apbu;

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; std::cout << "[PASS] " << msg << "\n"; } \
    else { g_fail++; std::cerr << "[FAIL] " << msg << "\n"; } \
} while (0)

int main() {
    std::cout << "=== APBU AirbusChaosMod Core Unit Tests ===\n";

    // 1. Flight Physics Lab BET + Goman-Khrabrov Aerodynamics
    {
        AeroBetEngine eng;
        AeroConfig cfg;
        FlightState st;
        st.Alt = 1500.0f;
        st.Speed = 88.0f;
        st.Pitch = 2.5f;
        st.Throttle = 0.65f;
        st.bAirborne = true;
        st.bGear = false;
        st.bPower = true;
        st.bEng0 = true;
        st.bEng1 = true;

        for (int i = 0; i < 400; ++i) eng.Step(st, 0.02, cfg);
        std::cout << "   CRUISE: V=" << st.Speed << " alt=" << st.Alt << " pitch=" << st.Pitch
                  << " vs=" << st.VS << " a=" << st.alphaDeg << " g=" << st.GLoad
                  << " stallFrac=" << st.stallFrac << " L=" << st.liftN << " D=" << st.dragN << "\n";
        CHECK(std::isfinite(st.Speed) && std::isfinite(st.Alt) && std::isfinite(st.GLoad),
              "BET cruise: all states finite");
        CHECK(st.Speed > 40.0f && st.Speed < 200.0f, "BET cruise: realistic airspeed");
        CHECK(!st.bStall, "BET cruise: not stalled");

        // Stall trigger check (low speed < 24 m/s + high pitch)
        st.Speed = 19.0f;
        st.Pitch = 22.0f;
        st.VS = -2.0f;
        st.Throttle = 0.0f;
        for (int i = 0; i < 40; ++i) eng.Step(st, 0.02, cfg);
        CHECK(st.bStall, "BET stall: low-speed / high-AoA triggers bStall");

        // Overspeed trigger check
        st.bFlaps = false;
        st.Speed = 148.0f;
        st.Pitch = 0.0f;
        st.VS = 0.0f;
        st.Throttle = 1.0f;
        eng.Step(st, 0.02, cfg);
        CHECK(st.bOverspeed, "BET overspeed: redline triggers bOverspeed");

        // Bank angle check (raised to > 80 deg: quiet at 75 deg, warns at 85 deg)
        st.Roll = 75.0f;
        eng.Step(st, 0.02, cfg);
        bool quietAt75 = !st.bBankAngle;
        st.Roll = 85.0f;
        eng.Step(st, 0.02, cfg);
        CHECK(quietAt75 && st.bBankAngle, "BET bank angle: quiet at 75 deg, |Roll| > 80 deg triggers bBankAngle");

        // EGPWS Terrain Ahead + Pull Up check (reliable even with gear DOWN enroute; suppressed only in <1.8km landing corridor)
        {
            AeroBetEngine tEng;
            FlightState ts;
            ts.bAirborne = true; ts.bGear = false; ts.Speed = 95.0f; ts.Alt = 600.0f;
            ts.DestX = 12000.0f; ts.X = 1000.0f; ts.ridgeX = 1600.0f; ts.ridgeAlt = 650.0f; ts.Pitch = 0.0f; ts.Throttle = 0.7f;
            tEng.Step(ts, 0.02, cfg);
            CHECK(ts.bTerrainAhead && ts.bPullUp, "EGPWS: gear UP + steep ridge ahead triggers TERRAIN AHEAD + PULL UP");

            // With gear DOWN enroute (distToDestM = 11 km > 1.8 km) -> MUST STILL fire TERRAIN AHEAD + PULL UP!
            ts.bGear = true; ts.bGpws = false;
            tEng.Step(ts, 0.02, cfg);
            CHECK(ts.bTerrainAhead && ts.bPullUp, "EGPWS: gear DOWN enroute toward ridge STILL triggers TERRAIN AHEAD + PULL UP");

            // Inside destination final landing corridor (<1.8 km, gear DOWN, gentle descent VS > -12 m/s) -> suppressed!
            FlightState landTs;
            landTs.bAirborne = true; landTs.bGear = true; landTs.Speed = 55.0f; landTs.Alt = 110.0f;
            landTs.DestX = 12000.0f; landTs.X = 10800.0f; landTs.Pitch = -3.0f; landTs.VS = -4.0f; landTs.Throttle = 0.3f;
            AeroBetEngine lEng;
            lEng.Step(landTs, 0.02, cfg);
            CHECK(!landTs.bTerrainAhead && !landTs.bPullUp,
                  "EGPWS: suppressed ONLY inside destination <1.8 km final landing corridor with gear down & gentle descent");
        }

        // GPWS Sink Rate check (2.5x less sensitive: quiet at -12.5/-15 m/s, fires at -20 low-alt / -28 normal / -40 pull-up)
        {
            AeroBetEngine sEng;
            FlightState ss;
            ss.bAirborne = true; ss.bGear = true; ss.Speed = 80.0f; ss.Alt = 500.0f;
            ss.VS = -12.5f; ss.Pitch = -5.0f; ss.Throttle = 0.2f;
            sEng.Step(ss, 0.02, cfg);
            CHECK(!ss.bSinkRate, "GPWS Sink Rate (2.5x less sensitive): VS=-12.5 m/s at 500m stays quiet");

            ss.Alt = 500.0f; ss.VS = -20.5f;
            sEng.Step(ss, 0.02, cfg);
            CHECK(ss.bSinkRate && !ss.bPullUp, "GPWS Sink Rate: VS=-20.5 m/s (< -18.75) below 750m triggers SINK RATE");

            ss.Alt = 1200.0f; ss.VS = -28.0f;
            sEng.Step(ss, 0.02, cfg);
            CHECK(ss.bSinkRate, "GPWS Sink Rate: VS=-28.0 m/s (< -26.25) high-alt triggers SINK RATE");

            ss.Alt = 250.0f; ss.VS = -40.0f;
            sEng.Step(ss, 0.02, cfg);
            CHECK(ss.bSinkRate && ss.bPullUp, "GPWS Sink Rate: VS=-40.0 m/s (< -37.5) below 350m escalates to PULL UP");
        }

        // Asymmetric icing roll moment check
        FlightState iceSt;
        iceSt.Alt = 2000.0f; iceSt.Speed = 90.0f; iceSt.Pitch = 3.0f; iceSt.bAirborne = true;
        iceSt.IceL = 0.9f; iceSt.IceR = 0.0f;
        AeroBetEngine iceEng;
        iceEng.Step(iceSt, 0.02, cfg);
        CHECK(std::abs(iceSt.rollMomentNm) > 1000.0, "BET asymmetric wing icing produces nonzero roll moment");

        // Auto-trim OFF by default check
        CHECK(!cfg.autoTrimEnabled, "AeroConfig: autoTrimEnabled is FALSE by default");

        // Dynamic CG shift (longitudinal: aft CG pitches nose up, forward CG pitches nose down)
        {
            auto runCgCase = [&](double cgX, double cgY) {
                AeroBetEngine e;
                AeroConfig c;
                FlightState s;
                s.Alt = 1500.0f; s.Speed = 88.0f; s.Pitch = 2.5f; s.Throttle = 0.65f;
                s.bAirborne = true; s.bGear = false; s.bPower = true; s.bEng0 = true; s.bEng1 = true;
                s.occupantMassKg = 2400.0; s.cgShiftXM = cgX; s.cgShiftYM = cgY; s.occupantCount = 30;
                for (int i = 0; i < 80; ++i) e.Step(s, 0.02, c);
                return s;
            };
            FlightState sNeut = runCgCase(0.0, 0.0);
            FlightState sAft  = runCgCase(-0.65, 0.0);
            FlightState sFwd  = runCgCase(+0.65, 0.0);
            std::cout << "   CG_LONG: pitch_fwd=" << sFwd.Pitch << " pitch_neut=" << sNeut.Pitch
                      << " pitch_aft=" << sAft.Pitch << "\n";
            CHECK(sAft.Pitch > sNeut.Pitch + 2.0f && sFwd.Pitch < sNeut.Pitch - 1.5f,
                  "Dynamic CG longitudinal: aft CG pitches nose up & fwd CG pitches nose down (no auto-trim)");

            // Dynamic CG shift (lateral: crowd moving right rolls aircraft right-wing-down)
            FlightState sLat = runCgCase(0.0, +0.45);
            std::cout << "   CG_LAT: roll=" << sLat.Roll << " rollMom=" << sLat.rollMomentNm << "\n";
            CHECK(sLat.rollMomentNm > 5000.0 && sLat.Roll > 3.0f,
                  "Dynamic CG lateral: right-side crowd produces right-wing-down roll");
        }

        // Deep Stall (T-tail / high-alpha wing-wake blanking)
        {
            AeroBetEngine dEng;
            AeroConfig dCfg;
            FlightState ds;
            ds.Alt = 3000.0f; ds.Speed = 44.0f; ds.Pitch = 20.0f; ds.VS = -8.0f;
            ds.Throttle = 0.05f; ds.bAirborne = true; ds.bGear = false; ds.bPower = true; ds.bEng0 = true; ds.bEng1 = true;
            ds.occupantMassKg = 2500.0; ds.cgShiftXM = -0.85; ds.YokeY = 1.0f;
            bool enteredDeep = false;
            double minTailQ = 1.0;
            double maxAlpha = 0.0;
            for (int i = 0; i < 200; ++i) {
                dEng.Step(ds, 0.02, dCfg);
                minTailQ = std::min(minTailQ, ds.tailPressureRatio);
                maxAlpha = std::max(maxAlpha, ds.alphaDeg);
                if (ds.bDeepStall) enteredDeep = true;
            }
            std::cout << "   DEEP_STALL: maxAlpha=" << maxAlpha << " minTailQ=" << minTailQ
                      << " enteredDeep=" << enteredDeep << " vs=" << ds.VS << "\n";
            CHECK(enteredDeep && minTailQ < 0.55 && maxAlpha >= 24.0,
                  "Deep Stall: aft CG + high AoA blanks tail wake (tailPressureRatio < 0.55) and sets bDeepStall");
        }

        // Stall Spin + PARE Recovery
        {
            AeroBetEngine spEng;
            AeroConfig spCfg;
            FlightState sp;
            sp.Alt = 4500.0f; sp.Speed = 40.0f; sp.Pitch = 22.0f; sp.VS = -6.0f;
            sp.Throttle = 0.1f; sp.bAirborne = true; sp.bGear = false; sp.bPower = true; sp.bEng0 = true; sp.bEng1 = true;
            sp.IceL = 0.85f; sp.cgShiftYM = -0.30; sp.YokeY = 0.9f; sp.YokeX = -0.4f;
            bool enteredSpin = false;
            double maxSpinRate = 0.0;
            for (int i = 0; i < 250; ++i) {
                spEng.Step(sp, 0.02, spCfg);
                maxSpinRate = std::max(maxSpinRate, std::abs(sp.spinRateDegS));
                if (sp.bSpin) enteredSpin = true;
            }
            std::cout << "   SPIN_ENTRY: entered=" << enteredSpin << " maxSpinRate=" << maxSpinRate
                      << " deg/s hdg=" << sp.Heading << " alt=" << sp.Alt << " alpha=" << sp.alphaDeg << "\n";
            CHECK(enteredSpin && maxSpinRate > 20.0,
                  "Stall Spin: asymmetric stall enters sustained autorotation (bSpin=true, |r| > 20 deg/s)");

            // PARE Recovery: Power idle, neutralize asymmetry, opposite roll/yaw, nose-down pitch break
            double dirSign = (sp.spinRateDegS >= 0.0) ? 1.0 : -1.0;
            sp.Throttle = 0.0f; sp.IceL = 0.0f; sp.IceR = 0.0f; sp.cgShiftYM = 0.0;
            sp.YokeY = -1.0f; sp.YokeX = static_cast<float>(-dirSign * 0.9);
            bool recovered = false;
            for (int i = 0; i < 400; ++i) {
                spEng.Step(sp, 0.02, spCfg);
                if (!sp.bSpin && sp.alphaDeg < 16.0) { recovered = true; break; }
            }
            std::cout << "   SPIN_RECOVER: recovered=" << recovered << " spin=" << sp.bSpin
                      << " r=" << sp.spinRateDegS << " alpha=" << sp.alphaDeg << " V=" << sp.Speed << "\n";
            CHECK(recovered && std::isfinite(sp.Speed) && std::isfinite(sp.Heading),
                  "Stall Spin PARE Recovery: exits spin cleanly with finite state");
        }

        // Slotted Fowler Flap Aerodynamics (clean vs flaps-down)
        {
            auto makeFlapState = [](bool bFlaps, float spd, float pitch) {
                FlightState s;
                s.Alt = 1000.0f; s.Speed = spd; s.Pitch = pitch; s.Throttle = 0.5f;
                s.bAirborne = true; s.bGear = false; s.bPower = true; s.bEng0 = true; s.bEng1 = true;
                s.bFlaps = bFlaps;
                return s;
            };
            AeroBetEngine eClean, eFlaps;
            FlightState sClean = makeFlapState(false, 65.0f, 3.0f);
            FlightState sFlaps = makeFlapState(true,  65.0f, 3.0f);
            eClean.Step(sClean, 0.02, cfg);
            eFlaps.Step(sFlaps, 0.02, cfg);
            std::cout << "   FLAPS_65: L_clean=" << sClean.liftN << " L_flaps=" << sFlaps.liftN
                      << " D_clean=" << sClean.dragN << " D_flaps=" << sFlaps.dragN
                      << " M_clean=" << sClean.pitchMomentNm << " M_flaps=" << sFlaps.pitchMomentNm << "\n";
            CHECK(sFlaps.liftN > sClean.liftN * 1.25 && sFlaps.dragN > sClean.dragN * 1.40,
                  "Flaps aero: flaps deployed produces significantly higher lift (>1.25x) and drag (>1.40x)");

            // Distinct untrimmed pitching moment / trim shift over 60 steps
            AeroBetEngine eCleanT, eFlapsT;
            FlightState tClean = makeFlapState(false, 65.0f, 3.0f);
            FlightState tFlaps = makeFlapState(true,  65.0f, 3.0f);
            double initMdiff = std::abs(sFlaps.pitchMomentNm - sClean.pitchMomentNm);
            for (int i = 0; i < 60; ++i) {
                eCleanT.Step(tClean, 0.02, cfg);
                eFlapsT.Step(tFlaps, 0.02, cfg);
            }
            std::cout << "   FLAPS_TRIM: initMdiff=" << initMdiff
                      << " pitch_clean=" << tClean.Pitch << " pitch_flaps=" << tFlaps.Pitch << "\n";
            CHECK(initMdiff > 10000.0 && std::abs(tFlaps.Pitch - tClean.Pitch) > 0.5f,
                  "Flaps aero: flaps produce distinct pitching moment & untrimmed pitch shift");

            // Lower stall speed with flaps deployed (V = 21.5 m/s: below 24 clean, above 19 flaps!)
            AeroBetEngine eStC, eStF;
            FlightState stClean = makeFlapState(false, 21.5f, 4.0f);
            FlightState stFlaps = makeFlapState(true,  21.5f, 4.0f);
            eStC.Step(stClean, 0.02, cfg);
            eStF.Step(stFlaps, 0.02, cfg);
            CHECK(stClean.bStall && !stFlaps.bStall && stFlaps.liftN > stClean.liftN,
                  "Flaps aero: lowers stall speed (21.5 m/s stalls clean, flies un-stalled with flaps)");

            // Flap-extended overspeed placard Vfe (V = 95 m/s)
            AeroBetEngine eOvC, eOvF;
            FlightState ovClean = makeFlapState(false, 95.0f, 0.0f);
            FlightState ovFlaps = makeFlapState(true,  95.0f, 0.0f);
            eOvC.Step(ovClean, 0.02, cfg);
            eOvF.Step(ovFlaps, 0.02, cfg);
            CHECK(!ovClean.bOverspeed && ovFlaps.bOverspeed,
                  "Flaps aero: Vfe overspeed placard triggers at 95 m/s with flaps down, not clean");
        }

        // Under-wing engine thrust line (mild nose-up pitch moment, NOT over-wing nose-down)
        {
            AeroBetEngine eLo, eHi;
            FlightState sLo, sHi;
            sLo.Alt = 1500.0f; sLo.Speed = 90.0f; sLo.Pitch = 2.0f; sLo.bAirborne = true; sLo.Throttle = 0.0f;
            sHi = sLo; sHi.Throttle = 1.0f;
            eLo.Step(sLo, 0.02, cfg);
            eHi.Step(sHi, 0.02, cfg);
            std::cout << "   THRUST_LINE: M_idle=" << sLo.pitchMomentNm << " M_toga=" << sHi.pitchMomentNm << "\n";
            CHECK(sHi.pitchMomentNm > sLo.pitchMomentNm + 20000.0,
                  "Under-wing thrust line: full thrust pitches nose UP (no over-wing nose-down tendency)");
        }

        // GPWS Mode 4 destination approach (TOO LOW, GEAR / TOO LOW, FLAPS)
        {
            auto checkMode4 = [&](float distM, float altM, bool bGear, bool bFlaps) {
                AeroBetEngine e;
                FlightState s;
                s.bAirborne = true; s.DestX = 12000.0f; s.X = 12000.0f - distM;
                s.Alt = altM; s.Speed = 72.0f; s.Pitch = 2.0f; s.Throttle = 0.35f;
                s.bGear = bGear; s.bFlaps = bFlaps;
                e.Step(s, 0.02, cfg);
                return s;
            };
            auto mBoth = checkMode4(2000.0f, 120.0f, false, false);
            auto mFlap = checkMode4(2000.0f, 120.0f, true,  false);
            auto mGear = checkMode4(2000.0f, 120.0f, false, true);
            auto mFar  = checkMode4(9000.0f, 120.0f, false, false);
            CHECK(mBoth.bTooLowGear && mBoth.bTooLowFlaps,
                  "GPWS Mode 4: within 3NM + low alt + gear/flaps UP triggers BOTH TooLowGear & TooLowFlaps");
            CHECK(!mFlap.bTooLowGear && mFlap.bTooLowFlaps,
                  "GPWS Mode 4: gear DOWN + flaps UP triggers TooLowFlaps only");
            CHECK(mGear.bTooLowGear && !mGear.bTooLowFlaps,
                  "GPWS Mode 4: gear UP + flaps DOWN triggers TooLowGear only");
            CHECK(!mFar.bTooLowGear && !mFar.bTooLowFlaps,
                  "GPWS Mode 4: far from destination (>3NM) suppresses Mode 4 warnings");
        }
    }

    // 2. Weighted-Average Multi-Yoke Mixer + Strict WASD-Only DUAL INPUT
    {
        YokeMixer mix;
        mix.SetSeatWeight(100, 1.0); // Captain
        mix.SetSeatWeight(200, 1.0); // Equal-weight copilot
        mix.SetSeatWeight(300, 0.5); // Toilet pilot seat

        // Single pilot = 100% authority
        mix.SubmitInput(100, 1, 0.8, -0.4, 0.5, false, 1.0);
        auto o1 = mix.Compute(1.0);
        CHECK(std::abs(o1.yokeX - 0.8) < 1e-6 && !o1.bDualInput, "Mixer single pilot gives 100% authority, no DUAL INPUT");

        // One pilot steering + second pilot pushing THROTTLE ONLY -> MUST NOT trigger DUAL INPUT!
        mix.SubmitInput(200, 2, 0.0, 0.0, 1.0, false, 1.02);
        auto oThr = mix.Compute(1.02);
        CHECK(!oThr.bDualInput, "Mixer: steering + throttle-only does NOT trigger DUAL INPUT");

        // Two equal-weight pilots pulling opposite left/right -> cancel to 0 AND trigger DUAL INPUT!
        mix.SubmitInput(200, 2, -0.8, 0.0, 0.0, false, 1.05);
        auto oOpp = mix.Compute(1.05);
        CHECK(std::abs(oOpp.yokeX) < 1e-6 && oOpp.bDualInput, "Mixer: equal opposite yoke cancels to 0 and triggers DUAL INPUT");

        // Two-to-one input weight ratio.
        mix.Clear();
        mix.SetSeatWeight(100, 1.0);
        mix.SetSeatWeight(200, 0.5);
        mix.SubmitInput(100, 1, 1.0, 0.0, 0.0, false, 2.0);
        mix.SubmitInput(200, 2, -0.5, 0.0, 0.0, false, 2.0);
        auto oW = mix.Compute(2.0);
        CHECK(std::abs(oW.yokeX - 0.5) < 1e-6 && oW.bDualInput, "Mixer: asymmetric weighted average = +0.5 and triggers DUAL INPUT");

        // Drag throttle isolation (>= 9.5)
        mix.Clear();
        mix.SubmitInput(100, 1, 0.0, 0.0, 10.75, false, 3.0);
        mix.SubmitInput(200, 2, 0.0, 0.0, -0.5, false, 3.0);
        auto oDrag = mix.Compute(3.0);
        CHECK(oDrag.hasDragThrottle && std::abs(oDrag.dragThrottle - 0.75) < 1e-6, "Mixer: drag throttle >= 9.5 isolated from keyboard throttle");
    }

    // 3. FleetManager: Twin Independent Planes, Crash Survival, Evacuation, First-Arrival Settlement
    {
        FleetManager fm;
        int p0 = fm.RegisterPlane(0x1001, 0.0);
        int p1 = fm.RegisterPlane(0x2002, 27.5);
        CHECK(p0 == 0 && p1 == 1 && fm.SurvivingCount() == 2, "Fleet: 2 planes registered side-by-side");

        auto* pl0 = fm.GetPlane(0);
        auto* pl1 = fm.GetPlane(1);
        pl0->state.bAirborne = true; pl0->state.Speed = 90.0f; pl0->state.Alt = 1500.0f; pl0->state.DestX = 5000.0f;
        pl1->state.bAirborne = true; pl1->state.Speed = 105.0f; pl1->state.Alt = 1800.0f; pl1->state.DestX = 5000.0f;
        fm.StepAll(0.02, 1.0);
        double dx = 0, dy = 0, dz = 0;
        fm.GetRelativeOffsetM(1, dx, dy, dz);
        CHECK(std::abs(dy - 27.5) < 1.0 && dz > 200.0, "Fleet: Plane #2 flies independently with distinct altitude & offset");

        // Crash Plane #0 -> Plane #1 must take over Primary, fleet survives, crew evacuated!
        pl0->state.bCrashed = true;
        fm.StepAll(0.02, 1.02);
        CHECK(!fm.AreAllCrashed() && fm.SurvivingCount() == 1 && fm.PrimaryIndex() == 1,
              "Fleet survival: crashing Plane #0 promotes Plane #1 without ending run");

        std::vector<uintptr_t> evacCrew = {11, 12, 13, 14};
        auto assigns = fm.PlanEvacuation(0, evacCrew);
        CHECK(assigns.size() == 4 && assigns[0].toPlaneIdx == 1 && assigns[3].toPlaneIdx == 1,
              "Fleet evacuation: all 4 crew moved to surviving Plane #1");

        // First-arrival settlement when Plane #1 reaches DestX
        pl1->state.X = 5050.0f;
        fm.StepAll(0.02, 1.04);
        CHECK(fm.IsSettlementTriggered() && fm.SettlementWinner() == 1,
              "Fleet settlement: Plane #1 arrival triggers settlement");

        // Independent secondary plane takeoff + 0-passenger settlement
        fm.Reset();
        CHECK(fm.PlaneCount() == 0 && !fm.IsSettlementTriggered(),
              "Fleet reset: clears all planes and settlement state cleanly");
        fm.RegisterPlane(0x3001, 0.0);
        fm.RegisterPlane(0x4002, 27.5);
        auto* q0 = fm.GetPlane(0);
        auto* q1 = fm.GetPlane(1);
        q0->state.bAirborne = false; q0->state.Speed = 0.0f; q0->state.DestX = 4000.0f;
        q1->state.bAirborne = true;  q1->state.Speed = 95.0f; q1->state.Alt = 800.0f;
        q1->state.occupantCount = 0; q1->state.DestX = 4000.0f; q1->state.X = 4010.0f;
        fm.StepAll(0.02, 2.0);
        CHECK(fm.IsSettlementTriggered() && fm.SettlementWinner() == 1 && !q0->state.bAirborne,
              "Fleet 0-pax settlement: Plane #2 arrives with 0 pax while Plane #1 stays parked");
    }

    // 3b. Menu Warning Silence & Full-Envelope Wing-Walk CG / Detachment Cutoff
    {
        AirbusAudioMixer tmpAudio;
        ActiveWarnings ow{}; ow.overspeed = true;
        tmpAudio.SetActiveWarnings(ow);
        CHECK(tmpAudio.GetActiveWarnings().overspeed, "Audio watchdog: overspeed set before menu return");
        tmpAudio.SetActiveWarnings({});
        CHECK(!tmpAudio.GetActiveWarnings().AnyActive(), "Audio watchdog: cleared immediately on menu return/reset");

        AeroBetEngine eWing, eDet;
        AeroConfig cWing;
        FlightState sWing, sDet;
        sWing.Alt = 1500.0f; sWing.Speed = 88.0f; sWing.Pitch = 2.5f; sWing.bAirborne = true;
        sWing.occupantMassKg = 170.0; sWing.cgShiftYM = +1.0; // standing far out on right wing
        sDet = sWing;
        sDet.occupantMassKg = 0.0; sDet.cgShiftYM = 0.0;     // detached into open air
        eWing.Step(sWing, 0.02, cWing);
        eDet.Step(sDet, 0.02, cWing);
        CHECK(sWing.rollMomentNm > 5000.0 && std::abs(sDet.rollMomentNm) < std::abs(sWing.rollMomentNm) * 0.2,
              "CG envelope: wing-walk rolls aircraft; detachment immediately removes phantom roll moment");
    }

    // 3c. Inter-Aircraft Collision Physics (Hull damage, Window shatter, High-impulse Engine Fire)
    {
        // Moderate scrape: relSpeed ~ 8 m/s, dy = 6 m -> Hull drops + windows shatter, NO engine fire
        FleetManager cfm;
        cfm.RegisterPlane(0x5001, 0.0);
        cfm.RegisterPlane(0x5002, 6.0);
        auto* a = cfm.GetPlane(0);
        auto* b = cfm.GetPlane(1);
        a->state.bAirborne = true; a->state.Alt = 1500.0f; a->state.Speed = 80.0f; a->state.Heading = 0.0f; a->state.Hull = 100.0f;
        b->state.bAirborne = true; b->state.Alt = 1500.0f; b->state.Speed = 88.0f; b->state.Heading = 0.0f; b->state.Hull = 100.0f;
        auto ev1 = cfm.CheckInterPlaneCollisions(10.0);
        CHECK(ev1.size() == 1 && a->state.Hull < 100.0f && b->state.Hull < 100.0f &&
              ev1[0].shatterRight_A && ev1[0].shatterLeft_B && !ev1[0].igniteEngineR_A,
              "Inter-plane collision (moderate): Hull damaged & windows shattered, no fire below threshold");

        // High-impulse engine impact: relSpeed ~ 20 m/s, dy = 10 m -> Engine fires ignite on both impacted sides!
        cfm.Reset();
        cfm.RegisterPlane(0x6001, 0.0);
        cfm.RegisterPlane(0x6002, 10.0);
        a = cfm.GetPlane(0);
        b = cfm.GetPlane(1);
        a->state.bAirborne = true; a->state.Alt = 1500.0f; a->state.Speed = 80.0f; a->state.Heading = 0.0f; a->state.Hull = 100.0f;
        b->state.bAirborne = true; b->state.Alt = 1500.0f; b->state.Speed = 100.0f; b->state.Heading = 0.0f; b->state.Hull = 100.0f;
        auto ev2 = cfm.CheckInterPlaneCollisions(10.0);
        CHECK(ev2.size() == 1 && ev2[0].igniteEngineR_A && ev2[0].igniteEngineL_B &&
              a->state.bEngineFireR && b->state.bEngineFireL,
              "Inter-plane collision (high impulse): impacted engines ignite & trigger fire flags");
    }

    // 4. Cross-Plane Multi-Speaker PA Mixing + High-Priority Warning Preemption
    {
        CrossPlanePaMixer pa;
        ActiveWarnings warn{};
        pa.SetSpeakerActive(0xA1, 0, true, 1.0, warn);
        pa.SetSpeakerActive(0xB2, 1, true, 1.0, warn);
        CHECK(pa.GetActiveSpeakerCount(1.0, warn) == 2, "PA: two simultaneous speakers across planes allowed");

        // Mix 2 sine voice frames -> output non-zero and bounded
        std::vector<int16_t> v1(200), v2(200);
        for (int i = 0; i < 200; ++i) {
            v1[i] = static_cast<int16_t>(16000 * std::sin(i * 0.1));
            v2[i] = static_cast<int16_t>(16000 * std::sin(i * 0.23));
        }
        auto mixed = CrossPlanePaMixer::MixVoiceFrames({v1, v2});
        int peak = 0;
        for (auto s : mixed) peak = std::max(peak, std::abs(static_cast<int>(s)));
        CHECK(peak > 1000 && peak <= 32767, "PA: mixed voice stream non-zero and clip-free");

        // Stall preemption check
        warn.stall = true;
        pa.SetSpeakerActive(0xC3, 0, true, 1.05, warn);
        CHECK(pa.GetActiveSpeakerCount(1.05, warn) == 0 && pa.GetPreemptedCount() > 0,
              "PA: high-priority STALL warning preempts cockpit PA cleanly");
    }

    // 5. Real Airbus/Boeing EGPWS/GPWS WAV Loading Verification (all 11 clips: stall_voice.wav + ap_disconnect.wav) + Strict Priority Ladder
    {
        AirbusAudioMixer audio;
        int n = audio.LoadEmbedded();
        CHECK(n == 11, "Audio: all 11 real Airbus/Boeing EGPWS/GPWS + AP disconnect WAV clips loaded with non-zero RMS");
        const char* labels[11] = {"STALL_VOICE", "FIRE_CRC", "TERRAIN_AHEAD", "PULL_UP", "SINK_RATE",
                                  "TOO_LOW_GEAR", "TOO_LOW_FLAPS", "OVERSPEED", "BANK_ANGLE", "DUAL_INPUT", "AP_DISCONNECT"};
        for (int i = 0; i < 11; ++i) {
            const auto& c = audio.GetClip(static_cast<WarningId>(i));
            std::cout << "   WAV " << labels[i] << ": sr=" << c.sampleRate
                      << " dur=" << c.durationSec << "s rms=" << c.rms << "\n";
        }
        const auto& stallClip = audio.GetClip(WarningId::Stall);
        const auto& apOffClip = audio.GetClip(WarningId::ApDisconnect);
        CHECK(stallClip.loaded && stallClip.path.find("stall_voice.wav") != std::string::npos,
              "Audio: STALL loads voice-only stall_voice.wav (no cricket/horn)");
        CHECK(apOffClip.loaded && apOffClip.path.find("ap_disconnect.wav") != std::string::npos &&
              apOffClip.rms >= 0.03 && apOffClip.rms <= 0.16,
              "Audio: AP disconnect loads quiet spacious ap_disconnect.wav (~0.28 peak gain)");

        // Strict single-channel Airbus FWC priority tests (AP disconnect one-shot never interrupts Stall/Fire priority!)
        ActiveWarnings w1{}; w1.stall = true; w1.overspeed = true; w1.dualInput = true;
        audio.TriggerOneShot(WarningId::ApDisconnect);
        CHECK(audio.SelectPriorityWarning(w1, false, true) == static_cast<int>(WarningId::Stall) &&
              audio.HasPendingOneShot() && audio.GetTriggerCount(WarningId::ApDisconnect) == 1,
              "Priority: STALL stays top continuous warning while AP disconnect one-shot queues cleanly alongside");

        ActiveWarnings w2{}; w2.engineFire = true; w2.pullUp = true; w2.overspeed = true; w2.dualInput = true;
        CHECK(audio.SelectPriorityWarning(w2, false, true) == static_cast<int>(WarningId::EngineFire),
              "Priority: ENGINE FIRE overrides PULL UP, OVERSPEED, and DUAL INPUT");

        ActiveWarnings w3{}; w3.tooLowGear = true; w3.tooLowFlaps = true; w3.overspeed = true; w3.dualInput = true;
        CHECK(audio.SelectPriorityWarning(w3, false, true) == static_cast<int>(WarningId::TooLowGear) &&
              audio.SelectPriorityWarning(w3, true,  true) == static_cast<int>(WarningId::TooLowFlaps),
              "Priority: Mode 4 Gear+Flaps alternate cleanly 1-by-1 and suppress OVERSPEED/DUAL INPUT");

        ActiveWarnings w4{}; w4.overspeed = true; w4.bankAngle = true; w4.dualInput = true;
        CHECK(audio.SelectPriorityWarning(w4, false, true) == static_cast<int>(WarningId::Overspeed),
              "Priority: OVERSPEED overrides BANK ANGLE and DUAL INPUT");

        ActiveWarnings w5{}; w5.dualInput = true;
        CHECK(audio.SelectPriorityWarning(w5, false, true) == static_cast<int>(WarningId::DualInput),
              "Priority: DUAL INPUT plays when no higher-priority warning is active");
    }

    // 6. Shared Tab panel, host telemetry and guest clearing.
    {
        TabFlightSummary line;
        char out[32] = {};
        CHECK(!line.Copy(out,sizeof(out)), "Tab: no flight overlay before the host starts");
        line.Update("Planes 2\nWarnings FIRE");
        CHECK(line.Copy(out,sizeof(out)) && std::string(out)=="Planes 2\nWarnings FIRE", "Tab: live Full summary");
        CHECK(line.Copy(out,5) && std::string(out)=="Plan", "Tab: bounded output");
        line.Update("");
        CHECK(!line.Copy(out,sizeof(out)) && !out[0], "Tab: no host details after leaving a room");
    }

    // 7. Oleo-Pneumatic Hard-Landing Bounce & Porpoising Physics
    {
        AeroConfig cfg{};
        // 7a. Soft landing settles cleanly without bounce
        {
            AeroBetEngine eng;
            FlightState st{};
            st.bAirborne = true; st.bGear = true; st.bFlaps = true;
            st.Alt = 0.01f; st.VS = -1.5f; st.Pitch = 1.0f; st.Speed = 52.0f;
            st.X = 12000.0f; st.DestX = 12000.0f; st.Hull = 100.0f; st.Throttle = 0.0f;
            eng.Step(st, 0.05, cfg);
            std::cout << "   LAND_SOFT: alt=" << st.Alt << " vs=" << st.VS << " bounce=" << st.bounceCount
                      << " landed=" << st.bLanded << " hull=" << st.Hull << " crashed=" << st.bCrashed << "\n";
            CHECK(st.bounceCount == 0 && st.bLanded && st.Hull == 100.0f && !st.bCrashed,
                  "Landing: soft touchdown settles cleanly (no bounce, Hull=100)");
        }
        // 7b. Hard main-gear landing rebounds airborne with MLG nose-down derotation & hull load
        {
            AeroBetEngine eng;
            FlightState st{};
            st.bAirborne = true; st.bGear = true; st.bFlaps = true;
            st.Alt = 0.05f; st.VS = -6.0f; st.Pitch = 4.0f; st.Speed = 68.0f;
            st.X = 12000.0f; st.DestX = 12000.0f; st.Hull = 100.0f; st.Throttle = 0.0f;
            eng.Step(st, 0.05, cfg);
            std::cout << "   LAND_HARD_MLG: alt=" << st.Alt << " vs=" << st.VS << " pitch=" << st.Pitch
                      << " bounce=" << st.bounceCount << " g=" << st.GLoad << " hull=" << st.Hull << "\n";
            CHECK(st.Alt > 0.05f && st.VS > 1.5f && st.bounceCount == 1 && !st.bLanded &&
                  st.Pitch < 4.0f && st.GLoad > 2.5f && st.Hull < 100.0f && !st.bCrashed,
                  "Landing: hard MLG touchdown bounces airborne with derotation & hull damage");
        }
        // 7c. Nose-first hard touchdown kicks nose UP & triggers multi-bounce porpoising
        {
            AeroBetEngine eng;
            FlightState st{};
            st.bAirborne = true; st.bGear = true; st.bFlaps = false;
            st.Alt = 0.05f; st.VS = -5.5f; st.Pitch = -3.0f; st.Speed = 68.0f;
            st.X = 11500.0f; st.DestX = 12000.0f; st.Hull = 100.0f; st.Throttle = 0.0f;
            eng.Step(st, 0.05, cfg);
            bool firstKickUp = (st.Pitch > -3.0f) && st.bPorpoising && st.bounceCount == 1 && st.VS > 1.5f;
            for (int i = 0; i < 300 && !st.bCrashed; ++i) {
                st.YokeY = -0.25f;
                eng.Step(st, 0.02, cfg);
            }
            std::cout << "   LAND_PORPOISE: firstKickUp=" << firstKickUp << " totalBounces=" << st.bounceCount
                      << " porpoising=" << st.bPorpoising << " hull=" << st.Hull << " crashed=" << st.bCrashed << "\n";
            CHECK(firstKickUp && st.bounceCount >= 2,
                  "Landing: nose-first hard touchdown kicks nose UP & triggers multi-bounce porpoising");
        }
        // 7d. Go-around above 25 m clears bounce count & porpoising state
        {
            AeroBetEngine eng;
            FlightState st{};
            st.bAirborne = true; st.bGear = true; st.bFlaps = false;
            st.bounceCount = 2; st.bPorpoising = true;
            st.Alt = 30.0f; st.VS = 2.0f; st.Pitch = 6.0f; st.Speed = 75.0f;
            st.X = 12000.0f; st.DestX = 12000.0f; st.Hull = 90.0f; st.Throttle = 0.9f;
            eng.Step(st, 0.02, cfg);
            CHECK(st.bounceCount == 0 && !st.bPorpoising,
                  "Landing: go-around above 25 m clears bounceCount & bPorpoising");
        }
    }

    // 8. Independent Multi-Plane Door / Hazard / Seat State Isolation
    {
        FleetManager fm;
        int i0 = fm.RegisterPlane(0xA0001000, 0.0);
        int i1 = fm.RegisterPlane(0xA0002000, 27.5);
        fm.MapSeatToPlane(0xB0000001, i0);
        fm.MapSeatToPlane(0xB0000002, i1);
        auto* p0 = fm.GetPlane(i0);
        auto* p1 = fm.GetPlane(i1);
        p0->state.bDoorOpen = true;
        p1->state.bDoorOpen = false;
        p0->state.bEngineFireL = true;
        p1->state.bEngineFireL = false;
        p0->state.bAirborne = false; p0->state.Speed = 0.0f;
        p1->state.bAirborne = true;  p1->state.Speed = 78.0f; p1->state.Alt = 350.0f;
        CHECK(fm.FindPlaneForSeat(0xB0000001) == 0 && fm.FindPlaneForSeat(0xB0000002) == 1,
              "Isolation: seat routing separates Plane #1 and Plane #2");
        CHECK(p0->state.bDoorOpen && !p1->state.bDoorOpen,
              "Isolation: door-open state on Plane #1 does not leak to Plane #2");
        CHECK(p0->state.bEngineFireL && !p1->state.bEngineFireL && !p0->state.bAirborne && p1->state.bAirborne,
              "Isolation: engine fire & takeoff state remain fully independent per plane");
    }

    // 9. ClearAllWarnings immediately cancels continuous & one-shot warnings (menu / non-host client guard)
    {
        AirbusAudioMixer mx;
        int loaded = mx.LoadEmbedded();
        ActiveWarnings w{}; w.overspeed = true; w.stall = true;
        mx.SetActiveWarnings(w);
        if (loaded == 11) mx.TriggerOneShot(WarningId::Overspeed);
        mx.ClearAllWarnings();
        CHECK(!mx.GetActiveWarnings().AnyActive() && !mx.HasPendingOneShot(),
              "Audio guard: ClearAllWarnings clears overspeed/stall loops and one-shots immediately");
    }

    // 10. ETS2 Non-Holonomic Baggage Tug Trailer Kinematics (zero lateral axle slip)
    {
        auto maxSlipInSim = [](double tugX, double tugY, double tugYaw, double cartYaw,
                               double stepFwd, double stepYawDeg, int steps,
                               double& outPhi, double& outCartYaw) {
            double maxSlip = 0.0;
            for (int i = 0; i < steps; ++i) {
                double rad = tugYaw * TugTrailerPhysics::kDeg2Rad;
                double nx = tugX + stepFwd * std::cos(rad);
                double ny = tugY + stepFwd * std::sin(rad);
                double nyaw = TugTrailerPhysics::WrapDeg(tugYaw + stepYawDeg);
                double prevHitchX = tugX - TugTrailerPhysics::kHitchOffsetCm * std::cos(rad);
                double prevHitchY = tugY - TugTrailerPhysics::kHitchOffsetCm * std::sin(rad);
                double prevAxX = prevHitchX - TugTrailerPhysics::kCartLengthCm * std::cos(cartYaw * TugTrailerPhysics::kDeg2Rad);
                double prevAxY = prevHitchY - TugTrailerPhysics::kCartLengthCm * std::sin(cartYaw * TugTrailerPhysics::kDeg2Rad);
                auto r = TugTrailerPhysics::StepNoSlip(tugX, tugY, tugYaw, nx, ny, 0.0, nyaw, cartYaw);
                double midRad = (cartYaw + 0.5 * TugTrailerPhysics::WrapDeg(r.cartYawDeg - cartYaw)) * TugTrailerPhysics::kDeg2Rad;
                double slip = std::abs((r.axleX - prevAxX) * (-std::sin(midRad)) + (r.axleY - prevAxY) * std::cos(midRad));
                maxSlip = std::max(maxSlip, slip);
                tugX = nx; tugY = ny; tugYaw = nyaw; cartYaw = r.cartYawDeg;
                outPhi = r.hitchAngleDeg; outCartYaw = r.cartYawDeg;
            }
            return maxSlip;
        };

        double phiA = 0.0, cyA = 0.0;
        double slipA = maxSlipInSim(0, 0, 0, 20.0, 4.0, 0.0, 250, phiA, cyA);
        CHECK(std::abs(phiA) < 5.0 && slipA < 0.05,
              "Tug trailer (forward pull): straightens +20 deg hitch angle toward 0 with zero lateral slip");

        double phiB = 0.0, cyB = 0.0;
        double slipB = maxSlipInSim(0, 0, 0, 10.0, -4.0, 0.0, 40, phiB, cyB);
        CHECK(phiB > 15.0 && slipB < 0.05,
              "Tug trailer (straight reverse): amplifies +10 deg hitch angle (ETS2 instability) with zero lateral slip");

        double phiC = 0.0, cyC = 0.0;
        double slipC = maxSlipInSim(0, 0, 0, 0.0, -4.0, 0.8, 30, phiC, cyC);
        CHECK(cyC < 0.0 && slipC < 0.05,
              "Tug trailer (reverse + steer): pivots trailer tail opposite hitch swing with zero lateral slip");

        double phiD = 0.0, cyD = 0.0;
        (void)maxSlipInSim(0, 0, 0, 25.0, -6.0, -1.5, 200, phiD, cyD);
        CHECK(std::abs(phiD) <= TugTrailerPhysics::kMaxJackknifeDeg + 1e-6,
              "Tug trailer (jackknife stop): clamps cleanly at +/-65 deg mechanical stop");
    }

    // 11. P0 Bug #1: Atomic IPC Snapshot, Drop/Retry & ACK Convergence (HOST, HOOKS, FLEET count, MAPPED_STATIONS)
    {
        // 11a. ACK header format + parse round-trip
        IpcAckState srcAck{};
        srcAck.alive = true;
        srcAck.hostActive = true;
        srcAck.hookCrew = true;
        srcAck.hookPC = true;
        srcAck.hookPlane = true;
        srcAck.hookSteam = true;
        srcAck.fleetCount = 2;
        srcAck.mappedStations = 124;
        std::string snap = FormatAckHeader(srcAck) + "FLEET count=2 primary=0 surv=2 settle=0 winner=-1 allcrashed=0\n";
        IpcAckState parsed = ParseAckSnapshot(snap);
        CHECK(parsed.alive && parsed.hostActive && parsed.hookCrew && parsed.hookPC &&
              parsed.hookPlane && parsed.hookSteam && parsed.fleetCount == 2 && parsed.mappedStations == 124,
              "IPC ACK: FormatAckHeader/ParseAckSnapshot preserves HOST, HOOKS, FLEET count, MAPPED_STATIONS");

        // 11b. Atomic temp-file promotion rejects truncated writes & atomically commits complete snapshots
        const std::string tmpF = R"(build\test_ipc_from.tmp)";
        const std::string dstF = R"(build\test_ipc_from.txt)";
        std::remove(tmpF.c_str());
        std::remove(dstF.c_str());
        bool w1 = WriteAtomicSnapshot(tmpF, dstF, 1, {"SET_HOST_MODE 1", "HOOK_PLANE 1000 0.0"});
        uint64_t rSeq = 0;
        std::vector<std::string> rLines;
        bool ok1 = ReadCompleteSnapshot(dstF, rSeq, rLines);
        // Simulate a half-written/truncated temp file (no END sentinel) -> MUST NOT overwrite dstF!
        {
            std::ofstream bad(tmpF, std::ios::binary | std::ios::trunc);
            bad << "SEQ 2\nCG 0 0.0\n";
        }
        bool promotedTrunc = PromoteTempSnapshotAtomic(tmpF, dstF);
        uint64_t rSeqAfter = 0;
        std::vector<std::string> rLinesAfter;
        bool okAfter = ReadCompleteSnapshot(dstF, rSeqAfter, rLinesAfter);
        CHECK(w1 && ok1 && rSeq == 1 && rLines.size() == 2 && !promotedTrunc && okAfter && rSeqAfter == 1,
              "IPC atomic write: rejects truncated temp file without corrupting committed from_lua.txt");
        std::remove(tmpF.c_str());
        std::remove(dstF.c_str());

        // 11c. Full drop/retry convergence across Phase 1, Phase 2, and VANILLA_PASSIVE reset
        IpcRetryStateMachine sm;
        IpcAckState coreAck{};
        coreAck.alive = true;
        coreAck.hookSteam = true;
        std::unordered_set<uintptr_t> corePlanes;
        std::unordered_set<uintptr_t> coreStations;
        bool coreVtblsCaptured = false;

        auto applyBatchToCore = [&](const std::vector<std::string>& cmds) {
            for (const auto& line : cmds) {
                std::istringstream iss(line);
                std::string cmd;
                iss >> cmd;
                if (cmd == "RESET_FLEET") {
                    corePlanes.clear();
                    coreStations.clear();
                    coreAck.fleetCount = 0;
                    coreAck.mappedStations = 0;
                } else if (cmd == "SET_HOST_MODE") {
                    int v = 0; iss >> v;
                    coreAck.hostActive = (v != 0);
                    if (!coreAck.hostActive) {
                        corePlanes.clear();
                        coreStations.clear();
                        coreAck.fleetCount = 0;
                        coreAck.mappedStations = 0;
                    }
                } else if (cmd == "HOOK_CREW") {
                    coreAck.hookCrew = true;
                } else if (cmd == "HOOK_PC") {
                    coreAck.hookPC = true;
                } else if (cmd == "HOOK_PLANE") {
                    uintptr_t p = 0; iss >> std::hex >> p;
                    if (p) {
                        corePlanes.insert(p);
                        coreAck.hookPlane = true;
                        coreAck.fleetCount = corePlanes.size();
                    }
                } else if (cmd == "CAPTURE_VTBL") {
                    coreVtblsCaptured = true;
                } else if (cmd == "MAP_STATION" || cmd == "MAP_SEAT") {
                    uintptr_t s = 0; iss >> std::hex >> s;
                    if (s) {
                        coreStations.insert(s);
                        coreAck.mappedStations = coreStations.size();
                    }
                }
            }
        };

        auto hasCmdPrefix = [](const std::vector<std::string>& cmds, const char* prefix) {
            for (const auto& c : cmds) {
                if (c.rfind(prefix, 0) == 0) return true;
            }
            return false;
        };

        sm.EnterHostPhase1(0xC001, 0xD001, 0xA001);
        // Tick 1: DROPPED (simulates old in-place truncation race)
        auto p1Tick1 = sm.BuildCommandsForTick(coreAck);
        CHECK(hasCmdPrefix(p1Tick1, "RESET_FLEET") && hasCmdPrefix(p1Tick1, "SET_HOST_MODE 1") &&
              hasCmdPrefix(p1Tick1, "HOOK_CREW ") && hasCmdPrefix(p1Tick1, "HOOK_PC ") &&
              hasCmdPrefix(p1Tick1, "HOOK_PLANE "),
              "IPC Phase 1 tick 1: emits full init batch (RESET_FLEET, SET_HOST_MODE 1, HOOK_CREW/PC/PLANE)");

        // Tick 2: still un-ACKed after drop -> retries all hooks & host mode WITHOUT re-emitting RESET_FLEET
        auto p1Tick2 = sm.BuildCommandsForTick(coreAck);
        CHECK(!hasCmdPrefix(p1Tick2, "RESET_FLEET") && hasCmdPrefix(p1Tick2, "SET_HOST_MODE 1") &&
              hasCmdPrefix(p1Tick2, "HOOK_CREW ") && hasCmdPrefix(p1Tick2, "HOOK_PC ") &&
              hasCmdPrefix(p1Tick2, "HOOK_PLANE ") && !sm.IsPhase1Converged(coreAck),
              "IPC Phase 1 drop/retry: retries SET_HOST_MODE 1 + HOOK_CREW/PC/PLANE cleanly until ACKed");

        // Tick 3: delivered to C++ -> Phase 1 converges!
        applyBatchToCore(p1Tick2);
        CHECK(sm.IsPhase1Converged(coreAck) && coreAck.hostActive && coreAck.hookCrew &&
              coreAck.hookPC && coreAck.hookPlane && coreAck.fleetCount == 1,
              "IPC Phase 1 convergence: C++ confirms HOST=1, HOOKS crew=1 pc=1 plane=1, FLEET count=1");

        // Phase 2: Plane #2 + 4 vtables + 72 stations + 8 seats
        std::vector<std::pair<std::string, uintptr_t>> vtbls = {
            {"item", 0xE1}, {"hazard", 0xE2}, {"pax", 0xE3}, {"station", 0xE4}
        };
        std::vector<std::pair<uintptr_t, int>> stList;
        for (uintptr_t i = 0; i < 36; ++i) stList.push_back({0x10000 + i, 0});
        for (uintptr_t i = 0; i < 36; ++i) stList.push_back({0x20000 + i, 1});
        std::vector<IpcRetryStateMachine::SeatSpec> seatList = {
            {0x10000, 0, 1.0}, {0x10001, 0, 1.0}, {0x20000, 1, 1.0}, {0x20001, 1, 1.0}
        };
        sm.CompletePhase2(0xA002, 25.5, vtbls, stList, seatList);

        // Drop first Phase 2 batch (simulate partial/dropped write)
        auto p2Tick1 = sm.BuildCommandsForTick(coreAck);
        CHECK(hasCmdPrefix(p2Tick1, "CAPTURE_VTBL ") && hasCmdPrefix(p2Tick1, "HOOK_PLANE a002") &&
              hasCmdPrefix(p2Tick1, "MAP_STATION ") && hasCmdPrefix(p2Tick1, "MAP_SEAT ") &&
              !sm.IsPhase2Converged(coreAck),
              "IPC Phase 2 tick 1 (dropped): emits CAPTURE_VTBL, HOOK_PLANE p2, MAP_STATION, MAP_SEAT");

        // Tick 2: delivered -> Phase 2 converges to FLEET count==2 & MAPPED_STATIONS==72 (>=60)!
        auto p2Tick2 = sm.BuildCommandsForTick(coreAck);
        applyBatchToCore(p2Tick2);
        auto p2Tick3 = sm.BuildCommandsForTick(coreAck);
        CHECK(sm.IsPhase2Converged(coreAck) && coreVtblsCaptured &&
              coreAck.fleetCount == 2 && coreAck.mappedStations == 72 && p2Tick3.empty(),
              "IPC Phase 2 convergence: FLEET count==2, MAPPED_STATIONS==72 (>=60), and zero redundant retries after ACK");

        // Return to menu -> VANILLA_PASSIVE retries until C++ ACKs HOST=0 & FLEET count=0
        sm.EnterVanillaPassive();
        auto menuTick1 = sm.BuildCommandsForTick(coreAck);
        CHECK(hasCmdPrefix(menuTick1, "SET_HOST_MODE 0") && hasCmdPrefix(menuTick1, "RESET_FLEET"),
              "IPC menu reset: emits SET_HOST_MODE 0 + RESET_FLEET while C++ still reports HOST=1");
        applyBatchToCore(menuTick1);
        auto menuTick2 = sm.BuildCommandsForTick(coreAck);
        CHECK(!coreAck.hostActive && coreAck.fleetCount == 0 && coreAck.mappedStations == 0 && menuTick2.empty(),
              "IPC menu convergence: C++ confirms HOST=0, FLEET count=0, MAPPED_STATIONS=0 and stays quiet");
    }

    // 12. P0 Bug #2: Strict Per-Plane Independent Door State, Kind 8 Side 1 Isolation & Active-Player HUD Sync
    {
        TwinPlaneDoorController dc;
        int i0 = dc.RegisterPlane(0xAA0001, 0.0, 0.0, 0.0);
        int i1 = dc.RegisterPlane(0xAA0002, 0.0, 2550.0, 0.0);
        CHECK(i0 == 0 && i1 == 1, "Doors: registered Plane #1 (Y=0) and Plane #2 (Y=+2550)");

        // Build complete door sets for both planes (Kind 7, 8 Side 0, 8 Side 1, 9, 10) + cockpit seats + stray far actor
        std::vector<SimStation> stations = {
            // Plane #1 doors (all initially open = 1)
            {0x1101, kStationKind_CabinDoor, 0, 1,  860.0, -180.0, 0.0},
            {0x1102, kStationKind_ExitHatch, 0, 1,   85.0, -195.0, 0.0},
            {0x1103, kStationKind_ExitHatch, 1, 0,   85.0,  195.0, 0.0}, // Companion handle (Side 1 -> toggles Side 0!)
            {0x1104, kStationKind_Hatch,     0, 1, -400.0,    0.0, 120.0},
            {0x1105, kStationKind_CargoRamp, 0, 1, -900.0,    0.0, 0.0},
            {0x1110, 1,                      0, 0,  950.0,  -60.0, 0.0}, // Plane #1 Captain seat
            // Plane #2 doors (all initially open = 1)
            {0x2201, kStationKind_CabinDoor, 0, 1,  860.0, 2370.0, 0.0},
            {0x2202, kStationKind_ExitHatch, 0, 1,   85.0, 2355.0, 0.0},
            {0x2203, kStationKind_ExitHatch, 1, 0,   85.0, 2745.0, 0.0}, // Plane #2 companion handle (Side 1!)
            {0x2204, kStationKind_Hatch,     0, 1, -400.0, 2550.0, 120.0},
            {0x2205, kStationKind_CargoRamp, 0, 1, -900.0, 2550.0, 0.0},
            {0x2210, 1,                      0, 0,  950.0, 2490.0, 0.0}, // Plane #2 Captain seat
            // Unmapped out-of-range stray station (must NEVER cross-match Plane #1 or Plane #2!)
            {0x9999, kStationKind_CabinDoor, 0, 1, 9000.0, 9000.0, 0.0},
        };
        for (int k = 0; k < 6; ++k) dc.MapStation(stations[k].ptr, 0);
        for (int k = 6; k < 12; ++k) dc.MapStation(stations[k].ptr, 1);
        dc.RefreshAllPlanes(stations);

        CHECK(dc.MappedStationCount() == 12 &&
              dc.ResolvePlaneForStation(stations[12]) == -1 &&
              dc.FindStation(0, kStationKind_CabinDoor, -1, stations)->ptr == 0x1101 &&
              dc.FindStation(1, kStationKind_CabinDoor, -1, stations)->ptr == 0x2201,
              "Doors: strict per-plane FindStation isolation with zero cross-plane/unmapped fallback");

        // Scenario A: Close ALL doors on Plane #1 while Plane #2 doors remain OPEN
        dc.InteractToggleDoor(0x1101, stations); // Plane #1 CabinDoor -> closed
        dc.InteractToggleDoor(0x1102, stations); // Plane #1 ExitHatch Side 0 -> closed
        dc.InteractToggleDoor(0x1104, stations); // Plane #1 Hatch -> closed
        dc.InteractToggleDoor(0x1105, stations); // Plane #1 CargoRamp -> closed
        dc.RefreshAllPlanes(stations);

        CHECK(dc.CanPlaneTakeOff(0, stations) && !dc.CanPlaneTakeOff(1, stations) &&
              (dc.GetPlane(0)->flags1 & kFlag1_DoorOpenBit) == 0 &&
              (dc.GetPlane(0)->visualFlags1 & kFlag1_DoorOpenBit) == 0 &&
              (dc.GetPlane(1)->flags1 & kFlag1_DoorOpenBit) != 0 &&
              (dc.GetPlane(1)->visualFlags1 & kFlag1_DoorOpenBit) != 0,
              "Doors (P1 closed / P2 open): Plane #1 clears +0x331 & +0x45d and allows takeoff; Plane #2 stays blocked");

        CHECK(!dc.IsHudDoorWarningActive(0x1110, 950.0, -60.0, 0.0) &&
              dc.IsHudDoorWarningActive(0x2210, 950.0, 2490.0, 0.0) &&
              !dc.IsHudDoorWarningActive(0, 100.0, 0.0, 50.0) &&
              dc.IsHudDoorWarningActive(0, 100.0, 2550.0, 50.0),
              "HUD door sync (P1 closed / P2 open): HUD clears CLOSE DOORS on Plane #1 and warns on Plane #2");

        // Scenario B: Re-open Plane #1 CargoRamp, then close ALL doors on Plane #2 using Kind 8 Side 1 handle!
        dc.InteractToggleDoor(0x1105, stations); // Re-open Plane #1 CargoRamp
        dc.InteractToggleDoor(0x2201, stations); // Plane #2 CabinDoor -> closed
        dc.InteractToggleDoor(0x2203, stations); // Plane #2 ExitHatch Side 1 -> MUST toggle Plane #2 Side 0 (NOT Plane #1!)
        dc.InteractToggleDoor(0x2204, stations); // Plane #2 Hatch -> closed
        dc.InteractToggleDoor(0x2205, stations); // Plane #2 CargoRamp -> closed
        dc.RefreshAllPlanes(stations);

        CHECK(stations[1].doorState == 0 && stations[7].doorState == 0 &&
              !dc.CanPlaneTakeOff(0, stations) && dc.CanPlaneTakeOff(1, stations) &&
              (dc.GetPlane(0)->visualFlags1 & kFlag1_DoorOpenBit) != 0 &&
              (dc.GetPlane(1)->visualFlags1 & kFlag1_DoorOpenBit) == 0,
              "Doors (P2 closed via Kind 8 Side 1 / P1 open): Plane #2 clears +0x331 & +0x45d & allows takeoff without touching Plane #1 hatch");

        CHECK(dc.IsHudDoorWarningActive(0x1110, 950.0, -60.0, 0.0) &&
              !dc.IsHudDoorWarningActive(0x2210, 950.0, 2490.0, 0.0),
              "HUD door sync (P2 closed / P1 open): Plane #2 HUD clears CLOSE DOORS while Plane #1 HUD warns");

        // Scenario C: Re-opening ANY door on Plane #2 immediately restores HUD warning & blocks Plane #2 takeoff only
        dc.InteractToggleDoor(0x2203, stations); // Re-open Plane #2 ExitHatch via Side 1
        dc.RefreshAllPlanes(stations);
        CHECK(!dc.CanPlaneTakeOff(1, stations) &&
              (dc.GetPlane(1)->flags1 & kFlag1_DoorOpenBit) != 0 &&
              (dc.GetPlane(1)->visualFlags1 & kFlag1_DoorOpenBit) != 0 &&
              dc.IsHudDoorWarningActive(0x2210, 950.0, 2490.0, 0.0) &&
              stations[1].doorState == 0,
              "Doors (re-open): re-opening Plane #2 door immediately restores warning & blocks takeoff on Plane #2 only");
    }

    // 13. P0 Bug #3: Dynamic Local-Player Treadmill, Clean Ground-Roll->Liftoff, Plane-Local Containment & Fall-Teleport Guard
    {
        // 13a. Dynamic local-active-plane treadmill offset (local ALWAYS at 0 cm delta; other shifts by other - local; >3km clamped & hidden)
        const Vec3d origins[2] = { {0.0, 0.0, 0.0}, {0.0, 2550.0, 0.0} };
        FlightState f0{}, f1{};

        // Both parked: switching local player 0 <-> 1 produces ZERO world jump for either plane!
        auto lp0 = ComputeTreadmillWorldPos(0, 0, origins, f0, f1);
        auto op0 = ComputeTreadmillWorldPos(0, 1, origins, f0, f1);
        auto lp1 = ComputeTreadmillWorldPos(1, 1, origins, f0, f1);
        auto op1 = ComputeTreadmillWorldPos(1, 0, origins, f0, f1);
        CHECK(lp0.worldX == 0.0 && lp0.worldY == 0.0 && lp0.worldZ == 0.0 && !lp0.shouldHide &&
              op0.worldX == 0.0 && op0.worldY == 2550.0 && op0.worldZ == 0.0 && !op0.shouldHide &&
              lp1.worldX == 0.0 && lp1.worldY == 2550.0 && lp1.worldZ == 0.0 && !lp1.shouldHide &&
              op1.worldX == 0.0 && op1.worldY == 0.0 && op1.worldZ == 0.0 && !op1.shouldHide,
              "Treadmill (parked): both planes stay at exact parked origins (0 cm jump when switching L=0 <-> L=1)");

        // Plane #2 rolling & airborne (X=500m, Alt=80m) while Plane #1 stays parked (X=0, Alt=0), local player on Plane #2 (L=1):
        // Plane #2 MUST remain at (0, +2550, 0) (0 cm jump!), while Plane #1 recedes to (-50000, 0, -8000) cm with the airport!
        f1.X = 500.0f; f1.Y = 0.0f; f1.Alt = 80.0f; f1.bAirborne = true; f1.Speed = 75.0f;
        auto localP2 = ComputeTreadmillWorldPos(1, 1, origins, f0, f1);
        auto otherP1 = ComputeTreadmillWorldPos(1, 0, origins, f0, f1);
        CHECK(localP2.isLocalPlane && std::abs(localP2.worldX - 0.0) < 1e-6 &&
              std::abs(localP2.worldY - 2550.0) < 1e-6 && std::abs(localP2.worldZ - 0.0) < 1e-6 && !localP2.shouldHide,
              "Treadmill (P2 flying, L=1): local Plane #2 stays stationary at (0, +2550, 0) — 0 cm teleportation!");
        CHECK(!otherP1.isLocalPlane && std::abs(otherP1.worldX - (-50000.0)) < 1e-3 &&
              std::abs(otherP1.worldY - 0.0) < 1e-3 && std::abs(otherP1.worldZ - (-8000.0)) < 1e-3 && !otherP1.shouldHide,
              "Treadmill (P2 flying, L=1): parked Plane #1 smoothly recedes to (-50000, 0, -8000) cm aligned with airport");

        // Side-by-side formation flight: Plane #1 at (1200, 0, 300), Plane #2 at (1205, 2, 302) -> visible right beside each other!
        f0.X = 1200.0f; f0.Y = 0.0f; f0.Alt = 300.0f; f0.bAirborne = true;
        f1.X = 1205.0f; f1.Y = 2.0f; f1.Alt = 302.0f; f1.bAirborne = true;
        auto formLocal = ComputeTreadmillWorldPos(1, 1, origins, f0, f1);
        auto formOther = ComputeTreadmillWorldPos(1, 0, origins, f0, f1);
        CHECK(std::abs(formLocal.worldY - 2550.0) < 1e-6 &&
              std::abs(formOther.worldX - (-500.0)) < 1e-3 &&
              std::abs(formOther.worldY - (-200.0)) < 1e-3 &&
              std::abs(formOther.worldZ - (-200.0)) < 1e-3 && !formOther.shouldHide,
              "Treadmill (formation): both planes fly smoothly side-by-side relative to local Plane #2");

        // Beyond 3 km render threshold (4.78 km separation) -> clamped to <= 300000 cm & hidden, with 2900 m re-show hysteresis!
        f0.X = 0.0f; f0.Y = 0.0f; f0.Alt = 0.0f; f0.bAirborne = false;
        f1.X = 4780.0f; f1.Y = 0.0f; f1.Alt = 600.0f; f1.bAirborne = true;
        auto farOther = ComputeTreadmillWorldPos(1, 0, origins, f0, f1, false);
        double clampedDistCm = std::hypot(farOther.worldX - origins[1].x,
                                          std::hypot(farOther.worldY - origins[1].y, farOther.worldZ - origins[1].z));
        f1.X = 2950.0f; f1.Alt = 0.0f;
        auto hystStillHidden = ComputeTreadmillWorldPos(1, 0, origins, f0, f1, true);
        f1.X = 2800.0f; f1.Alt = 0.0f;
        auto hystShown = ComputeTreadmillWorldPos(1, 0, origins, f0, f1, true);
        CHECK(farOther.shouldHide && farOther.distM > 4700.0 && clampedDistCm <= 300001.0 &&
              hystStillHidden.shouldHide && !hystShown.shouldHide,
              "Treadmill (>3km clamp/hide): clamps other plane to 3000 m, hides >3km, re-shows <2.9km hysteresis");

        // 13b. Ground-roll -> liftoff transition without fighting bAirborne / Phase (zero green/grey flicker!)
        FlightState rollSt{};
        rollSt.bAirborne = false; rollSt.bDoorOpen = false; rollSt.bGear = true;
        rollSt.Throttle = 0.95f; rollSt.Speed = 20.0f; rollSt.Pitch = 0.0f; rollSt.DestX = 18000.0f;
        CHECK(!ShouldStepBetAero(rollSt) && ComputeRunwayAutoRotatePitchDeg(rollSt, 0.02f) == 0.0f,
              "Ground-roll: BET does NOT step or auto-rotate while rolling below lowered Vr (!bAirborne)");

        // Holding full Shift past lowered auto-rotate speed (40 m/s clean) eases pitch smoothly toward liftoff (>5.5 deg)
        rollSt.Speed = 42.0f;
        for (int i = 0; i < 60; ++i) rollSt.Pitch = ComputeRunwayAutoRotatePitchDeg(rollSt, 0.02f);
        CHECK(rollSt.Pitch > 5.5f && rollSt.Pitch <= 7.0f,
              "Ground-roll auto-rotate: full Shift past 40 m/s eases pitch past liftoff threshold");

        // Open door suppresses auto-rotate completely
        FlightState openDoorSt = rollSt; openDoorSt.bDoorOpen = true; openDoorSt.Pitch = 0.0f;
        CHECK(ComputeRunwayAutoRotatePitchDeg(openDoorSt, 0.02f) == 0.0f,
              "Ground-roll door guard: open door prevents auto-rotate assist");

        // GameMode Phase selection: Plane #2 rolling/airborne while Plane #1 stays parked -> ALWAYS selects Plane #2 (no Phase 1 overwrite!)
        PlanePhaseSummary gmP0{true, false, false, false, 0.0f, 0.0f, 0.0f};
        PlanePhaseSummary gmP1{true, false, false, false, 12.0f, 0.8f, 0.0f};
        CHECK(SelectGameModeActivePlaneIdx(gmP0, gmP1, 1) == 1 &&
              SelectGameModeActivePlaneIdx(gmP0, gmP1, 0) == 1,
              "Phase isolation: Plane #2 rolling (>4 m/s) drives GameMode Phase 1->2 even while Plane #1 is parked");
        gmP1.airborne = true; gmP1.speed = 68.0f; gmP1.alt = 250.0f;
        CHECK(SelectGameModeActivePlaneIdx(gmP0, gmP1, 1) == 1 &&
              SelectGameModeActivePlaneIdx(gmP0, gmP1, 0) == 1,
              "Phase isolation: parked Plane #1 NEVER resets Phase back to 1 while Plane #2 is airborne");

        // Liftoff handoff into BET: Alt=0, VS=2, Pitch=6, Speed=62, Throttle=1.0 -> stays airborne continuously with rising Alt!
        AeroBetEngine toEng;
        AeroConfig toCfg{};
        FlightState toSt{};
        toSt.bAirborne = true; toSt.bGear = true; toSt.bPower = true; toSt.bEng0 = true; toSt.bEng1 = true;
        toSt.Speed = 62.0f; toSt.Pitch = 6.0f; toSt.VS = 2.0f; toSt.Alt = 0.0f; toSt.X = 450.0f;
        toSt.Throttle = 1.0f; toSt.DestX = 18000.0f;
        bool stayedAirborne = true;
        for (int i = 0; i < 150; ++i) {
            toEng.Step(toSt, 0.02, toCfg);
            if (!toSt.bAirborne || toSt.bCrashed || toSt.bLanded) { stayedAirborne = false; break; }
        }
        CHECK(stayedAirborne && toSt.Alt > 10.0f && toSt.VS > 0.0f && toSt.X > 600.0f,
              "Liftoff handoff: BET climb from vanilla liftoff (Alt=0, VS=2, Pitch=6) stays airborne with zero flicker");

        // 13c. Plane-local IsLocalPointInsideCabin / IsLocalPointOnWing (Plane #2 at Y=+2550 recognized inside!)
        const double p2WorldY = 2550.0;
        CHECK(IsLocalPointInsideCabin(950.0, 2490.0 - p2WorldY, 90.0, false) &&
              !IsLocalPointInsideCabin(950.0, 2490.0, 90.0, false) &&
              IsLocalPointOnWing(50.0, 3050.0 - p2WorldY, 40.0),
              "Plane-local geometry: Plane #2 cockpit (Y=2490) and wing (Y=3050) pass containment after subtracting plane origin");

        // 13d. Seated crew fall-teleport suppression + 1.0 s per-crew cooldown
        CrewFallTeleportGuard fg;
        // Seated in Plane #2 copilot seat (even if momentarily outside box or bLost toggled) -> NEVER teleport!
        CHECK(!fg.ShouldTeleportCrew(0xC001, true, false, true, true, -500.0, 0.0, 10.0) &&
              !fg.ShouldTeleportCrew(0xC001, true, false, false, true, -900.0, 0.0, 10.2),
              "Fall-teleport guard: seated player (copilot/captain/cabin pilot) NEVER triggers fall-teleport");
        // Unseated inside cabin -> NEVER teleport!
        CHECK(!fg.ShouldTeleportCrew(0xC001, false, true, false, true, 90.0, 0.0, 11.0),
              "Fall-teleport guard: unseated player inside alive airframe never teleports");
        // Unseated on ground (not airborne, not bLost) -> NEVER teleport!
        CHECK(!fg.ShouldTeleportCrew(0xC001, false, false, false, false, -300.0, 0.0, 11.5),
              "Fall-teleport guard: unseated player on airport ground while plane parked never teleports");
        // Unseated genuinely dropped below cabin floor while airborne -> fires ONCE, then suppressed for 1.0 s!
        bool tp1 = fg.ShouldTeleportCrew(0xC001, false, false, false, true, -320.0, 0.0, 12.0);
        bool tp2 = fg.ShouldTeleportCrew(0xC001, false, false, false, true, -320.0, 0.0, 12.2);
        bool tp3 = fg.ShouldTeleportCrew(0xC001, false, false, true,  true, -320.0, 0.0, 12.8);
        bool tp4 = fg.ShouldTeleportCrew(0xC001, false, false, false, true, -320.0, 0.0, 13.05);
        // Different crew member has independent cooldown
        bool tpOther = fg.ShouldTeleportCrew(0xC002, false, false, true, true, -400.0, 0.0, 12.2);
        CHECK(tp1 && !tp2 && !tp3 && tp4 && tpOther,
              "Fall-teleport guard: fires once on genuine airborne drop, enforces 1.0 s per-crew cooldown (zero 5 Hz spam)");
    }

    // 14. Deliverable 2: Cabin Pilot Seat Dual Round ALT + SPD Gauges (Needle Math + Visibility Gating)
    {
        // Speed needle calibration matches TrashJet 0x04aa59cc (Speed * 0.006 * 260 - 130)
        const double spd0    = ComputeSpeedNeedleAngleDeg(0.0);
        const double spdMid  = ComputeSpeedNeedleAngleDeg(kGaugeSpeedMaxMps * 0.5);
        const double spdMax  = ComputeSpeedNeedleAngleDeg(kGaugeSpeedMaxMps);
        const double spdOver = ComputeSpeedNeedleAngleDeg(240.0);
        const double spdNeg  = ComputeSpeedNeedleAngleDeg(-15.0);
        CHECK(std::abs(spd0 - (-130.0)) < 1e-4 &&
              std::abs(spdMid - 0.0) < 1e-4 &&
              std::abs(spdMax - 130.0) < 1e-4 &&
              std::abs(spdOver - 130.0) < 1e-4 &&
              std::abs(spdNeg - (-130.0)) < 1e-4,
              "Cabin SPD gauge needle math: 0->-130 deg, mid->0 deg, max->+130 deg, clamped safely");

        // Altitude needle calibration matches TrashJet 0x04aa59eb (Alt * 0.00025 * 260 - 130)
        const double alt0    = ComputeAltNeedleAngleDeg(0.0);
        const double altMid  = ComputeAltNeedleAngleDeg(2000.0);
        const double altMax  = ComputeAltNeedleAngleDeg(4000.0);
        const double altOver = ComputeAltNeedleAngleDeg(9500.0);
        const double altNeg  = ComputeAltNeedleAngleDeg(-250.0);
        CHECK(std::abs(alt0 - (-130.0)) < 1e-4 &&
              std::abs(altMid - 0.0) < 1e-4 &&
              std::abs(altMax - 130.0) < 1e-4 &&
              std::abs(altOver - 130.0) < 1e-4 &&
              std::abs(altNeg - (-130.0)) < 1e-4,
              "Cabin ALT gauge needle math: 0m->-130 deg, 2000m->0 deg, 4000m->+130 deg, clamped safely");

        // Unit conversion sanity
        CHECK(std::abs(MetersToFeet(1000.0) - 3280.84) < 0.05 &&
              std::abs(MpsToKnots(100.0) - 194.384) < 0.05,
              "Cabin gauge digital readout conversions (m->ft, m/s->kt) accurate");

        // Cabin pilot seat classification: ONLY Kind=1/2 with relX < 680 and non-toilet!
        const bool cabL_fwd   = IsCabinPilotSeat(1, 545.0, false);
        const bool cabR_aft   = IsCabinPilotSeat(2, -305.0, false);
        const bool cockpitL   = IsCabinPilotSeat(1, 1078.0, false);
        const bool cockpitEdge= IsCabinPilotSeat(2, 680.0, false);
        const bool paxInner   = IsCabinPilotSeat(18, 410.0, false);
        const bool toiletSeat = IsCabinPilotSeat(18, -650.0, true);
        const bool toiletFlag = IsCabinPilotSeat(1, -650.0, true);
        const bool tugSeat    = IsCabinPilotSeat(32, -1380.0, false);
        CHECK(cabL_fwd && cabR_aft && !cockpitL && !cockpitEdge && !paxInner && !toiletSeat && !toiletFlag && !tugSeat,
              "Cabin gauge seat gating: active ONLY in cabin Kind=1/2 (relX < 680), hidden in cockpit/pax/toilet/tug");

        // Overlay visibility gating: requires HOST_ACTIVE + game focused + cabin pilot seat
        CHECK(ShouldShowCabinGauges(true, true, true) &&
              !ShouldShowCabinGauges(false, true, true) &&   // VANILLA_PASSIVE (menu/showcase/non-host)
              !ShouldShowCabinGauges(true, false, true) &&   // Game window unfocused
              !ShouldShowCabinGauges(true, true, false),     // Stood up / cockpit / pax seat
              "Cabin gauge visibility gate: strictly requires HOST_ACTIVE + focused game + cabin pilot seat");
    }

    // 15. Deliverable 3A: Shared Physical World 3D Weather Field (Spatial Invariance + Storm Dodging)
    {
        WorldWeatherField wf1, wf2;
        std::vector<WeatherCell3D> nativeCells;
        WeatherCell3D stormCell{};
        stormCell.xM = 6000.0;
        stormCell.yM = 200.0;
        stormCell.altM = 1500.0;
        stormCell.radiusM = 1100.0;
        stormCell.halfHeightM = 900.0;
        stormCell.type = TJWeather::Storm;
        stormCell.power = 0.90f;
        stormCell.isCloudDeck = true;
        nativeCells.push_back(stormCell);

        wf1.BuildForContract(0x20261231u, 15000.0, 9000.0, 1200.0, 3, nativeCells);
        wf2.BuildForContract(0x20261231u, 15000.0, 9000.0, 1200.0, 3, nativeCells);
        CHECK(wf1.IsInitialized() && wf1.Cells().size() == wf2.Cells().size() && wf1.Cells().size() >= 6,
              "WorldWeatherField: deterministic per-contract rebuild produces identical 3D weather cells");

        // Spatial invariance: Plane #1 at t=30s and Plane #2 at t=120s crossing exact same (X,Y,Alt)
        // hit the EXACT same storm cell with bit-identical weather, power, turbulence, lightning risk, and cloud deck!
        const double testX = 6050.0, testY = 225.5, testAlt = 1480.0;
        WeatherSample p1AtT30  = wf1.SampleAt(testX, testY, testAlt);
        WeatherSample p2AtT120 = wf2.SampleAt(testX, testY, testAlt);
        CHECK(p1AtT30.weather == static_cast<uint8_t>(TJWeather::Storm) &&
              p1AtT30.weather == p2AtT120.weather &&
              std::abs(p1AtT30.weatherPower - p2AtT120.weatherPower) < 1e-6f &&
              std::abs(p1AtT30.turbulenceIntensity - p2AtT120.turbulenceIntensity) < 1e-6f &&
              std::abs(p1AtT30.lightningRisk - p2AtT120.lightningRisk) < 1e-6f &&
              p1AtT30.inCloudDeck && p1AtT30.inCloudDeck == p2AtT120.inCloudDeck &&
              p1AtT30.dominantCellIdx == p2AtT120.dominantCellIdx &&
              p1AtT30.lightningRisk > 0.5f,
              "WorldWeatherField spatial invariance: Plane #1 (t=30s) & Plane #2 (t=120s) at same (X,Y,Alt) get identical Storm sample");

        // Lateral steering around storm cell (Y offset well outside radius=1100m) dodges the thunderstorm!
        WeatherSample dodgedLateral = wf1.SampleAt(6000.0, 2600.0, 1500.0);
        // Climbing cleanly above storm top (1500 + 900 = 2400 -> test at 3600m) also avoids it!
        WeatherSample dodgedAbove   = wf1.SampleAt(6000.0, 200.0, 3600.0);
        CHECK(dodgedLateral.weather != static_cast<uint8_t>(TJWeather::Storm) &&
              dodgedLateral.lightningRisk == 0.0f &&
              dodgedAbove.weather != static_cast<uint8_t>(TJWeather::Storm) &&
              dodgedAbove.lightningRisk == 0.0f,
              "WorldWeatherField storm avoidance: lateral Y dodge & over-top climb cleanly clear thunderhead");

        // Mountain ridge lee-wave turbulence present near (RidgeX, 0, RidgeAlt + 260)
        WeatherSample ridgeSample = wf1.SampleAt(9250.0, 0.0, 1460.0);
        CHECK(ridgeSample.turbulenceIntensity > 0.35f && ridgeSample.inCloudDeck,
              "WorldWeatherField ridge alignment: generates lee-wave turbulence & cloud cap over TJContract RidgeX/RidgeAlt");
    }

    // 16. Deliverable 3B: Independent Asynchronous Per-Plane Random Event Scheduler
    {
        PerPlaneEventScheduler sched;
        sched.Reset(0x55AA1234u);

        WeatherSample clearWx{};
        clearWx.weather = static_cast<uint8_t>(TJWeather::Clear);
        clearWx.weatherPower = 0.0f;

        // Zero triggers when in VANILLA_PASSIVE (hostModActive=false) or parked (!airborne) or low alt!
        bool firedWhenBlocked = false;
        for (int step = 0; step < 2000; ++step) {
            if (sched.StepPlane(0, false, true,  false, false, 1500.0f, 95.0f, clearWx, 0.1).has_value()) firedWhenBlocked = true;
            if (sched.StepPlane(0, true,  false, false, false, 0.0f,    0.0f,  clearWx, 0.1).has_value()) firedWhenBlocked = true;
            if (sched.StepPlane(1, true,  true,  true,  false, 1500.0f, 95.0f, clearWx, 0.1).has_value()) firedWhenBlocked = true;
            if (sched.StepPlane(1, true,  true,  false, true,  0.0f,    10.0f, clearWx, 0.1).has_value()) firedWhenBlocked = true;
        }
        CHECK(!firedWhenBlocked && sched.GetTotalTriggered(0) == 0 && sched.GetTotalTriggered(1) == 0,
              "PerPlaneEventScheduler gating: zero hazard triggers in VANILLA_PASSIVE, parked, crashed, or landed");

        // Run both planes airborne for 180 s in parallel: verify asynchronous fire times & different hazard streams!
        std::vector<std::pair<double, uint8_t>> p0Events, p1Events;
        for (int step = 0; step < 1800; ++step) {
            double t = step * 0.1;
            if (auto ev0 = sched.StepPlane(0, true, true, false, false, 1500.0f, 95.0f, clearWx, 0.1)) {
                p0Events.push_back({t, ev0->kind});
            }
            if (auto ev1 = sched.StepPlane(1, true, true, false, false, 1500.0f, 95.0f, clearWx, 0.1)) {
                p1Events.push_back({t, ev1->kind});
            }
        }
        bool asyncTimes = (!p0Events.empty() && !p1Events.empty() &&
                           std::abs(p0Events[0].first - p1Events[0].first) > 0.5);
        bool diffKindsOrCount = (p0Events.size() != p1Events.size());
        for (size_t i = 0; i < std::min(p0Events.size(), p1Events.size()); ++i) {
            if (p0Events[i].second != p1Events[i].second) diffKindsOrCount = true;
        }
        CHECK(p0Events.size() >= 3 && p1Events.size() >= 3 && asyncTimes && diffKindsOrCount,
              "PerPlaneEventScheduler async independence: Plane #1 & Plane #2 fire different hazards at asynchronous times");

        // Storm isolation: Plane #0 inside Storm gets lightning hazard while Plane #1 parked gets ZERO bleed!
        PerPlaneEventScheduler stormSched;
        stormSched.Reset(0x77778888u);
        WeatherSample stormWx{};
        stormWx.weather = static_cast<uint8_t>(TJWeather::Storm);
        stormWx.weatherPower = 0.95f;
        stormWx.lightningRisk = 0.95f;
        bool p0Lightning = false;
        bool p1Bleed = false;
        for (int step = 0; step < 1200; ++step) {
            if (auto ev0 = stormSched.StepPlane(0, true, true, false, false, 1600.0f, 92.0f, stormWx, 0.1)) {
                if (ev0->fromLightning && ev0->planeIdx == 0) p0Lightning = true;
            }
            if (stormSched.StepPlane(1, true, false, false, false, 0.0f, 0.0f, clearWx, 0.1).has_value()) {
                p1Bleed = true;
            }
        }
        CHECK(p0Lightning && !p1Bleed && stormSched.GetTotalTriggered(1) == 0,
              "PerPlaneEventScheduler storm lightning isolation: triggers strictly on Plane #1 inside storm with zero cross-plane bleed");

        // 17. Reliable monotonic ACK-driven C++ -> Lua CMD queue (zero drops across 50ms writer / 200ms reader cycles!)
        ReliableCmdQueue cq;
        uint64_t id1 = cq.Enqueue("SPAWN_HAZARD 0 0 1");
        uint64_t id2 = cq.Enqueue("STORM_LIGHTNING 0");
        // Simulate 3 consecutive 50 ms C++ rewrites BEFORE Lua polls at 200 ms:
        std::string w1 = cq.FormatCmdLines();
        std::string w2 = cq.FormatCmdLines();
        std::string w3 = cq.FormatCmdLines();
        bool persistedAcrossRewrites = (w1 == w2 && w2 == w3 &&
                                        w3.find("CMD 1 SPAWN_HAZARD 0 0 1") != std::string::npos &&
                                        w3.find("CMD 2 STORM_LIGHTNING 0") != std::string::npos);
        // Lua ACKs up to id2 -> queue empties cleanly; new command gets monotonic id3 > id2
        cq.AckUpTo(id2);
        bool ackCleared = cq.Pending().empty() && cq.LastAckedId() == id2;
        uint64_t id3 = cq.Enqueue("EVAC_PLANE 1");
        // Fleet reset clears stale queued commands without rewinding monotonic IDs
        cq.ClearForReset();
        CHECK(id1 == 1 && id2 == 2 && id3 == 3 && persistedAcrossRewrites && ackCleared &&
              cq.Pending().empty() && cq.LastAckedId() == id3,
              "ReliableCmdQueue: zero drops across 50ms/200ms IPC cycles, monotonic ACK retirement, clean reset clear");
    }

    // 18. APBU-Fix4A Deliverable 1: GFeel Root-Cause Fix (0.0 at 1G/ground, deadzone +/-0.12G, scale 0.26, positive on negative-G)
    {
        FlightState defSt{};
        CHECK(defSt.GFeel == 0.0f, "GFeel init: FlightState::GFeel defaults to exact 0.0f");

        // Ground roll strictly outputs GFeel=0.0, GLoad=1.0, Turb=0.0
        AeroBetEngine gEng;
        AeroConfig gCfg{};
        FlightState gst{};
        gst.bAirborne = false; gst.Speed = 15.0f; gst.Throttle = 0.7f; gst.GFeel = 0.9f; gst.Turb = 0.6f;
        gEng.Step(gst, 0.02, gCfg);
        CHECK(gst.GFeel == 0.0f && gst.GLoad == 1.0f && gst.Turb == 0.0f,
              "GFeel ground: parked / ground roll forces GFeel=0.0, GLoad=1.0, Turb=0.0");

        // Exact deadzone, softened scale 0.26, clamp [-0.75, +1.25], and negative-G ceiling float sign
        const double gf1G      = AeroBetEngine::ComputeTargetGFeel(1.0);
        const double gfInside1 = AeroBetEngine::ComputeTargetGFeel(1.11);
        const double gfInside2 = AeroBetEngine::ComputeTargetGFeel(0.89);
        const double gfZeroG   = AeroBetEngine::ComputeTargetGFeel(0.0);    // deltaG=+1.0 -> +(1.0-0.12)*0.26 = +0.2288
        const double gfInv1G   = AeroBetEngine::ComputeTargetGFeel(-1.0);   // deltaG=+2.0 -> +(2.0-0.12)*0.26 = +0.4888
        const double gfHighPos = AeroBetEngine::ComputeTargetGFeel(4.5);    // clamped to -0.75
        CHECK(gf1G == 0.0 && gfInside1 == 0.0 && gfInside2 == 0.0 &&
              std::abs(gfZeroG - 0.2288) < 1e-4 &&
              std::abs(gfInv1G - 0.4888) < 1e-4 &&
              gfHighPos >= -0.75 - 1e-6 && gfHighPos <= -0.74,
              "GFeel formula: exact 0.0 inside +/-0.12G deadzone, softened 0.26 scale, positive on 0G/inverted, clamped [-0.75, +1.25]");

        // 1G level cruise settles to GFeel == 0.0 (zero cabin bouncing!)
        AeroBetEngine cEng;
        FlightState cst{};
        cst.bAirborne = true; cst.bGear = false; cst.bAP = true; cst.DestX = 20000.0f; cst.X = 2000.0f;
        cst.Alt = 340.0f; cst.Speed = 65.0f; cst.Throttle = 0.48f; cst.Pitch = 0.5f;
        for (int i = 0; i < 250; ++i) cEng.Step(cst, 0.02, gCfg);
        std::cout << "   GFEEL_CRUISE: V=" << cst.Speed << " alt=" << cst.Alt << " g=" << cst.GLoad
                  << " gfeel=" << cst.GFeel << " pitch=" << cst.Pitch << "\n";
        CHECK(std::abs(cst.GFeel) < 0.05f && std::abs(cst.GLoad - 1.0f) < 0.25f,
              "GFeel cruise: steady 1G level flight settles cleanly near GFeel == 0.0 (zero floating items)");
    }

    // 19. APBU-Fix4A Deliverable 2: Halved Stall Speed (24/19 m/s), Sustained 1G Flight at 28 m/s Clean, Low Vr (25/30 m/s), High-G Stall
    {
        AeroConfig cfg{};
        CHECK(cfg.stallSpeedCleanMps == 24.0 && cfg.stallSpeedFlapsMps == 19.0 &&
              cfg.vrFlapsMps == 25.0 && cfg.vrCleanMps == 30.0,
              "AeroConfig Fix4A: stall speeds 24/19 m/s and Vr 25/30 m/s");

        // Sustained 1G level flight at 28 m/s clean (above 24 m/s clean stall, NOT sinking like a rock!)
        AeroBetEngine slowEng;
        FlightState slowSt{};
        slowSt.bAirborne = true; slowSt.bGear = false; slowSt.bFlaps = false;
        slowSt.Alt = 800.0f; slowSt.Speed = 28.0f; slowSt.Pitch = 9.0f; slowSt.VS = 0.0f;
        slowSt.Throttle = 0.35f; slowSt.YokeY = 0.22f;
        slowEng.Step(slowSt, 0.02, cfg);
        std::cout << "   SLOW_28_CLEAN: L=" << slowSt.liftN << " W=" << (params::kMassKg * 9.80665)
                  << " g=" << slowSt.GLoad << " alpha=" << slowSt.alphaDeg << " stall=" << slowSt.bStall << "\n";
        CHECK(slowSt.GLoad >= 0.95f && !slowSt.bStall,
              "Halved stall physics: genuinely sustains ~1G lift at 28 m/s clean without stalling");

        // Sustained 1G lift at 22 m/s with flaps deployed (above 19 m/s flaps stall!)
        AeroBetEngine flapSlowEng;
        FlightState flapSlow{};
        flapSlow.bAirborne = true; flapSlow.bGear = false; flapSlow.bFlaps = true;
        flapSlow.Alt = 800.0f; flapSlow.Speed = 22.0f; flapSlow.Pitch = 7.0f; flapSlow.VS = 0.0f;
        flapSlow.Throttle = 0.45f;
        flapSlowEng.Step(flapSlow, 0.02, cfg);
        std::cout << "   SLOW_22_FLAPS: L=" << flapSlow.liftN << " g=" << flapSlow.GLoad
                  << " alpha=" << flapSlow.alphaDeg << " stall=" << flapSlow.bStall << "\n";
        CHECK(flapSlow.GLoad >= 0.95f && !flapSlow.bStall,
              "Halved stall physics: genuinely sustains ~1G lift at 22 m/s flaps without stalling");

        // Low Vr liftoff (~25 m/s flaps / ~30 m/s clean) via BOTH AeroBetEngine AND Hook_PlaneTick ground assist!
        FlightState grFlap{}; grFlap.bAirborne = false; grFlap.bFlaps = true; grFlap.Throttle = 1.0f; grFlap.Speed = 26.0f;
        float gpF = 0.0f;
        GroundLiftoffAssistResult resF{};
        for (int i = 0; i < 40 && !resF.liftedOff; ++i) {
            resF = ComputeGroundRollLiftoffAssist(grFlap, gpF, 1.0, 0.02f, cfg);
            gpF = resF.pitchDeg;
            grFlap.Pitch = gpF;
        }
        FlightState grClean{}; grClean.bAirborne = false; grClean.bFlaps = false; grClean.Throttle = 1.0f; grClean.Speed = 31.0f;
        float gpC = 0.0f;
        GroundLiftoffAssistResult resC{};
        for (int i = 0; i < 40 && !resC.liftedOff; ++i) {
            resC = ComputeGroundRollLiftoffAssist(grClean, gpC, 1.0, 0.02f, cfg);
            gpC = resC.pitchDeg;
            grClean.Pitch = gpC;
        }
        CHECK(resF.liftedOff && resF.pitchDeg >= 6.5f && resC.liftedOff && resC.pitchDeg >= 6.5f,
              "Low Vr liftoff assist: S-key lifts nose smoothly and achieves liftoff at ~25 m/s flaps & ~30 m/s clean");

        // High-speed dive + full stick pull MUST still trigger genuine high-AoA accelerated stall!
        AeroBetEngine diveEng;
        FlightState diveSt{};
        diveSt.bAirborne = true; diveSt.bGear = false; diveSt.bFlaps = false;
        diveSt.Alt = 2200.0f; diveSt.Speed = 105.0f; diveSt.Pitch = -22.0f; diveSt.VS = -39.0f;
        diveSt.Throttle = 0.25f; diveSt.YokeY = 1.0f;
        bool accelStalled = false;
        double peakAlpha = 0.0;
        for (int i = 0; i < 120; ++i) {
            diveEng.Step(diveSt, 0.02, cfg);
            peakAlpha = std::max(peakAlpha, diveSt.alphaDeg);
            if (diveSt.bStall && diveSt.Speed > 50.0f) accelStalled = true;
        }
        std::cout << "   ACCEL_STALL: peakAlpha=" << peakAlpha << " V=" << diveSt.Speed
                  << " stalled=" << accelStalled << "\n";
        CHECK(accelStalled && peakAlpha > 15.0,
              "High-AoA accelerated stall: high-speed dive + full S pull triggers genuine stall (alpha > 15 deg)");
    }

    // 20. APBU-Fix4A Deliverable 3: Full 360-deg Unrestricted Roll, Zero 90-deg Singularity & Real Inverted Flight
    {
        AeroBetEngine rollEng;
        AeroConfig cfg{};
        FlightState rSt{};
        rSt.bAirborne = true; rSt.bGear = false; rSt.Alt = 2000.0f; rSt.Speed = 80.0f;
        rSt.Pitch = 2.0f; rSt.Roll = 0.0f; rSt.Throttle = 0.6f; rSt.YokeX = 1.0f;
        bool passed90 = false, wrapped180 = false, allFinite = true;
        float prevRoll = 0.0f;
        for (int i = 0; i < 250; ++i) {
            rollEng.Step(rSt, 0.02, cfg);
            if (!std::isfinite(rSt.Roll) || !std::isfinite(rSt.Heading) || !std::isfinite(rSt.VS)) allFinite = false;
            if (std::abs(rSt.Roll) > 95.0f) passed90 = true;
            if (prevRoll > 120.0f && rSt.Roll < -120.0f) wrapped180 = true;
            prevRoll = rSt.Roll;
        }
        std::cout << "   ROLL_360: passed90=" << passed90 << " wrapped180=" << wrapped180
                  << " finalRoll=" << rSt.Roll << " hdg=" << rSt.Heading << "\n";
        CHECK(allFinite && passed90 && wrapped180,
              "360-deg unrestricted roll: passes +/-90 deg smoothly with zero tan singularity and wraps across +/-180 deg");

        // Inverted flight stability: Roll=180 deg, pushing stick forward (uPitch < 0) holds altitude with negative-G & positive GFeel!
        AeroBetEngine invEng;
        FlightState invSt{};
        invSt.bAirborne = true; invSt.bGear = false; invSt.Alt = 2000.0f; invSt.Speed = 75.0f;
        invSt.Roll = 180.0f; invSt.Pitch = 5.5f; invSt.VS = 0.0f; invSt.Throttle = 0.65f;
        invSt.YokeY = -0.35f; // push forward while inverted to hold nose up!
        for (int i = 0; i < 60; ++i) {
            invEng.Step(invSt, 0.02, cfg);
        }
        std::cout << "   INVERTED: roll=" << invSt.Roll << " pitch=" << invSt.Pitch << " alt=" << invSt.Alt
                  << " vs=" << invSt.VS << " g=" << invSt.GLoad << " gfeel=" << invSt.GFeel << "\n";
        CHECK(std::abs(invSt.Roll) > 170.0f && invSt.Alt > 1970.0f &&
              invSt.GLoad < -0.3f && invSt.GFeel > 0.15f,
              "Inverted flight: pushing forward at Roll=180 deg sustains altitude with negative-G and positive GFeel ceiling float");
    }

    // 21. APBU-Fix4A Deliverable 6: Smart Terrain-Following AP, Autothrottle, <1.8km Handback & Alarm Auto-Disconnect
    {
        AeroConfig cfg{};
        // 21a. Early gentle ridge climb (+5..+10 deg) & urgent steep ridge climb (+15..+22 deg, full throttle, alpha <= 11.5 deg)
        {
            AeroBetEngine apEng;
            FlightState st{};
            st.bAirborne = true; st.bGear = false; st.bAP = true;
            st.DestX = 16000.0f; st.X = 3500.0f; st.Y = 350.0f; st.Alt = 340.0f;
            st.Speed = 65.0f; st.Throttle = 0.45f; st.ridgeX = 5200.0f; st.ridgeAlt = 700.0f;
            apEng.Step(st, 0.02, cfg);
            bool enteredGentle = st.bSmartApActive && (st.apClimbMode == 1);

            // Closer urgent ridge (650m out: inside <700m steep climb zone, outside last-ditch <500m crash pull-up!)
            // -> steep climb + full throttle + NEVER stalls itself!
            AeroBetEngine steepEng;
            FlightState stUrg{};
            stUrg.bAirborne = true; stUrg.bGear = false; stUrg.bAP = true;
            stUrg.DestX = 16000.0f; stUrg.X = 4550.0f; stUrg.Alt = 350.0f;
            stUrg.Speed = 65.0f; stUrg.Throttle = 0.45f; stUrg.ridgeX = 5200.0f; stUrg.ridgeAlt = 700.0f;
            bool enteredSteep = false, hitFullThr = false, apSelfStalled = false;
            double maxApAlpha = 0.0;
            for (int i = 0; i < 250; ++i) {
                steepEng.Step(stUrg, 0.02, cfg);
                if (stUrg.apClimbMode == 2) enteredSteep = true;
                if (stUrg.Throttle >= 0.99f) hitFullThr = true;
                if (stUrg.bStall) apSelfStalled = true;
                maxApAlpha = std::max(maxApAlpha, stUrg.alphaDeg);
            }
            std::cout << "   SMART_AP_RIDGE: gentle=" << enteredGentle << " steep=" << enteredSteep
                      << " fullThr=" << hitFullThr << " finalAlt=" << stUrg.Alt
                      << " pitch=" << stUrg.Pitch << " alpha=" << stUrg.alphaDeg
                      << " maxAlpha=" << maxApAlpha << " stalled=" << apSelfStalled << "\n";
            CHECK(enteredGentle && enteredSteep && hitFullThr && !apSelfStalled &&
                  stUrg.Alt > 420.0f && stUrg.Pitch >= 14.0f && maxApAlpha <= 12.0,
                  "Smart AP terrain following: early gentle climb, urgent steep climb at full throttle, zero self-stall");
        }

        // 21b. Neutral autothrottle (~62-68 m/s clean, < Vfe-8 flaps) & lateral waypoint tracking toward Y=0
        {
            AeroBetEngine atEng;
            FlightState st{};
            st.bAirborne = true; st.bGear = false; st.bAP = true;
            st.DestX = 20000.0f; st.X = 2000.0f; st.Y = 400.0f; st.Alt = 340.0f;
            st.Speed = 48.0f; st.Throttle = 0.30f;
            for (int i = 0; i < 400; ++i) atEng.Step(st, 0.02, cfg);
            bool spdNeutral = (st.Speed >= 58.0f && st.Speed <= 72.0f);
            bool trackedY   = (st.Y < 350.0f);

            // Flaps extended -> autothrottle caps speed strictly < Vfe - 8 m/s (77 m/s)
            AeroBetEngine atFlap;
            FlightState stF{};
            stF.bAirborne = true; stF.bFlaps = true; stF.bAP = true;
            stF.DestX = 20000.0f; stF.X = 2000.0f; stF.Alt = 340.0f;
            stF.Speed = 80.0f; stF.Throttle = 0.90f;
            for (int i = 0; i < 300; ++i) atFlap.Step(stF, 0.02, cfg);
            std::cout << "   SMART_AP_AT: cleanV=" << st.Speed << " Y=" << st.Y
                      << " flapsV=" << stF.Speed << " flapsThr=" << stF.Throttle << "\n";
            CHECK(spdNeutral && trackedY && stF.Speed < (cfg.vfeFlapsOverspeedMps - 8.0),
                  "Smart AP autothrottle & waypoint: holds ~62-68 m/s clean, steers back to Y=0, caps flaps < Vfe-8 m/s");
        }

        // 21c. Approach handback (< 1.8 km from DestX): disengages Smart AP & autothrottle override
        {
            AeroBetEngine hbEng;
            FlightState st{};
            st.bAirborne = true; st.bAP = true; st.DestX = 12000.0f; st.X = 10500.0f; // dist = 1500m <= 1800m
            st.Alt = 300.0f; st.Speed = 52.0f; st.Throttle = 0.37f;
            hbEng.Step(st, 0.02, cfg);
            CHECK(!st.bSmartApActive && std::abs(st.Throttle - 0.37f) < 1e-4f && st.bAP,
                  "Smart AP approach handback (<1.8 km): disengages Smart AP & autothrottle override cleanly");
        }

        // 21d. Alarm Auto-Disconnect on ALL serious alarms: Engine Fire, Cabin Fire, Fuel empty, Engine lost, Stall, PULL UP
        {
            auto testApDisconnect = [&](auto mutate) {
                AeroBetEngine e;
                FlightState s{};
                s.bAirborne = true; s.bAP = true; s.DestX = 16000.0f; s.X = 3000.0f;
                s.Alt = 600.0f; s.Speed = 65.0f; s.Throttle = 0.5f; s.Fuel = 0.8f;
                s.bEng0 = true; s.bEng1 = true;
                mutate(s);
                e.Step(s, 0.02, cfg);
                return (!s.bAP) && s.bApAutoDisconnected;
            };
            bool dEngFire   = testApDisconnect([](FlightState& s){ s.bEngineFireL = true; });
            bool dCabFire   = testApDisconnect([](FlightState& s){ s.bCabinFire = true; });
            bool dFuelEmpty = testApDisconnect([](FlightState& s){ s.Fuel = 0.005f; });
            bool dEngLost   = testApDisconnect([](FlightState& s){ s.bEng1 = false; });
            bool dStall     = testApDisconnect([](FlightState& s){ s.Speed = 20.0f; });
            bool dPullUp    = testApDisconnect([](FlightState& s){ s.Alt = 100.0f; s.VS = -12.0f; s.Pitch = -10.0f; });
            CHECK(dEngFire && dCabFire && dFuelEmpty && dEngLost && dStall && dPullUp,
                  "Smart AP alarm auto-disconnect: clears bAP immediately on EngineFire, CabinFire, FuelEmpty, EngLost, Stall, PullUp");
        }
    }

    // 22. APBU-Fix4B: All 12 Multi-Plane Isolation, Attach, Anti-Bounce, Next-Day, Survivor & Fire Alarm Deliverables
    {
        // 22.2 (Deliverable 2): Plane-local StandUp exit math (zero Plane #1 blink!) + IsLocalPointInCabinXY/OutsideOnAirframe
        {
            const Vec3d p2Orig = {0.0, 2550.0, 0.0};
            // Plane #2 cockpit pilot seat (relX=950, relY=-60 -> world Y=2490): MUST land inside Plane #2 cockpit (Y=2526), NEVER Y=996!
            const CabinFrame rotated({5000.0,-8100.0,300.0},90.0);
            const auto aisle=ComputeStandUpExitPos({4922.,-7690.,300.},rotated.origin,18,false,90.);
            const auto turn=rotated.local(aisle);
            CHECK(std::abs(aisle.x-4990.)<1e-4 && std::abs(aisle.y+7690.)<1e-4 &&
                  std::abs(turn.x-410.)<1e-4 && std::abs(turn.y-10.)<1e-4 && turn.z==95.,
                  "Crew exits into the correct rotated aisle");
            for (auto kind : {1u,2u,18u}) {
                for(double x : {-100.0,0.0,370.0,900.0}){
                    auto seat=rotated.world({x,40.,kind==18u?316.:269.});
                    auto exit=rotated.local(ComputeStandUpExitPos(seat,rotated.origin,uint8_t(kind),false,90.));
                    CHECK(std::abs(exit.y)<1e-5 && std::abs(exit.z-398.)<1e-5 &&
                          std::abs(std::abs(exit.x-x)-80.)<1e-5, "Stay on the roof when leaving an added seat");
                }
            }
            Vec3d exitCockpit = ComputeStandUpExitPos({950.0, 2490.0, 0.0}, p2Orig, 1, false);
            // Plane #2 cabin outer pilot seat (relX=455, relY=-148 -> world Y=2402): lands cleanly in Plane #2 center aisle (Y=2550)!
            Vec3d exitCabPilot = ComputeStandUpExitPos({455.0, 2402.0, -20.0}, p2Orig, 1, false);
            // Plane #2 pax seat (relX=410, relY=+78 -> world Y=2628): lands toward Plane #2 center aisle (Y=2560)!
            Vec3d exitPax = ComputeStandUpExitPos({410.0, 2628.0, 0.0}, p2Orig, 18, false);
            // Plane #2 invisible toilet seat (relX=-650, relY=+137): steps forward inside lavatory (relX=-590, Y=2687)!
            Vec3d exitToilet = ComputeStandUpExitPos({-650.0, 2687.0, 0.0}, p2Orig, 18, true);

            CHECK(std::abs(exitCockpit.x - 875.0) < 1e-4 && std::abs(exitCockpit.y - 2526.0) < 1e-4 &&
                  std::abs(exitCabPilot.x - 455.0) < 1e-4 && std::abs(exitCabPilot.y - 2550.0) < 1e-4 &&
                  std::abs(exitPax.y - 2560.0) < 1e-4 &&
                  std::abs(exitToilet.x - (-590.0)) < 1e-4 && std::abs(exitToilet.y - 2687.0) < 1e-4,
                  "Fix4B D2 StandUp: Plane #2 cockpit/cabin/pax/toilet exits land Frame-0 inside Plane #2 (zero Plane #1 blink)");

            CHECK(IsLocalPointInCabinXY(400.0, 2550.0 - p2Orig.y) &&
                  !IsLocalPointInCabinXY(400.0, 2550.0) &&
                  IsLocalPointOutsideOnAirframe(0.0, 3050.0 - p2Orig.y, 100.0, false) &&
                  !IsLocalPointOutsideOnAirframe(400.0, 2550.0 - p2Orig.y, 100.0, false),
                  "Fix4B D2 Plane-local XY/Airframe: Plane #2 coordinates pass cabin/roof/wing checks cleanly");
        }

        // 22.3 (Deliverable 3): Calm-cruise 0..5000m equilibrium (nz ~ 1.0G, GFeel == 0.0f), Low-Vr no-reset, Takeoff shake & isolation
        {
            AeroConfig cfg{};
            const float testAlts[5] = { 100.0f, 860.0f, 2000.0f, 4037.0f, 5000.0f };
            bool allCalm1G = true;
            for (float a : testAlts) {
                AeroBetEngine e;
                FlightState s{};
                s.bAirborne = true; s.bGear = false; s.bAP = false; s.DestX = 20000.0f; s.X = 2000.0f;
                s.Alt = a; s.Speed = 65.0f; s.Pitch = 1.5f; s.VS = 0.0f; s.Throttle = 0.45f;
                e.Step(s, 0.02, cfg);
                if (std::abs(s.GLoad - 1.0f) > 0.12f || std::abs(s.GFeel) > 1e-4f) {
                    std::cout << "   CALM_ALT_FAIL alt=" << a << " g=" << s.GLoad << " gfeel=" << s.GFeel << "\n";
                    allCalm1G = false;
                }
            }
            CHECK(allCalm1G,
                  "Fix4B D3 Calm-flight equilibrium (0..5000 m): IAS dynamic pressure holds nz ≈ 1.0 G and GFeel == 0.0f (fixes g=0.43)");

            // Low-Vr touchdown suppression prevents 10x LOW_VR_LIFTOFF oscillation between 30..59 m/s
            CHECK(ShouldSuppressVanillaTouchdownBelow60(true, false, false, 31.0f, 0.35f, 2.5f, 6.5f, 400.0f, 12000.0f) &&
                  ShouldSuppressVanillaTouchdownBelow60(true, false, false, 53.0f, 8.0f, 1.0f, 4.0f, 700.0f, 12000.0f) &&
                  !ShouldSuppressVanillaTouchdownBelow60(true, false, false, 68.0f, 10.0f, 1.0f, 4.0f, 700.0f, 12000.0f) &&
                  !ShouldSuppressVanillaTouchdownBelow60(true, false, false, 50.0f, 0.1f, -1.5f, 1.0f, 11500.0f, 12000.0f) &&
                  !ShouldSuppressVanillaTouchdownBelow60(true, false, false, 45.0f, 0.1f, -8.0f, -10.0f, 500.0f, 12000.0f) &&
                  !ShouldSuppressVanillaTouchdownBelow60(false, false, false, 35.0f, 0.35f, 2.5f, 6.5f, 400.0f, 12000.0f),
                  "Fix4B D3 Low-Vr latch: suppresses false vanilla bAirborne=0 below 60 m/s without blocking real landings/crashes");

            // Smooth (Speed/60)^2 takeoff shake tapering cleanly after liftoff + strict parked-plane isolation
            const float shParked = ComputeTakeoffShakeIntensity(0.0f, 0.0f, false);
            const float sh30     = ComputeTakeoffShakeIntensity(30.0f, 0.0f, false);
            const float sh60     = ComputeTakeoffShakeIntensity(60.0f, 0.0f, false);
            const float shMidAir = ComputeTakeoffShakeIntensity(60.0f, 22.5f, true);
            const float shHigh   = ComputeTakeoffShakeIntensity(60.0f, 50.0f, true);
            CHECK(shParked == 0.0f &&
                  std::abs(sh30 - (sh60 * 0.25f)) < 1e-5f &&
                  sh60 > 0.30f &&
                  std::abs(shMidAir - (sh60 * 0.50f)) < 1e-5f &&
                  shHigh == 0.0f &&
                  !ShouldApplyPlaneShakeToLocalPlayer(1, 0, false, 0.0f) &&
                  !ShouldApplyPlaneShakeToLocalPlayer(0, 0, false, 0.0f) &&
                  ShouldApplyPlaneShakeToLocalPlayer(1, 1, false, 35.0f),
                  "Fix4B D3 Takeoff shake: smooth (Speed/60)^2 tapering 0..45 m AGL, strictly isolated from parked plane");
        }

        // 22.4 (Deliverable 4): Plane #2 HullLadder (Kind=34) plane-local geometry translation
        {
            const Vec3d origins[2] = { {0.0, 0.0, 0.0}, {0.0, 2550.0, 0.0} };
            const Vec3d p2RungWorld = {-115.0, 2550.0 + 220.0, 150.0};
            const int chosen = SelectHullLadderPlaneIdx(p2RungWorld, origins, 2);
            const Vec3d localRung = WorldToHullLadderLocal(p2RungWorld, origins[chosen]);
            const Vec3d roundTrip = HullLadderLocalToWorld(localRung, origins[chosen]);
            CHECK(chosen == 1 &&
                  std::abs(localRung.x - (-115.0)) < 1e-6 &&
                  std::abs(localRung.y - 220.0) < 1e-6 &&
                  std::abs(roundTrip.y - p2RungWorld.y) < 1e-6,
                  "Fix4B D4 HullLadder: Plane #2 rung hit-test/project/eval translates cleanly via plane origin");
        }

        // 22.5 (Deliverable 5): Tool-closet whitelist (ZERO Kind=22 luggage!) & >25 m stray airborne item destroy
        {
            CHECK(IsToolClosetWhitelistItem(1) &&   // Extinguisher
                  IsToolClosetWhitelistItem(2) &&   // Hammer/wrench
                  IsToolClosetWhitelistItem(3) &&   // Duct tape
                  IsToolClosetWhitelistItem(8) &&   // Coffee pot
                  IsToolClosetWhitelistItem(35) &&  // Trolley
                  IsToolClosetWhitelistItem(49) &&  // DoorPatch kit
                  !IsToolClosetWhitelistItem(20) && // SuitcaseA
                  !IsToolClosetWhitelistItem(21) && // SuitcaseB
                  !IsToolClosetWhitelistItem(22) && // SuitcaseC (NEVER clone!)
                  !IsToolClosetWhitelistItem(23) && // Duffel
                  !IsToolClosetWhitelistItem(24) && // Backpack
                  !IsToolClosetWhitelistItem(26),   // Cargo crate
                  "Fix4B D5 Whitelist: clones fixed tool-closet/galley equipment ONLY (strictly rejects Kind=22 & all luggage)");

            CHECK(ShouldDestroyStrayAirborneItem(30.0, 40.0, false, true) &&
                  !ShouldDestroyStrayAirborneItem(30.0, 40.0, true, true) &&   // Held item NEVER destroyed
                  !ShouldDestroyStrayAirborneItem(30.0, 40.0, false, false) && // Ground item NEVER destroyed
                  !ShouldDestroyStrayAirborneItem(10.0, 40.0, false, true) &&  // Near Plane #1 preserved
                  !ShouldDestroyStrayAirborneItem(40.0, 12.0, false, true),    // Near Plane #2 preserved
                  "Fix4B D5 Stray item cleanup: destroys unheld airborne items >25 m from both planes, preserves manual carrying");
        }

        // 22.6 (Deliverable 6): Apron trees, yellow GPU cart (SM_GroundPower) & SM_BoardingArch no-collision rules
        {
            CHECK(IsApronTreeObstacle("SM_Tree_A_12", 500.0, 2600.0) &&
                  IsApronTreeObstacle("SM_Bush_04", -2000.0, 1200.0) &&
                  !IsApronTreeObstacle("SM_Tree_A_99", 500.0, 200.0) &&
                  IsApronGpuCartObstacle("SM_GroundPower_01", 860.0, 2200.0) &&
                  !IsApronGpuCartObstacle("SM_GroundPower_02", 860.0, 400.0) &&
                  IsBoardingArchMesh("SM_BoardingArch"),
                  "Fix4B D6 Apron obstacles: detects trees in [-4000..4000]x[900..4600], SM_GroundPower in [300..1400]x[1200..3200], SM_BoardingArch");
        }

        // 22.7 (Deliverable 7): Pass-through inter-plane collision + bounded momentum transfer + Alt >= 0 + engine fire
        {
            FleetManager cfm;
            cfm.RegisterPlane(0x7001, 0.0);
            cfm.RegisterPlane(0x7002, 10.0);
            auto* a = cfm.GetPlane(0);
            auto* b = cfm.GetPlane(1);
            a->state.bAirborne = true; a->state.Alt = 0.0f; a->state.Speed = 70.0f; a->state.VS = -2.0f; a->state.Y = 0.0f;
            b->state.bAirborne = true; b->state.Alt = 0.0f; b->state.Speed = 95.0f; b->state.VS = +4.0f; b->state.Y = 0.0f;
            auto evs = cfm.CheckInterPlaneCollisions(20.0);
            CHECK(evs.size() == 1 && evs[0].passThrough &&
                  a->state.Y == 0.0f && b->state.Y == 0.0f && // Pass-through: zero violent Y teleport!
                  evs[0].dvSpeedA > 0.0 && std::abs(evs[0].dvSpeedA + evs[0].dvSpeedB) < 1e-6 &&
                  std::abs(evs[0].dvSpeedA) <= 18.0 &&
                  evs[0].dvVsA > 0.0 && std::abs(evs[0].dvVsA + evs[0].dvVsB) < 1e-6 &&
                  a->state.Alt >= 0.0f && b->state.Alt >= 0.0f &&
                  evs[0].igniteEngineR_A && evs[0].igniteEngineL_B,
                  "Fix4B D7 Inter-plane collision: pass-through overlap, bounded momentum transfer, Alt >= 0, engine-zone fire");
        }

        // 22.8 (Deliverable 8): Next-Day (Results -> Boarding) complete reset + silence warnings outside flight
        {
            CHECK(IsNextDayTransition(kTJPhase_Results, kTJPhase_Boarding) &&
                  IsNextDayTransition(kTJPhase_GameOver, kTJPhase_Boarding) &&
                  IsNextDayTransition(kTJPhase_Landed, kTJPhase_Lobby) &&
                  !IsNextDayTransition(kTJPhase_Takeoff, kTJPhase_Cruise) &&
                  ShouldSilenceWarningsForPhase(kTJPhase_Boarding, true) &&
                  ShouldSilenceWarningsForPhase(kTJPhase_Results, true) &&
                  ShouldSilenceWarningsForPhase(kTJPhase_GameOver, true) &&
                  ShouldSilenceWarningsForPhase(kTJPhase_Cruise, false) &&
                  !ShouldSilenceWarningsForPhase(kTJPhase_Cruise, true),
                  "Fix4B D8 Next-Day phase & silence: detects Results/GameOver->Boarding and silences all warnings outside airborne flight");

            FleetManager ndFm;
            ndFm.RegisterPlane(0x8001, 0.0);
            ndFm.RegisterPlane(0x8002, 25.5);
            auto* p1 = ndFm.GetPlane(1);
            p1->state.X = 9500.0f; p1->state.Alt = 1400.0f; p1->state.Fuel = 0.2f; p1->state.Hull = 15.0f;
            p1->state.bCrashed = true; p1->state.bAirborne = true; p1->state.bEngineFireL = true;
            p1->lowVrAirborneLatched = true; p1->evacuated = true;
            CHECK(!ndFm.TryLatchArrival(1), "Airport: crashed plane cannot claim arrival");
            p1->state.bCrashed=false;
            p1->state.bLanded=true;
            CHECK(ndFm.TryLatchArrival(1) && !ndFm.TryLatchArrival(1), "Airport: record arrival once across all engine ticks");
            ndFm.GetPlane(0)->state.bLanded=true;
            CHECK(!ndFm.TryLatchArrival(0) && ndFm.SettlementWinner()==1 && ndFm.PrimaryIndex()==0,
                "Airport: mirrored native landing cannot steal #2 result or change the primary actor");
            p1->state.bCrashed=true;
            ndFm.ResetForNextDay();
            CHECK(!ndFm.TryLatchArrival(0) && !ndFm.TryLatchArrival(1) && p1->state.DestX==0 &&
                !ndFm.IsSettlementTriggered() && ndFm.SettlementWinner()==-1,
                "Airport: no inherited destination, winner or zero-distance win on the new day");
            CHECK(p1->baseLateralOffsetM == 25.5 && p1->state.X == 0.0f && p1->state.Alt == 0.0f &&
                  p1->state.Fuel == 1.0f && p1->state.Hull == 100.0f && !p1->state.bCrashed &&
                  !p1->state.bAirborne && !p1->state.bEngineFireL && !p1->lowVrAirborneLatched && !p1->evacuated,
                  "Fix4B D8 FleetManager::ResetForNextDay: resets Plane #2 offset/fuel/hull/flags/latches cleanly");
        }

        // 22.9 (Deliverable 9): Exact IsValidSurvivor crash rule truth table
        {
            CHECK(!IsValidSurvivorState(true, false, 0, true, 80.0f) &&   // Empty airborne plane -> FALSE
                  !IsValidSurvivorState(true, false, 2, false, 0.0f) &&   // Parked occupied plane -> FALSE
                  !IsValidSurvivorState(true, false, 1, false, 3.9f) &&   // Slow taxi < 4 m/s -> FALSE
                  IsValidSurvivorState(true, false, 1, false, 4.0f) &&    // Rolling >= 4 m/s with crew -> TRUE
                  IsValidSurvivorState(true, false, 1, true, 0.0f) &&     // Airborne with crew -> TRUE
                  !IsValidSurvivorState(true, true, 2, true, 75.0f),      // Crashed plane -> FALSE
                  "Fix4B D9 IsValidSurvivor truth table: exact !bCrashed && crew>=1 && (bAirborne || Speed>=4.0)");

            FleetManager survFm;
            survFm.RegisterPlane(0x9001, 0.0);
            survFm.RegisterPlane(0x9002, 25.5);
            auto* sp0 = survFm.GetPlane(0);
            auto* sp1 = survFm.GetPlane(1);
            sp0->state.bCrashed = true; sp0->occupantCrewCount = 2;
            // Plane #2 parked empty -> NO valid survivor -> empty evac (triggers Next Day!)
            sp1->state.bAirborne = false; sp1->state.Speed = 0.0f; sp1->occupantCrewCount = 0;
            bool noSurvWhenEmpty = (survFm.FindValidSurvivor(0) == -1) &&
                                   survFm.PlanEvacuationToValidSurvivors(0, {101, 102}).empty();
            // Plane #2 occupied & airborne 10 km away -> VALID survivor -> evacuates all crew regardless of distance!
            sp1->state.bAirborne = true; sp1->state.X = 10000.0f; sp1->occupantCrewCount = 1;
            auto evacValid = survFm.PlanEvacuationToValidSurvivors(0, {101, 102});
            CHECK(noSurvWhenEmpty && survFm.FindValidSurvivor(0) == 1 &&
                  evacValid.size() == 2 && evacValid[0].toPlaneIdx == 1 && evacValid[1].toPlaneIdx == 1,
                  "Fix4B D9 Crash rule: evacuates regardless of distance ONLY to valid survivor; empty/parked triggers Next Day");
        }

        // 22.11 (Deliverable 11): Per-plane decompression suction physics & wind/breach audio isolation
        {
            const bool p1Sealed = IsPlaneDecompressed(true, false, 0, 0);
            const bool p2Open   = IsPlaneDecompressed(true, true, 0, 0);
            const bool p2Window = IsPlaneDecompressed(true, false, 0x0001, 0);
            const bool p2Breach = IsPlaneDecompressed(true, false, 0, 1);
            CHECK(!p1Sealed && p2Open && p2Window && p2Breach &&
                  !ShouldApplySuctionForce(1, 0, true, true) &&    // Breached Plane #2 NEVER pulls Plane #1 actor!
                  !ShouldApplySuctionForce(0, 0, true, false) &&   // Sealed Plane #1 has ZERO interior suction!
                  ShouldApplySuctionForce(1, 1, true, true) &&     // Breached Plane #2 pulls its own cabin actor!
                  !ShouldPlayDecompressionWindAudio(false, false, true) && // Sealed cabin -> ZERO wind audio!
                  ShouldPlayDecompressionWindAudio(true, false, true) &&   // Breached cabin -> wind audio plays!
                  IsBreachOrWindSoundName(L"suction_loop") &&
                  IsBreachOrWindSoundName(L"k_door_rush") &&
                  IsBreachOrWindSoundName(L"c06_breach"),
                  "Fix4B D11 Suction & wind audio isolation: sealed plane has zero pull & zero suction/door-rush/breach audio");
        }

        // 22.12 (Deliverable 12): Fire warning volume lowered (~38%) & strictly capped at 2 plays per continuous fire episode!
        {
            AirbusAudioMixer fireMix;
            int loaded = fireMix.LoadEmbedded();
            fireMix.SetVolume(1.0f);
            CHECK(loaded == 11 &&
                  AirbusAudioMixer::GetWarningGain(WarningId::EngineFire) >= 0.35f &&
                  AirbusAudioMixer::GetWarningGain(WarningId::EngineFire) <= 0.40f &&
                  AirbusAudioMixer::GetWarningGain(WarningId::Stall) == 1.0f,
                  "Fix4B D12 Fire warning gain: EngineFire lowered to 38% (within 35-40% of normal warning amplitude)");

            // Measure raw WAV peak vs mixed Fire PCM peak AND verify EXACT 2-play cap across 8 seconds continuous fire!
            const auto& fireClip = fireMix.GetClip(WarningId::EngineFire);
            int rawPeak = 0;
            for (auto s : fireClip.samples) rawPeak = std::max(rawPeak, std::abs(static_cast<int>(s)));

            ActiveWarnings fw{};
            fw.engineFire = true;
            fireMix.SetActiveWarnings(fw);

            std::array<size_t, AirbusAudioMixer::kNumWarnings> playPos{};
            std::array<int, AirbusAudioMixer::kNumWarnings> cooldown{};
            bool mode4Flip = false;
            std::vector<int16_t> block(AirbusAudioMixer::kBlockFrames, 0);

            int mixedPeak = 0;
            int tailNonZero = 0;
            // 350 blocks * 1024 samples / 44100 Hz ≈ 8.1 seconds (clip is 0.75s -> would play ~9x uncapped!)
            for (int b = 0; b < 350; ++b) {
                fireMix.MixBlockInto(block, playPos, cooldown, mode4Flip);
                for (auto s : block) {
                    int a = std::abs(static_cast<int>(s));
                    mixedPeak = std::max(mixedPeak, a);
                    if (b >= 150 && a > 0) tailNonZero++;
                }
            }
            const double peakRatio = (rawPeak > 0) ? (static_cast<double>(mixedPeak) / static_cast<double>(rawPeak)) : 0.0;
            const int countAfterEp1 = fireMix.GetFireChimeCount();
            const uint64_t trigAfterEp1 = fireMix.GetTriggerCount(WarningId::EngineFire);

            // Extinguish fire -> resets fireChimeCount to 0 -> new fire episode plays 2 more times!
            fw.engineFire = false;
            fireMix.SetActiveWarnings(fw);
            const int countAfterExtinguish = fireMix.GetFireChimeCount();
            fw.engineFire = true;
            fireMix.SetActiveWarnings(fw);
            for (int b = 0; b < 200; ++b) {
                fireMix.MixBlockInto(block, playPos, cooldown, mode4Flip);
            }
            const int countAfterEp2 = fireMix.GetFireChimeCount();
            const uint64_t trigAfterEp2 = fireMix.GetTriggerCount(WarningId::EngineFire);

            // ClearAllWarnings (Next Day / Fleet Reset) also resets fireChimeCount to 0!
            fireMix.ClearAllWarnings();
            std::cout << "   FIRE_CAP: peakRatio=" << peakRatio << " ep1Count=" << countAfterEp1
                      << " ep1Trig=" << trigAfterEp1 << " tailNonZero=" << tailNonZero
                      << " afterExt=" << countAfterExtinguish << " ep2Count=" << countAfterEp2
                      << " ep2Trig=" << trigAfterEp2 << "\n";
            CHECK(peakRatio >= 0.35 && peakRatio <= 0.41 &&
                  countAfterEp1 == 2 && trigAfterEp1 == 2 && tailNonZero == 0 &&
                  countAfterExtinguish == 0 &&
                  countAfterEp2 == 2 && trigAfterEp2 == 4 &&
                  fireMix.GetFireChimeCount() == 0,
                  "Fix4B D12 Fire warning cap: ~38% PCM gain, plays EXACTLY 2x per continuous fire, resets ONLY on extinguish/ClearAllWarnings");
        }

        // 22.13 (Fix4B Remediation): ClosetTransform shift, treadmill item sync, strict Plane #1 AABB & door/glass SFX isolation
        {
            Vec3d ct = { -350.0, 120.0, 110.0 };
            ShiftClosetTranslation(ct, { 0.0, 2550.0, 0.0 });
            CHECK(std::abs(ct.x - (-350.0)) < 1e-6 &&
                  std::abs(ct.y - 2670.0) < 1e-6 &&
                  std::abs(ct.z - 110.0) < 1e-6,
                  "Fix4B Rem: ShiftClosetTranslation shifts Plane #2 ClosetTransform.Translation cleanly by plane delta");

            CHECK(ShouldShiftItemWithTreadmill(false, 12.0, 0.0, 0.0) &&
                  !ShouldShiftItemWithTreadmill(true, 12.0, 0.0, 0.0) &&
                  !ShouldShiftItemWithTreadmill(false, 0.001, 0.0, 0.0),
                  "Fix4B Rem: ShouldShiftItemWithTreadmill moves unheld items rigidly with treadmill & skips held items");

            CHECK(ShouldTrackPlane1AirframeStation(410.0, 78.0, 0.0, 18) &&       // Cabin pax seat
                  ShouldTrackPlane1AirframeStation(0.0, -520.0, 20.0, 14) &&     // Wing/engine station
                  ShouldTrackPlane1AirframeStation(-115.0, 220.0, 120.0, 34) &&  // HullLadder
                  !ShouldTrackPlane1AirframeStation(400.0, -1050.0, 0.0, 18) &&  // Terminal waiting seat (MUST exclude!)
                  !ShouldTrackPlane1AirframeStation(860.0, -219.0, 0.0, 24) &&   // Airport StartBoarding station
                  !ShouldTrackPlane1AirframeStation(-1380.0, -900.0, -160.0, 32),// Baggage Tug
                  "Fix4B Rem: ShouldTrackPlane1AirframeStation captures ONLY Plane #1 airframe stations (excludes terminal seats)");

            CHECK(IsBreachOrWindSoundName(L"suction_loop") &&
                  IsBreachOrWindSoundName(L"door_open") &&
                  IsBreachOrWindSoundName(L"hatch_open") &&
                  IsBreachOrWindSoundName(L"hatch_close") &&
                  IsBreachOrWindSoundName(L"glass_break") &&
                  !IsBreachOrWindSoundName(L"coffee_pour"),
                  "Fix4B Rem: IsBreachOrWindSoundName covers real PlaySoundAtLoc door/hatch/glass SFX IDs");

            // ClosetSlot Branch 1 (100..117) AND Branch 2 (0..13), Plane #2 hazard receded-treadmill safety & breach origin filter
            const Vec3d p0Receded = { -50000.0, 0.0, -8000.0 };
            const Vec3d p1Live    = { 0.0, 2550.0, 0.0 };
            const Vec3d hzFromZero = TranslatePlane2HazardLoc({ 40.0, 560.0, 25.0 }, p0Receded, p1Live);
            const Vec3d hzFromP0   = TranslatePlane2HazardLoc({ -49960.0, 120.0, -7975.0 }, p0Receded, p1Live);
            CHECK(IsValidClosetSlot(0) && IsValidClosetSlot(13) && !IsValidClosetSlot(14) &&
                  !IsValidClosetSlot(-1) && IsValidClosetSlot(100) && IsValidClosetSlot(117) && !IsValidClosetSlot(118) &&
                  std::abs(hzFromZero.x - 40.0) < 1e-4 && std::abs(hzFromZero.y - 3110.0) < 1e-4 && std::abs(hzFromZero.z - 25.0) < 1e-4 &&
                  std::abs(hzFromP0.x - 40.0) < 1e-4 && std::abs(hzFromP0.y - 2670.0) < 1e-4 && std::abs(hzFromP0.z - 25.0) < 1e-4 &&
                  IsBreachNearPlaneOrigin({ 200.0, 2700.0, 100.0 }, p1Live) &&
                  !IsBreachNearPlaneOrigin({ 200.0, 0.0, 100.0 }, p1Live),
                  "Fix4B Rem2: ClosetSlot 0..13/100..117, receded-treadmill hazard translation, & dual-decompression breach filter");
        }
    }

    std::cout << "\n=== RESULT: " << g_pass << " passed, " << g_fail << " failed ===\n";
    return (g_fail == 0) ? 0 : 1;
}
