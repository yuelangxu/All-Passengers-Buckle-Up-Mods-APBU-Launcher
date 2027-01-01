#pragma once
#include <filesystem>
// Reliable IPC protocol + ACK-driven convergence controller for APBU_AirbusCore.
// Used directly by both APBU_AirbusCore.dll (atomic snapshot consume & ACK formatting)
// and tests/test_airbus_core.cpp (drop/retry & ACK convergence verification).

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace apbu {

struct IpcAckState {
    bool alive = false;
    bool hostActive = false;
    bool hookCrew = false;
    bool hookPC = false;
    bool hookPlane = false;
    bool hookSteam = false;
    size_t fleetCount = 0;
    size_t mappedStations = 0;
};

inline std::string FormatAckHeader(const IpcAckState& s) {
    std::ostringstream oss;
    oss << "ALIVE " << (s.alive ? 1 : 0) << "\n";
    oss << "HOST=" << (s.hostActive ? 1 : 0) << "\n";
    oss << "HOOKS crew=" << (s.hookCrew ? 1 : 0)
        << " pc=" << (s.hookPC ? 1 : 0)
        << " plane=" << (s.hookPlane ? 1 : 0)
        << " steam=" << (s.hookSteam ? 1 : 0) << "\n";
    oss << "MAPPED_STATIONS=" << s.mappedStations << "\n";
    return oss.str();
}

inline IpcAckState ParseAckSnapshot(const std::string& text) {
    IpcAckState out{};
    std::istringstream iss(text);
    std::string line;
    auto parseKeyInt = [](const std::string& ln, const char* key, int64_t& val) -> bool {
        size_t pos = ln.find(key);
        if (pos == std::string::npos) return false;
        pos += std::char_traits<char>::length(key);
        if (pos >= ln.size()) return false;
        try {
            val = std::stoll(ln.substr(pos));
            return true;
        } catch (...) {
            return false;
        }
    };
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("ALIVE", 0) == 0) {
            out.alive = (line.find('1') != std::string::npos);
        } else if (line.rfind("HOST=", 0) == 0) {
            int64_t v = 0;
            if (parseKeyInt(line, "HOST=", v)) out.hostActive = (v != 0);
        } else if (line.rfind("HOOKS ", 0) == 0) {
            int64_t v = 0;
            if (parseKeyInt(line, "crew=", v)) out.hookCrew = (v != 0);
            if (parseKeyInt(line, "pc=", v)) out.hookPC = (v != 0);
            if (parseKeyInt(line, "plane=", v)) out.hookPlane = (v != 0);
            if (parseKeyInt(line, "steam=", v)) out.hookSteam = (v != 0);
        } else if (line.rfind("MAPPED_STATIONS=", 0) == 0) {
            int64_t v = 0;
            if (parseKeyInt(line, "MAPPED_STATIONS=", v) && v >= 0) {
                out.mappedStations = static_cast<size_t>(v);
            }
        } else if (line.rfind("FLEET ", 0) == 0) {
            int64_t v = 0;
            if (parseKeyInt(line, "count=", v) && v >= 0) {
                out.fleetCount = static_cast<size_t>(v);
            }
        }
    }
    return out;
}

inline bool ReadCompleteSnapshot(const std::filesystem::path& path, uint64_t& outSeq, std::vector<std::string>& outLines) {
    outSeq = 0;
    outLines.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return false;
    std::vector<std::string> raw;
    bool hasEnd = false;
    std::string ln;
    while (std::getline(f, ln)) {
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        if (ln == "END") {
            hasEnd = true;
            break;
        }
        raw.push_back(std::move(ln));
    }
    if (!hasEnd || raw.empty() || raw[0].rfind("SEQ ", 0) != 0) return false;
    try {
        outSeq = std::stoull(raw[0].substr(4));
    } catch (...) {
        return false;
    }
    outLines.assign(raw.begin() + 1, raw.end());
    return true;
}

inline bool PromoteTempSnapshotAtomic(const std::filesystem::path& tmpPath, const std::filesystem::path& dstPath) {
    uint64_t seq = 0;
    std::vector<std::string> lines;
    if (!ReadCompleteSnapshot(tmpPath, seq, lines)) return false;
#ifdef _WIN32
    return MoveFileExW(tmpPath.c_str(), dstPath.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return std::rename(tmpPath.c_str(), dstPath.c_str()) == 0;
#endif
}

inline bool WriteAtomicSnapshot(const std::filesystem::path& tmpPath, const std::filesystem::path& dstPath,
                                uint64_t seq, const std::vector<std::string>& lines) {
    std::ostringstream oss;
    oss << "SEQ " << seq << "\n";
    for (const auto& l : lines) oss << l << "\n";
    oss << "END\n";
    {
        std::ofstream of(tmpPath, std::ios::binary | std::ios::trunc);
        if (!of.is_open()) return false;
        const std::string data = oss.str();
        of.write(data.data(), static_cast<std::streamsize>(data.size()));
        of.flush();
        if (!of.good()) return false;
    }
#ifdef _WIN32
    return MoveFileExW(tmpPath.c_str(), dstPath.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return std::rename(tmpPath.c_str(), dstPath.c_str()) == 0;
#endif
}

// Mirrors the exact ACK-driven retry state machine in lua/Scripts/main.lua so
// drop/retry convergence can be tested deterministically end-to-end.
class IpcRetryStateMachine {
public:
    struct SeatSpec {
        uintptr_t addr = 0;
        int planeIdx = 0;
        double weight = 1.0;
    };

    void Reset() {
        hostActive_ = false;
        phase2Done_ = false;
        resetSentForWorld_ = false;
        crewPtr_ = 0;
        pcPtr_ = 0;
        plane1Ptr_ = 0;
        plane2Ptr_ = 0;
        plane2LatM_ = 25.5;
        vtbls_.clear();
        stations_.clear();
        seats_.clear();
    }

    void EnterHostPhase1(uintptr_t crewPtr, uintptr_t pcPtr, uintptr_t plane1Ptr) {
        hostActive_ = true;
        crewPtr_ = crewPtr;
        pcPtr_ = pcPtr;
        plane1Ptr_ = plane1Ptr;
    }

    void CompletePhase2(uintptr_t plane2Ptr, double plane2LatM,
                        const std::vector<std::pair<std::string, uintptr_t>>& vtbls,
                        const std::vector<std::pair<uintptr_t, int>>& stations,
                        const std::vector<SeatSpec>& seats) {
        phase2Done_ = true;
        plane2Ptr_ = plane2Ptr;
        plane2LatM_ = plane2LatM;
        vtbls_ = vtbls;
        stations_.clear();
        for (const auto& kv : stations) stations_[kv.first] = kv.second;
        seats_ = seats;
    }

    void EnterVanillaPassive() {
        Reset();
    }

    bool IsPhase1Converged(const IpcAckState& ack) const {
        return hostActive_ && ack.hostActive && ack.hookCrew && ack.hookPC &&
               ack.hookPlane && ack.fleetCount >= 1;
    }

    bool IsPhase2Converged(const IpcAckState& ack) const {
        if (!IsPhase1Converged(ack) || !phase2Done_) return false;
        size_t wantPlanes = (plane2Ptr_ != 0) ? 2u : 1u;
        size_t wantStations = std::max<size_t>(stations_.size(), (wantPlanes >= 2u ? 60u : 0u));
        return ack.fleetCount >= wantPlanes && ack.mappedStations >= wantStations;
    }

    // Build exact retry command batch given the latest ACK snapshot from to_lua.txt.
    std::vector<std::string> BuildCommandsForTick(const IpcAckState& ack) {
        std::vector<std::string> out;
        auto hexStr = [](uintptr_t p) {
            std::ostringstream hs;
            hs << std::hex << p;
            return hs.str();
        };

        if (!hostActive_) {
            if (ack.hostActive || ack.fleetCount > 0 || ack.mappedStations > 0) {
                out.push_back("SET_HOST_MODE 0");
                out.push_back("RESET_FLEET");
            }
            return out;
        }

        if (!resetSentForWorld_) {
            out.push_back("RESET_FLEET");
            resetSentForWorld_ = true;
        }
        if (!ack.hostActive) {
            out.push_back("SET_HOST_MODE 1");
        }
        if (!ack.hookCrew && crewPtr_ != 0) {
            out.push_back("HOOK_CREW " + hexStr(crewPtr_));
        }
        if (!ack.hookPC && pcPtr_ != 0) {
            out.push_back("HOOK_PC " + hexStr(pcPtr_));
        }
        if ((!ack.hookPlane || ack.fleetCount < 1) && plane1Ptr_ != 0) {
            out.push_back("HOOK_PLANE " + hexStr(plane1Ptr_) + " 0.0");
        }

        if (phase2Done_ && !IsPhase2Converged(ack)) {
            if (!ack.hostActive) out.push_back("SET_HOST_MODE 1");
            for (const auto& kv : vtbls_) {
                if (kv.second != 0) {
                    out.push_back("CAPTURE_VTBL " + kv.first + " " + hexStr(kv.second));
                }
            }
            if (plane1Ptr_ != 0 && ack.fleetCount < 1) {
                out.push_back("HOOK_PLANE " + hexStr(plane1Ptr_) + " 0.0");
            }
            if (plane2Ptr_ != 0 && ack.fleetCount < 2) {
                std::ostringstream p2;
                p2 << "HOOK_PLANE " << std::hex << plane2Ptr_ << " " << std::dec << plane2LatM_;
                out.push_back(p2.str());
            }
            size_t wantStations = std::max<size_t>(stations_.size(), (plane2Ptr_ != 0 ? 60u : 0u));
            if (ack.mappedStations < wantStations) {
                for (const auto& kv : stations_) {
                    out.push_back("MAP_STATION " + hexStr(kv.first) + " " + std::to_string(kv.second));
                }
                for (const auto& s : seats_) {
                    std::ostringstream ss;
                    ss << "MAP_SEAT " << std::hex << s.addr << " " << std::dec << s.planeIdx << " " << s.weight;
                    out.push_back(ss.str());
                }
            }
        }
        return out;
    }

private:
    bool hostActive_ = false;
    bool phase2Done_ = false;
    bool resetSentForWorld_ = false;
    uintptr_t crewPtr_ = 0;
    uintptr_t pcPtr_ = 0;
    uintptr_t plane1Ptr_ = 0;
    uintptr_t plane2Ptr_ = 0;
    double plane2LatM_ = 25.5;
    std::vector<std::pair<std::string, uintptr_t>> vtbls_;
    std::unordered_map<uintptr_t, int> stations_;
    std::vector<SeatSpec> seats_;
};

// Reliable monotonic ACK-driven C++ -> Lua command queue.
// Eliminates command loss when C++ rewrites to_lua.txt faster (50 ms) than Lua polls (200 ms):
// commands remain in the queue until Lua acknowledges `CMD_ACK <id>`, and Lua deduplicates by `id > lastProcessedCmdId`.
class ReliableCmdQueue {
public:
    struct Entry {
        uint64_t id = 0;
        std::string payload;
    };

    static constexpr size_t kMaxPending = 64;

    uint64_t Enqueue(const std::string& payload) {
        if (payload.empty()) return 0;
        if (entries_.size() >= kMaxPending) {
            entries_.erase(entries_.begin());
        }
        const uint64_t id = nextId_++;
        entries_.push_back({id, payload});
        return id;
    }

    void AckUpTo(uint64_t ackId) {
        if (ackId > lastAckedId_) {
            lastAckedId_ = ackId;
        }
        entries_.erase(
            std::remove_if(entries_.begin(), entries_.end(),
                           [this](const Entry& e) { return e.id <= lastAckedId_; }),
            entries_.end());
    }

    void ClearForReset() {
        entries_.clear();
        if (nextId_ > 1 && (nextId_ - 1) > lastAckedId_) {
            lastAckedId_ = nextId_ - 1;
        }
    }

    const std::vector<Entry>& Pending() const { return entries_; }
    uint64_t LastAckedId() const { return lastAckedId_; }
    uint64_t NextId() const { return nextId_; }

    std::string FormatCmdLines() const {
        std::ostringstream oss;
        for (const auto& e : entries_) {
            if (e.id > lastAckedId_) {
                oss << "CMD " << e.id << " " << e.payload << "\n";
            }
        }
        return oss.str();
    }

private:
    std::vector<Entry> entries_;
    uint64_t nextId_ = 1;
    uint64_t lastAckedId_ = 0;
};

} // namespace apbu
