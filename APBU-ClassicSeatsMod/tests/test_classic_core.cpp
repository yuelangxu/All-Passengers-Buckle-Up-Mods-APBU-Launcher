#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

#include "cabin_gauge_overlay.hpp"
#include "yoke_mixer.hpp"

static int g_pass = 0;
static int g_fail = 0;

static void Check(bool cond, const char* name) {
    if (cond) {
        g_pass++;
    } else {
        g_fail++;
        std::printf("FAIL: %s\n", name);
    }
}

static void CheckNear(double a, double b, double eps, const char* name) {
    Check(std::abs(a - b) <= eps, name);
}

int main() {
    // 1. YokeMixer multi-pilot averaging (cockpit + cabin pilot seats)
    {
        apbu::YokeMixer mixer;
        mixer.SetSeatWeight(1001, 1.0);
        mixer.SetSeatWeight(2001, 1.0);
        mixer.SubmitInput(1001, 10, 0.8, 0.2, 0.6, false, 1.00);
        mixer.SubmitInput(2001, 20, -0.2, 0.6, 1.0, true, 1.05);
        auto out = mixer.Compute(1.10);
        Check(out.activeYokeCount == 2, "two active steering pilots");
        CheckNear(out.yokeX, 0.30, 1e-6, "averaged yokeX");
        CheckNear(out.yokeY, 0.40, 1e-6, "averaged yokeY");
        CheckNear(out.throttle, 0.80, 1e-6, "averaged keyboard throttle");
        Check(!out.bBoost, "boost tie (50%) does not latch");
        Check(out.bDualInput, "conflicting yoke axes flagged (note: Classic plays zero audio)");
    }

    // 2. YokeMixer stale expiration & boost majority
    {
        apbu::YokeMixer mixer;
        mixer.SubmitInput(1001, 10, 0.5, 0.0, 0.4, true, 1.00);
        mixer.SubmitInput(2001, 20, -0.5, 0.0, 0.8, false, 1.50);
        auto out = mixer.Compute(1.55); // seat 1001 expired (> 0.35 s)
        Check(out.activeYokeCount == 1, "stale pilot expired");
        CheckNear(out.yokeX, -0.5, 1e-6, "fresh pilot drives yokeX");
        CheckNear(out.throttle, 0.8, 1e-6, "fresh pilot drives throttle");
        Check(!out.bBoost, "expired boost ignored");
    }

    // 3. YokeMixer drag throttle mode (>= 9.5)
    {
        apbu::YokeMixer mixer;
        mixer.SubmitInput(1001, 10, 0.0, 0.0, 10.65, true, 2.00);
        auto out = mixer.Compute(2.05);
        Check(out.hasDragThrottle, "drag throttle detected");
        CheckNear(out.dragThrottle, 0.65, 1e-6, "drag throttle decoded");
        Check(out.bBoost, "single pilot boost active");
        Check(out.activeYokeCount == 0, "throttle-only does not count as steering");
    }

    // 4. Cabin pilot seat gating (strictly Kind 1/2, relX < 680, non-toilet)
    Check(apbu::IsCabinPilotSeat(1, 545.0, false), "cabin left pilot seat allowed");
    Check(apbu::IsCabinPilotSeat(2, -305.0, false), "cabin right rear pilot seat allowed");
    Check(!apbu::IsCabinPilotSeat(1, 790.0, false), "cockpit pilot seat excluded from cabin gauge");
    Check(!apbu::IsCabinPilotSeat(2, 680.0, false), "bulkhead boundary excluded");
    Check(!apbu::IsCabinPilotSeat(18, 200.0, false), "ordinary pax seat excluded");
    Check(!apbu::IsCabinPilotSeat(1, -650.0, true), "toilet seat excluded even if Kind=1");
    Check(!apbu::IsCabinPilotSeat(18, -650.0, true), "toilet pax seat excluded");

    // 5. Visibility gate requires host + focus + cabin pilot seat
    Check(apbu::ShouldShowCabinGauges(true, true, true), "all true shows gauges");
    Check(!apbu::ShouldShowCabinGauges(false, true, true), "passive mode hides gauges");
    Check(!apbu::ShouldShowCabinGauges(true, false, true), "unfocused window hides gauges");
    Check(!apbu::ShouldShowCabinGauges(true, true, false), "stand-up/cockpit hides gauges");

    // 6. Gauge needle calibration matches TrashJet cockpit dials
    CheckNear(apbu::ComputeSpeedNeedleAngleDeg(0.0), -130.0, 1e-5, "speed 0 -> -130 deg");
    CheckNear(apbu::ComputeSpeedNeedleAngleDeg(83.333333), 0.0, 1e-2, "speed mid -> 0 deg");
    CheckNear(apbu::ComputeSpeedNeedleAngleDeg(200.0), 130.0, 1e-5, "speed clamped -> +130 deg");
    CheckNear(apbu::ComputeAltNeedleAngleDeg(0.0), -130.0, 1e-5, "alt 0 -> -130 deg");
    CheckNear(apbu::ComputeAltNeedleAngleDeg(2000.0), 0.0, 1e-5, "alt 2000m -> 0 deg");
    CheckNear(apbu::ComputeAltNeedleAngleDeg(5000.0), 130.0, 1e-5, "alt clamped -> +130 deg");

    // 7. Overlay unit conversion helpers
    CheckNear(apbu::MetersToFeet(1000.0), 3280.84, 0.05, "meters to feet");
    CheckNear(apbu::MpsToKnots(50.0), 97.19, 0.05, "mps to knots");

    // 8. Solo pilot passthrough / idle cabin-seat non-interference predicate
    auto isActive = [](double yx, double yy, double thr, bool boost) {
        return (std::abs(yx) > 0.10) || (std::abs(yy) > 0.10) ||
               (thr >= 9.5) || (std::abs(thr) > 0.10) || boost;
    };
    Check(!isActive(0.0, 0.0, 0.0, false), "idle seated rider ignored");
    Check(!isActive(0.05, -0.05, 0.05, false), "sub-deadzone idle rider ignored");
    Check(isActive(0.0, 0.0, 0.0, true), "boost-only pilot counted active");
    Check(isActive(0.0, 0.0, 10.5, false), "drag-throttle pilot counted active");
    {
        // Only active pilot submitted -> boost preserved (100% weight, never diluted by idle riders)
        apbu::YokeMixer mixer;
        if (isActive(0.0, 0.0, 1.0, true)) mixer.SubmitInput(1001, 10, 0.0, 0.0, 1.0, true, 1.00);
        if (isActive(0.0, 0.0, 0.0, false)) mixer.SubmitInput(2001, 20, 0.0, 0.0, 0.0, false, 1.01);
        auto out = mixer.Compute(1.02);
        Check(out.activeTotalCount == 1, "idle cabin riders excluded from active mix");
        Check(out.bBoost, "solo active pilot boost preserved with idle riders");
        CheckNear(out.throttle, 1.0, 1e-6, "solo active pilot throttle preserved");
    }

    // 9. Default 0.50 weights, proportional auto-normalization, personal priority & zero-weight suppression
    {
        apbu::YokeMixer mixer;
        CheckNear(mixer.GetEffectiveWeight(1001, 10), 0.5, 1e-6, "default effective weight is 0.50");
        // Cockpit left=0.80, right=0.20, cabin=default 0.50
        mixer.SetSeatWeight(1001, 0.80);
        mixer.SetSeatWeight(1002, 0.20);
        mixer.SubmitInput(1001, 10, 1.0, 0.0, 1.0, true, 3.00);
        mixer.SubmitInput(1002, 20, -1.0, 0.0, 0.0, false, 3.01);
        auto out = mixer.Compute(3.02);
        // (0.8*1.0 + 0.2*-1.0) / 1.0 = 0.60
        CheckNear(out.yokeX, 0.60, 1e-6, "cockpit L/R proportional normalization 0.8/0.2");
        Check(out.bBoost, "higher-weight pilot wins boost");

        // Personal weight overrides seat weight (personal priority!)
        mixer.SetCrewWeight(20, 0.80); // crew 20 in 0.20 seat -> effective 0.80!
        auto out2 = mixer.Compute(3.03);
        // Live re-evaluation: 0.80 vs 0.80 -> 0.00!
        CheckNear(out2.yokeX, 0.0, 1e-6, "personal weight overrides seat weight in real time");

        // Non-normalized personal weights (0.60 vs 0.30 -> 2:1 ratio -> (0.6*1 + 0.3*-1)/0.9 = +1/3)
        mixer.SetCrewWeight(10, 0.60);
        mixer.SetCrewWeight(20, 0.30);
        auto out3 = mixer.Compute(3.04);
        CheckNear(out3.yokeX, 1.0 / 3.0, 1e-6, "arbitrary weights auto-normalize (0.6 vs 0.3)");

        // Zero weight completely suppresses pilot even against another or solo
        mixer.SetCrewWeight(20, 0.0);
        auto out4 = mixer.Compute(3.05);
        CheckNear(out4.yokeX, 1.0, 1e-6, "0.00 weight pilot has zero influence");
        Check(out4.activeYokeCount == 1, "0.00 weight pilot excluded from dual input");

        // Personal weight == 0.50 means default/unmodified -> follows seat weight!
        mixer.SetSeatWeight(1002, 0.80);
        mixer.SetCrewWeight(20, 0.20);
        CheckNear(mixer.GetEffectiveWeight(1002, 20), 0.20, 1e-6, "personal != 0.50 overrides seat weight");
        mixer.SetCrewWeight(20, 0.50);
        CheckNear(mixer.GetEffectiveWeight(1002, 20), 0.80, 1e-6, "personal == 0.50 falls back to seat weight");
        Check(!mixer.HasCrewWeight(20), "personal == 0.50 clears custom override");

        // Reset restores everything to 0.50
        mixer.ResetAllWeights();
        CheckNear(mixer.GetEffectiveWeight(1001, 10), 0.5, 1e-6, "reset restores seat & crew to 0.50");
        CheckNear(mixer.GetEffectiveWeight(1002, 20), 0.5, 1e-6, "reset restores right seat & crew to 0.50");
    }

    // 10. Strict per-axis neutral exclusion (neutral 0 on pitch/roll/throttle contributes ZERO weight!)
    {
        apbu::YokeMixer mixer;
        // Front pilot holds S (pitch=-1.0, roll=0); 5 cabin pilots hold D (roll=+1.0, pitch=0)
        // and 1 cabin pilot raises throttle (+1.0, pitch=0, roll=0), plus 3 completely neutral riders!
        mixer.SubmitInput(1001, 10, 0.0, -1.0, 0.0, false, 4.00);
        for (int i = 0; i < 5; ++i) {
            mixer.SubmitInput(2000 + i, 100 + i, 1.0, 0.0, 0.0, false, 4.00);
        }
        mixer.SubmitInput(2010, 110, 0.0, 0.0, 1.0, false, 4.00);
        for (int i = 0; i < 3; ++i) {
            mixer.SubmitInput(2020 + i, 120 + i, 0.0, 0.0, 0.0, false, 4.00);
        }
        auto out = mixer.Compute(4.01);
        CheckNear(out.yokeY, -1.0, 1e-6, "solo pitch S not diluted by roll/throttle/idle riders");
        CheckNear(out.yokeX,  1.0, 1e-6, "roll D not diluted by pitch/throttle/idle riders");
        CheckNear(out.throttle, 1.0, 1e-6, "throttle raise not diluted by pitch/roll/idle riders");

        // Two pilots fighting on pitch (0.8 vs 0.2) + 5 roll-only pilots -> pitch still +0.60!
        mixer.Clear();
        mixer.SetSeatWeight(1001, 0.80);
        mixer.SetSeatWeight(1002, 0.20);
        mixer.SubmitInput(1001, 10, 0.0,  1.0, 0.0, false, 5.00);
        mixer.SubmitInput(1002, 20, 0.0, -1.0, 0.0, false, 5.00);
        mixer.SubmitInput(2001, 30, 1.0,  0.0, 0.0, false, 5.00); // roll-only (pitch neutral)
        auto out2 = mixer.Compute(5.01);
        CheckNear(out2.yokeY, 0.60, 1e-6, "pitch blend unaffected by neutral-pitch roller");
        CheckNear(out2.yokeX, 1.00, 1e-6, "roll unaffected by pitch-only pilots");

        // RemoveSeat immediately clears released pilot without 350ms ghost drag
        mixer.RemoveSeat(1002);
        auto out3 = mixer.Compute(5.02);
        CheckNear(out3.yokeY, 1.00, 1e-6, "RemoveSeat clears released pilot immediately");
    }

    std::printf("test_classic_core: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
