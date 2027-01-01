#pragma once
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Host-only real-time pilot weight routing.
// - In Classic (or Full if exported), forwards live seat/crew weights directly to the core DLL's apbu_set_weights.
// - In Lite (no Classic/Full core DLL), installs a guarded vtable hook on ATJCrew::ServerPilot_Implementation
//   with the exact same 0.0..1.0 auto-normalizing mixer and personal-weight-priority precedence.
namespace apbu_weights {
using U = uintptr_t;
using Pilot = void(__fastcall*)(void*, void*, float, unsigned char);
using SetWeightsFn = int(*)(const char*);
using SetCaptainFn = int(*)(U, U, U);

constexpr double kDefaultWeight = 0.5;
constexpr double kEps = 1e-6;
constexpr double kStaleSec = 0.35;
constexpr double kDeadzone = 0.10;

struct Sample {
    U seat = 0;
    U crew = 0;
    double yx = 0.0;
    double yy = 0.0;
    double thr = 0.0;
    bool boost = false;
    double ts = 0.0;
};

struct Blend {
    double yx = 0.0;
    double yy = 0.0;
    double thr = 0.0;
    bool hasDrag = false;
    bool boost = false;
    int activeTotal = 0;
    double totalWeight = 0.0;
};

struct Mixer {
    std::unordered_map<U, double> seatWeights;
    std::unordered_map<U, double> crewWeights;
    std::unordered_map<U, Sample> samples;
    double otherWeight = kDefaultWeight;
    U activePlane = 0;
    bool active = false;

    static double clampW(double w) {
        return std::isfinite(w) ? std::clamp(w, 0.0, 1.0) : kDefaultWeight;
    }

    double effectiveWeight(U seat, U crew) const {
        if (crew) {
            auto cit = crewWeights.find(crew);
            if (cit != crewWeights.end() && std::abs(cit->second - kDefaultWeight) > 1e-4) {
                return cit->second;
            }
        }
        if (seat) {
            auto sit = seatWeights.find(seat);
            if (sit != seatWeights.end()) return sit->second;
        }
        return otherWeight;
    }

    void resetWeights() {
        otherWeight = kDefaultWeight;
        seatWeights.clear();
        crewWeights.clear();
    }

    void clearSession() {
        samples.clear();
        resetWeights();
        activePlane = 0;
        active = false;
    }

    Blend compute(double now) {
        for (auto it = samples.begin(); it != samples.end(); ) {
            if (now - it->second.ts > kStaleSec) it = samples.erase(it);
            else ++it;
        }
        Blend out{};
        // Strict per-axis normalization: neutral (0) input on an axis contributes ZERO weight
        // to that axis so idle riders or single-axis pilots never dilute pitch/roll/throttle.
        double sumWX = 0.0, sumYX = 0.0;
        double sumWPY = 0.0, sumYY = 0.0;
        double sumWK = 0.0, sumK = 0.0;
        double sumWD = 0.0, sumD = 0.0;
        double sumWAll = 0.0, sumWBoost = 0.0;
        for (const auto& kv : samples) {
            const auto& s = kv.second;
            const double w = effectiveWeight(s.seat, s.crew);
            out.activeTotal++;
            if (w <= kEps) continue;
            const bool activeX = std::abs(s.yx) > kDeadzone;
            const bool activeY = std::abs(s.yy) > kDeadzone;
            const bool drag = s.thr >= 9.5;
            const bool keyThr = !drag && std::abs(s.thr) > kDeadzone;
            if (!activeX && !activeY && !drag && !keyThr && !s.boost) continue;
            sumWAll += w;
            if (s.boost) sumWBoost += w;
            if (activeX) {
                sumWX += w;
                sumYX += w * s.yx;
            }
            if (activeY) {
                sumWPY += w;
                sumYY += w * s.yy;
            }
            if (drag) {
                sumWD += w;
                sumD += w * std::clamp(s.thr - 10.0, 0.0, 1.0);
            } else if (keyThr) {
                sumWK += w;
                sumK += w * std::clamp(s.thr, -1.0, 1.0);
            }
        }
        out.totalWeight = sumWAll;
        if (sumWX > kEps) out.yx = std::clamp(sumYX / sumWX, -1.0, 1.0);
        if (sumWPY > kEps) out.yy = std::clamp(sumYY / sumWPY, -1.0, 1.0);
        if (sumWD > kEps) {
            out.hasDrag = true;
            out.thr = 10.0 + std::clamp(sumD / sumWD, 0.0, 1.0);
        } else if (sumWK > kEps) {
            out.thr = std::clamp(sumK / sumWK, -1.0, 1.0);
        }
        if (sumWAll > kEps) out.boost = (sumWBoost > 0.5 * sumWAll);
        return out;
    }
};

inline std::mutex g_mu;
inline Mixer g_lite;
inline Pilot g_vanilla = nullptr;

inline double nowSec() {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return duration<double>(steady_clock::now() - t0).count();
}

inline bool isSampleActive(double yx, double yy, float thr, bool boost) {
    return std::abs(yx) > kDeadzone || std::abs(yy) > kDeadzone ||
           thr >= 9.5f || std::abs(thr) > kDeadzone || boost;
}

inline bool readPilotArgs(void* crew, void* axes, double& yx, double& yy, U& seat, unsigned char& kind) noexcept {
    yx = yy = 0.0; seat = 0; kind = 0;
    __try {
        if (axes) {
            std::memcpy(&yx, axes, 8);
            std::memcpy(&yy, reinterpret_cast<const unsigned char*>(axes) + 8, 8);
        }
        if (crew) {
            seat = *reinterpret_cast<const U*>(reinterpret_cast<const unsigned char*>(crew) + 0xe18);
            if (seat) kind = *reinterpret_cast<const unsigned char*>(seat + 0x300);
        }
        return std::isfinite(yx) && std::isfinite(yy);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline void writeCrewInput(void* crew, double yx, double yy) noexcept {
    if (!crew) return;
    __try {
        auto* c = reinterpret_cast<unsigned char*>(crew);
        double ny = -yy;
        std::memcpy(c + 0xe88, &yx, 8);
        std::memcpy(c + 0xe90, &ny, 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

inline void writePlaneCache(U plane, double yx, double yy, float tVal, unsigned char boost) noexcept {
    if (!plane) return;
    __try {
        auto* p = reinterpret_cast<unsigned char*>(plane);
        std::memcpy(p + 0x750, &yx, 8);
        std::memcpy(p + 0x758, &yy, 8);
        std::memcpy(p + 0x760, &tVal, 4);
        p[0x7d0] = boost;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

inline U parseHex(const std::string& s) {
    if (s.empty()) return 0;
    U v = 0;
    auto res = std::from_chars(s.data(), s.data() + s.size(), v, 16);
    return (res.ec == std::errc{} && res.ptr == s.data() + s.size()) ? v : 0;
}

inline void __fastcall routePilot(void* crew, void* axes, float throttle, unsigned char boost) {
    if (!g_vanilla) return;
    double yx = 0.0, yy = 0.0;
    U seat = 0;
    unsigned char kind = 0;
    if (!readPilotArgs(crew, axes, yx, yy, seat, kind) || (kind != 1 && kind != 2)) {
        g_vanilla(crew, axes, throttle, boost);
        return;
    }

    const U crewId = reinterpret_cast<U>(crew);
    const double now = nowSec();
    const bool sampleActive = isSampleActive(yx, yy, throttle, boost != 0);
    bool hostActive = false;
    double thisWeight = kDefaultWeight;
    int activeCount = 0;
    U plane = 0;
    Blend mix{};

    {
        std::lock_guard<std::mutex> lk(g_mu);
        hostActive = g_lite.active;
        plane = g_lite.activePlane;
        if (hostActive) {
            thisWeight = g_lite.effectiveWeight(seat, crewId);
            for (auto it = g_lite.samples.begin(); it != g_lite.samples.end(); ) {
                if (now - it->second.ts > kStaleSec) it = g_lite.samples.erase(it);
                else ++it;
            }
            if (sampleActive && thisWeight > kEps) {
                g_lite.samples[seat] = {seat, crewId, std::clamp(yx, -1.0, 1.0),
                    std::clamp(yy, -1.0, 1.0), static_cast<double>(throttle), boost != 0, now};
            } else {
                g_lite.samples.erase(seat);
            }
            activeCount = static_cast<int>(g_lite.samples.size());
            if (activeCount >= 1) mix = g_lite.compute(now);
        }
    }

    if (!hostActive) {
        g_vanilla(crew, axes, throttle, boost);
        return;
    }

    if (thisWeight <= kEps || !sampleActive) {
        writeCrewInput(crew, 0.0, 0.0);
        if (activeCount == 0) {
            double zero[2] = {0.0, 0.0};
            g_vanilla(crew, zero, 0.0f, 0);
            if (plane) writePlaneCache(plane, 0.0, 0.0, 0.0f, 0);
        }
        return;
    }

    if (activeCount <= 1 || mix.activeTotal <= 1) {
        writeCrewInput(crew, yx, yy);
        g_vanilla(crew, axes, throttle, boost);
        if (plane && throttle < 9.5f) {
            float tVal = std::clamp(throttle, -1.0f, 1.0f);
            writePlaneCache(plane, std::clamp(yx, -1.0, 1.0), std::clamp(yy, -1.0, 1.0), tVal, boost ? 1 : 0);
        }
        return;
    }

    if (mix.totalWeight <= kEps) {
        double zero[2] = {0.0, 0.0};
        g_vanilla(crew, zero, 0.0f, 0);
        if (plane) writePlaneCache(plane, 0.0, 0.0, 0.0f, 0);
        return;
    }

    double outAxes[2] = {mix.yx, mix.yy};
    float outThr = static_cast<float>(mix.thr);
    g_vanilla(crew, outAxes, outThr, mix.boost ? 1 : 0);
    if (plane) {
        float tVal = mix.hasDrag ? 0.0f : std::clamp(outThr, -1.0f, 1.0f);
        writePlaneCache(plane, mix.yx, mix.yy, tVal, mix.boost ? 1 : 0);
    }
}

inline bool installLiteHook() noexcept {
    if (!gameui::supported()) return false;
    auto site = reinterpret_cast<void**>(gameui::base + 0x85F64A0);
    if (g_vanilla) return *site == reinterpret_cast<void*>(&routePilot);
    auto expected = gameui::base + 0x49F55B0;
    if (*site != expected) return false;
    DWORD old = 0, ignored = 0;
    if (!VirtualProtect(site, sizeof(void*), PAGE_READWRITE, &old)) return false;
    g_vanilla = reinterpret_cast<Pilot>(expected);
    const bool ok = InterlockedCompareExchangePointer(site, reinterpret_cast<void*>(&routePilot), expected) == expected;
    VirtualProtect(site, sizeof(void*), old, &ignored);
    if (!ok) g_vanilla = nullptr;
    return ok;
}

inline void parseInto(Mixer& m, const std::string& spec) {
    m.resetWeights();
    m.activePlane = 0;
    std::istringstream iss(spec);
    std::string tok;
    while (iss >> tok) {
        if (tok == "P") {
            std::string hex;
            if (iss >> hex) m.activePlane = parseHex(hex);
        } else if (tok == "B") {
            double w;
            if (iss >> w) m.otherWeight = Mixer::clampW(w);
        } else if (tok == "L" || tok == "R") {
            std::string hex; double w = kDefaultWeight;
            if (iss >> hex >> w) {
                if (U seat = parseHex(hex)) m.seatWeights[seat] = Mixer::clampW(w);
            }
        } else if (tok == "C") {
            std::string hex; double w = kDefaultWeight;
            if (iss >> hex >> w) {
                if (U crew = parseHex(hex)) m.crewWeights[crew] = Mixer::clampW(w);
            }
        }
    }
}

inline int syncWeights(const std::string& spec, bool hostActive) {
    HMODULE core = GetModuleHandleW(L"APBU_ClassicCore.dll");
    if (!core) core = GetModuleHandleW(L"APBU_AirbusCore.dll");
    if (core) {
        if (auto fn = reinterpret_cast<SetWeightsFn>(GetProcAddress(core, "apbu_set_weights"))) {
            return fn(hostActive ? spec.c_str() : "");
        }
        return 0;
    }

    // Lite mode: manage ATJCrew::ServerPilot_Implementation hook ourselves.
    if (!hostActive) {
        std::lock_guard<std::mutex> lk(g_mu);
        g_lite.clearSession();
        return 1;
    }
    if (!installLiteHook()) return 0;
    std::lock_guard<std::mutex> lk(g_mu);
    parseInto(g_lite, spec);
    g_lite.active = true;
    return 1;
}

} // namespace apbu_weights

// Legacy compatibility stub (no forced 100% captain lock).
inline int apbuCaptain(std::string_view text) {
    if (text == "0") return apbu_weights::syncWeights("", false);
    return 0;
}
