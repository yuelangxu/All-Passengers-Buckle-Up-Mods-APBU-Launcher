#pragma once
// Per-aircraft weighted-average multi-pilot yoke & throttle mixer.
// Supports 0.0..1.0 real-time weights (default 0.5) with automatic proportional
// normalization and strict precedence: personal crew weight > seat weight > 0.5 default.
// Strictly implements Airbus DUAL INPUT detection on pitch/roll WASD axes ONLY
// (throttle-only inputs NEVER trigger DUAL INPUT).

#include <unordered_map>
#include <vector>
#include <sstream>
#include <cmath>
#include <algorithm>
#include <cstdint>

namespace apbu {

constexpr double kDefaultPilotWeight = 0.5;
constexpr double kWeightEpsilon = 1e-6;

struct PilotInputSample {
    uintptr_t seatId = 0;     // ATJStation* or Crew*
    uintptr_t crewId = 0;
    double yokeX = 0.0;       // [-1..1] roll (A/D)
    double yokeY = 0.0;       // [-1..1] pitch (W/S)
    double throttle = 0.0;    // keyboard [-1..1] OR mouse drag (>= 9.5 -> abs pos = throttle - 10.0)
    bool bBoost = false;
    double weight = kDefaultPilotWeight;
    double timestampSec = 0.0;
};

struct MixedPilotOutput {
    double yokeX = 0.0;
    double yokeY = 0.0;
    double throttle = 0.0;
    bool hasDragThrottle = false;
    double dragThrottle = 0.0;
    bool bBoost = false;
    bool bDualInput = false;      // TRUE iff >= 2 seats have conflicting WASD yoke inputs
    int activeYokeCount = 0;      // seats actively steering pitch/roll (with weight > 0)
    int activeTotalCount = 0;     // seats sending any non-stale input
    double totalWeight = 0.0;     // sum of effective weights across active samples
    uintptr_t leadCrewId = 0;
};

class YokeMixer {
public:
    double staleTimeoutSec = 0.35;
    double yokeDeadzone = 0.10;
    double throttleDeadzone = 0.10;
    double dualInputDiffThreshold = 0.35;

    static double ClampWeight(double w) {
        if (!std::isfinite(w)) return kDefaultPilotWeight;
        return std::clamp(w, 0.0, 1.0);
    }

    void SetSeatWeight(uintptr_t seatId, double w) {
        if (!seatId) return;
        seatWeights_[seatId] = ClampWeight(w);
    }

    void ClearSeatWeights() {
        seatWeights_.clear();
    }

    double GetSeatWeight(uintptr_t seatId) const {
        auto it = seatWeights_.find(seatId);
        return (it != seatWeights_.end()) ? it->second : cabinWeight_;
    }

    void SetCrewWeight(uintptr_t crewId, double w) {
        if (!crewId) return;
        double cw = ClampWeight(w);
        if (std::abs(cw - kDefaultPilotWeight) <= 1e-4) {
            crewWeights_.erase(crewId);
        } else {
            crewWeights_[crewId] = cw;
        }
    }

    void ClearCrewWeight(uintptr_t crewId) {
        crewWeights_.erase(crewId);
    }

    void ClearCrewWeights() {
        crewWeights_.clear();
    }

    bool HasCrewWeight(uintptr_t crewId) const {
        auto it = crewWeights_.find(crewId);
        return it != crewWeights_.end() && std::abs(it->second - kDefaultPilotWeight) > 1e-4;
    }

    // Strict precedence: modified personal weight (!= 0.50) > seat weight > default 0.50.
    // Personal weight == 0.50 means default/unmodified, so cockpit Left/Right seat weight applies!
    double GetEffectiveWeight(uintptr_t seatId, uintptr_t crewId) const {
        if (crewId) {
            auto cit = crewWeights_.find(crewId);
            if (cit != crewWeights_.end() && std::abs(cit->second - kDefaultPilotWeight) > 1e-4) {
                return cit->second;
            }
        }
        return GetSeatWeight(seatId);
    }

    void CopyWeightsFrom(const YokeMixer& source) {
        seatWeights_ = source.seatWeights_;
        crewWeights_ = source.crewWeights_;
        cabinWeight_ = source.cabinWeight_;
    }

    void ApplyWeights(const char* spec) {
        ResetAllWeights();
        std::istringstream in(spec);
        char tag;
        while (in >> tag) {
            uintptr_t id{};
            double w{};
            if (tag == 'B') {
                if (in >> w) cabinWeight_ = ClampWeight(w);
                continue;
            }
            if (!(in >> std::hex >> id >> std::dec)) break;
            if (tag == 'P') continue;
            if (!(in >> w)) break;
            if (tag == 'C') SetCrewWeight(id, w);
            else if (tag == 'L' || tag == 'R') SetSeatWeight(id, w);
        }
    }

    void ResetAllWeights() {
        cabinWeight_ = kDefaultPilotWeight;
        seatWeights_.clear();
        crewWeights_.clear();
    }

    void SubmitInput(uintptr_t seatId, uintptr_t crewId,
                     double yokeX, double yokeY, double throttle,
                     bool bBoost, double nowSec) {
        PilotInputSample s;
        s.seatId = seatId;
        s.crewId = crewId;
        s.yokeX = std::clamp(std::isfinite(yokeX) ? yokeX : 0.0, -1.0, 1.0);
        s.yokeY = std::clamp(std::isfinite(yokeY) ? yokeY : 0.0, -1.0, 1.0);
        s.throttle = std::isfinite(throttle) ? throttle : 0.0;
        s.bBoost = bBoost;
        s.weight = GetEffectiveWeight(seatId, crewId);
        s.timestampSec = nowSec;
        samples_[seatId] = s;
    }

    void RemoveSeat(uintptr_t seatId) {
        if (!seatId) return;
        samples_.erase(seatId);
    }

    MixedPilotOutput Compute(double nowSec) {
        // Prune stale inputs
        for (auto it = samples_.begin(); it != samples_.end(); ) {
            if (nowSec - it->second.timestampSec > staleTimeoutSec) {
                it = samples_.erase(it);
            } else {
                ++it;
            }
        }

        MixedPilotOutput out;
        std::vector<const PilotInputSample*> activeYoke;
        // Strict per-axis normalization: neutral (0) input on an axis contributes
        // ZERO weight to that axis so idle passengers or roll-only/throttle-only pilots
        // NEVER dilute another pilot's pitch, roll, or throttle authority!
        double sumWX = 0.0, sumYokeX = 0.0;
        double sumWPY = 0.0, sumYokeY = 0.0;
        double sumWK = 0.0, sumKeyThr = 0.0;
        double sumWD = 0.0, sumDragThr = 0.0;
        double sumWAll = 0.0, sumWBoost = 0.0;
        double bestWeight = -1.0;

        for (auto& kv : samples_) {
            auto& s = kv.second;
            // Re-evaluate live weight in case host adjusted a slider mid-input!
            const double w = GetEffectiveWeight(s.seatId, s.crewId);
            s.weight = w;

            out.activeTotalCount++;
            if (w <= kWeightEpsilon) continue;

            const bool activeX = (std::abs(s.yokeX) > yokeDeadzone);
            const bool activeY = (std::abs(s.yokeY) > yokeDeadzone);
            const bool isSteering = activeX || activeY;
            const bool isDrag = (s.throttle >= 9.5);
            const bool isKeyThr = (!isDrag) && (std::abs(s.throttle) > throttleDeadzone);

            if (!isSteering && !isDrag && !isKeyThr && !s.bBoost) continue;

            sumWAll += w;
            if (s.bBoost) sumWBoost += w;
            if (w > bestWeight) {
                bestWeight = w;
                out.leadCrewId = s.crewId;
            }

            if (isSteering) {
                activeYoke.push_back(&s);
            }
            if (activeX) {
                sumWX += w;
                sumYokeX += w * s.yokeX;
            }
            if (activeY) {
                sumWPY += w;
                sumYokeY += w * s.yokeY;
            }
            if (isDrag) {
                double dPos = std::clamp(s.throttle - 10.0, 0.0, 1.0);
                sumWD += w;
                sumDragThr += w * dPos;
            } else if (isKeyThr) {
                double kThr = std::clamp(s.throttle, -1.0, 1.0);
                sumWK += w;
                sumKeyThr += w * kThr;
            }
        }

        out.totalWeight = sumWAll;
        out.activeYokeCount = static_cast<int>(activeYoke.size());
        if (sumWX > kWeightEpsilon) {
            out.yokeX = std::clamp(sumYokeX / sumWX, -1.0, 1.0);
        }
        if (sumWPY > kWeightEpsilon) {
            out.yokeY = std::clamp(sumYokeY / sumWPY, -1.0, 1.0);
        }
        if (sumWD > kWeightEpsilon) {
            out.hasDragThrottle = true;
            out.dragThrottle = std::clamp(sumDragThr / sumWD, 0.0, 1.0);
            out.throttle = 10.0 + out.dragThrottle;
        } else if (sumWK > kWeightEpsilon) {
            out.throttle = std::clamp(sumKeyThr / sumWK, -1.0, 1.0);
        }
        if (sumWAll > kWeightEpsilon) {
            out.bBoost = (sumWBoost > 0.5 * sumWAll);
        }

        // Strict Airbus DUAL INPUT check:
        // ONLY pitch/roll WASD yoke axes (YokeX / YokeY) are compared!
        // Throttle-only pilots are NOT in activeYoke, so they never trigger DUAL INPUT.
        if (activeYoke.size() >= 2) {
            for (size_t i = 0; i < activeYoke.size() && !out.bDualInput; ++i) {
                for (size_t j = i + 1; j < activeYoke.size(); ++j) {
                    const auto* a = activeYoke[i];
                    const auto* b = activeYoke[j];
                    bool oppX = (a->yokeX * b->yokeX < 0.0) &&
                                (std::abs(a->yokeX) > yokeDeadzone) &&
                                (std::abs(b->yokeX) > yokeDeadzone);
                    bool oppY = (a->yokeY * b->yokeY < 0.0) &&
                                (std::abs(a->yokeY) > yokeDeadzone) &&
                                (std::abs(b->yokeY) > yokeDeadzone);
                    double diff = std::hypot(a->yokeX - b->yokeX, a->yokeY - b->yokeY);
                    if (oppX || oppY || diff > dualInputDiffThreshold) {
                        out.bDualInput = true;
                        break;
                    }
                }
            }
        }
        return out;
    }

    void Clear() { samples_.clear(); }

private:
    double cabinWeight_ = kDefaultPilotWeight;
    std::unordered_map<uintptr_t, PilotInputSample> samples_;
    std::unordered_map<uintptr_t, double> seatWeights_;
    std::unordered_map<uintptr_t, double> crewWeights_;
};

} // namespace apbu
