#pragma once
// Strict per-plane door/station isolation & local-player HUD synchronization logic.
// Shared directly by APBU_AirbusCore.dll (runtime hooks) and tests/test_airbus_core.cpp.

#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace apbu {

// Verified TrashJet door bit inside ATJPlane Flags1 (+0x331) and VisualFlags1 (+0x45d)
constexpr uint8_t kFlag1_DoorOpenBit = 0x10u;

// Verified ATJStation::Kind values relevant to doors/hatches/ramps
constexpr uint8_t kStationKind_CabinDoor = 7;
constexpr uint8_t kStationKind_ExitHatch = 8;
constexpr uint8_t kStationKind_Hatch     = 9;
constexpr uint8_t kStationKind_CargoRamp = 10;

// Maximum squared distance (cm^2) from a plane root for fallback spatial ownership.
// Plane #1 is at (0,0,0) and Plane #2 is at (0,+2550,0); fuselage half-length ~1650 cm.
// Returning -1 outside this radius guarantees zero cross-plane false attribution!
constexpr double kMaxAirframeOwnershipRadiusCm = 2200.0;
constexpr double kMaxAirframeOwnershipRadiusSq = kMaxAirframeOwnershipRadiusCm * kMaxAirframeOwnershipRadiusCm;

inline bool IsDoorStationKind(uint8_t kind) {
    return kind == kStationKind_CabinDoor
        || kind == kStationKind_ExitHatch
        || kind == kStationKind_Hatch
        || kind == kStationKind_CargoRamp;
}

inline bool IsDoorStateOpen(uint8_t doorState) {
    // Verified from AreAllDoorsClosed (0x04a95e00): DoorState == 1 || DoorState == 2 -> open/moving
    return doorState == 1u || doorState == 2u;
}

inline uint8_t SetDoorOpenFlagBit(uint8_t flags1, bool doorOpen) {
    return doorOpen ? static_cast<uint8_t>(flags1 | kFlag1_DoorOpenBit)
                    : static_cast<uint8_t>(flags1 & ~kFlag1_DoorOpenBit);
}

// Strict spatial fallback between Plane #0 and Plane #1: never blindly falls back to Plane #0
// if the actor is out of range or closer to Plane #1.
inline int ResolvePlaneIdxByPosition(double ax, double ay, double az,
                                     double x0, double y0, double z0,
                                     double x1, double y1, double z1) {
    double dx0 = ax - x0, dy0 = ay - y0, dz0 = az - z0;
    double dx1 = ax - x1, dy1 = ay - y1, dz1 = az - z1;
    double d0 = dx0 * dx0 + dy0 * dy0 + dz0 * dz0;
    double d1 = dx1 * dx1 + dy1 * dy1 + dz1 * dz1;
    if (d0 <= d1 && d0 < kMaxAirframeOwnershipRadiusSq) return 0;
    if (d1 <  d0 && d1 < kMaxAirframeOwnershipRadiusSq) return 1;
    return -1;
}

// Pure model of the twin-plane door & HUD routing rules (used by unit tests to verify
// exact runtime invariants across Plane #1, Plane #2, Kind 8 Side 0/1, unmapped stations, and HUD).
struct SimStation {
    uintptr_t ptr = 0;
    uint8_t kind = 0;
    int32_t side = 0;
    uint8_t doorState = 0; // 0=closed, 1=open, 2=moving/blown
    double x = 0.0, y = 0.0, z = 0.0;
};

struct SimPlane {
    uintptr_t ptr = 0;
    double x = 0.0, y = 0.0, z = 0.0;
    uint8_t flags1 = 0;       // ATJPlane + 0x331
    uint8_t visualFlags1 = 0; // ATJPlane + 0x45d (read by HUD @ 0x0499fd3d & Objective @ 0x04b6633a)
};

class TwinPlaneDoorController {
public:
    void Reset() {
        planes_.clear();
        objToPlane_.clear();
        mappedStations_.clear();
        localFallbackPlaneIdx_ = 0;
    }

    int RegisterPlane(uintptr_t ptr, double x, double y, double z) {
        for (size_t i = 0; i < planes_.size(); ++i) {
            if (planes_[i].ptr == ptr) return static_cast<int>(i);
        }
        SimPlane sp{};
        sp.ptr = ptr;
        sp.x = x; sp.y = y; sp.z = z;
        planes_.push_back(sp);
        return static_cast<int>(planes_.size()) - 1;
    }

    void MapStation(uintptr_t ptr, int planeIdx) {
        if (!ptr || (planeIdx != 0 && planeIdx != 1)) return;
        objToPlane_[ptr] = planeIdx;
        mappedStations_[ptr] = planeIdx;
    }

    size_t MappedStationCount() const { return mappedStations_.size(); }

    void SetLocalFallbackPlane(int planeIdx) {
        localFallbackPlaneIdx_ = (planeIdx == 1) ? 1 : 0;
    }

    int ResolvePlaneForStation(const SimStation& st) const {
        if (planes_.size() <= 1) return -1;
        auto it = objToPlane_.find(st.ptr);
        if (it != objToPlane_.end()) return it->second;
        return ResolvePlaneIdxByPosition(
            st.x, st.y, st.z,
            planes_[0].x, planes_[0].y, planes_[0].z,
            planes_[1].x, planes_[1].y, planes_[1].z);
    }

    // Strict FindStation: when wantPlane >= 0, NEVER returns a station belonging to the other plane
    // or an unmapped out-of-range station (-1).
    SimStation* FindStation(int wantPlane, uint8_t kind, int32_t side, std::vector<SimStation>& stations) const {
        for (auto& st : stations) {
            if (st.kind != kind) continue;
            if (side >= 0 && st.side != side) continue;
            if (wantPlane >= 0) {
                if (ResolvePlaneForStation(st) != wantPlane) continue;
            }
            return &st;
        }
        return nullptr;
    }

    // Exact match to binary AreAllDoorsClosed (0x04a95e00) with strict per-plane isolation:
    // checks (7, -1), (9, -1), (10, -1), and (8, 0).
    bool AreAllDoorsClosed(int planeIdx, std::vector<SimStation>& stations) const {
        const uint8_t kinds[3] = {kStationKind_CabinDoor, kStationKind_Hatch, kStationKind_CargoRamp};
        for (uint8_t k : kinds) {
            SimStation* st = FindStation(planeIdx, k, -1, stations);
            if (st && IsDoorStateOpen(st->doorState)) return false;
        }
        SimStation* hatch = FindStation(planeIdx, kStationKind_ExitHatch, 0, stations);
        if (hatch && IsDoorStateOpen(hatch->doorState)) return false;
        return true;
    }

    // Exact match to patched ATJStation::Interact (including Kind 8 Side 1 -> FindStation(ownPlane, 8, 0)!)
    bool InteractToggleDoor(uintptr_t stationPtr, std::vector<SimStation>& stations) {
        SimStation* clicked = nullptr;
        for (auto& st : stations) {
            if (st.ptr == stationPtr) { clicked = &st; break; }
        }
        if (!clicked || !IsDoorStationKind(clicked->kind)) return false;
        int ownerPlane = ResolvePlaneForStation(*clicked);
        if (ownerPlane < 0 && planes_.size() == 1) ownerPlane = 0;
        if (ownerPlane < 0) return false;

        SimStation* target = clicked;
        if (clicked->kind == kStationKind_ExitHatch && clicked->side != 0) {
            // Patched 0x04b24df2 path: resolves THAT plane's Kind 8 Side 0 hatch!
            target = FindStation(ownerPlane, kStationKind_ExitHatch, 0, stations);
            if (!target) return false;
        }
        target->doorState = (target->doorState == 0u) ? 1u : 0u;
        RefreshPlaneDoorBits(ownerPlane, stations);
        return true;
    }

    void RefreshPlaneDoorBits(int planeIdx, std::vector<SimStation>& stations) {
        if (planeIdx < 0 || static_cast<size_t>(planeIdx) >= planes_.size()) return;
        bool open = !AreAllDoorsClosed(planeIdx, stations);
        planes_[planeIdx].flags1       = SetDoorOpenFlagBit(planes_[planeIdx].flags1, open);
        planes_[planeIdx].visualFlags1 = SetDoorOpenFlagBit(planes_[planeIdx].visualFlags1, open);
    }

    void RefreshAllPlanes(std::vector<SimStation>& stations) {
        for (size_t i = 0; i < planes_.size(); ++i) {
            RefreshPlaneDoorBits(static_cast<int>(i), stations);
        }
    }

    int ResolveActiveLocalPlane(uintptr_t seatedSeatPtr, double pawnX, double pawnY, double pawnZ) const {
        if (planes_.size() <= 1) return 0;
        if (seatedSeatPtr != 0) {
            auto it = objToPlane_.find(seatedSeatPtr);
            if (it != objToPlane_.end() && (it->second == 0 || it->second == 1)) return it->second;
        }
        int byPos = ResolvePlaneIdxByPosition(
            pawnX, pawnY, pawnZ,
            planes_[0].x, planes_[0].y, planes_[0].z,
            planes_[1].x, planes_[1].y, planes_[1].z);
        if (byPos == 0 || byPos == 1) return byPos;
        return localFallbackPlaneIdx_;
    }

    const SimPlane* GetHudPlaneForLocalPlayer(uintptr_t seatedSeatPtr, double pawnX, double pawnY, double pawnZ) const {
        if (planes_.empty()) return nullptr;
        int idx = ResolveActiveLocalPlane(seatedSeatPtr, pawnX, pawnY, pawnZ);
        return &planes_[idx];
    }

    bool IsHudDoorWarningActive(uintptr_t seatedSeatPtr, double pawnX, double pawnY, double pawnZ) const {
        const SimPlane* p = GetHudPlaneForLocalPlayer(seatedSeatPtr, pawnX, pawnY, pawnZ);
        if (!p) return false;
        return (p->visualFlags1 & kFlag1_DoorOpenBit) != 0;
    }

    bool CanPlaneTakeOff(int planeIdx, std::vector<SimStation>& stations) const {
        return AreAllDoorsClosed(planeIdx, stations);
    }

    const SimPlane* GetPlane(int idx) const {
        if (idx < 0 || static_cast<size_t>(idx) >= planes_.size()) return nullptr;
        return &planes_[idx];
    }

private:
    std::vector<SimPlane> planes_;
    std::unordered_map<uintptr_t, int> objToPlane_;
    std::unordered_map<uintptr_t, int> mappedStations_;
    int localFallbackPlaneIdx_ = 0;
};

} // namespace apbu
