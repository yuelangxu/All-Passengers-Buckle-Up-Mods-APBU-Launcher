#pragma once
// Multi-aircraft FleetManager:
// - Independent FlightState + AeroBetEngine + YokeMixer per plane (Plane #1, #2, ...)
// - Side-by-side relative 3D world offsets (wingtip-to-wingtip at takeoff)
// - Fleet Survival: crash of 1 plane does NOT fail run while >= 1 plane survives;
//   evacuates all players on the crashed plane evenly/randomly across survivors.
// - First-Arrival Settlement: ANY surviving plane reaching DestX triggers settlement.

#include <vector>
#include <unordered_map>
#include <algorithm>
#include <random>
#include <cstdint>
#include "aero_bet_engine.hpp"
#include "yoke_mixer.hpp"
#include "multi_plane_isolation.hpp"

namespace apbu {

struct EvacAssignment {
    uintptr_t crewId = 0;
    int fromPlaneIdx = 0;
    int toPlaneIdx = 0;
};

struct CollisionEvent {
    int planeA = 0;
    int planeB = 0;
    double relSpeedMps = 0.0;
    double hullDamage = 0.0;
    double dvSpeedA = 0.0;
    double dvSpeedB = 0.0;
    double dvVsA = 0.0;
    double dvVsB = 0.0;
    bool passThrough = true;
    bool igniteEngineL_A = false;
    bool igniteEngineR_A = false;
    bool igniteEngineL_B = false;
    bool igniteEngineR_B = false;
    bool shatterLeft_A = false;
    bool shatterRight_A = false;
    bool shatterLeft_B = false;
    bool shatterRight_B = false;
};

struct FleetPlane {
    int index = 0;
    uintptr_t actorPtr = 0;
    double baseLateralOffsetM = 0.0; // e.g. 0.0 for Plane #0, +25.5m for Plane #1 (wingtip-to-wingtip)
    bool active = true;
    bool initialized = false;
    bool evacuated = false;
    bool prevAP = false;
    bool wasAirborneLastTick = false;
    bool lowVrAirborneLatched = false;
    float lastAirborneRoll = 0.0f;
    float groundRollPitchDeg = 0.0f;
    float lastBetAltM = 0.0f;
    float lastBetVsMps = 0.0f;
    float lastBetSpeedMps = 0.0f;
    float lastBetPitchDeg = 0.0f;
    float takeoffShakeIntensity = 0.0f;
    double collisionFireGraceUntilL = 0.0;
    double collisionFireGraceUntilR = 0.0;
    int occupantCrewCount = 0;
    FlightState state;
    AeroBetEngine aero;
    YokeMixer mixer;
};

class FleetManager {
public:
    AeroConfig aeroConfig;
    std::mt19937 rng{0xA320F1F7u};

    void Reset() {
        planes_.clear();
        seatToPlane_.clear();
        primaryIdx_ = 0;
        settlementTriggered_ = false;
        settlementWinnerIdx_ = -1;
        allCrashed_ = false;
        lastCollisionSec_ = -10.0;
    }

    int RegisterPlane(uintptr_t actorPtr, double baseLateralOffsetM) {
        for (const auto& p : planes_) {
            if (p.actorPtr == actorPtr && actorPtr != 0) return p.index;
        }
        FleetPlane fp;
        fp.index = static_cast<int>(planes_.size());
        fp.actorPtr = actorPtr;
        fp.baseLateralOffsetM = baseLateralOffsetM;
        fp.state.Y = 0.0f; // Bay-relative displacement (0 when parked); geographic Y = baseLateralOffsetM + state.Y
        fp.state.Fuel = 1.0f;
        fp.state.Hull = 100.0f;
        fp.state.bGear = true;
        fp.state.bPower = true;
        fp.state.bEng0 = true;
        fp.state.bEng1 = true;
        fp.state.DestX = 12000.0f;
        planes_.push_back(std::move(fp));
        return static_cast<int>(planes_.size()) - 1;
    }

    void MapSeatToPlane(uintptr_t seatPtr, int planeIdx) {
        if (seatPtr != 0) seatToPlane_[seatPtr] = planeIdx;
    }

    int FindPlaneForSeat(uintptr_t seatPtr) const {
        auto it = seatToPlane_.find(seatPtr);
        return (it != seatToPlane_.end()) ? it->second : primaryIdx_;
    }

    int FindPlaneByActor(uintptr_t actorPtr) const {
        for (const auto& p : planes_) {
            if (p.actorPtr == actorPtr) return p.index;
        }
        return -1;
    }

    FleetPlane* GetPlane(int idx) {
        if (idx < 0 || idx >= static_cast<int>(planes_.size())) return nullptr;
        return &planes_[idx];
    }

    const FleetPlane* GetPlane(int idx) const {
        if (idx < 0 || idx >= static_cast<int>(planes_.size())) return nullptr;
        return &planes_[idx];
    }

    size_t PlaneCount() const { return planes_.size(); }
    int PrimaryIndex() const { return primaryIdx_; }
    bool IsSettlementTriggered() const { return settlementTriggered_; }
    int SettlementWinner() const { return settlementWinnerIdx_; }
    // The engine ticks the two actors separately. Latch before enqueueing
    // any result, without changing who owns the cockpit or the native plane.
    bool TryLatchArrival(int idx) {
        if (settlementTriggered_) return false;
        auto* p=GetPlane(idx);
        if (!p || !p->active || p->state.bCrashed) return false;
        const auto& f=p->state;
        if (!f.bLanded && !(f.DestX>500.0f && f.X>=f.DestX)) return false;
        settlementWinnerIdx_=idx;
        settlementTriggered_=true;
        return true;
    }
    bool AreAllCrashed() const { return allCrashed_; }

    int SurvivingCount() const {
        int c = 0;
        for (const auto& p : planes_) {
            if (p.active && !p.state.bCrashed) c++;
        }
        return c;
    }

    std::vector<int> SurvivingIndices() const {
        std::vector<int> res;
        for (const auto& p : planes_) {
            if (p.active && !p.state.bCrashed) res.push_back(p.index);
        }
        return res;
    }

    // Deliverable 9: Exact IsValidSurvivor crash rule:
    // Continue day & evacuate crashed-plane players ONLY if another plane has:
    //   !bCrashed && occupantCrewCount >= 1 && (bAirborne || Speed >= 4.0f)
    static bool IsValidSurvivor(const FleetPlane& p) {
        return IsValidSurvivorState(p.active, p.state.bCrashed, p.occupantCrewCount, p.state.bAirborne, p.state.Speed);
    }

    std::vector<int> ValidSurvivorIndices(int excludePlaneIdx = -1) const {
        std::vector<int> res;
        for (const auto& p : planes_) {
            if (p.index == excludePlaneIdx) continue;
            if (IsValidSurvivor(p)) res.push_back(p.index);
        }
        return res;
    }

    int FindValidSurvivor(int excludePlaneIdx) const {
        auto vs = ValidSurvivorIndices(excludePlaneIdx);
        return vs.empty() ? -1 : vs[0];
    }

    void SetOccupantCrewCount(int planeIdx, int count) {
        if (auto* fp = GetPlane(planeIdx)) {
            fp->occupantCrewCount = std::max(0, count);
        }
    }

    // Deliverable 8: Next-Day complete twin state reset (keeps registered actors & baseLateralOffsetM!)
    void ResetForNextDay() {
        primaryIdx_ = 0;
        settlementTriggered_ = false;
        settlementWinnerIdx_ = -1;
        allCrashed_ = false;
        lastCollisionSec_ = -10.0;
        for (auto& p : planes_) {
            p.evacuated = false;
            p.prevAP = false;
            p.wasAirborneLastTick = false;
            p.lowVrAirborneLatched = false;
            p.lastAirborneRoll = 0.0f;
            p.groundRollPitchDeg = 0.0f;
            p.lastBetAltM = 0.0f;
            p.lastBetVsMps = 0.0f;
            p.lastBetSpeedMps = 0.0f;
            p.lastBetPitchDeg = 0.0f;
            p.takeoffShakeIntensity = 0.0f;
            p.collisionFireGraceUntilL = 0.0;
            p.collisionFireGraceUntilR = 0.0;
            p.state = FlightState{};
            p.state.DestX = 0.0f; // wait for the next contract
            p.state.Fuel = 1.0f;
            p.state.Hull = 100.0f;
            p.state.Alt = 0.0f;
            p.state.GLoad = 1.0f;
            p.state.GFeel = 0.0f;
            p.state.bGear = true;
            p.state.bPower = true;
            p.state.bEng0 = true;
            p.state.bEng1 = true;
            p.aero.Reset();
            p.mixer.Clear();
        }
    }

    // Relative position (meters) of plane idx relative to primary plane (for UE world transform)
    void GetRelativeOffsetM(int idx, double& dx, double& dy, double& dz) const {
        if (planes_.empty() || idx < 0 || idx >= static_cast<int>(planes_.size())) {
            dx = dy = dz = 0.0;
            return;
        }
        const auto& base = planes_[primaryIdx_];
        const auto& target = planes_[idx];
        dx = target.state.X - base.state.X;
        dy = (target.baseLateralOffsetM + target.state.Y) - (base.baseLateralOffsetM + base.state.Y);
        dz = target.state.Alt - base.state.Alt;
    }

    // Step all planes independently and evaluate survival & first-arrival settlement
    void StepAll(double dt, double nowSec) {
        for (auto& p : planes_) {
            if (!p.active || p.state.bCrashed || p.state.bLanded) continue;
            auto mix = p.mixer.Compute(nowSec);
            if (mix.activeYokeCount > 0) {
                p.state.YokeX = static_cast<float>(mix.yokeX);
                p.state.YokeY = static_cast<float>(mix.yokeY);
            }
            if (mix.hasDragThrottle) {
                p.state.Throttle = static_cast<float>(mix.dragThrottle);
            } else if (mix.activeTotalCount > 0) {
                p.state.Throttle = static_cast<float>(std::clamp(p.state.Throttle + mix.throttle * dt * 0.55, 0.0, 1.0));
            }
            if (mix.activeTotalCount > 0) {
                p.state.bBoost = mix.bBoost;
            }
            p.aero.Step(p.state, dt, aeroConfig);
        }

        // Check first-arrival settlement (ANY surviving plane reaching destination)
        if (!settlementTriggered_) {
            for (const auto& p : planes_) {
                if (TryLatchArrival(p.index)) {
                    primaryIdx_ = p.index;
                    break;
                }
            }
        }

        // Check survival & promote a surviving plane if primary crashed
        auto surv = SurvivingIndices();
        if (surv.empty() && !planes_.empty()) {
            allCrashed_ = true;
        } else if (!surv.empty()) {
            allCrashed_ = false;
            if (planes_[primaryIdx_].state.bCrashed) {
                primaryIdx_ = surv[0];
            }
        }
    }

    std::vector<CollisionEvent> CheckInterPlaneCollisions(double nowSec) {
        std::vector<CollisionEvent> events;
        if (planes_.size() < 2 || (nowSec - lastCollisionSec_) < 0.6) return events;

        constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;
        for (size_t i = 0; i < planes_.size(); ++i) {
            auto& A = planes_[i];
            if (!A.active || A.state.bCrashed) continue;
            for (size_t j = i + 1; j < planes_.size(); ++j) {
                auto& B = planes_[j];
                if (!B.active || B.state.bCrashed) continue;
                // Only collide when at least one plane is airborne or moving
                if (!A.state.bAirborne && !B.state.bAirborne && A.state.Speed <= 2.0f && B.state.Speed <= 2.0f) continue;

                double dx = static_cast<double>(B.state.X - A.state.X);
                double dy = (B.baseLateralOffsetM + static_cast<double>(B.state.Y))
                          - (A.baseLateralOffsetM + static_cast<double>(A.state.Y));
                double dz = static_cast<double>(B.state.Alt - A.state.Alt);
                if (std::abs(dx) >= 24.0 || std::abs(dy) >= 22.0 || std::abs(dz) >= 6.5) continue;

                double hA = A.state.Heading * kDeg2Rad;
                double hB = B.state.Heading * kDeg2Rad;
                double dvx = B.state.Speed * std::cos(hB) - A.state.Speed * std::cos(hA);
                double dvy = B.state.Speed * std::sin(hB) - A.state.Speed * std::sin(hA);
                double dvz = B.state.VS - A.state.VS;
                double relSpd = std::sqrt(dvx * dvx + dvy * dvy + dvz * dvz);
                if (std::abs(dy) < 18.0 && std::abs(dx) < 16.0) {
                    relSpd = std::max(relSpd, 3.0);
                }

                lastCollisionSec_ = nowSec;
                CollisionEvent ev{};
                ev.planeA = static_cast<int>(i);
                ev.planeB = static_cast<int>(j);
                ev.relSpeedMps = relSpd;
                ev.hullDamage = std::clamp(relSpd * 1.4, 6.0, 45.0);
                ev.passThrough = true;

                A.state.Hull = static_cast<float>(std::max(0.0, static_cast<double>(A.state.Hull) - ev.hullDamage));
                B.state.Hull = static_cast<float>(std::max(0.0, static_cast<double>(B.state.Hull) - ev.hullDamage));
                if (A.state.Hull <= 0.0f) A.state.bCrashed = true;
                if (B.state.Hull <= 0.0f) B.state.bCrashed = true;

                // Deliverable 7: Pass-through overlap with bounded momentum transfer (ZERO violent Y-teleport!)
                // and strict Alt >= 0 clamp so colliding planes NEVER sink underground.
                const double dvSpd = std::clamp((static_cast<double>(B.state.Speed) - static_cast<double>(A.state.Speed)) * 0.25, -18.0, 18.0);
                const double dvVs  = std::clamp((static_cast<double>(B.state.VS)    - static_cast<double>(A.state.VS))    * 0.35, -8.0,   8.0);
                ev.dvSpeedA = +dvSpd;
                ev.dvSpeedB = -dvSpd;
                ev.dvVsA    = +dvVs;
                ev.dvVsB    = -dvVs;

                A.state.Speed = static_cast<float>(std::clamp(static_cast<double>(A.state.Speed) + ev.dvSpeedA, 0.0, 210.0));
                B.state.Speed = static_cast<float>(std::clamp(static_cast<double>(B.state.Speed) + ev.dvSpeedB, 0.0, 210.0));
                A.state.VS    = static_cast<float>(std::clamp(static_cast<double>(A.state.VS)    + ev.dvVsA,   -35.0, 35.0));
                B.state.VS    = static_cast<float>(std::clamp(static_cast<double>(B.state.VS)    + ev.dvVsB,   -35.0, 35.0));
                A.state.Alt   = std::max(0.0f, A.state.Alt);
                B.state.Alt   = std::max(0.0f, B.state.Alt);

                const double signY = (dy >= 0.0) ? 1.0 : -1.0;
                const double rollKick = std::clamp(relSpd * 0.45, 3.0, 16.0);
                const double hdgKick  = std::clamp(relSpd * 0.20, 1.0,  8.0);
                A.state.Roll = static_cast<float>(AeroBetEngine::WrapRollDeg180(A.state.Roll - signY * rollKick));
                B.state.Roll = static_cast<float>(AeroBetEngine::WrapRollDeg180(B.state.Roll + signY * rollKick));
                A.state.Heading = static_cast<float>(std::remainder(static_cast<double>(A.state.Heading) - signY * hdgKick, 360.0));
                B.state.Heading = static_cast<float>(std::remainder(static_cast<double>(B.state.Heading) + signY * hdgKick, 360.0));

                // Engine-nacelle zone overlap ignites engine fire (ATJHazard Kind=0)!
                if (relSpd >= 12.0 && std::abs(dx) < 14.0 && std::abs(dy) >= 3.5 && std::abs(dy) <= 18.0) {
                    if (dy >= 0.0) {
                        A.state.bEngineFireR = true; ev.igniteEngineR_A = true;
                        B.state.bEngineFireL = true; ev.igniteEngineL_B = true;
                    } else {
                        A.state.bEngineFireL = true; ev.igniteEngineL_A = true;
                        B.state.bEngineFireR = true; ev.igniteEngineR_B = true;
                    }
                }

                // Collision reaching fuselage window zone shatters cabin glass panes!
                if (relSpd >= 5.0 && std::abs(dx) < 15.0 && std::abs(dy) < 11.0) {
                    if (dy >= 0.0) {
                        ev.shatterRight_A = true;
                        ev.shatterLeft_B  = true;
                    } else {
                        ev.shatterLeft_A  = true;
                        ev.shatterRight_B = true;
                    }
                }

                events.push_back(ev);
                return events;
            }
        }
        return events;
    }

    // Generate even & random evacuation assignments for players on a crashed plane
    // Returns empty if no surviving plane remains (meaning full fleet failure).
    std::vector<EvacAssignment> PlanEvacuation(int crashedPlaneIdx, const std::vector<uintptr_t>& crewOnPlane) {
        std::vector<EvacAssignment> out;
        auto* cp = GetPlane(crashedPlaneIdx);
        if (!cp || cp->evacuated || !cp->state.bCrashed) return out;

        auto surv = SurvivingIndices();
        if (surv.empty()) return out;

        std::vector<uintptr_t> shuffled = crewOnPlane;
        std::shuffle(shuffled.begin(), shuffled.end(), rng);
        std::shuffle(surv.begin(), surv.end(), rng);

        for (size_t i = 0; i < shuffled.size(); ++i) {
            out.push_back({shuffled[i], crashedPlaneIdx, surv[i % surv.size()]});
        }
        cp->evacuated = true;
        return out;
    }

    // Deliverable 9: Strict IsValidSurvivor evacuation planner
    std::vector<EvacAssignment> PlanEvacuationToValidSurvivors(int crashedPlaneIdx, const std::vector<uintptr_t>& crewOnPlane) {
        std::vector<EvacAssignment> out;
        auto* cp = GetPlane(crashedPlaneIdx);
        if (!cp || cp->evacuated || !cp->state.bCrashed) return out;

        auto surv = ValidSurvivorIndices(crashedPlaneIdx);
        if (surv.empty()) return out;

        std::vector<uintptr_t> shuffled = crewOnPlane;
        std::shuffle(shuffled.begin(), shuffled.end(), rng);
        std::shuffle(surv.begin(), surv.end(), rng);

        for (size_t i = 0; i < shuffled.size(); ++i) {
            out.push_back({shuffled[i], crashedPlaneIdx, surv[i % surv.size()]});
        }
        cp->evacuated = true;
        return out;
    }

private:
    std::vector<FleetPlane> planes_;
    std::unordered_map<uintptr_t, int> seatToPlane_;
    int primaryIdx_ = 0;
    bool settlementTriggered_ = false;
    int settlementWinnerIdx_ = -1;
    bool allCrashed_ = false;
    double lastCollisionSec_ = -10.0;
};

} // namespace apbu
