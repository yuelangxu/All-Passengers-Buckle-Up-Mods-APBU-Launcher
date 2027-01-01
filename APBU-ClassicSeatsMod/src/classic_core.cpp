// Single-plane Classic with independently switchable BET and flight alerts.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "trashjet_build.hpp"

#include "yoke_mixer.hpp"
#include "treadmill_flight_sync.hpp"
#include "plane_door_sync.hpp"
#include "airbus_audio.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace {

// Verified TrashJet offsets (TrashJet-Win64-Shipping.exe, build 27809580)
constexpr size_t kOff_Actor_Root        = 0x01b8; // AActor::RootComponent
constexpr size_t kOff_Comp_WorldPos     = 0x0210; // USceneComponent::ComponentToWorld.Translation (3 doubles)
constexpr size_t kOff_Crew_Seat         = 0x0e18; // ATJStation*
constexpr size_t kOff_Crew_PilotInput   = 0x0e88; // FVector2D (double x, y)
constexpr size_t kOff_Station_Kind      = 0x0300; // uint8_t (1=PilotSeat, 2=CopilotSeat, 18=PaxSeat)
constexpr size_t kOff_Plane_Flight       = 0x02cc; // FTJFlight (X +0x00, Y +0x04, Alt +0x08, Speed +0x20, VS +0x24, DestX +0x50)
constexpr size_t kOff_Plane_Flags0       = 0x0330; // 0x01=bAirborne, 0x04=bFlaps
constexpr size_t kOff_Plane_Flags1       = 0x0331; // 0x01=bStall, 0x02=bCrashed, 0x04=bLanded, 0x10=bDoorOpen
constexpr size_t kOff_Plane_VisualFlight = 0x03f8; // Visual/HUD FTJFlight copy (Speed at +0x418)
constexpr size_t kOff_Plane_YokeX        = 0x0750; // double
constexpr size_t kOff_Plane_YokeY       = 0x0758; // double
constexpr size_t kOff_Plane_Throttle    = 0x0760; // float
constexpr size_t kOff_Plane_bBoostHeld  = 0x07d0; // uint8_t

// Multiplayer control
constexpr size_t kVtbl_Crew_ServerPilot = 0x0a48;

constexpr double kClassicVmoMps         = 132.0;
constexpr double kClassicVfeMps         = 85.0;
constexpr double kClassicStallCleanMps  = 40.0;
constexpr double kClassicStallFlapsMps  = 32.0;

using FnServerPilot = void(__fastcall*)(void* crew, void* yokeVec2D, float throttle, uint8_t bBoost);

HMODULE g_hModule = nullptr;
fs::path g_modDir;
fs::path g_ipcDir;
fs::path g_fromLuaTmpPath;
fs::path g_fromLuaPath;
fs::path g_toLuaTmpPath;
fs::path g_toLuaPath;
fs::path g_logPath;

std::mutex g_logMu;
std::mutex g_stateMu;
std::mutex g_ipcMu;

std::atomic<bool> g_initialized{false};
std::atomic<bool> g_stopWorker{false};
std::atomic<bool> g_hostModActive{false};
std::atomic<bool> g_crewHooked{false};

std::atomic<uintptr_t> g_vtblCrew{0};
std::atomic<uintptr_t> g_planeActor{0};
std::atomic<uintptr_t> g_localCrewPtr{0};
std::atomic<int> g_lastActivePilotCount{0};

std::unordered_map<uintptr_t, double> g_activePilotSeenSec;

inline bool IsPilotSampleActive(double yx, double yy, double throttle, bool bBoost) {
    return (std::abs(yx) > 0.10) || (std::abs(yy) > 0.10) ||
           (throttle >= 9.5) || (std::abs(throttle) > 0.10) || bBoost;
}

FnServerPilot g_origServerPilot = nullptr;
apbu::YokeMixer g_mixer;
std::unordered_set<uintptr_t> g_toiletSeats;
std::unordered_set<uintptr_t> g_registeredSeats;
uint64_t g_lastSeqProcessed = 0;

std::thread g_worker;

double NowSec() {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return std::chrono::duration<double>(clock::now() - t0).count();
}

void LogLine(const std::string& msg) {
    if (g_logPath.empty()) return;
    std::lock_guard<std::mutex> lk(g_logMu);
    std::ofstream out(g_logPath, std::ios::app);
    if (!out) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char ts[32];
    std::snprintf(ts, sizeof(ts), "[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);
    out << ts << msg << "\n";
}

bool SafeReadVtbl(const void* obj, uintptr_t& outVtbl) {
    outVtbl = 0;
    if (!obj) return false;
    __try {
        outVtbl = *reinterpret_cast<const uintptr_t*>(obj);
        return outVtbl != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadPtr(const void* addr, void*& outPtr) {
    outPtr = nullptr;
    if (!addr) return false;
    __try {
        outPtr = *reinterpret_cast<void* const*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU8(const void* addr, uint8_t& outVal) {
    outVal = 0;
    if (!addr) return false;
    __try {
        outVal = *reinterpret_cast<const uint8_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadF32(const void* addr, float& outVal) {
    outVal = 0.0f;
    if (!addr) return false;
    __try {
        std::memcpy(&outVal, addr, 4);
        return std::isfinite(outVal);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeGetActorWorldPos(const void* actor, double& x, double& y, double& z) {
    x = y = z = 0.0;
    if (!actor) return false;
    __try {
        const auto* root = *reinterpret_cast<const uint8_t* const*>(reinterpret_cast<const uint8_t*>(actor) + kOff_Actor_Root);
        if (!root) return false;
        std::memcpy(&x, root + kOff_Comp_WorldPos + 0,  8);
        std::memcpy(&y, root + kOff_Comp_WorldPos + 8,  8);
        std::memcpy(&z, root + kOff_Comp_WorldPos + 16, 8);
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadPilotArgs(void* crew, void* yokeVec2D, double& yx, double& yy, uintptr_t& seatPtr, uint8_t& kind) {
    yx = 0.0; yy = 0.0; seatPtr = 0; kind = 0;
    __try {
        if (yokeVec2D) {
            std::memcpy(&yx, reinterpret_cast<uint8_t*>(yokeVec2D), 8);
            std::memcpy(&yy, reinterpret_cast<uint8_t*>(yokeVec2D) + 8, 8);
        }
        if (crew) {
            seatPtr = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(crew) + kOff_Crew_Seat);
            if (seatPtr) {
                kind = *reinterpret_cast<uint8_t*>(seatPtr + kOff_Station_Kind);
            }
        }
        return std::isfinite(yx) && std::isfinite(yy);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void SafeWriteCrewPilotInput(void* crew, double yx, double yy) {
    if (!crew) return;
    __try {
        uint8_t* c = reinterpret_cast<uint8_t*>(crew);
        double ny = -yy; // match vanilla ATJCrew::ServerPilot sign inversion (0x4a0aff7)
        std::memcpy(c + kOff_Crew_PilotInput, &yx, 8);
        std::memcpy(c + kOff_Crew_PilotInput + 8, &ny, 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void SafeWritePilotCache(void* plane, double yx, double yy, float tVal, uint8_t bBoost) {
    if (!plane) return;
    __try {
        uint8_t* p = reinterpret_cast<uint8_t*>(plane);
        std::memcpy(p + kOff_Plane_YokeX, &yx, 8);
        std::memcpy(p + kOff_Plane_YokeY, &yy, 8);
        std::memcpy(p + kOff_Plane_Throttle, &tVal, 4);
        p[kOff_Plane_bBoostHeld] = bBoost;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

struct VanillaFlightReadout {
    bool valid = false;
    float xM = 0.0f;
    float yM = 0.0f;
    float destXM = 0.0f;
    float altM = 0.0f;
    float speedMps = 0.0f;
    float visSpeedMps = 0.0f;
    float vsMps = 0.0f;
    bool bAirborne = false;
    bool bFlaps = false;
    bool bStall = false;
    bool bCrashed = false;
    bool bLanded = false;
    bool bDoorOpen = false;
};

VanillaFlightReadout ReadVanillaFlight(uintptr_t planeAddr) {
    VanillaFlightReadout r;
    if (!planeAddr) return r;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(planeAddr);
    float x = 0.0f, y = 0.0f, destX = 0.0f, alt = 0.0f, spd = 0.0f, visSpd = 0.0f, vs = 0.0f;
    uint8_t f0 = 0, f1 = 0;
    if (!SafeReadF32(p + kOff_Plane_Flight + 0x08, alt)) return r;
    if (!SafeReadF32(p + kOff_Plane_Flight + 0x20, spd)) return r;
    if (!SafeReadF32(p + kOff_Plane_Flight + 0x24, vs)) return r;
    if (!SafeReadU8(p + kOff_Plane_Flags0, f0)) return r;
    if (!SafeReadU8(p + kOff_Plane_Flags1, f1)) return r;
    SafeReadF32(p + kOff_Plane_Flight + 0x00, x);
    SafeReadF32(p + kOff_Plane_Flight + 0x04, y);
    SafeReadF32(p + kOff_Plane_Flight + 0x50, destX);
    if (!SafeReadF32(p + kOff_Plane_VisualFlight + 0x20, visSpd)) visSpd = spd;
    r.valid = true;
    r.xM = x;
    r.yM = y;
    r.destXM = destX;
    r.altM = alt;
    r.speedMps = spd;
    r.visSpeedMps = visSpd;
    r.vsMps = vs;
    r.bAirborne = (f0 & 0x01u) != 0;
    r.bFlaps = (f0 & 0x04u) != 0;
    r.bStall = (f1 & 0x01u) != 0;
    r.bCrashed = (f1 & 0x02u) != 0;
    r.bLanded = (f1 & 0x04u) != 0;
    r.bDoorOpen = (f1 & 0x10u) != 0;
    return r;
}

bool PatchVtableSlot(void** vtbl, size_t byteOffset, void* detour, void** origOut) {
    if (!vtbl || !detour) return false;
    void** slot = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(vtbl) + byteOffset);
    DWORD oldProt = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    if (origOut && *origOut == nullptr) {
        *origOut = *slot;
    }
    *slot = detour;
    VirtualProtect(slot, sizeof(void*), oldProt, &oldProt);
    return true;
}

#include "classic_flight.hpp"
// ATJCrew::ServerPilot_Implementation (+0x0a48)
// Weighted average across cockpit + cabin drivable pilot seats.
// Exclusive steering is opt-in. Bind it to this crew, this exact
// cockpit seat, and this airframe. Other players keep their seat state.
struct Captain {
    uintptr_t crew=0, seat=0, plane=0;
    bool seated() const {
        void* current=nullptr;
        return crew && seat && SafeReadPtr(reinterpret_cast<const uint8_t*>(crew)+kOff_Crew_Seat,current)
            && reinterpret_cast<uintptr_t>(current)==seat;
    }
};
Captain g_captain{}; // protected by g_stateMu

void __fastcall Hook_ServerPilot(void* crew, void* yokeVec2D, float throttle, uint8_t bBoost) {
    if (!g_hostModActive.load(std::memory_order_acquire)) {
        if (g_origServerPilot) g_origServerPilot(crew, yokeVec2D, throttle, bBoost);
        return;
    }
    double yx = 0.0, yy = 0.0;
    uintptr_t seatPtr = 0;
    uint8_t kind = 0;
    if (!SafeReadPilotArgs(crew, yokeVec2D, yx, yy, seatPtr, kind)) {
        if (g_origServerPilot) g_origServerPilot(crew, yokeVec2D, throttle, bBoost);
        return;
    }
    if (kind != 1u && kind != 2u) return;



    const double now = NowSec();
    const bool thisActive = IsPilotSampleActive(yx, yy, throttle, bBoost != 0);
    int activeSeats = 0;
    double thisWeight = apbu::kDefaultPilotWeight;
    apbu::MixedPilotOutput mix{};
    uintptr_t targetPlane = g_planeActor.load(std::memory_order_acquire);
    const uintptr_t crewId = reinterpret_cast<uintptr_t>(crew);
    {
        std::lock_guard<std::mutex> lk(g_stateMu);
        if (g_toiletSeats.count(seatPtr) != 0) return;
        if (g_captain.crew) {
            if (!g_captain.seated() || targetPlane!=g_captain.plane) {
                g_activePilotSeenSec.clear();
                g_mixer.Clear();
                g_captain={};
            } else if (crewId!=g_captain.crew || seatPtr!=g_captain.seat) {
                SafeWriteCrewPilotInput(crew,0.0,0.0);
                return;
            }
        }
        thisWeight = g_mixer.GetEffectiveWeight(seatPtr, crewId);
        if (thisWeight <= apbu::kWeightEpsilon) {
            SafeWriteCrewPilotInput(crew, 0.0, 0.0);
        } else {
            SafeWriteCrewPilotInput(crew, yx, yy);
        }
        for (auto it = g_activePilotSeenSec.begin(); it != g_activePilotSeenSec.end(); ) {
            if (now - it->second > g_mixer.staleTimeoutSec) {
                it = g_activePilotSeenSec.erase(it);
            } else {
                ++it;
            }
        }
        if (thisActive && thisWeight > apbu::kWeightEpsilon) {
            g_activePilotSeenSec[seatPtr] = now;
            g_mixer.SubmitInput(seatPtr, crewId, yx, yy, throttle, bBoost != 0, now);
        } else {
            g_activePilotSeenSec.erase(seatPtr);
            g_mixer.RemoveSeat(seatPtr);
        }
        activeSeats = static_cast<int>(g_activePilotSeenSec.size());
        g_lastActivePilotCount.store(activeSeats, std::memory_order_release);
        if (activeSeats >= 1) {
            mix = g_mixer.Compute(now);
        }
    }

    if (!g_origServerPilot) return;

    // A 0.00-weight pilot or a neutral (0-input) seated rider NEVER interferes with
    // active pilots! Only clear the plane back to 0 when ZERO pilots are actively inputting.
    if (thisWeight <= apbu::kWeightEpsilon || !thisActive) {
        if (activeSeats == 0) {
            double zeroVec[2] = {0.0, 0.0};
            g_origServerPilot(crew, zeroVec, 0.0f, 0);
            if (targetPlane) SafeWritePilotCache(reinterpret_cast<void*>(targetPlane), 0.0, 0.0, 0.0f, 0);
        }
        return;
    }

    // Solo active pilot: 100% full authority (never diluted or stomped by neutral riders!)
    if (activeSeats <= 1 || mix.activeTotalCount <= 1) {
        g_origServerPilot(crew, yokeVec2D, throttle, bBoost);
        if (targetPlane && throttle < 9.5f) {
            float tVal = std::clamp(throttle, -1.0f, 1.0f);
            SafeWritePilotCache(reinterpret_cast<void*>(targetPlane),
                std::clamp(yx, -1.0, 1.0), std::clamp(yy, -1.0, 1.0), tVal, bBoost ? 1 : 0);
        }
        return;
    }

    if (mix.totalWeight <= apbu::kWeightEpsilon) {
        double zeroVec[2] = {0.0, 0.0};
        g_origServerPilot(crew, zeroVec, 0.0f, 0);
        if (targetPlane) SafeWritePilotCache(reinterpret_cast<void*>(targetPlane), 0.0, 0.0, 0.0f, 0);
        return;
    }

    double outVec[2] = {mix.yokeX, mix.yokeY};
    float outThr = static_cast<float>(mix.throttle);
    g_origServerPilot(crew, outVec, outThr, mix.bBoost ? 1 : 0);
    if (targetPlane) {
        float tVal = mix.hasDragThrottle ? 0.0f : std::clamp(outThr, -1.0f, 1.0f);
        SafeWritePilotCache(reinterpret_cast<void*>(targetPlane), mix.yokeX, mix.yokeY, tVal, mix.bBoost ? 1 : 0);
    }
}

uintptr_t ParseHexPtr(const std::string& s) {
    if (s.empty()) return 0;
    try {
        return static_cast<uintptr_t>(std::stoull(s, nullptr, 16));
    } catch (...) {
        return 0;
    }
}

void ProcessFromLua() {
    // Atomically swap staged from_lua.tmp -> from_lua.txt inside g_ipcMu so worker & sync_flush never race!
    if (!g_fromLuaTmpPath.empty()) {
        MoveFileExW(g_fromLuaTmpPath.c_str(), g_fromLuaPath.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    std::ifstream in(g_fromLuaPath, std::ios::binary);
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    in.close();

    std::string line;
    uint64_t seq = 0;
    bool hasEnd = false;
    std::string body = ss.str();
    {
        std::istringstream ls(body);
        while (std::getline(ls, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("SEQ ", 0) == 0) {
                try { seq = std::stoull(line.substr(4)); } catch (...) { seq = 0; }
            } else if (line == "END") {
                hasEnd = true;
            }
        }
    }
    if (!hasEnd || seq == 0 || seq == g_lastSeqProcessed) return;
    g_lastSeqProcessed = seq;

    std::istringstream ls(body);
    while (std::getline(ls, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ws(line);
        std::string cmd;
        ws >> cmd;
        if (cmd == "RESET") {
            std::lock_guard<std::mutex> lk(g_stateMu);
            g_mixer.Clear();
            g_mixer.ResetAllWeights();
            classic_flight::resetRoom();
            g_activePilotSeenSec.clear();
            g_lastActivePilotCount.store(0, std::memory_order_release);
            g_captain={};
            g_toiletSeats.clear();
            g_registeredSeats.clear();
            g_planeActor.store(0, std::memory_order_release);
            g_localCrewPtr.store(0, std::memory_order_release);
            LogLine("RESET classic core state");
        } else if (cmd == "HOST_MODE") {
            int val = 0;
            ws >> val;
            bool active = (val != 0);
            bool prevActive = g_hostModActive.exchange(active, std::memory_order_acq_rel);
            if (!active) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                classic_flight::resetRoom();
                g_captain={};
                g_mixer.Clear();
                g_activePilotSeenSec.clear();
                g_lastActivePilotCount.store(0, std::memory_order_release);
            }
            if (active != prevActive) {
                LogLine(std::string("HOST_MODE=") + (active ? "1" : "0"));
            }
        } else if (cmd == "HOOK_CREW") {
            std::string hex;
            ws >> hex;
            uintptr_t crewAddr = ParseHexPtr(hex);
            if (crewAddr && !g_crewHooked.load(std::memory_order_acquire)) {
                uintptr_t vtbl = 0;
                if (SafeReadVtbl(reinterpret_cast<const void*>(crewAddr), vtbl) && vtbl > 0x10000) {
                    g_vtblCrew.store(vtbl, std::memory_order_release);
                    if (PatchVtableSlot(reinterpret_cast<void**>(vtbl), kVtbl_Crew_ServerPilot,
                                        reinterpret_cast<void*>(&Hook_ServerPilot),
                                        reinterpret_cast<void**>(&g_origServerPilot))) {
                        g_crewHooked.store(true, std::memory_order_release);
                        char msg[128];
                        std::snprintf(msg, sizeof(msg),
                                      "HOOKED ATJCrew::ServerPilot_Implementation vtbl=0x%llx (classic single-plane mode)",
                                      static_cast<unsigned long long>(vtbl));
                        LogLine(msg);
                    }
                }
            }
        } else if (cmd == "REG_PLANE") {
            std::string hex;
            ws >> hex;
            uintptr_t p = ParseHexPtr(hex);
            uintptr_t prevP = g_planeActor.exchange(p, std::memory_order_acq_rel);
            if (p != prevP) {
                classic_flight::attach(p);
                LogLine("REG_PLANE 0x" + hex);
            }
        } else if (cmd == "FLIGHT_PHASE") {
            std::lock_guard<std::mutex> lock(g_stateMu);
            ws >> classic_flight::phase;
        } else if (cmd == "MAP_SEAT") {
            std::string hex;
            double w = apbu::kDefaultPilotWeight;
            ws >> hex >> w;
            uintptr_t s = ParseHexPtr(hex);
            if (s) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                g_registeredSeats.insert(s);
            }
        } else if (cmd == "MAP_TOILET") {
            std::string hex;
            ws >> hex;
            uintptr_t s = ParseHexPtr(hex);
            if (s) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                g_toiletSeats.insert(s);
            }
        } else if (cmd == "SET_LOCAL_CREW") {
            std::string hex;
            ws >> hex;
            g_localCrewPtr.store(ParseHexPtr(hex), std::memory_order_release);
        }
    }
}

void WriteToLua() {
    std::ostringstream oss;
    oss << "ALIVE 1\n";
    oss << "HOST " << (g_hostModActive.load(std::memory_order_acquire) ? 1 : 0) << "\n";
    oss << "HOOK_CREW " << (g_crewHooked.load(std::memory_order_acquire) ? 1 : 0) << "\n";
    uintptr_t p = g_planeActor.load(std::memory_order_acquire);
    if (p) {
        VanillaFlightReadout rf = ReadVanillaFlight(p);
        if (rf.valid) {
            float distM = std::hypot(rf.destXM - rf.xM, rf.yM);
            float etaSec = (rf.visSpeedMps > 20.0f && distM >= 0.0f) ? (distM / rf.visSpeedMps) : 0.0f;
            char line[384];
            std::snprintf(line, sizeof(line),
                          "PLANE %llx spd=%.2f visSpd=%.2f alt=%.2f vs=%.2f x=%.1f y=%.1f destX=%.1f eta=%.2f air=%d flaps=%d stall=%d door=%d pilots=%d crash=%d",
                          static_cast<unsigned long long>(p),
                          rf.speedMps, rf.visSpeedMps, rf.altM, rf.vsMps,
                          rf.xM, rf.yM, rf.destXM, etaSec,
                          rf.bAirborne ? 1 : 0, rf.bFlaps ? 1 : 0,
                          rf.bStall ? 1 : 0, rf.bDoorOpen ? 1 : 0,
                          g_lastActivePilotCount.load(std::memory_order_acquire), rf.bCrashed ? 1 : 0);
            oss << line << "\n";
        }
    }
    oss << "END\n";

    std::ofstream out(g_toLuaTmpPath, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << oss.str();
    out.flush();
    out.close();
    MoveFileExW(g_toLuaTmpPath.c_str(), g_toLuaPath.c_str(), MOVEFILE_REPLACE_EXISTING);
}

void InitPaths(HMODULE hMod) {
    wchar_t buf[32768]{};
    GetModuleFileNameW(hMod, buf, 32768);
    g_modDir = fs::path(buf).parent_path();
    g_ipcDir = g_modDir / L"ipc";
    std::error_code ec;
    fs::create_directories(g_ipcDir, ec);
    g_fromLuaTmpPath = g_ipcDir / L"from_lua.tmp";
    g_fromLuaPath = g_ipcDir / L"from_lua.txt";
    g_toLuaTmpPath = g_ipcDir / L"to_lua.tmp";
    g_toLuaPath = g_ipcDir / L"to_lua.txt";
    g_logPath = g_modDir / L"AirbusClassicMod_core.log";
}

void WorkerLoop() {
    while (!g_stopWorker.load(std::memory_order_acquire)) {
        {
            std::lock_guard<std::mutex> lk(g_ipcMu);
            ProcessFromLua();
            WriteToLua();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

void EnsureInitialized() {
    if (g_initialized.exchange(true)) return;
    InitPaths(g_hModule);
    LogLine("BUILD 27809580 layout verified");
    LogLine("APBU_ClassicCore.dll initialized (single plane, optional BET and flight warnings)");
    g_stopWorker.store(false, std::memory_order_release);
    g_worker = std::thread(WorkerLoop);
}

} // namespace

extern "C" __declspec(dllexport) int apbu_flight_modes(int requested){
    return classic_flight::setOptions(requested);
}
extern "C" __declspec(dllexport) int apbu_set_weights(const char* spec) {
    if (!spec) return 0;
    std::lock_guard<std::mutex> lock(g_stateMu);
    g_captain = {};
    g_mixer.ApplyWeights(spec);
    return 1;
}

extern "C" __declspec(dllexport) int apbu_set_captain(uintptr_t crew,uintptr_t seat,uintptr_t plane) {
    std::lock_guard<std::mutex> lock(g_stateMu);
    Captain next{crew,seat,plane};
    if (crew && (!plane || g_planeActor.load()!=plane || !g_hostModActive.load() || !g_origServerPilot || !next.seated())) return 0;
    g_activePilotSeenSec.clear();
    g_lastActivePilotCount.store(0);
    g_mixer.Clear();
    g_captain=next;
    LogLine(crew ? "CAPTAIN active 100%" : "CAPTAIN released");
    return 1;
}

extern "C" __declspec(dllexport) int luaopen_APBU_ClassicCore(void* /*L*/) {
    EnsureInitialized();
    return 0;
}

extern "C" __declspec(dllexport) int apbu_classic_sync_flush(void* /*L*/) {
    EnsureInitialized();
    std::lock_guard<std::mutex> lk(g_ipcMu);
    ProcessFromLua();
    WriteToLua();
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        if (!apbu_build::Compatible()) return FALSE;
        DisableThreadLibraryCalls(hModule);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stopWorker.store(true, std::memory_order_release);
        classic_flight::audio.DetachForProcessExit();
        if (g_worker.joinable()) g_worker.detach();
    }
    return TRUE;
}
