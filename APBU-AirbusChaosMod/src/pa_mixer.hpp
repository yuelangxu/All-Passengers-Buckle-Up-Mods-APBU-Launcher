#pragma once
// Cross-plane multi-speaker Cockpit PA broadcast manager.
// Allows ANY pilot/crew in ANY surviving plane's cockpit to hold the PA key (B)
// and broadcast simultaneously to ALL planes, mixing/overlaying multiple voices
// together unless preempted by a high-priority Airbus warning (Fire/Stall/Overspeed).

#include <unordered_map>
#include <vector>
#include <cstdint>
#include <algorithm>
#include <cmath>
#include "airbus_audio.hpp"

namespace apbu {

struct PaSpeakerState {
    uintptr_t controllerPtr = 0;
    int planeIdx = 0;
    bool active = false;
    double lastHeartbeatSec = 0.0;
};

class CrossPlanePaMixer {
public:
    bool preemptOnHighPriorityWarning = true;
    double timeoutSec = 0.5;

    void SetSpeakerActive(uintptr_t controllerPtr, int planeIdx, bool active, double nowSec, const ActiveWarnings& warn) {
        if (controllerPtr == 0) return;
        if (!active) {
            speakers_.erase(controllerPtr);
            return;
        }
        if (preemptOnHighPriorityWarning && warn.IsHighPriorityWarningActive()) {
            // Track as preempted (do not drop silently — caller logs ducking/preemption)
            preemptedCount_++;
            speakers_[controllerPtr] = {controllerPtr, planeIdx, false, nowSec};
            return;
        }
        speakers_[controllerPtr] = {controllerPtr, planeIdx, true, nowSec};
    }

    int GetActiveSpeakerCount(double nowSec, const ActiveWarnings& warn) {
        Prune(nowSec);
        if (preemptOnHighPriorityWarning && warn.IsHighPriorityWarningActive()) {
            return 0;
        }
        int c = 0;
        for (const auto& kv : speakers_) {
            if (kv.second.active) c++;
        }
        return c;
    }

    // Mix arbitrary number of simultaneous float PCM voice streams from multiple cockpits
    // with soft-limiter saturation so voices stack cleanly without clipping!
    static std::vector<int16_t> MixVoiceFrames(const std::vector<std::vector<int16_t>>& streams, float gainPerVoice = 0.90f) {
        size_t maxLen = 0;
        for (const auto& st : streams) maxLen = std::max(maxLen, st.size());
        std::vector<int16_t> out(maxLen, 0);
        if (streams.empty() || maxLen == 0) return out;

        const float norm = (streams.size() > 1) ? (1.0f / std::sqrt(static_cast<float>(streams.size()))) : 1.0f;
        for (size_t i = 0; i < maxLen; ++i) {
            float acc = 0.0f;
            for (const auto& st : streams) {
                if (i < st.size()) acc += (st[i] / 32768.0f) * gainPerVoice;
            }
            // Soft tanh limiter so overlaid voices stay clear and audible
            float y = std::tanh(acc * norm * 1.15f);
            out[i] = static_cast<int16_t>(std::clamp(y * 32767.0f, -32767.0f, 32767.0f));
        }
        return out;
    }

    uint64_t GetPreemptedCount() const { return preemptedCount_; }
    void Clear() { speakers_.clear(); }

private:
    void Prune(double nowSec) {
        for (auto it = speakers_.begin(); it != speakers_.end(); ) {
            if (nowSec - it->second.lastHeartbeatSec > timeoutSec) {
                it = speakers_.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::unordered_map<uintptr_t, PaSpeakerState> speakers_;
    uint64_t preemptedCount_ = 0;
};

} // namespace apbu
