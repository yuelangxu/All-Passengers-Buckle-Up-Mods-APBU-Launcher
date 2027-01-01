#pragma once
#include <filesystem>
// Authentic Airbus/Boeing FWC + EGPWS Strict Single-Channel Priority Aural Mixer (Win32 waveOut)
// Exact Airbus A320 FCOM aural priority order (ONLY the highest active warning plays — NO muddy overlap!):
//   0. STALL          (A320 "STALL, STALL" voice-only — highest priority, no cricket/horn)
//   1. ENGINE FIRE    (A320 CRC - Continuous Repetitive Chime)
//   2. TERRAIN AHEAD  (A320/Boeing EGPWS "TERRAIN AHEAD, PULL UP")
//   3. PULL UP        (A320/Boeing EGPWS "PULL UP")
//   4. SINK RATE      (A320/Boeing GPWS Mode 1 "SINK RATE")
//   5. TOO LOW GEAR   (A320/Boeing GPWS Mode 4A "TOO LOW, GEAR")
//   6. TOO LOW FLAPS  (A320/Boeing GPWS Mode 4B "TOO LOW, FLAPS")
//      Note: If BOTH TooLowGear and TooLowFlaps are active, they alternate cleanly 1-by-1 without overlapping.
//   7. OVERSPEED      (Vmo/Vfe Clacker)
//   8. BANK ANGLE     (GPWS "BANK ANGLE")
//   9. DUAL INPUT     (A320 "DUAL INPUT")
//  10. AP DISCONNECT  (One-shot quiet spacious Airbus Cavalry Charge — mixes cleanly without disrupting higher alerts)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

#include <string>
#include <vector>
#include <array>
#include <mutex>
#include <thread>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <algorithm>
#include <cstring>

extern "C" IMAGE_DOS_HEADER __ImageBase;
namespace apbu {

enum class WarningId : int {
    Stall        = 0,
    EngineFire   = 1,
    TerrainAhead = 2,
    PullUp       = 3,
    SinkRate     = 4,
    TooLowGear   = 5,
    TooLowFlaps  = 6,
    Overspeed    = 7,
    BankAngle    = 8,
    DualInput    = 9,
    ApDisconnect = 10,
    Count        = 11
};

struct WavClip {
    std::string path;
    uint32_t sampleRate = 44100;
    std::vector<int16_t> samples;
    double rms = 0.0;
    double durationSec = 0.0;
    bool loaded = false;
};

struct ActiveWarnings {
    bool stall        = false;
    bool engineFire   = false;
    bool terrainAhead = false;
    bool pullUp       = false;
    bool sinkRate     = false;
    bool tooLowGear   = false;
    bool tooLowFlaps  = false;
    bool overspeed    = false;
    bool bankAngle    = false;
    bool dualInput    = false;

    bool IsHighPriorityWarningActive() const {
        return stall || engineFire || terrainAhead || pullUp || tooLowGear || tooLowFlaps || overspeed;
    }
    bool AnyActive() const {
        return stall || engineFire || terrainAhead || pullUp || sinkRate ||
               tooLowGear || tooLowFlaps || overspeed || bankAngle || dualInput;
    }
    bool Get(WarningId id) const {
        switch (id) {
            case WarningId::Stall:        return stall;
            case WarningId::EngineFire:   return engineFire;
            case WarningId::TerrainAhead: return terrainAhead;
            case WarningId::PullUp:       return pullUp;
            case WarningId::SinkRate:     return sinkRate;
            case WarningId::TooLowGear:   return tooLowGear;
            case WarningId::TooLowFlaps:  return tooLowFlaps;
            case WarningId::Overspeed:    return overspeed;
            case WarningId::BankAngle:    return bankAngle;
            case WarningId::DualInput:    return dualInput;
            default: return false;
        }
    }
};

class AirbusAudioMixer {
public:
    static constexpr int kNumWarnings = static_cast<int>(WarningId::Count);
    static constexpr int kSampleRate = 44100;
    static constexpr int kBlockFrames = 1024;
    static constexpr int kNumBuffers = 4;
    // Deliverable 12: Fire warning volume lowered (~38% of normal gain) & capped at 2 plays per continuous fire episode
    static constexpr float kEngineFireGain = 0.38f;
    static constexpr int kMaxFireChimesPerEpisode = 2;

    AirbusAudioMixer() = default;
    ~AirbusAudioMixer() { Stop(); }

    static constexpr float GetWarningGain(WarningId id) {
        return (id == WarningId::EngineFire) ? kEngineFireGain : 1.0f;
    }

    // Pure strict Airbus FWC single-channel priority selector (returns -1 if none active).
    // If requireLoaded == true, skips unloaded clips.
    // Respects Deliverable 12 fire chime cap (fireChimeCount_ < kMaxFireChimesPerEpisode).
    int SelectPriorityWarning(const ActiveWarnings& w, bool mode4Flip = false, bool requireLoaded = false) const {
        auto ok = [&](WarningId id) {
            int idx = static_cast<int>(id);
            return w.Get(id) && (!requireLoaded || clips_[idx].loaded);
        };
        if (ok(WarningId::Stall))        return static_cast<int>(WarningId::Stall);
        if (ok(WarningId::EngineFire) && fireChimeCount_ < kMaxFireChimesPerEpisode) {
            return static_cast<int>(WarningId::EngineFire);
        }
        if (ok(WarningId::TerrainAhead)) return static_cast<int>(WarningId::TerrainAhead);
        if (ok(WarningId::PullUp))       return static_cast<int>(WarningId::PullUp);
        if (ok(WarningId::SinkRate))     return static_cast<int>(WarningId::SinkRate);
        // GPWS Mode 4 alternation when both gear & flaps are missing on approach
        if (ok(WarningId::TooLowGear) && ok(WarningId::TooLowFlaps)) {
            return static_cast<int>(mode4Flip ? WarningId::TooLowFlaps : WarningId::TooLowGear);
        }
        if (ok(WarningId::TooLowGear))   return static_cast<int>(WarningId::TooLowGear);
        if (ok(WarningId::TooLowFlaps))  return static_cast<int>(WarningId::TooLowFlaps);
        if (ok(WarningId::Overspeed))    return static_cast<int>(WarningId::Overspeed);
        if (ok(WarningId::BankAngle))    return static_cast<int>(WarningId::BankAngle);
        if (ok(WarningId::DualInput))    return static_cast<int>(WarningId::DualInput);
        return -1;
    }

    static bool LoadClip(int index,const char* name,WavClip& out) {
        out={};
        out.path=name;
        HMODULE mod=reinterpret_cast<HMODULE>(&__ImageBase);
        auto resource=FindResourceW(mod,MAKEINTRESOURCEW(401+index),MAKEINTRESOURCEW(10));
        if(!resource)return false;
        auto bytes=SizeofResource(mod,resource);
        const auto* data=static_cast<const uint8_t*>(LockResource(LoadResource(mod,resource)));
        if(!data||bytes<44)return false;
        std::vector<uint8_t> buf(data,data+bytes);
        if (std::memcmp(buf.data(), "RIFF", 4) != 0 || std::memcmp(buf.data() + 8, "WAVE", 4) != 0)
            return false;

        uint16_t afmt = 0, channels = 0, bps = 0;
        uint32_t sr = 0;
        const uint8_t* pcm = nullptr;
        uint32_t pcmBytes = 0;

        size_t pos = 12;
        while (pos + 8 <= buf.size()) {
            uint32_t csz = 0;
            std::memcpy(&csz, buf.data() + pos + 4, 4);
            if (pos + 8 + csz > buf.size()) break;
            if (std::memcmp(buf.data() + pos, "fmt ", 4) == 0 && csz >= 16) {
                std::memcpy(&afmt, buf.data() + pos + 8, 2);
                std::memcpy(&channels, buf.data() + pos + 10, 2);
                std::memcpy(&sr, buf.data() + pos + 12, 4);
                std::memcpy(&bps, buf.data() + pos + 22, 2);
            } else if (std::memcmp(buf.data() + pos, "data", 4) == 0) {
                pcm = buf.data() + pos + 8;
                pcmBytes = csz;
            }
            pos += 8 + csz + (csz & 1);
        }
        if (afmt != 1 || bps != 16 || channels == 0 || sr == 0 || !pcm || pcmBytes < 2)
            return false;

        size_t frames = pcmBytes / (2 * channels);
        std::vector<int16_t> mono(frames);
        double sumSq = 0.0;
        for (size_t i = 0; i < frames; ++i) {
            int32_t acc = 0;
            for (uint16_t c = 0; c < channels; ++c) {
                int16_t s = 0;
                std::memcpy(&s, pcm + (i * channels + c) * 2, 2);
                acc += s;
            }
            int16_t m = static_cast<int16_t>(acc / channels);
            mono[i] = m;
            double v = m / 32768.0;
            sumSq += v * v;
        }
        out.sampleRate = sr;
        out.samples = std::move(mono);
        out.rms = std::sqrt(sumSq / std::max<size_t>(1, frames));
        out.durationSec = static_cast<double>(frames) / sr;
        out.loaded = (out.rms > 1e-4 && frames > 100);
        return out.loaded;
    }

    int LoadEmbedded() {
        std::lock_guard<std::mutex> lk(mu_);
        const char* names[kNumWarnings] = {
            "stall_voice.wav",
            "engine_fire_crc.wav",
            "terrain_pull_up.wav",
            "pull_up.wav",
            "sink_rate.wav",
            "too_low_gear.wav",
            "too_low_flaps.wav",
            "overspeed.wav",
            "bank_angle.wav",
            "dual_input.wav",
            "ap_disconnect.wav",
        };
        int count = 0;
        for (int i = 0; i < kNumWarnings; ++i) {
            if (LoadClip(i,names[i],clips_[i])) count++;
        }
        return count;
    }

    const WavClip& GetClip(WarningId id) const { return clips_[static_cast<int>(id)]; }
    void SetVolume(float vol) { volume_.store(std::clamp(vol, 0.0f, 1.0f)); }
    float GetVolume() const { return volume_.load(); }

    void SetActiveWarnings(const ActiveWarnings& w) {
        std::lock_guard<std::mutex> lk(mu_);
        // Deliverable 12: Reset fireChimeCount ONLY after fire is completely extinguished (!engineFire)
        if (!w.engineFire) {
            fireChimeCount_ = 0;
        }
        warnings_ = w;
    }

    void ClearAllWarnings() {
        std::lock_guard<std::mutex> lk(mu_);
        warnings_ = {};
        fireChimeCount_ = 0;
        oneShotActive_.fill(false);
        oneShotPos_.fill(0);
        resetPlayback_.store(true, std::memory_order_release);
    }

    int GetFireChimeCount() const {
        std::lock_guard<std::mutex> lk(mu_);
        return fireChimeCount_;
    }

    // Deterministic single-block PCM mixer used by BOTH the live waveOut MixLoop and offline unit tests!
    void MixBlockInto(std::vector<int16_t>& out,
                      std::array<size_t, kNumWarnings>& playPos,
                      std::array<int, kNumWarnings>& cooldown,
                      bool& mode4Flip) {
        static constexpr int kRepeatGap[kNumWarnings] = {
            static_cast<int>(kSampleRate * 0.25), // Stall (voice-only)
            static_cast<int>(kSampleRate * 0.10), // Engine Fire CRC
            static_cast<int>(kSampleRate * 0.30), // Terrain Ahead + Pull Up
            static_cast<int>(kSampleRate * 0.15), // Pull Up
            static_cast<int>(kSampleRate * 0.35), // Sink Rate
            static_cast<int>(kSampleRate * 0.30), // Too Low Gear
            static_cast<int>(kSampleRate * 0.30), // Too Low Flaps
            static_cast<int>(kSampleRate * 0.08), // Overspeed
            static_cast<int>(kSampleRate * 0.65), // Bank Angle
            static_cast<int>(kSampleRate * 0.25), // Dual Input
            0,                                    // AP Disconnect (one-shot only)
        };
        const int blockFrames = static_cast<int>(out.size());
        std::fill(out.begin(), out.end(), static_cast<int16_t>(0));
        const float vol = volume_.load();

        std::lock_guard<std::mutex> lk(mu_);
        if (resetPlayback_.exchange(false, std::memory_order_acq_rel)) {
            playPos.fill(0);
            cooldown.fill(0);
            mode4Flip = false;
        }
        int highest = SelectPriorityWarning(warnings_, mode4Flip, true);

        for (int i = 0; i < kNumWarnings; ++i) {
            const bool playContinuous = (i == highest);
            const bool playOne = oneShotActive_[i];
            if (!clips_[i].loaded) continue;
            const float effectiveGain = vol * GetWarningGain(static_cast<WarningId>(i));

            if (playContinuous) {
                if (cooldown[i] > 0) {
                    cooldown[i] = std::max(0, cooldown[i] - blockFrames);
                } else {
                    if (playPos[i] == 0) {
                        if (i == static_cast<int>(WarningId::EngineFire) &&
                            fireChimeCount_ >= kMaxFireChimesPerEpisode) {
                            continue;
                        }
                        triggerCount_[i]++;
                    }
                    for (int f = 0; f < blockFrames; ++f) {
                        if (playPos[i] < clips_[i].samples.size()) {
                            float s = out[f] + clips_[i].samples[playPos[i]++] * effectiveGain;
                            out[f] = static_cast<int16_t>(std::clamp(s, -32767.0f, 32767.0f));
                        } else {
                            playPos[i] = 0;
                            cooldown[i] = kRepeatGap[i];
                            if (i == static_cast<int>(WarningId::EngineFire)) {
                                fireChimeCount_++;
                            }
                            if (warnings_.tooLowGear && warnings_.tooLowFlaps &&
                                (i == static_cast<int>(WarningId::TooLowGear) || i == static_cast<int>(WarningId::TooLowFlaps))) {
                                mode4Flip = !mode4Flip;
                            }
                            break;
                        }
                    }
                }
            } else {
                playPos[i] = 0;
                cooldown[i] = 0;
            }

            if (playOne) {
                for (int f = 0; f < blockFrames; ++f) {
                    if (oneShotPos_[i] < clips_[i].samples.size()) {
                        float s = out[f] + clips_[i].samples[oneShotPos_[i]++] * effectiveGain;
                        out[f] = static_cast<int16_t>(std::clamp(s, -32767.0f, 32767.0f));
                    } else {
                        oneShotActive_[i] = false;
                        oneShotPos_[i] = 0;
                        break;
                    }
                }
            }
        }
    }

    bool HasPendingOneShot() const {
        std::lock_guard<std::mutex> lk(mu_);
        for (bool a : oneShotActive_) {
            if (a) return true;
        }
        return false;
    }

    ActiveWarnings GetActiveWarnings() const {
        std::lock_guard<std::mutex> lk(mu_);
        return warnings_;
    }

    void TriggerOneShot(WarningId id) {
        std::lock_guard<std::mutex> lk(mu_);
        int idx = static_cast<int>(id);
        if (idx >= 0 && idx < kNumWarnings && clips_[idx].loaded) {
            oneShotPos_[idx] = 0;
            oneShotActive_[idx] = true;
            triggerCount_[idx]++;
        }
    }

    uint64_t GetTriggerCount(WarningId id) const {
        return triggerCount_[static_cast<int>(id)].load();
    }

    bool Start() {
        if (running_.exchange(true)) return true;
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = 1;
        wf.nSamplesPerSec = kSampleRate;
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = 2;
        wf.nAvgBytesPerSec = kSampleRate * 2;
        if (waveOutOpen(&hwo_, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            running_.store(false);
            hwo_ = nullptr;
            return false;
        }
        for (int i = 0; i < kNumBuffers; ++i) {
            bufs_[i].assign(kBlockFrames, 0);
            ZeroMemory(&hdrs_[i], sizeof(WAVEHDR));
            hdrs_[i].lpData = reinterpret_cast<LPSTR>(bufs_[i].data());
            hdrs_[i].dwBufferLength = kBlockFrames * 2;
            waveOutPrepareHeader(hwo_, &hdrs_[i], sizeof(WAVEHDR));
            hdrs_[i].dwFlags |= WHDR_DONE;
        }
        thread_ = std::thread([this]() { MixLoop(); });
        return true;
    }

    void Stop() {
        if (!running_.exchange(false)) return;
        if (thread_.joinable()) thread_.join();
        if (hwo_) {
            waveOutReset(hwo_);
            for (int i = 0; i < kNumBuffers; ++i) {
                waveOutUnprepareHeader(hwo_, &hdrs_[i], sizeof(WAVEHDR));
            }
            waveOutClose(hwo_);
            hwo_ = nullptr;
        }
    }

    // Safe for DllMain(DLL_PROCESS_DETACH): never joins or calls waveOutClose under Windows Loader Lock.
    void DetachForProcessExit() {
        running_.store(false);
        if (thread_.joinable()) thread_.detach();
        hwo_ = nullptr;
    }

    bool IsRunning() const { return running_.load(); }

private:
    void MixLoop() {
        std::array<size_t, kNumWarnings> playPos{};
        std::array<int, kNumWarnings> cooldown{};
        bool mode4Flip = false;

        int curBuf = 0;
        while (running_.load()) {
            WAVEHDR& hdr = hdrs_[curBuf];
            if (!(hdr.dwFlags & WHDR_DONE)) {
                Sleep(5);
                continue;
            }
            MixBlockInto(bufs_[curBuf], playPos, cooldown, mode4Flip);
            waveOutWrite(hwo_, &hdr, sizeof(WAVEHDR));
            curBuf = (curBuf + 1) % kNumBuffers;
        }
    }

    mutable std::mutex mu_;
    std::array<WavClip, kNumWarnings> clips_{};
    ActiveWarnings warnings_{};
    int fireChimeCount_ = 0;
    std::array<size_t, kNumWarnings> oneShotPos_{};
    std::array<bool, kNumWarnings> oneShotActive_{};
    std::array<std::atomic<uint64_t>, kNumWarnings> triggerCount_{};
    std::atomic<bool> resetPlayback_{false};
    std::atomic<float> volume_{0.85f};
    std::atomic<bool> running_{false};
    HWAVEOUT hwo_ = nullptr;
    std::array<std::vector<int16_t>, kNumBuffers> bufs_;
    std::array<WAVEHDR, kNumBuffers> hdrs_{};
    std::thread thread_;
};

} // namespace apbu

