#pragma once
// Authentic ETS2-style non-holonomic zero-lateral-slip kinematics for TrashJet's baggage tug trailer.
// Verified constants from ATJStation::StepTugPhysics (RVA 0x4b2e690):
//   L_hitch = 150.0 cm (tug origin -> hitch pin)
//   L_cart  = 230.0 cm (hitch pin -> trailer axle center)
// Zero lateral slip constraint at trailer axle:
//   d(axle) . right(cartYaw) == 0  =>  d(cartYawRad) = (dh . right(cartYaw)) / L_cart

#include <algorithm>
#include <cmath>

namespace apbu {

struct TugTrailerResult {
    double cartYawDeg = 0.0;
    double axleX = 0.0;
    double axleY = 0.0;
    double axleZ = 0.0;
    double hitchAngleDeg = 0.0;
    bool jackknifeClamped = false;
};

class TugTrailerPhysics {
public:
    static constexpr double kHitchOffsetCm   = 150.0;
    static constexpr double kCartLengthCm    = 230.0;
    static constexpr double kMaxJackknifeDeg = 65.0;
    static constexpr int    kSubsteps        = 4;
    static constexpr double kDeg2Rad         = 3.14159265358979323846 / 180.0;
    static constexpr double kRad2Deg         = 180.0 / 3.14159265358979323846;

    static double WrapDeg(double deg) {
        while (deg > 180.0) deg -= 360.0;
        while (deg < -180.0) deg += 360.0;
        return deg;
    }

    static TugTrailerResult StepNoSlip(
        double prevTugX, double prevTugY, double prevTugYawDeg,
        double curTugX,  double curTugY,  double curTugZ, double curTugYawDeg,
        double prevCartYawDeg)
    {
        double prevTugRad = prevTugYawDeg * kDeg2Rad;
        double curTugRad  = curTugYawDeg * kDeg2Rad;

        double h0x = prevTugX - kHitchOffsetCm * std::cos(prevTugRad);
        double h0y = prevTugY - kHitchOffsetCm * std::sin(prevTugRad);
        double h1x = curTugX  - kHitchOffsetCm * std::cos(curTugRad);
        double h1y = curTugY  - kHitchOffsetCm * std::sin(curTugRad);

        double dhx = h1x - h0x;
        double dhy = h1y - h0y;
        double dhLen = std::sqrt(dhx * dhx + dhy * dhy);

        double cartYawRad = WrapDeg(prevCartYawDeg) * kDeg2Rad;
        if (dhLen >= 1e-4) {
            double sx = dhx / kSubsteps;
            double sy = dhy / kSubsteps;
            for (int i = 0; i < kSubsteps; ++i) {
                double rx = -std::sin(cartYawRad);
                double ry =  std::cos(cartYawRad);
                double latProj = sx * rx + sy * ry;
                cartYawRad += latProj / kCartLengthCm;
            }
        }

        double phi = WrapDeg(cartYawRad * kRad2Deg - curTugYawDeg);
        bool clamped = false;
        if (phi > kMaxJackknifeDeg) {
            phi = kMaxJackknifeDeg;
            clamped = true;
        } else if (phi < -kMaxJackknifeDeg) {
            phi = -kMaxJackknifeDeg;
            clamped = true;
        }

        double newCartYawDeg = WrapDeg(curTugYawDeg + phi);
        double newCartRad = newCartYawDeg * kDeg2Rad;

        TugTrailerResult out{};
        out.cartYawDeg = newCartYawDeg;
        out.axleX = h1x - kCartLengthCm * std::cos(newCartRad);
        out.axleY = h1y - kCartLengthCm * std::sin(newCartRad);
        out.axleZ = curTugZ;
        out.hitchAngleDeg = phi;
        out.jackknifeClamped = clamped;
        return out;
    }
};

} // namespace apbu
