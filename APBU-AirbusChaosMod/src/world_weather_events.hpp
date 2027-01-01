#pragma once
// Shared Physical World 3D Weather Field (Clouds / Thunderstorms / Turbulence / Air Pockets / Icing)
// + Independent Asynchronous Per-Plane Random Hazard Scheduler.
//
// Verified TrashJet enum values (extracted from TrashJet-Win64-Shipping.exe reflection):
//   ETJWeather: 0=Clear, 1=Turbulence, 2=Storm, 3=Ice, 4=AirPockets
//   ETJHazard : 0=Fire,  1=Ice,        2=Breach, 3=Puddle, 4=Vomit, 5=Leak, 6=Overflow
//   FTJContract: DistanceKm (+0x04), Danger (+0x08), Seed (+0x10), RidgeX (+0x14),
//                RidgeAlt (+0x18), Cells (+0x28 TArray<FTJWeatherCell {X, Y, R, Type, Power}>)

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace apbu {

enum class TJWeather : uint8_t {
    Clear      = 0,
    Turbulence = 1,
    Storm      = 2,
    Ice        = 3,
    AirPockets = 4,
};

enum class TJHazardKind : uint8_t {
    Fire     = 0,
    Ice      = 1,
    Breach   = 2,
    Puddle   = 3,
    Vomit    = 4,
    Leak     = 5,
    Overflow = 6,
};

struct WeatherCell3D {
    double xM = 0.0;           // fixed physical world X along route (meters)
    double yM = 0.0;           // fixed physical world lateral Y (meters; 0 = route centerline)
    double altM = 1200.0;      // fixed physical altitude center (meters)
    double radiusM = 1200.0;   // horizontal radius (meters)
    double halfHeightM = 700.0;// vertical half-thickness (meters)
    TJWeather type = TJWeather::Clear;
    float power = 0.5f;        // [0..1]
    bool isCloudDeck = true;   // true for visual cloud decks & thunderheads
};

struct WeatherSample {
    uint8_t weather = 0;            // ETJWeather byte for FTJFlight::Weather (+0x320 / +0x44c)
    float weatherPower = 0.0f;      // [0..1] for FTJFlight::WeatherPower (+0x324 / +0x450)
    float turbulenceIntensity = 0.0f; // [0..1]
    float verticalGustMps = 0.0f;   // m/s downdraft/updraft bias (air pockets / storm convection)
    float icingRatePerSec = 0.0f;   // IceL/IceR accumulation rate per second [0..0.15]
    float lightningRisk = 0.0f;     // [0..1] >0 inside Storm thunderheads
    bool inCloudDeck = false;
    int dominantCellIdx = -1;
};

struct ScheduledHazardEvent {
    int planeIdx = 0;
    uint8_t kind = 0;     // ETJHazard (0..6)
    int side = 0;         // 0=Left/default, 1=Right
    bool fromLightning = false;
};

// Deterministic 64-bit SplitMix PRNG (zero platform STL distribution drift across compilers/runs)
class DeterministicRng {
public:
    explicit DeterministicRng(uint64_t seed = 0xA320F1F7u) : state_(seed ? seed : 0x9E3779B97F4A7C15ULL) {}

    void Seed(uint64_t seed) {
        state_ = seed ? seed : 0x9E3779B97F4A7C15ULL;
    }

    uint64_t NextU64() {
        uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    double NextUnit() {
        return static_cast<double>(NextU64() >> 11) * (1.0 / 9007199254740992.0); // [0, 1)
    }

    double NextRange(double lo, double hi) {
        return lo + (hi - lo) * NextUnit();
    }

    int NextInt(int lo, int hiInclusive) {
        if (hiInclusive <= lo) return lo;
        uint64_t span = static_cast<uint64_t>(hiInclusive - lo + 1);
        return lo + static_cast<int>(NextU64() % span);
    }

private:
    uint64_t state_ = 0x9E3779B97F4A7C15ULL;
};

// Shared Physical World 3D Weather Field:
// Deterministic per-contract map of cloud decks, thunderheads, turbulence cells, air pockets,
// and icing layers at FIXED physical world (X, Y, Alt, Radius) coordinates.
// Pure spatial sampling guarantees:
//   - Two planes crossing the same (X, Y, Alt) minutes apart hit the EXACT same storm/cloud.
//   - Steering laterally around a storm cell (|Y - cell.yM| > radius) or climbing/descending
//     outside its altitude band cleanly avoids it!
class WorldWeatherField {
public:
    static int SeverityRank(TJWeather w) {
        switch (w) {
            case TJWeather::Storm:      return 4;
            case TJWeather::Ice:        return 3;
            case TJWeather::AirPockets: return 2;
            case TJWeather::Turbulence: return 1;
            case TJWeather::Clear:
            default:                    return 0;
        }
    }

    void Clear() {
        cells_.clear();
        initialized_ = false;
        contractSeed_ = 0;
        destXM_ = 12000.0;
    }

    bool IsInitialized() const { return initialized_; }
    uint32_t ContractSeed() const { return contractSeed_; }
    const std::vector<WeatherCell3D>& Cells() const { return cells_; }

    void BuildForContract(
        uint32_t contractSeed,
        double destXM,
        double ridgeXM,
        double ridgeAltM,
        int danger = 2,
        const std::vector<WeatherCell3D>& nativeContractCells = {})
    {
        cells_.clear();
        destXM_ = std::clamp(destXM, 4000.0, 60000.0);
        const int clampedDanger = std::clamp(danger, 1, 5);

        uint32_t effSeed = contractSeed;
        if (effSeed == 0) {
            uint64_t h = static_cast<uint64_t>(std::llround(destXM_)) * 2654435761ULL
                       ^ static_cast<uint64_t>(std::llround(ridgeXM)) * 40503ULL
                       ^ static_cast<uint64_t>(std::llround(ridgeAltM)) * 65537ULL;
            effSeed = static_cast<uint32_t>((h ^ (h >> 32)) | 1u);
        }
        contractSeed_ = effSeed;
        DeterministicRng rng(static_cast<uint64_t>(effSeed) ^ 0x57454154484552ULL);

        // 1. Ingest native TJContract.Cells first so ATJOutsideWorld StormClouds align 1:1 with physics!
        for (const auto& nc : nativeContractCells) {
            if (nc.radiusM <= 10.0) continue;
            WeatherCell3D c = nc;
            if (c.halfHeightM <= 10.0) {
                switch (c.type) {
                    case TJWeather::Storm:
                        c.altM = 1600.0;
                        c.halfHeightM = 1500.0;
                        c.isCloudDeck = true;
                        break;
                    case TJWeather::Ice:
                        c.altM = 2000.0;
                        c.halfHeightM = 900.0;
                        c.isCloudDeck = true;
                        break;
                    case TJWeather::AirPockets:
                        c.altM = 1150.0;
                        c.halfHeightM = 750.0;
                        c.isCloudDeck = false;
                        break;
                    case TJWeather::Turbulence:
                        c.altM = 1100.0;
                        c.halfHeightM = 850.0;
                        c.isCloudDeck = true;
                        break;
                    default:
                        c.altM = 1000.0;
                        c.halfHeightM = 600.0;
                        c.isCloudDeck = true;
                        break;
                }
            }
            c.power = std::clamp(c.power, 0.1f, 1.0f);
            cells_.push_back(c);
        }

        // 2. Mountain ridge lee-wave turbulence & orographic cloud cap when RidgeAlt > 0
        if (ridgeAltM > 150.0 && ridgeXM > 1000.0 && ridgeXM < destXM_ - 800.0) {
            WeatherCell3D ridgeCell{};
            ridgeCell.xM = ridgeXM + 250.0;
            ridgeCell.yM = 0.0;
            ridgeCell.altM = ridgeAltM + 260.0;
            ridgeCell.radiusM = 1350.0;
            ridgeCell.halfHeightM = 520.0;
            ridgeCell.type = TJWeather::Turbulence;
            ridgeCell.power = static_cast<float>(std::clamp(0.45 + 0.08 * clampedDanger, 0.45, 0.90));
            ridgeCell.isCloudDeck = true;
            cells_.push_back(ridgeCell);
        }

        // 3. Deterministic 3D thunderheads (Storm + lightning zone), icing layers, air pockets, & cloud decks
        //    Placed at fixed physical (X, Y, Alt) coordinates along the route so lateral Y steering dodges them!
        const bool hasNativeStorm = std::any_of(cells_.begin(), cells_.end(),
            [](const WeatherCell3D& c) { return c.type == TJWeather::Storm; });

        const int extraStorms = hasNativeStorm ? std::max(1, clampedDanger / 2) : (1 + clampedDanger / 2);
        const double usableStart = std::max(1800.0, destXM_ * 0.16);
        const double usableEnd   = std::max(usableStart + 1500.0, destXM_ * 0.84);

        for (int i = 0; i < extraStorms; ++i) {
            double frac = (static_cast<double>(i) + 0.5) / static_cast<double>(extraStorms);
            double jitterX = rng.NextRange(-0.08, 0.08) * (usableEnd - usableStart);
            double sx = std::clamp(usableStart + frac * (usableEnd - usableStart) + jitterX, usableStart, usableEnd);
            // Offset slightly left/right of centerline so dodging laterally is always possible & rewarding
            double sideSign = (i % 2 == 0) ? 1.0 : -1.0;
            double sy = sideSign * rng.NextRange(120.0, 750.0);
            WeatherCell3D storm{};
            storm.xM = sx;
            storm.yM = sy;
            storm.altM = rng.NextRange(1150.0, 1750.0);
            storm.radiusM = rng.NextRange(950.0, 1450.0);
            storm.halfHeightM = rng.NextRange(850.0, 1250.0);
            storm.type = TJWeather::Storm;
            storm.power = static_cast<float>(rng.NextRange(0.68, 0.98));
            storm.isCloudDeck = true;
            cells_.push_back(storm);
        }

        // High-altitude icing layer (flanking or mid-route above 1450 m)
        {
            WeatherCell3D ice{};
            ice.xM = rng.NextRange(destXM_ * 0.30, destXM_ * 0.72);
            ice.yM = rng.NextRange(-600.0, 600.0);
            ice.altM = rng.NextRange(1850.0, 2400.0);
            ice.radiusM = rng.NextRange(1400.0, 2000.0);
            ice.halfHeightM = 550.0;
            ice.type = TJWeather::Ice;
            ice.power = static_cast<float>(rng.NextRange(0.55, 0.90));
            ice.isCloudDeck = true;
            cells_.push_back(ice);
        }

        // Air pocket downdraft cell
        {
            WeatherCell3D pocket{};
            pocket.xM = rng.NextRange(destXM_ * 0.25, destXM_ * 0.78);
            pocket.yM = rng.NextRange(-900.0, 900.0);
            pocket.altM = rng.NextRange(750.0, 1500.0);
            pocket.radiusM = rng.NextRange(850.0, 1300.0);
            pocket.halfHeightM = 550.0;
            pocket.type = TJWeather::AirPockets;
            pocket.power = static_cast<float>(rng.NextRange(0.50, 0.85));
            pocket.isCloudDeck = false;
            cells_.push_back(pocket);
        }

        // Fair-weather / light-turbulence physical cloud decks across the sky
        const int numDecks = 4;
        for (int i = 0; i < numDecks; ++i) {
            WeatherCell3D deck{};
            double frac = (static_cast<double>(i) + 0.35) / static_cast<double>(numDecks);
            deck.xM = destXM_ * (0.12 + 0.78 * frac) + rng.NextRange(-400.0, 400.0);
            deck.yM = rng.NextRange(-1600.0, 1600.0);
            deck.altM = rng.NextRange(650.0, 1900.0);
            deck.radiusM = rng.NextRange(1100.0, 1800.0);
            deck.halfHeightM = rng.NextRange(260.0, 420.0);
            deck.type = (i % 2 == 0) ? TJWeather::Turbulence : TJWeather::Clear;
            deck.power = static_cast<float>(deck.type == TJWeather::Turbulence ? rng.NextRange(0.25, 0.50) : rng.NextRange(0.20, 0.40));
            deck.isCloudDeck = true;
            cells_.push_back(deck);
        }

        initialized_ = true;
    }

    // Pure spatial sample at fixed physical world coordinates (geoXM, geoYM, altM).
    // Completely invariant to time t and planeIdx!
    WeatherSample SampleAt(double geoXM, double geoYM, double altM) const {
        WeatherSample out{};
        if (!initialized_ || cells_.empty()) return out;
        if (!std::isfinite(geoXM) || !std::isfinite(geoYM) || !std::isfinite(altM)) return out;

        int bestRank = 0;
        float bestPower = 0.0f;
        int bestIdx = -1;

        for (size_t i = 0; i < cells_.size(); ++i) {
            const auto& c = cells_[i];
            if (c.radiusM <= 1.0 || c.halfHeightM <= 1.0) continue;

            const double dx = geoXM - c.xM;
            const double dy = geoYM - c.yM;
            const double rNormSq = (dx * dx + dy * dy) / (c.radiusM * c.radiusM);
            if (rNormSq >= 1.0) continue;

            const double dz = std::abs(altM - c.altM) / c.halfHeightM;
            if (dz >= 1.0) continue;

            // Smooth radial + vertical envelope: 1.0 at center, 0.0 at boundary
            const double hWeight = 1.0 - rNormSq;
            const double vWeight = 1.0 - dz * dz;
            const float effPower = static_cast<float>(std::clamp(static_cast<double>(c.power) * hWeight * vWeight, 0.0, 1.0));
            if (effPower <= 0.01f) continue;

            if (c.isCloudDeck) {
                out.inCloudDeck = true;
            }

            switch (c.type) {
                case TJWeather::Storm:
                    out.turbulenceIntensity = std::max(out.turbulenceIntensity, std::min(1.0f, effPower * 1.15f));
                    out.lightningRisk = std::max(out.lightningRisk, effPower);
                    out.verticalGustMps -= effPower * 1.8f;
                    if (altM >= 1100.0) {
                        out.icingRatePerSec = std::max(out.icingRatePerSec, effPower * 0.025f);
                    }
                    break;
                case TJWeather::Ice:
                    out.turbulenceIntensity = std::max(out.turbulenceIntensity, effPower * 0.35f);
                    out.icingRatePerSec = std::max(out.icingRatePerSec, effPower * 0.055f);
                    break;
                case TJWeather::AirPockets:
                    out.turbulenceIntensity = std::max(out.turbulenceIntensity, effPower * 0.75f);
                    out.verticalGustMps -= effPower * 4.5f;
                    break;
                case TJWeather::Turbulence:
                    out.turbulenceIntensity = std::max(out.turbulenceIntensity, effPower * 0.85f);
                    break;
                case TJWeather::Clear:
                default:
                    out.turbulenceIntensity = std::max(out.turbulenceIntensity, effPower * 0.12f);
                    break;
            }

            const int rank = SeverityRank(c.type);
            if (rank > bestRank || (rank == bestRank && effPower > bestPower)) {
                bestRank = rank;
                bestPower = effPower;
                bestIdx = static_cast<int>(i);
            }
        }

        if (bestIdx >= 0) {
            out.weather = static_cast<uint8_t>(cells_[bestIdx].type);
            out.weatherPower = bestPower;
            out.dominantCellIdx = bestIdx;
        }
        return out;
    }

private:
    bool initialized_ = false;
    uint32_t contractSeed_ = 0;
    double destXM_ = 12000.0;
    std::vector<WeatherCell3D> cells_;
};

// Independent Asynchronous Per-Plane Random Hazard Scheduler.
// Each plane has its own RNG stream, cooldown timer, lightning timer, and active-airborne gate.
// Plane #0 and Plane #1 fire different hazards at different asynchronous times with ZERO bleed.
class PerPlaneEventScheduler {
public:
    static constexpr int kMaxPlanes = 4;

    struct Config {
        double minIntervalSec = 24.0;
        double maxIntervalSec = 52.0;
        double initialMinDelaySec = 14.0;
        double initialMaxDelaySec = 32.0;
        double lightningCooldownSec = 11.0;
        float minAirborneAltM = 60.0f;
        float minAirborneSpeedMps = 35.0f;
    };

    Config config;

    PerPlaneEventScheduler() { Reset(0xA3201001u); }

    void Reset(uint32_t contractSeed) {
        baseSeed_ = contractSeed ? contractSeed : 0xA3201001u;
        for (int i = 0; i < kMaxPlanes; ++i) {
            auto& ps = states_[i];
            ps = PlaneEventState{};
            // Distinct orthogonal seed per plane guarantees asynchronous independent timelines!
            const uint64_t planeSeed =
                (static_cast<uint64_t>(baseSeed_) * 0x9E3779B97F4A7C15ULL) ^
                (static_cast<uint64_t>(i + 1) * 0xD1B54A32D192ED03ULL) ^
                0xA320C4A05ULL;
            ps.rng.Seed(planeSeed);
            ps.nextEventTimerSec = ps.rng.NextRange(config.initialMinDelaySec, config.initialMaxDelaySec);
            ps.lightningCooldownSec = ps.rng.NextRange(3.0, 7.0);
        }
    }

    double GetRemainingCooldown(int planeIdx) const {
        if (planeIdx < 0 || planeIdx >= kMaxPlanes) return 0.0;
        return states_[planeIdx].nextEventTimerSec;
    }

    int GetTotalTriggered(int planeIdx) const {
        if (planeIdx < 0 || planeIdx >= kMaxPlanes) return 0;
        return states_[planeIdx].totalTriggered;
    }

    std::optional<ScheduledHazardEvent> StepPlane(
        int planeIdx,
        bool hostModActive,
        bool planeAirborne,
        bool planeCrashed,
        bool planeLanded,
        float altM,
        float speedMps,
        const WeatherSample& wx,
        double dt)
    {
        if (!hostModActive || planeIdx < 0 || planeIdx >= kMaxPlanes) return std::nullopt;
        if (!planeAirborne || planeCrashed || planeLanded) return std::nullopt;
        if (altM < config.minAirborneAltM || speedMps < config.minAirborneSpeedMps) return std::nullopt;

        const double clampedDt = std::clamp(dt, 0.001, 0.25);
        auto& ps = states_[planeIdx];
        ps.elapsedAirborneSec += clampedDt;

        // 1. Storm thunderhead lightning hazard (strictly when THIS plane is inside a Storm cell!)
        if (wx.lightningRisk > 0.25f) {
            ps.lightningCooldownSec -= clampedDt * (0.8 + static_cast<double>(wx.lightningRisk));
            if (ps.lightningCooldownSec <= 0.0) {
                ps.lightningCooldownSec = ps.rng.NextRange(config.lightningCooldownSec * 0.75,
                                                           config.lightningCooldownSec * 1.45);
                if (ps.rng.NextUnit() < (0.35 + 0.45 * static_cast<double>(wx.lightningRisk))) {
                    ScheduledHazardEvent ev{};
                    ev.planeIdx = planeIdx;
                    ev.kind = (ps.rng.NextUnit() < 0.65)
                        ? static_cast<uint8_t>(TJHazardKind::Fire)
                        : static_cast<uint8_t>(TJHazardKind::Breach);
                    ev.side = ps.rng.NextInt(0, 1);
                    ev.fromLightning = true;
                    ps.lastKind = ev.kind;
                    ps.totalTriggered++;
                    return ev;
                }
            }
        } else {
            // Gently recover lightning timer outside storm cells
            ps.lightningCooldownSec = std::min(config.lightningCooldownSec, ps.lightningCooldownSec + clampedDt * 0.35);
        }

        // 2. Independent asynchronous random cabin/airframe hazard timer for THIS plane
        // Mildly accelerates in rough weather while staying strictly per-plane
        const double weatherRateMult = 1.0 + 0.35 * static_cast<double>(wx.weatherPower);
        ps.nextEventTimerSec -= clampedDt * weatherRateMult;
        if (ps.nextEventTimerSec > 0.0) {
            return std::nullopt;
        }

        ps.nextEventTimerSec = ps.rng.NextRange(config.minIntervalSec, config.maxIntervalSec);
        uint8_t picked = PickWeightedHazardKind(ps, wx);
        ScheduledHazardEvent ev{};
        ev.planeIdx = planeIdx;
        ev.kind = picked;
        ev.side = (picked == static_cast<uint8_t>(TJHazardKind::Overflow)) ? 0 : ps.rng.NextInt(0, 1);
        ev.fromLightning = false;
        ps.lastKind = picked;
        ps.totalTriggered++;
        return ev;
    }

private:
    struct PlaneEventState {
        DeterministicRng rng{0xA3201001u};
        double nextEventTimerSec = 20.0;
        double lightningCooldownSec = 6.0;
        double elapsedAirborneSec = 0.0;
        int lastKind = -1;
        int totalTriggered = 0;
    };

    static uint8_t PickWeightedHazardKind(PlaneEventState& ps, const WeatherSample& wx) {
        // Weights for ETJHazard: {Fire=0, Ice=1, Breach=2, Puddle=3, Vomit=4, Leak=5, Overflow=6}
        std::array<double, 7> w = {1.1, 0.5, 0.8, 2.2, 2.4, 1.8, 1.5};
        const auto wt = static_cast<TJWeather>(wx.weather);
        if (wt == TJWeather::Storm) {
            w[0] += 2.6; // Fire
            w[2] += 2.2; // Breach
            w[4] += 1.2; // Vomit
        } else if (wt == TJWeather::Ice) {
            w[1] += 4.0; // Ice
            w[5] += 1.0; // Leak
        } else if (wt == TJWeather::Turbulence || wt == TJWeather::AirPockets) {
            w[4] += 2.5; // Vomit
            w[3] += 1.6; // Puddle
            w[6] += 1.2; // Overflow
            w[5] += 1.2; // Leak
        }
        // Reduce immediate back-to-back repeats on the same plane
        if (ps.lastKind >= 0 && ps.lastKind < 7) {
            w[ps.lastKind] *= 0.25;
        }
        double total = 0.0;
        for (double v : w) total += v;
        double r = ps.rng.NextRange(0.0, total);
        double acc = 0.0;
        for (uint8_t k = 0; k < 7; ++k) {
            acc += w[k];
            if (r <= acc) return k;
        }
        return static_cast<uint8_t>(TJHazardKind::Puddle);
    }

    uint32_t baseSeed_ = 0xA3201001u;
    std::array<PlaneEventState, kMaxPlanes> states_{};
};

} // namespace apbu
