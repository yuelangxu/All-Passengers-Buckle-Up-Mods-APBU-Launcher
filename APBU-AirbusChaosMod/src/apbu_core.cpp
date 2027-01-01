// APBU_AirbusCore.dll
// Native C++17 core for ALL PASSENGERS BUCKLE UP Demo (TrashJet, UE 5.8)
// Loaded in-process by UE4SS Lua mod (package.loadlib -> luaopen_APBU_AirbusCore).
// Zero dependency on UE4SS internal C++ headers or STL ABI.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "trashjet_build.hpp"
#include <intrin.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "aero_bet_engine.hpp"
#include "yoke_mixer.hpp"
#include "fleet_manager.hpp"
#include "pa_mixer.hpp"
#include "airbus_audio.hpp"
#include "tab_player_overlay.hpp"
#include "tug_trailer_physics.hpp"
#include "ipc_protocol.hpp"
#include "plane_door_sync.hpp"
#include "treadmill_flight_sync.hpp"
#include "world_weather_events.hpp"
#include "multi_plane_isolation.hpp"

namespace {

// Verified TrashJet offsets inside ATJPlane / ATJCrew / ATJStation
constexpr size_t kOff_UObject_Outer       = 0x0020; // UObject::OuterPrivate
constexpr size_t kOff_Actor_Root          = 0x01b8; // AActor::RootComponent
constexpr size_t kOff_Comp_WorldPos       = 0x0210; // USceneComponent::ComponentToWorld.Translation (3 doubles)
constexpr size_t kOff_Crew_Seat           = 0x0e18; // ATJStation*
constexpr size_t kOff_Crew_PilotInput     = 0x0e88; // FVector2D (double x, y)
constexpr size_t kOff_Crew_bLost          = 0x0c58; // uint8_t
constexpr size_t kOff_Station_CartYaw     = 0x02fc; // float (replicated world yaw deg)
constexpr size_t kOff_Station_Kind        = 0x0300; // uint8_t (1=PilotSeat, 2=CopilotSeat, 7=CabinDoor, 8=ExitHatch, 9=Hatch, 10=CargoRamp, 18=Seat, 32=Tug)
constexpr size_t kOff_Station_Side        = 0x0304; // int32_t
constexpr size_t kOff_Station_DoorState   = 0x0308; // uint8_t (1 or 2 = open/moving)
constexpr size_t kOff_Station_TugSpeed    = 0x03a8; // float (cm/s)
constexpr size_t kOff_Station_CartAxlePos = 0x03b8; // FVector (double x, y, z)
constexpr size_t kOff_Station_VisualCartYaw = 0x0430; // float (visual world yaw deg)
constexpr size_t kOff_Hazard_Kind         = 0x02a8; // uint8_t
constexpr size_t kOff_Hazard_Side         = 0x02b0; // int32_t
constexpr size_t kOff_Pax_PState          = 0x0940; // uint8_t (1=Queue, 2=Boarding, 3=Seated)
constexpr size_t kOff_Plane_Flight        = 0x02cc; // FTJFlight (authoritative)
constexpr size_t kOff_Plane_Flags0        = 0x0330; // bAirborne..bEng1
constexpr size_t kOff_Plane_Flags1        = 0x0331; // bStall..bDoorOpen(0x10)..bGpws
constexpr size_t kOff_Plane_BlownWindows  = 0x0334; // uint16_t bitmask (L=0x0155, R=0x02AA)
constexpr size_t kOff_Plane_PatchedWindows= 0x0336; // uint16_t bitmask (duct-tape patched windows)
constexpr size_t kOff_Plane_TerrainAlt    = 0x03a8; // float terrain height under plane (meters, written by ATJPlane::Tick @ 0x4a96bc1)
constexpr size_t kOff_Plane_VisualFlight  = 0x03f8; // FTJFlight (visual/HUD copy populated in ATJPlane::Tick)
constexpr size_t kOff_Plane_VisualFlags0  = 0x045c; // Visual Flags0 (read by HUD @ 0x0499fd0b)
constexpr size_t kOff_Plane_VisualFlags1  = 0x045d; // Visual Flags1 (bit 0x10 = bDoorOpen, read by HUD @ 0x0499fd3d & Objective @ 0x04b6633a)
constexpr size_t kOff_Plane_VisualYoke    = 0x0460; // FVector2D (double x, y) read by ATJStation::Tick
constexpr size_t kOff_Plane_BreachesData  = 0x04e8; // FVector* TArray<FVector> Breaches.Data (stride 0x18, 3 doubles)
constexpr size_t kOff_Plane_BreachesNum   = 0x04f0; // int32_t TArray<FVector> Breaches.Num (read by ComputeWindAndSuction & OutsideWorld)
constexpr size_t kOff_Plane_BreachStrData = 0x04f8; // float* TArray<float> BreachStrengths.Data (parallel to Breaches)
constexpr size_t kOff_Item_Holder         = 0x02e8; // AActor* current holder (nullptr if unheld)
constexpr size_t kOff_Item_ClosetSlot     = 0x02f8; // int32_t tool-closet slot (100..117, -1 if non-closet)
constexpr size_t kOff_Item_ClosetTrans    = 0x0480; // double[3] FTransform::Translation inside ClosetTransform (+0x460..0x4bf)
constexpr size_t kOff_Plane_RampOpen      = 0x051c; // uint8_t (checked by IsPointInsideCabin @ 0x04a8bece)
constexpr size_t kOff_Plane_SuctionStr    = 0x053c; // float smoothed suction intensity read by OutsideWorld @ 0x4bcd2bc
constexpr size_t kOff_Plane_ActivePilot   = 0x0748; // TWeakObjectPtr
constexpr size_t kOff_Plane_YokeX         = 0x0750; // double
constexpr size_t kOff_Plane_YokeY         = 0x0758; // double
constexpr size_t kOff_Plane_Throttle      = 0x0760; // float
constexpr size_t kOff_Plane_LastInputTime = 0x0764; // float
constexpr size_t kOff_Plane_PrevVS        = 0x0798; // float prev vertical speed used by vanilla GFeel @ 0x4a9677e
constexpr size_t kOff_Plane_bBoostHeld    = 0x07d0; // uint8_t
constexpr size_t kOff_Plane_GroundPitchIn = 0x07e4; // float positive S-key pull [0..1] read on ground roll @ 0x4a94d4f
constexpr size_t kOff_Plane_RidgeX        = 0x0824; // float contract RidgeX (meters, read @ 0x4a943b2)
constexpr size_t kOff_Plane_RidgeAlt      = 0x0828; // float contract RidgeAlt (meters, read @ 0x4a943a4)

// Verified vtable slots
constexpr size_t kVtbl_Crew_ServerPilot   = 0x0a48;
constexpr size_t kVtbl_PC_ServerPA        = 0x0fb8;
constexpr size_t kVtbl_Plane_BeginPlay    = 0x0378;
constexpr size_t kVtbl_Plane_Tick         = 0x04f8;
constexpr size_t kVtbl_Station_Tick       = 0x04f8;
constexpr size_t kVtbl_Pax_Tick           = 0x04f8;

// Verified RVAs (from base 0x140000000; resolved dynamically with GetModuleHandleW(nullptr))
constexpr uintptr_t kRva_CheckEngineFire  = 0x04941990; // void*(ATJPlane*, uint8_t kind=0, uint8_t side=0|1)
constexpr uintptr_t kRva_CountHazards     = 0x04941620; // int32_t(UObject* ctx, uint8_t kind)
constexpr uintptr_t kRva_FindHazard       = 0x04941990; // ATJHazard*(UObject* ctx, uint8_t kind, int32_t side)
constexpr uintptr_t kRva_SpawnHazard      = 0x04948e80; // ATJHazard*(UWorld*, uint8_t kind, const double loc[3], int32_t slot, float level)
constexpr uintptr_t kRva_CrewStandUp      = 0x049fa5c0; // void(ATJCrew*)
constexpr uintptr_t kRva_FindStation      = 0x04b18b50; // ATJStation*(UObject* ctx, uint8_t kind, int32_t side)
constexpr uintptr_t kRva_WeakIsValid      = 0x01663d60; // bool(const FWeakObjectPtr*)
constexpr uintptr_t kRva_WeakGet          = 0x01662730; // UObject*(const FWeakObjectPtr*)
constexpr uintptr_t kRva_GetReg           = 0x04a16040; // UTJReg*(UObject* ctx) -> Plane weak ptr at +0xb0
constexpr uintptr_t kRva_GetGameState     = 0x04a47d00; // ATJGameState*(UObject* ctx) -> Plane ptr at +0x400
constexpr uintptr_t kRva_PlaySoundAtLoc   = 0x04a494f0; // void(UObject* ctx, const wchar_t* name, const double loc[3], float vol, float pitch)
constexpr uintptr_t kRva_MultiShake       = 0x04a490b0; // ATJGameState::MultiShake_Implementation(void* gs, float amount)
constexpr uintptr_t kRva_ItemOnRepCloset  = 0x04a53440; // void(ATJItem*)
constexpr uintptr_t kRva_ItemTick         = 0x04a55920; // void(ATJItem*, float dt)
constexpr uintptr_t kRva_RebuildBreaches  = 0x04a9e1f0; // void(ATJPlane*)
constexpr uintptr_t kRva_GetPlane         = 0x04a8b570; // ATJPlane*(UObject* ctx)
constexpr uintptr_t kRva_GetTerrainHeight = 0x04a8b9c0; // float(ATJPlane*, float x, float y, uint8_t* outOnRunway)
constexpr uintptr_t kRva_AreAllDoorsClosed= 0x04a8ab10; // bool(ATJPlane*)
constexpr uintptr_t kRva_UpdateDoorBit    = 0x04a8df20; // void(ATJPlane*, ATJStation*)
constexpr uintptr_t kRva_ZeroPaxGate      = 0x04a94957; // testb %sil,%sil; je +0x152 ("Board passengers first!")
constexpr uintptr_t kRva_IsInCabinXY      = 0x04a8be50; // uint8_t(ATJPlane*, const double pos[3])
constexpr uintptr_t kRva_JoltCabin        = 0x04a8c010; // void(ATJPlane*, const double impulse[3], float shake)
constexpr uintptr_t kRva_IsOutsideAirframe= 0x04a8e040; // uint8_t(ATJPlane*, const double pos[3])
constexpr uintptr_t kRva_RefreshWindows   = 0x04a8e170; // void(ATJPlane*)
constexpr uintptr_t kRva_FindSafeCabinSpot= 0x04a8ede0; // double*(ATJPlane*, double out[3], const double in[3], float r, float hh, void* ign)
constexpr uintptr_t kRva_PlaneTouchdown   = 0x04a9dab0; // void(ATJPlane*)
constexpr uintptr_t kRva_ComputeSuction   = 0x04a9e9e0; // double*(ATJPlane*, double out[3], const double pos[3])
constexpr uintptr_t kRva_HitTestHullLadder= 0x04b16e80; // uint8_t(const double rayOrig[3], const double rayDir[3], float maxDist, float hitR)
constexpr uintptr_t kRva_EvalHullLadder   = 0x04b17760; // double*(double out[3], float s, float offset)
constexpr uintptr_t kRva_ProjectHullLadder= 0x04b1e3f0; // float(const double pos[3], float offset)
constexpr uintptr_t kRva_ApplyTugVisuals  = 0x04b1ea90; // void(ATJStation*)
constexpr uintptr_t kRva_SetLoopVol       = 0x04bd72a0; // void(ATJOutsideWorld*, void* audioComp, float vol, float pitch, float dt)
constexpr size_t kOff_GS_Phase            = 0x0311;     // uint8_t ETJPhase
constexpr size_t kOff_Outside_WindLoop1   = 0x0e38;     // UAudioComponent* wind_loop #1
constexpr size_t kOff_Outside_WindLoop2   = 0x0e40;     // UAudioComponent* wind_loop #2
constexpr size_t kOff_Outside_AlarmMaster = 0x0e60;     // UAudioComponent* alarm_master_loop
constexpr size_t kOff_Outside_AlarmFire   = 0x0e68;     // UAudioComponent* alarm_fire_loop
constexpr size_t kOff_Outside_AlarmStall  = 0x0e70;     // UAudioComponent* alarm_stall_loop
constexpr uintptr_t kRva_InteractHatchSide1 = 0x04b1d48b; // raw UTJReg::Stations loop for Kind 8 Side != 0 -> patch to FindStation(rdi, 8, 0)
constexpr uintptr_t kRva_ComputeObjective   = 0x04b6e990; // uint8_t(ATJGameState*, UWorld*, ATJPlane*) -> reads [r8+0x45d] bit 0x10
constexpr uintptr_t kRva_IsPointInsideCabin = 0x04a8bec0; // uint8_t(ATJPlane*, const double pos[3]) -> vanilla assumes plane at (0,0,0)
constexpr uintptr_t kRva_IsPointOnWing      = 0x04a8bfb0; // uint8_t(ATJPlane*, const double pos[3]) -> vanilla assumes plane at (0,0,0)
constexpr uintptr_t kRva_RampXConst         = 0x098f4438; // double (-1150.0) used in IsPointInsideCabin ramp check
constexpr uintptr_t kRva_HudRangeStart      = 0x04966000; // HUD Draw/helper calls to GetPlane(UWorld*) @ 0x0498c834 & 0x049927e0 and FindHazard @ 0x049a11ab
constexpr uintptr_t kRva_HudRangeEnd        = 0x049af000;
constexpr uintptr_t kRva_CrewRangeStart     = 0x049dc000; // ATJCrew methods (cabin/wing containment checks)
constexpr uintptr_t kRva_CrewRangeEnd       = 0x04a15000;
constexpr uintptr_t kRva_GameModeRangeStart = 0x04a34000; // ATJGameMode global crew checks
constexpr uintptr_t kRva_GameModeRangeEnd   = 0x04a4c000;
constexpr uintptr_t kRva_GameModeTickStart  = 0x04a42c10; // ATJGameMode::Tick Phase 1->2->3 state machine (calls GetPlane @ 0x4a550a6 & 0x4a550be)
constexpr uintptr_t kRva_GameModeTickEnd    = 0x04a43677;
constexpr uintptr_t kRva_PcRangeStart       = 0x049f4d80; // ATJPlayerController camera/audio/UI helpers
constexpr uintptr_t kRva_PcRangeEnd         = 0x049f55af;
constexpr uintptr_t kRva_OutsideRangeStart  = 0x04bb0000; // ATJOutsideWorld::Tick (0x4bc2fc9) & helpers (0x4bce735, 0x4bcf593, 0x4bd3405)
constexpr uintptr_t kRva_OutsideRangeEnd    = 0x04bf0000;
constexpr uintptr_t kRva_GetActorRotation   = 0x025e32b0; // FRotator*(AActor*, double out[3])
constexpr uintptr_t kRva_SetActorLocRot   = 0x025f1040; // uint8_t(AActor*, double loc[3], double rot[3], uint8_t bSweep, void* hit, uint8_t teleport)
constexpr size_t kOff_Reg_PlaneWeak       = 0x00b0;
constexpr size_t kOff_Reg_HazardsData     = 0x00f8; // TArray<FWeakObjectPtr>::Data
constexpr size_t kOff_Reg_HazardsNum      = 0x0100; // TArray<FWeakObjectPtr>::Num
constexpr size_t kOff_Reg_StationsData    = 0x0108; // TArray<FWeakObjectPtr>::Data
constexpr size_t kOff_Reg_StationsNum     = 0x0110; // TArray<FWeakObjectPtr>::Num
constexpr size_t kOff_GS_PlanePtr         = 0x0400;

// Globals
HINSTANCE g_hInst = nullptr;
std::filesystem::path g_modDir;
std::filesystem::path g_ipcDir;
std::filesystem::path g_logPath;
std::mutex g_ipcMu;
std::mutex g_stateMu;
std::mutex g_logMu;
std::atomic<bool> g_running{false};
std::atomic<bool> g_coreInitialized{false};
std::atomic<uintptr_t> g_exeBase{0};
uint64_t g_lastIpcSeq = 0;
std::thread g_ipcThread;

apbu::FleetManager g_fleet;
apbu::CrossPlanePaMixer g_paMixer;
apbu::AirbusAudioMixer g_audio;
apbu::TabFlightSummary g_tabFlight;
apbu::WorldWeatherField g_weatherField;
apbu::PerPlaneEventScheduler g_eventScheduler;
apbu::WeatherSample g_lastWeatherSample[2]{};
std::vector<apbu::WeatherCell3D> g_pendingContractCells;
uint32_t g_activeContractSeed = 0;
double g_activeContractDestX = 12000.0;
double g_activeContractRidgeX = 0.0;
double g_activeContractRidgeAlt = 0.0;
int g_activeContractDanger = 2;

// Config
float g_audioVolume = 0.85f;
bool g_paPreempt = true;

// Hook originals
using FnServerPilot    = void(__fastcall*)(void* crew, void* yokeVec2D, float throttle, uint8_t bBoost);
using FnServerPA       = void(__fastcall*)(void* pc, uint8_t bOn);
using FnPlaneBeginPlay = void(__fastcall*)(void* plane);
using FnPlaneTick      = void(__fastcall*)(void* plane, float dt);
using FnCheckFire      = void*(__fastcall*)(void* plane, uint8_t kind, uint8_t side);
using FnGetObjCtx      = void*(__fastcall*)(void* ctx);
using FnVoidPlane      = void(__fastcall*)(void* plane);
using FnWeakIsValid         = uint8_t(__fastcall*)(const void* weakPtr);
using FnWeakGet             = void*(__fastcall*)(const void* weakPtr);
using FnAreAllDoorsClosed   = uint8_t(__fastcall*)(void* plane);
using FnGetTerrainHeight    = float(__fastcall*)(void* plane, float x, float y, uint8_t* outFlag);
using FnComputeObjective    = uint8_t(__fastcall*)(void* gs, void* world, void* plane);
using FnCrewStandUp         = void(__fastcall*)(void* crew);
using FnFindSafeCabinSpot   = double*(__fastcall*)(void* plane, double* outPos, const double* inPos, float radius, float halfHeight, void* ignoreActor);
using FnPlaneTouchdown      = void(__fastcall*)(void* plane);
using FnRiderAcceleration = double*(__fastcall*)(void*, double*, const double*, uint8_t);
FnRiderAcceleration g_originalRiderAcceleration=nullptr;
using FnJoltCabin           = void(__fastcall*)(void* plane, const double* impulse, float shake);
using FnMultiShake          = void(__fastcall*)(void* gs, float amount);
using FnHitTestHullLadder   = float(__fastcall*)(const double* rayOrigin, const double* rayDir, float maxDist, float hitRadius);
using FnEvalHullLadderPoint = double*(__fastcall*)(double* outPos, float s, float offset);
using FnProjectHullLadder   = float(__fastcall*)(const double* worldPos, float offset);
using FnItemOnRepCloset     = void(__fastcall*)(void* item);
using FnItemTick            = void(__fastcall*)(void* item, float dt);
using FnRebuildBreaches     = void(__fastcall*)(void* plane);
using FnSpawnHazard         = void*(__fastcall*)(void* world, uint8_t kind, const double* loc, int32_t slot, float level);
using FnComputeSuction      = double*(__fastcall*)(void* plane, double* outForce, const double* worldPos);
using FnSetLoopVol          = void(__fastcall*)(void* ow, void* audioComp, float targetVol, float pitch, float dt);
using FnPlaySoundAtLoc      = void(__fastcall*)(void* ctx, const wchar_t* soundName, const double* loc, float vol, float pitch);
using FnStationTick         = void(__fastcall*)(void* station, float dt);
using FnPaxTick        = void(__fastcall*)(void* pax, float dt);
using FnGetActorRot    = void*(__fastcall*)(void* actor, double outRot3[3]);
using FnSetActorLocRot = uint8_t(__fastcall*)(void* actor, const double loc[3], const double rot[3], uint8_t bSweep, void* outHit, uint8_t teleportType);

FnServerPilot    g_origServerPilot    = nullptr;
FnServerPA       g_origServerPA       = nullptr;
FnPlaneBeginPlay g_origPlaneBeginPlay = nullptr;
FnPlaneTick      g_origPlaneTick      = nullptr;
FnStationTick    g_origStationTick    = nullptr;
FnPaxTick        g_origPaxTick        = nullptr;
FnCheckFire      g_fnCheckFire        = nullptr;
FnGetObjCtx      g_fnGetReg           = nullptr;
FnGetObjCtx      g_fnGetGameState     = nullptr;
FnGetObjCtx      g_fnGetPlane         = nullptr;
FnVoidPlane      g_fnRefreshWindows   = nullptr;
FnVoidPlane      g_fnApplyTugVisuals  = nullptr;
FnGetActorRot    g_fnGetActorRotation = nullptr;
FnSetActorLocRot g_fnSetActorLocRot   = nullptr;
FnWeakIsValid         g_fnWeakIsValid          = nullptr;
FnWeakGet             g_fnWeakGet              = nullptr;
FnAreAllDoorsClosed   g_fnAreAllDoorsClosed    = nullptr;
FnGetTerrainHeight    g_fnGetTerrainHeight     = nullptr;
FnComputeObjective    g_origComputeObjective   = nullptr;
FnCrewStandUp         g_origCrewStandUp        = nullptr;
FnFindSafeCabinSpot   g_origFindSafeCabinSpot  = nullptr;
FnPlaneTouchdown      g_origPlaneTouchdown     = nullptr;
FnJoltCabin           g_origJoltCabin          = nullptr;
FnMultiShake          g_origMultiShake         = nullptr;
FnHitTestHullLadder   g_origHitTestHullLadder  = nullptr;
FnEvalHullLadderPoint g_origEvalHullLadder     = nullptr;
FnProjectHullLadder   g_origProjectHullLadder  = nullptr;
FnItemOnRepCloset     g_origItemOnRepCloset    = nullptr;
FnItemTick            g_origItemTick           = nullptr;
FnRebuildBreaches     g_origRebuildBreaches    = nullptr;
FnSpawnHazard         g_origSpawnHazard        = nullptr;
FnComputeSuction      g_origComputeSuction     = nullptr;
FnSetLoopVol          g_origSetLoopVol         = nullptr;
FnPlaySoundAtLoc      g_origPlaySoundAtLoc     = nullptr;
std::atomic<bool> g_stationVtblHooked{false};
std::atomic<bool> g_paxVtblHooked{false};

// Lock-free per-plane runtime snapshots & thread-local re-entrancy guards (NEVER acquire g_stateMu in inline hooks!)
std::atomic<bool>    g_planeLowVrLatched[2]{false, false};
std::atomic<bool>    g_planeAirborneSnap[2]{false, false};
std::atomic<float>   g_planeSpeedSnap[2]{0.0f, 0.0f};
std::atomic<bool>    g_planeDecompressedSnap[2]{false, false};
std::atomic<bool>    g_anyPlaneAirborneSnap{false};
std::atomic<uint8_t> g_gamePhaseSnap{0};
std::atomic<double>  g_lastTakeoffShakeSec{0.0};

thread_local int tls_standUpPlaneIdx = -1;
thread_local int tls_activePaxPlaneIdx = -1;
thread_local int tls_activeItemPlaneIdx = -1;
thread_local int tls_tickingPlaneIdx = -1;
thread_local int tls_joltPlaneIdx = -1;
thread_local int tls_inProjectHullLadder = 0;
thread_local int tls_lastLadderPlaneIdx = -1;

// Lock-free-safe queue for SpawnHazard -> Lua ATTACH_HAZARD (drained by Hook_PlaneTick / IpcWorker)
std::mutex g_hazardAttachMu;
std::vector<std::pair<uintptr_t, int>> g_pendingHazardAttachments;
std::unordered_map<uintptr_t, bool> g_toiletSeatMap;

struct PaxWaypoint { double x = 0.0, y = 0.0, z = 0.0; };
struct PaxRoute {
    int targetPlane = 0; // 0=lobby, 1=Plane#1 arch, 2=Plane#2 cabin
    std::vector<PaxWaypoint> wps;
    size_t idx = 0;
};
std::mutex g_paxRouteMu;
std::unordered_map<uintptr_t, PaxRoute> g_paxRoutes;

struct TugPrevPose {
    double x = 0.0, y = 0.0, z = 0.0;
    double yawDeg = 0.0;
    double cartYawDeg = 0.0;
};
std::mutex g_tugMu;
std::unordered_map<uintptr_t, TugPrevPose> g_tugPrevPoses;

// Lock-free / deadlock-free per-plane isolation state (NEVER lock g_stateMu in inline hooks!)
std::atomic<bool>      g_hostModActive{false};
std::atomic<uintptr_t> g_planeActors[2]{0, 0};
std::atomic<int>       g_planeCount{0};
std::atomic<uintptr_t> g_localPawnPtr{0};
std::atomic<int>       g_localPlaneIdx{0};
std::atomic<int>       g_gmActivePlaneIdx{0};
std::atomic<int>       g_treadmillLocalIdx{0};
std::atomic<bool>      g_hasRemotePlayers{false};
// Protected by g_stateMu. A missing controller for a few frames is not a cabin change.
double g_lastOccupantAt[2] = {-100.0,-100.0};
std::atomic<bool>      g_otherPlaneHidden{false};
std::atomic<double>    g_otherPlaneDistM{0.0};
apbu::Vec3d            g_parkedOriginsCm[2]{};
bool                   g_parkedOriginValid[2]{false, false};
std::mutex             g_mapMu;
std::unordered_map<uintptr_t, int> g_objToPlane;
std::unordered_map<uintptr_t, int> g_mappedStations;
std::unordered_set<uintptr_t>      g_stationAddrs;
std::unordered_set<uintptr_t>      g_planeItems[2];
std::vector<uintptr_t> g_liveCrew;
std::atomic<uintptr_t> g_vtblPlane{0};
std::atomic<uintptr_t> g_vtblStation{0};
std::atomic<uintptr_t> g_vtblCrew{0};
std::atomic<uintptr_t> g_vtblItem{0};
std::atomic<uintptr_t> g_vtblHazard{0};
std::atomic<uintptr_t> g_vtblPax{0};

void** g_crewVtbl = nullptr;
void** g_pcVtbl = nullptr;
void** g_planeVtbl = nullptr;

// Reliable monotonic ACK-driven C++ -> Lua command queue (guarded by g_stateMu)
apbu::ReliableCmdQueue g_pendingCmdQueue;
double g_startTimeSec = 0.0;
std::atomic<double> g_lastPlaneTickSec{0.0};

// Smooth target occupant CG per plane (fed by 5 Hz Lua IPC, blended at tick rate)
struct PendingCgTarget {
    double massKg = 0.0;
    double cgX = 0.0;
    double cgY = 0.0;
    int count = 0;
    bool valid = false;
};
std::array<PendingCgTarget, 8> g_cgTargets{};

double NowSec() {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return duration<double>(steady_clock::now() - t0).count();
}

void LogLine(const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_logMu);
    if (g_logPath.empty()) return;
    std::ofstream f(g_logPath, std::ios::app);
    if (!f.is_open()) return;
    f << "[" << NowSec() << "] " << msg << "\n";
}

bool SafeReadPtr(const void* addr, void*& out) {
    __try {
        out = *reinterpret_cast<void* const*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = nullptr;
        return false;
    }
}

bool SafeReadU64(const void* addr, uint64_t& out) {
    __try {
        std::memcpy(&out, addr, 8);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0;
        return false;
    }
}

bool SafeWriteU64(void* addr, uint64_t val) {
    __try {
        std::memcpy(addr, &val, 8);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* SafeCallGetObj(FnGetObjCtx fn, void* ctx) {
    if (!fn || !ctx) return nullptr;
    __try {
        return fn(ctx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool SafeWeakIsValid(const void* weakPtr) {
    if (!g_fnWeakIsValid || !weakPtr) return false;
    __try {
        return g_fnWeakIsValid(weakPtr) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* SafeWeakGet(const void* weakPtr) {
    if (!g_fnWeakGet || !weakPtr) return nullptr;
    __try {
        return g_fnWeakGet(weakPtr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void* CallOrigGetPlane(void* ctx) {
    if (!ctx || !g_fnGetReg || !g_fnWeakGet) return nullptr;
    void* reg = SafeCallGetObj(g_fnGetReg, ctx);
    if (!reg) return nullptr;
    return SafeWeakGet(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_PlaneWeak);
}

bool SafeReadVtbl(const void* obj, uintptr_t& out) {
    out = 0;
    if (!obj) return false;
    __try {
        out = *reinterpret_cast<const uintptr_t*>(obj);
        return out != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0;
        return false;
    }
}

bool SafeReadU8(const void* addr, uint8_t& out) {
    out = 0;
    if (!addr) return false;
    __try {
        out = *reinterpret_cast<const uint8_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0;
        return false;
    }
}

bool SafeWriteU8(void* addr, uint8_t val) {
    if (!addr) return false;
    __try {
        *reinterpret_cast<uint8_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadI32(const void* addr, int32_t& out) {
    out = 0;
    if (!addr) return false;
    __try {
        std::memcpy(&out, addr, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0;
        return false;
    }
}

bool SafeGetActorWorldPos(const void* actor, double& x, double& y, double& z) {
    x = y = z = 0.0;
    if (!actor) return false;
    __try {
        const uint8_t* root = *reinterpret_cast<const uint8_t* const*>(
            reinterpret_cast<const uint8_t*>(actor) + kOff_Actor_Root);
        if (!root) return false;
        std::memcpy(&x, root + kOff_Comp_WorldPos + 0,  8);
        std::memcpy(&y, root + kOff_Comp_WorldPos + 8,  8);
        std::memcpy(&z, root + kOff_Comp_WorldPos + 16, 8);
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsKnownActorVtbl(uintptr_t vtbl) {
    if (!vtbl) return false;
    return vtbl == g_vtblStation.load(std::memory_order_relaxed)
        || vtbl == g_vtblCrew.load(std::memory_order_relaxed)
        || vtbl == g_vtblItem.load(std::memory_order_relaxed)
        || vtbl == g_vtblHazard.load(std::memory_order_relaxed)
        || vtbl == g_vtblPax.load(std::memory_order_relaxed);
}

int LookupMappedPlane(uintptr_t ptr) {
    if (!ptr) return -1;
    std::lock_guard<std::mutex> lk(g_mapMu);
    auto it = g_objToPlane.find(ptr);
    return (it != g_objToPlane.end()) ? it->second : -1;
}

int ResolvePlaneIdxForActor(void* actor) {
    if (g_planeCount.load(std::memory_order_acquire) <= 1 || !actor) return -1;
    uintptr_t addr = reinterpret_cast<uintptr_t>(actor);
    uintptr_t p0 = g_planeActors[0].load(std::memory_order_acquire);
    uintptr_t p1 = g_planeActors[1].load(std::memory_order_acquire);
    if (addr == p0) return 0;
    if (addr == p1) return 1;

    int mapped = LookupMappedPlane(addr);
    if (mapped == 0 || mapped == 1) return mapped;

    uintptr_t vtbl = 0;
    if (!SafeReadVtbl(actor, vtbl)) return -1;

    if (vtbl == g_vtblCrew.load(std::memory_order_relaxed)) {
        void* seatPtr = nullptr;
        if (SafeReadPtr(reinterpret_cast<uint8_t*>(actor) + kOff_Crew_Seat, seatPtr) && seatPtr) {
            int sm = LookupMappedPlane(reinterpret_cast<uintptr_t>(seatPtr));
            if (sm == 0 || sm == 1) return sm;
            if (p0 && p1) {
                double sx = 0, sy = 0, sz = 0;
                double x0 = 0, y0 = 0, z0 = 0;
                double x1 = 0, y1 = 0, z1 = 0;
                if (SafeGetActorWorldPos(seatPtr, sx, sy, sz) &&
                    SafeGetActorWorldPos(reinterpret_cast<const void*>(p0), x0, y0, z0) &&
                    SafeGetActorWorldPos(reinterpret_cast<const void*>(p1), x1, y1, z1)) {
                    int sp = apbu::ResolvePlaneIdxByPosition(sx, sy, sz, x0, y0, z0, x1, y1, z1);
                    if (sp == 0 || sp == 1) return sp;
                }
            }
        }
    }

    if (IsKnownActorVtbl(vtbl) && p0 && p1) {
        double ax = 0, ay = 0, az = 0;
        double x0 = 0, y0 = 0, z0 = 0;
        double x1 = 0, y1 = 0, z1 = 0;
        if (SafeGetActorWorldPos(actor, ax, ay, az) &&
            SafeGetActorWorldPos(reinterpret_cast<const void*>(p0), x0, y0, z0) &&
            SafeGetActorWorldPos(reinterpret_cast<const void*>(p1), x1, y1, z1)) {
            // Strict radius check for BOTH planes â€” never blindly default out-of-range/unmapped actors to Plane #0!
            return apbu::ResolvePlaneIdxByPosition(ax, ay, az, x0, y0, z0, x1, y1, z1);
        }
    }
    return -1;
}

bool IsReturnAddrInRange(void* retAddr, uintptr_t startRva, uintptr_t endRva) {
    uintptr_t base = g_exeBase.load(std::memory_order_relaxed);
    if (!base || !retAddr) return false;
    uintptr_t addr = reinterpret_cast<uintptr_t>(retAddr);
    if (addr < base) return false;
    uintptr_t rva = addr - base;
    return (rva >= startRva && rva <= endRva);
}

bool IsHudReturnAddress(void* retAddr) {
    return IsReturnAddrInRange(retAddr, kRva_HudRangeStart, kRva_HudRangeEnd);
}

bool IsOutsideWorldReturnAddress(void* retAddr) {
    return IsReturnAddrInRange(retAddr, kRva_OutsideRangeStart, kRva_OutsideRangeEnd);
}

bool IsPcReturnAddress(void* retAddr) {
    return IsReturnAddrInRange(retAddr, kRva_PcRangeStart, kRva_PcRangeEnd);
}

bool IsGameModeTickReturnAddress(void* retAddr) {
    return IsReturnAddrInRange(retAddr, kRva_GameModeTickStart, kRva_GameModeTickEnd);
}

bool IsGlobalContainmentCaller(void* retAddr) {
    return IsReturnAddrInRange(retAddr, kRva_GameModeRangeStart, kRva_GameModeRangeEnd)
        || IsReturnAddrInRange(retAddr, kRva_CrewRangeStart, kRva_CrewRangeEnd)
        || IsReturnAddrInRange(retAddr, kRva_PcRangeStart, kRva_PcRangeEnd)
        || IsReturnAddrInRange(retAddr, kRva_OutsideRangeStart, kRva_OutsideRangeEnd);
}

bool SafeReadVec3d(const void* addr, double& x, double& y, double& z) {
    x = y = z = 0.0;
    if (!addr) return false;
    __try {
        std::memcpy(&x, reinterpret_cast<const uint8_t*>(addr) + 0,  8);
        std::memcpy(&y, reinterpret_cast<const uint8_t*>(addr) + 8,  8);
        std::memcpy(&z, reinterpret_cast<const uint8_t*>(addr) + 16, 8);
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadF64(const void* addr, double& out) {
    out = 0.0;
    if (!addr) return false;
    __try {
        std::memcpy(&out, addr, 8);
        return std::isfinite(out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int ResolveActiveLocalPlaneIdx() {
    if (g_planeCount.load(std::memory_order_acquire) <= 1) return 0;
    uintptr_t pawn = g_localPawnPtr.load(std::memory_order_acquire);
    if (pawn) {
        int pidx = ResolvePlaneIdxForActor(reinterpret_cast<void*>(pawn));
        if (pidx == 0 || pidx == 1) return pidx;
    }
    int fb = g_localPlaneIdx.load(std::memory_order_acquire);
    return (fb == 1) ? 1 : 0;
}

int ResolvePlaneIdxForContext(void* ctx) {
    if (g_planeCount.load(std::memory_order_acquire) <= 1 || !ctx) return -1;
    void* cur = ctx;
    for (int hop = 0; hop < 5 && cur; ++hop) {
        int pidx = ResolvePlaneIdxForActor(cur);
        if (pidx == 0 || pidx == 1) return pidx;
        void* outer = nullptr;
        if (!SafeReadPtr(reinterpret_cast<uint8_t*>(cur) + kOff_UObject_Outer, outer)) break;
        if (outer == cur) break;
        cur = outer;
    }
    return -1;
}

bool IsAirportOnlyStationKind(uint8_t kind) {
    return kind == 23 || kind == 24 || kind == 25 || kind == 26 || kind == 32 || kind == 35;
}

bool SafeReadBytes4(const uint8_t* p, uint8_t out[4]) {
    __try {
        std::memcpy(out, p, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadBytesN(const uint8_t* p, uint8_t* out, size_t n);

bool InstallInlineDetour14(uint8_t* target, const uint8_t sig4[4], void* detour, const char* label) {
    if (!target || !detour) {
        LogLine(std::string(label) + " ok=0 reason=null");
        return false;
    }
    uint8_t actual[4]{};
    if (!SafeReadBytes4(target, actual)) {
        LogLine(std::string(label) + " ok=0 reason=SEH_read");
        return false;
    }
    if (std::memcmp(actual, sig4, 4) != 0) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s ok=0 reason=sig_mismatch bytes=%02X%02X%02X%02X",
                      label, actual[0], actual[1], actual[2], actual[3]);
        LogLine(buf);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(target, 14, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogLine(std::string(label) + " ok=0 reason=VirtualProtect");
        return false;
    }
    uint8_t stub[14];
    stub[0] = 0xFF; stub[1] = 0x25;
    stub[2] = 0x00; stub[3] = 0x00; stub[4] = 0x00; stub[5] = 0x00;
    uint64_t dst = reinterpret_cast<uint64_t>(detour);
    std::memcpy(stub + 6, &dst, 8);
    std::memcpy(target, stub, 14);
    VirtualProtect(target, 14, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 14);
    LogLine(std::string(label) + " ok=1");
    return true;
}

// Clean non-RIP-relative trampoline detour: verifies exact `stealLen` prologue bytes (>= 14),
// copies `copyOffset..stealLen` into an RWX trampoline + absolute jump back to `target + stealLen`,
// and overwrites `target` with a 14-byte jump + NOP pad.
bool InstallTrampolineDetour(
    uint8_t* target,
    const uint8_t* expected,
    size_t stealLen,
    size_t copyOffset,
    void* detour,
    void** origTrampOut,
    const char* label)
{
    if (!target || !expected || !detour || !origTrampOut || stealLen < 14 || copyOffset >= stealLen || stealLen > 32) {
        LogLine(std::string(label) + " ok=0 reason=bad_args");
        return false;
    }
    uint8_t actual[32]{};
    if (!SafeReadBytesN(target, actual, stealLen)) {
        LogLine(std::string(label) + " ok=0 reason=SEH_read");
        return false;
    }
    if (std::memcmp(actual, expected, stealLen) != 0) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "%s ok=0 reason=sig_mismatch bytes=%02X%02X%02X%02X%02X%02X%02X%02X",
                      label, actual[0], actual[1], actual[2], actual[3], actual[4], actual[5], actual[6], actual[7]);
        LogLine(buf);
        return false;
    }
    auto* tramp = reinterpret_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) {
        LogLine(std::string(label) + " ok=0 reason=VirtualAlloc");
        return false;
    }
    const size_t copied = stealLen - copyOffset;
    std::memcpy(tramp, expected + copyOffset, copied);
    tramp[copied + 0] = 0xFF; tramp[copied + 1] = 0x25;
    tramp[copied + 2] = 0x00; tramp[copied + 3] = 0x00; tramp[copied + 4] = 0x00; tramp[copied + 5] = 0x00;
    uint64_t resumeAddr = reinterpret_cast<uint64_t>(target + stealLen);
    std::memcpy(tramp + copied + 6, &resumeAddr, 8);
    FlushInstructionCache(GetCurrentProcess(), tramp, copied + 14);
    *origTrampOut = tramp;

    DWORD oldProt = 0;
    if (!VirtualProtect(target, stealLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogLine(std::string(label) + " ok=0 reason=VirtualProtect");
        return false;
    }
    uint8_t stub[32];
    std::memset(stub, 0x90, stealLen);
    stub[0] = 0xFF; stub[1] = 0x25;
    stub[2] = 0x00; stub[3] = 0x00; stub[4] = 0x00; stub[5] = 0x00;
    uint64_t dst = reinterpret_cast<uint64_t>(detour);
    std::memcpy(stub + 6, &dst, 8);
    std::memcpy(target, stub, stealLen);
    VirtualProtect(target, stealLen, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, stealLen);
    LogLine(std::string(label) + " ok=1");
    return true;
}

bool SafeReadWStringBuf(const wchar_t* src, wchar_t* dst, size_t maxChars, size_t& outLen) {
    outLen = 0;
    if (!src || !dst || maxChars == 0) return false;
    __try {
        for (size_t i = 0; i < maxChars; ++i) {
            wchar_t ch = src[i];
            if (ch == L'\0') break;
            dst[outLen++] = ch;
        }
        return outLen > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outLen = 0;
        return false;
    }
}

bool SafeReadWString(const wchar_t* src, std::wstring& out, size_t maxChars = 64) {
    out.clear();
    wchar_t buf[65]{};
    size_t cap = std::min<size_t>(maxChars, 64);
    size_t len = 0;
    if (!SafeReadWStringBuf(src, buf, cap, len)) return false;
    out.assign(buf, len);
    return true;
}

bool SafeReadU16(const void* addr, uint16_t& out) {
    out = 0;
    if (!addr) return false;
    __try {
        std::memcpy(&out, addr, 2);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0;
        return false;
    }
}

bool SafeWriteU16(void* addr, uint16_t val) {
    if (!addr) return false;
    __try {
        std::memcpy(addr, &val, 2);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteI32(void* addr, int32_t val) {
    if (!addr) return false;
    __try {
        std::memcpy(addr, &val, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsMappedToiletSeat(uintptr_t seatAddr) {
    if (!seatAddr) return false;
    std::lock_guard<std::mutex> lk(g_mapMu);
    auto it = g_toiletSeatMap.find(seatAddr);
    return (it != g_toiletSeatMap.end() && it->second);
}

bool SafeGetPlaneOriginsSnapshot(apbu::Vec3d outOrigins[2], int& outCount) {
    outCount = g_planeCount.load(std::memory_order_acquire);
    if (outCount <= 0) return false;
    for (int i = 0; i < std::min(outCount, 2); ++i) {
        uintptr_t pa = g_planeActors[i].load(std::memory_order_acquire);
        if (!pa || !SafeGetActorWorldPos(reinterpret_cast<const void*>(pa), outOrigins[i].x, outOrigins[i].y, outOrigins[i].z)) {
            return false;
        }
    }
    return true;
}

int CountHazardsForPlaneSafe(void* ctxOrPlane, uint8_t kind, int wantPlane) {
    if (!ctxOrPlane || !g_fnGetReg) return 0;
    void* reg = SafeCallGetObj(g_fnGetReg, ctxOrPlane);
    if (!reg) return 0;
    void* dataPtr = nullptr;
    int32_t num = 0;
    if (!SafeReadPtr(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_HazardsData, dataPtr) || !dataPtr) return 0;
    if (!SafeReadI32(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_HazardsNum, num) || num <= 0 || num > 4096) return 0;
    auto* arr = reinterpret_cast<uint8_t*>(dataPtr);
    int cnt = 0;
    for (int32_t i = 0; i < num; ++i) {
        void* weak = arr + static_cast<size_t>(i) * 8;
        if (!SafeWeakIsValid(weak)) continue;
        void* hz = SafeWeakGet(weak);
        if (!hz) continue;
        uint8_t k = 255;
        if (!SafeReadU8(reinterpret_cast<uint8_t*>(hz) + kOff_Hazard_Kind, k) || k != kind) continue;
        if (wantPlane >= 0 && ResolvePlaneIdxForActor(hz) != wantPlane) continue;
        cnt++;
    }
    return cnt;
}

bool IsPlaneDecompressedLive(void* plane, int planeIdx) {
    if (!plane) return false;
    uint8_t f0 = 0, f1 = 0;
    uint16_t blown = 0;
    if (!SafeReadU8(reinterpret_cast<const uint8_t*>(plane) + kOff_Plane_Flags0, f0)) return false;
    SafeReadU8(reinterpret_cast<const uint8_t*>(plane) + kOff_Plane_Flags1, f1);
    SafeReadU16(reinterpret_cast<const uint8_t*>(plane) + kOff_Plane_BlownWindows, blown);
    const bool airborne = (f0 & 0x01) != 0;
    const bool doorOpen = (f1 & 0x10) != 0;
    const int breachCount = (g_planeCount.load(std::memory_order_acquire) > 1 && (planeIdx == 0 || planeIdx == 1))
        ? CountHazardsForPlaneSafe(plane, 2, planeIdx)
        : CountHazardsForPlaneSafe(plane, 2, -1);
    return apbu::IsPlaneDecompressed(airborne, doorOpen, blown, breachCount);
}

bool SafeReadF32(const void* addr, float& out) {
    out = 0.0f;
    if (!addr) return false;
    __try {
        std::memcpy(&out, addr, 4);
        return std::isfinite(out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0.0f;
        return false;
    }
}

bool SafeWriteF32(void* addr, float val) {
    if (!addr) return false;
    __try {
        std::memcpy(addr, &val, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteVec3d(void* addr, double x, double y, double z) {
    if (!addr) return false;
    __try {
        double v[3] = {x, y, z};
        std::memcpy(addr, v, 24);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeGetActorYawDeg(void* actor, double& yawDeg) {
    yawDeg = 0.0;
    if (!actor || !g_fnGetActorRotation) return false;
    __try {
        double rot[3] = {0.0, 0.0, 0.0};
        g_fnGetActorRotation(actor, rot);
        yawDeg = rot[1];
        return std::isfinite(yawDeg);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void SafeCallVoid(FnVoidPlane fn, void* obj) {
    if (!fn || !obj) return;
    __try {
        fn(obj);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool SafeSetActorLocRot(void* actor, double x, double y, double z, double yawDeg, bool bTeleport = true) {
    if (!actor || !g_fnSetActorLocRot) return false;
    __try {
        double loc[3] = {x, y, z};
        double rot[3] = {0.0, yawDeg, 0.0};
        return g_fnSetActorLocRot(actor, loc, rot, 0, nullptr, bTeleport ? 1 : 0) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSetActorLocKeepRot(void* actor, double x, double y, double z, bool bTeleport = true) {
    if (!actor || !g_fnSetActorLocRot || !g_fnGetActorRotation) return false;
    __try {
        double loc[3] = {x, y, z};
        double rot[3] = {0.0, 0.0, 0.0};
        g_fnGetActorRotation(actor, rot);
        return g_fnSetActorLocRot(actor, loc, rot, 0, nullptr, bTeleport ? 1 : 0) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeGetActorWorldPos(const void* actor, double& x, double& y, double& z);
bool SafeWriteVec3d(void* addr, double x, double y, double z);
bool SafeReadI32(const void* addr, int32_t& out);
bool IsPlaneDecompressedLive(void* plane, int planeIdx);
bool SafeGetPlaneOriginsSnapshot(apbu::Vec3d outOrigins[2], int& outCount);

// Shift all unheld ATJItems belonging to `planeIdx` rigidly with their owning plane during 60 FPS treadmill moves!
// Also updates ClosetTransform.Translation (+0x480) on closet items (ClosetSlot != -1) so vanilla ATJItem::Tick
// never snaps Plane #2's tools back to Plane #1 (Y=0)!
void ShiftPlaneItemsByDelta(int planeIdx, double dx, double dy, double dz) {
    if (planeIdx != 0 && planeIdx != 1) return;
    if (!apbu::ShouldShiftItemWithTreadmill(false, dx, dy, dz)) return;

    std::vector<uintptr_t> snapshot;
    {
        std::lock_guard<std::mutex> mlk(g_mapMu);
        snapshot.reserve(g_planeItems[planeIdx].size());
        for (uintptr_t p : g_planeItems[planeIdx]) {
            snapshot.push_back(p);
        }
    }
    const uintptr_t expectedItemVtbl = g_vtblItem.load(std::memory_order_acquire);
    for (uintptr_t itemAddr : snapshot) {
        if (!itemAddr) continue;
        void* item = reinterpret_cast<void*>(itemAddr);
        uintptr_t vtbl = 0;
        if (!SafeReadVtbl(item, vtbl)) continue;
        if (expectedItemVtbl != 0 && vtbl != expectedItemVtbl) continue;

        void* holder = nullptr;
        SafeReadPtr(reinterpret_cast<const uint8_t*>(item) + kOff_Item_Holder, holder);
        if (holder != nullptr) continue; // Held by a player -> follows the player naturally!

        int32_t closetSlot = -1;
        SafeReadI32(reinterpret_cast<const uint8_t*>(item) + kOff_Item_ClosetSlot, closetSlot);
        if (apbu::IsValidClosetSlot(closetSlot)) {
            double cx = 0.0, cy = 0.0, cz = 0.0;
            if (SafeReadVec3d(reinterpret_cast<const uint8_t*>(item) + kOff_Item_ClosetTrans, cx, cy, cz)) {
                apbu::Vec3d ct{cx, cy, cz};
                apbu::ShiftClosetTranslation(ct, {dx, dy, dz});
                SafeWriteVec3d(reinterpret_cast<uint8_t*>(item) + kOff_Item_ClosetTrans, ct.x, ct.y, ct.z);
            }
        }

        double ix = 0.0, iy = 0.0, iz = 0.0;
        if (SafeGetActorWorldPos(item, ix, iy, iz)) {
            SafeSetActorLocKeepRot(item, ix + dx, iy + dy, iz + dz, true);
        }
    }
}

void __fastcall Hook_PassengerTick(void* pax, float dt) {
    if (!g_hostModActive.load(std::memory_order_acquire) || !pax) {
        if (g_origPaxTick) g_origPaxTick(pax, dt);
        return;
    }

    uintptr_t key = reinterpret_cast<uintptr_t>(pax);
    PaxWaypoint wp{};
    bool hasRoute = false;
    {
        std::lock_guard<std::mutex> lk(g_paxRouteMu);
        auto it = g_paxRoutes.find(key);
        if (it != g_paxRoutes.end() && it->second.idx < it->second.wps.size()) {
            wp = it->second.wps[it->second.idx];
            hasRoute = true;
        }
    }

    if (!hasRoute) {
        // Deliverable 10: Strict per-plane passenger isolation â€” pin Hook_GetPlane to THIS passenger's plane
        // throughout ATJPassenger::Tick so parked Plane #1 NPCs NEVER read flying Plane #2's flight state!
        int prevPaxPlane = tls_activePaxPlaneIdx;
        if (g_planeCount.load(std::memory_order_acquire) > 1) {
            int pIdx = ResolvePlaneIdxForActor(pax);
            if (pIdx == 0 || pIdx == 1) {
                tls_activePaxPlaneIdx = pIdx;
            }
        }
        if (g_origPaxTick) g_origPaxTick(pax, dt);
        tls_activePaxPlaneIdx = prevPaxPlane;
        return;
    }

    // Active apron route: step smoothly at 60 FPS and DO NOT call g_origPaxTick (zero twitching!)
    double cx = 0.0, cy = 0.0, cz = 0.0;
    if (!SafeGetActorWorldPos(pax, cx, cy, cz)) return;

    double dx = wp.x - cx;
    double dy = wp.y - cy;
    double dz = wp.z - cz;
    double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    double stepCm = 240.0 * static_cast<double>(std::clamp(dt, 0.001f, 0.05f));

    double nx = wp.x, ny = wp.y, nz = wp.z;
    double yawDeg = std::atan2(dy, dx) * (180.0 / 3.14159265358979323846);
    bool reached = (dist <= std::max(stepCm, 30.0));
    if (!reached) {
        double inv = stepCm / dist;
        nx = cx + dx * inv;
        ny = cy + dy * inv;
        nz = cz + dz * inv;
    }
    SafeSetActorLocRot(pax, nx, ny, nz, yawDeg);

    if (reached) {
        bool finished = false;
        int targetPlane = 0;
        {
            std::lock_guard<std::mutex> lk(g_paxRouteMu);
            auto it = g_paxRoutes.find(key);
            if (it != g_paxRoutes.end()) {
                it->second.idx++;
                if (it->second.idx >= it->second.wps.size()) {
                    finished = true;
                    targetPlane = it->second.targetPlane;
                    g_paxRoutes.erase(it);
                }
            }
        }
        if (finished) {
            if (targetPlane == 0) {
                SafeWriteU8(reinterpret_cast<uint8_t*>(pax) + kOff_Pax_PState, 1); // Queue back in lobby
            } else if (targetPlane == 2) {
                std::lock_guard<std::mutex> mlk(g_mapMu);
                g_objToPlane[key] = 1;
            } else if (targetPlane == 1) {
                std::lock_guard<std::mutex> mlk(g_mapMu);
                g_objToPlane[key] = 0;
            }
        }
    }
}

void __fastcall Hook_StationTick(void* station, float dt) {
    if (!g_hostModActive.load(std::memory_order_acquire) || !station) {
        if (g_origStationTick) g_origStationTick(station, dt);
        return;
    }
    uint8_t kind = 0;
    if (!SafeReadU8(reinterpret_cast<uint8_t*>(station) + kOff_Station_Kind, kind) || kind != 32) {
        if (g_origStationTick) g_origStationTick(station, dt);
        return;
    }

    float prevCartYawF = 0.0f;
    SafeReadF32(reinterpret_cast<uint8_t*>(station) + kOff_Station_CartYaw, prevCartYawF);

    if (g_origStationTick) {
        g_origStationTick(station, dt);
    }

    double curX = 0.0, curY = 0.0, curZ = 0.0, curYaw = 0.0;
    if (!SafeGetActorWorldPos(station, curX, curY, curZ) || !SafeGetActorYawDeg(station, curYaw)) {
        return;
    }

    uintptr_t key = reinterpret_cast<uintptr_t>(station);
    TugPrevPose prev{};
    bool hasPrev = false;
    {
        std::lock_guard<std::mutex> lk(g_tugMu);
        auto it = g_tugPrevPoses.find(key);
        if (it != g_tugPrevPoses.end()) {
            prev = it->second;
            double ddx = curX - prev.x;
            double ddy = curY - prev.y;
            if ((ddx * ddx + ddy * ddy) < (500.0 * 500.0)) {
                hasPrev = true;
            }
        }
        if (!hasPrev) {
            float curCartYawF = prevCartYawF;
            SafeReadF32(reinterpret_cast<uint8_t*>(station) + kOff_Station_CartYaw, curCartYawF);
            g_tugPrevPoses[key] = {curX, curY, curZ, curYaw, static_cast<double>(curCartYawF)};
            return;
        }
    }

    auto res = apbu::TugTrailerPhysics::StepNoSlip(
        prev.x, prev.y, prev.yawDeg,
        curX, curY, curZ, curYaw,
        prev.cartYawDeg);

    {
        std::lock_guard<std::mutex> lk(g_tugMu);
        g_tugPrevPoses[key] = {curX, curY, curZ, curYaw, res.cartYawDeg};
    }

    auto* sb = reinterpret_cast<uint8_t*>(station);
    SafeWriteF32(sb + kOff_Station_CartYaw, static_cast<float>(res.cartYawDeg));
    SafeWriteF32(sb + kOff_Station_VisualCartYaw, static_cast<float>(res.cartYawDeg));
    SafeWriteVec3d(sb + kOff_Station_CartAxlePos, res.axleX, res.axleY, res.axleZ);
    SafeCallVoid(g_fnApplyTugVisuals, station);
}

bool PatchVtableSlot(void** vtbl, size_t byteOffset, void* detour, void** origOut);

void TryInstallStationTickHook() {
    if (g_stationVtblHooked.load(std::memory_order_acquire)) return;
    uintptr_t v = g_vtblStation.load(std::memory_order_acquire);
    if (!v) return;
    if (!g_stationVtblHooked.exchange(true)) {
        auto** vtbl = reinterpret_cast<void**>(v);
        if (PatchVtableSlot(vtbl, kVtbl_Station_Tick, reinterpret_cast<void*>(&Hook_StationTick), reinterpret_cast<void**>(&g_origStationTick))) {
            LogLine("HOOKED ATJStation::Tick (ETS2 non-holonomic tug trailer physics)");
        } else {
            g_stationVtblHooked.store(false, std::memory_order_release);
        }
    }
}

void TryInstallPaxTickHook() {
    if (g_paxVtblHooked.load(std::memory_order_acquire)) return;
    uintptr_t v = g_vtblPax.load(std::memory_order_acquire);
    if (!v) return;
    if (!g_paxVtblHooked.exchange(true)) {
        auto** vtbl = reinterpret_cast<void**>(v);
        if (PatchVtableSlot(vtbl, kVtbl_Pax_Tick, reinterpret_cast<void*>(&Hook_PassengerTick), reinterpret_cast<void**>(&g_origPaxTick))) {
            LogLine("HOOKED ATJPassenger::Tick (60 FPS smooth apron routing)");
        } else {
            g_paxVtblHooked.store(false, std::memory_order_release);
        }
    }
}

uint8_t __fastcall Hook_IsPointInsideCabin(void* plane, const double* pos);

void* __fastcall Hook_GetPlane(void* ctx) {
    if (g_hostModActive.load(std::memory_order_acquire) &&
        g_planeCount.load(std::memory_order_acquire) > 1 && ctx) {
        // A vanilla client has just one WorldRoot. Use the same primary
        // reference for scenery on the listen server, independently of the
        // ship supplying the host's instruments and controls.
        if (IsOutsideWorldReturnAddress(_ReturnAddress())) {
            const int reference=g_hasRemotePlayers.load(std::memory_order_acquire) ?
                0 : g_treadmillLocalIdx.load(std::memory_order_acquire);
            auto primary = g_planeActors[reference==1 ? 1 : 0].load(std::memory_order_acquire);
            if (primary) return reinterpret_cast<void*>(primary);
        }
        // Deliverable 2 & 10: Respect thread-local pins during ATJCrew::StandUp (after Seat cleared)
        // and ATJPassenger::Tick (strict per-plane passenger flight-state isolation)!
        int pidx = -1;
        if (tls_standUpPlaneIdx == 0 || tls_standUpPlaneIdx == 1) {
            pidx = tls_standUpPlaneIdx;
        } else if (tls_activePaxPlaneIdx == 0 || tls_activePaxPlaneIdx == 1) {
            pidx = tls_activePaxPlaneIdx;
        } else if (tls_activeItemPlaneIdx == 0 || tls_activeItemPlaneIdx == 1) {
            pidx = tls_activeItemPlaneIdx;
        } else if (tls_tickingPlaneIdx == 0 || tls_tickingPlaneIdx == 1) {
            pidx = tls_tickingPlaneIdx;
        }
        if (pidx == -1) {
            pidx = ResolvePlaneIdxForContext(ctx);
        }
        if (pidx == -1) {
            void* ret = _ReturnAddress();
            if (IsHudReturnAddress(ret) || IsOutsideWorldReturnAddress(ret) || IsPcReturnAddress(ret)) {
                // HUD (0x49927e0), ATJOutsideWorld::Tick (0x4bc2fc9), and ATJPlayerController follow local player's active plane!
                pidx = ResolveActiveLocalPlaneIdx();
            } else if (IsGameModeTickReturnAddress(ret)) {
                // ATJGameMode::Tick (0x4a550a6 / 0x4a550be) drives Phase 1->2->3 from the actively rolling/flying plane!
                pidx = g_gmActivePlaneIdx.load(std::memory_order_acquire);
            }
        }
        if (pidx == 0 || pidx == 1) {
            uintptr_t p = g_planeActors[pidx].load(std::memory_order_acquire);
            if (p) return reinterpret_cast<void*>(p);
        }
    }
    return CallOrigGetPlane(ctx);
}

uint8_t __fastcall Hook_IsInCabinXY(void* plane, const double* pos) {
    double wx = 0.0, wy = 0.0, wz = 0.0;
    if (!SafeReadVec3d(pos, wx, wy, wz)) return 0;

    auto testOnePlane = [&](void* pl, bool subtractPos) -> bool {
        double px = 0.0, py = 0.0, pz = 0.0;
        if (subtractPos) {
            if (!pl || !SafeGetActorWorldPos(pl, px, py, pz)) return false;
        }
        double yaw=0.0;
        if (subtractPos && !SafeGetActorYawDeg(pl,yaw)) return false;
        auto q=apbu::CabinFrame({px,py,pz},yaw).local({wx,wy,wz});
        return apbu::IsLocalPointInCabinXY(q.x, q.y);
    };

    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1) {
        return testOnePlane(plane, false) ? 1 : 0;
    }
    if (testOnePlane(plane, true)) return 1;
    if (IsGlobalContainmentCaller(_ReturnAddress())) {
        for (int i = 0; i < 2; ++i) {
            uintptr_t pa = g_planeActors[i].load(std::memory_order_acquire);
            if (pa && reinterpret_cast<void*>(pa) != plane && testOnePlane(reinterpret_cast<void*>(pa), true)) {
                return 1;
            }
        }
    }
    return 0;
}

uint8_t __fastcall Hook_IsOutsideOnAirframe(void* plane, const double* pos) {
    double wx = 0.0, wy = 0.0, wz = 0.0;
    if (!SafeReadVec3d(pos, wx, wy, wz)) return 0;

    double rampXConst = -1150.0;
    uintptr_t base = g_exeBase.load(std::memory_order_relaxed);
    if (base) {
        double liveConst = -1150.0;
        if (SafeReadF64(reinterpret_cast<const void*>(base + kRva_RampXConst), liveConst)) {
            rampXConst = liveConst;
        }
    }

    auto testOnePlane = [&](void* pl, bool subtractPos) -> bool {
        if (!pl) return false;
        uint8_t rampOpen = 0;
        SafeReadU8(reinterpret_cast<const uint8_t*>(pl) + kOff_Plane_RampOpen, rampOpen);
        double px = 0.0, py = 0.0, pz = 0.0;
        if (subtractPos) {
            if (!SafeGetActorWorldPos(pl, px, py, pz)) return false;
        }
        double yaw=0.0;
        if (subtractPos && !SafeGetActorYawDeg(pl,yaw)) return false;
        auto q=apbu::CabinFrame({px,py,pz},yaw).local({wx,wy,wz});
        return apbu::IsLocalPointOutsideOnAirframe(q.x, q.y, q.z, rampOpen != 0, rampXConst);
    };

    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1) {
        return testOnePlane(plane, false) ? 1 : 0;
    }
    if (testOnePlane(plane, true)) return 1;
    if (IsGlobalContainmentCaller(_ReturnAddress())) {
        for (int i = 0; i < 2; ++i) {
            uintptr_t pa = g_planeActors[i].load(std::memory_order_acquire);
            if (pa && reinterpret_cast<void*>(pa) != plane && testOnePlane(reinterpret_cast<void*>(pa), true)) {
                return 1;
            }
        }
    }
    return 0;
}

double* __fastcall Hook_FindSafeCabinSpot(
    void* plane, double* outPos, const double* inPos, float radius, float halfHeight, void* ignoreActor)
{
    if (!g_origFindSafeCabinSpot) return outPos;
    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1 || !plane || !outPos || !inPos) {
        return g_origFindSafeCabinSpot(plane, outPos, inPos, radius, halfHeight, ignoreActor);
    }
    const int planeIdx = ResolvePlaneIdxForActor(plane);
    if (planeIdx == 1) {
        // NEVER shift Plane #2's inPos into Plane #1's world space for UWorld::OverlapBlockingTestByChannel!
        // Clamp directly to Plane #2's safe cabin interior in Plane #2's own world coordinates.
        double px = 0.0, py = 0.0, pz = 0.0;
        double ix = 0.0, iy = 0.0, iz = 0.0;
        if (SafeGetActorWorldPos(plane, px, py, pz) && SafeReadVec3d(inPos, ix, iy, iz)) {
            double yaw=0.0;
            SafeGetActorYawDeg(plane,yaw);
            const apbu::CabinFrame frame({px,py,pz},yaw);
            auto in=frame.local({ix,iy,iz});
            const auto out=frame.world({std::clamp(in.x,-1080.0,1180.0),
                std::clamp(in.y,-155.0,155.0),std::clamp(in.z,80.0,185.0)});
            SafeWriteVec3d(outPos,out.x,out.y,out.z);
            return outPos;
        }
    }
    return g_origFindSafeCabinSpot(plane, outPos, inPos, radius, halfHeight, ignoreActor);
}

// Deliverable 2: Frame-0 clean plane-local ATJCrew::StandUp (ZERO 1-frame blink to Plane #1!)
void __fastcall Hook_CrewStandUp(void* crew) {
    if (!g_origCrewStandUp) return;
    if (!g_hostModActive.load(std::memory_order_acquire) || !crew) {
        g_origCrewStandUp(crew);
        return;
    }

    void* seatPtr = nullptr;
    uint8_t seatKind = 0;
    int ownerIdx = -1;
    bool isToilet = false;
    apbu::Vec3d seatPos{};
    apbu::Vec3d planePos{};
    bool hasCoords = false;
    double crewYaw = 0.0;
    SafeGetActorYawDeg(crew, crewYaw);

    if (SafeReadPtr(reinterpret_cast<uint8_t*>(crew) + kOff_Crew_Seat, seatPtr) && seatPtr) {
        SafeReadU8(reinterpret_cast<uint8_t*>(seatPtr) + kOff_Station_Kind, seatKind);
        isToilet = IsMappedToiletSeat(reinterpret_cast<uintptr_t>(seatPtr));
        if (g_planeCount.load(std::memory_order_acquire) > 1) {
            ownerIdx = ResolvePlaneIdxForActor(seatPtr);
        } else {
            ownerIdx = 0;
        }
        if (ownerIdx == 0 || ownerIdx == 1) {
            uintptr_t pa = g_planeActors[ownerIdx].load(std::memory_order_acquire);
            if (pa &&
                SafeGetActorWorldPos(seatPtr, seatPos.x, seatPos.y, seatPos.z) &&
                SafeGetActorWorldPos(reinterpret_cast<const void*>(pa), planePos.x, planePos.y, planePos.z)) {
                hasCoords = true;
            }
        }
    }

    int prevPin = tls_standUpPlaneIdx;
    if (ownerIdx == 0 || ownerIdx == 1) {
        tls_standUpPlaneIdx = ownerIdx;
    }
    g_origCrewStandUp(crew);
    tls_standUpPlaneIdx = prevPin;

    // Immediately land the player at exact plane-local exit position on Frame 0 (zero blink, bTeleport=true!)
    if (hasCoords && (seatKind == 1u || seatKind == 2u || seatKind == 18u)) {
        double yaw=0.0;
        const auto pa=g_planeActors[ownerIdx].load(std::memory_order_acquire);
        if (pa) SafeGetActorYawDeg(reinterpret_cast<void*>(pa),yaw);
        const auto exitPos=apbu::ComputeStandUpExitPos(seatPos,planePos,seatKind,isToilet,yaw);
        SafeSetActorLocRot(crew, exitPos.x, exitPos.y, exitPos.z, crewYaw, true);
    }
}

// Deliverable 3: Suppress false vanilla ATJPlane::Touchdown reset below 60 m/s once low-Vr liftoff latched!
void __fastcall Hook_PlaneTouchdown(void* plane) {
    if (!g_origPlaneTouchdown) return;
    if (g_hostModActive.load(std::memory_order_acquire) && plane) {
        int idx = ResolvePlaneIdxForActor(plane);
        if (idx != 0 && idx != 1) {
            uintptr_t pa = reinterpret_cast<uintptr_t>(plane);
            if (pa == g_planeActors[0].load(std::memory_order_acquire)) idx = 0;
            else if (pa == g_planeActors[1].load(std::memory_order_acquire)) idx = 1;
        }
        if ((idx == 0 || idx == 1) && g_planeLowVrLatched[idx].load(std::memory_order_acquire)) {
            const uint8_t* b = reinterpret_cast<const uint8_t*>(plane);
            const uint8_t* F = b + kOff_Plane_Flight;
            float x = 0.0f, alt = 0.0f, pitch = 0.0f, spd = 0.0f, vs = 0.0f, destX = 12000.0f;
            uint8_t f1 = 0;
            SafeReadF32(F + 0x00, x);
            SafeReadF32(F + 0x08, alt);
            SafeReadF32(F + 0x18, pitch);
            SafeReadF32(F + 0x20, spd);
            SafeReadF32(F + 0x24, vs);
            SafeReadF32(F + 0x50, destX);
            SafeReadU8(b + kOff_Plane_Flags1, f1);
            const bool crashed = (f1 & 0x02) != 0;
            const bool landed  = (f1 & 0x04) != 0;
            if (apbu::ShouldSuppressVanillaTouchdownBelow60(true, crashed, landed, spd, alt, vs, pitch, x, destX)) {
                return;
            }
        }
    }
    g_origPlaneTouchdown(plane);
}

// Deliverable 3: Eliminate vanilla random ground-roll cockpit hop & isolate cabin jolts per plane!
void __fastcall Hook_JoltCabin(void* plane, const double* impulse, float shake) {
    if (!g_origJoltCabin) return;
    int srcIdx = -1;
    if (g_hostModActive.load(std::memory_order_acquire) && plane) {
        uint8_t f0 = 0;
        SafeReadU8(reinterpret_cast<const uint8_t*>(plane) + kOff_Plane_Flags0, f0);
        const bool airborne = (f0 & 0x01) != 0;
        if (!airborne) {
            // Suppress vanilla's harsh 0x4aa0366 runway random vertical bounce impulses completely!
            return;
        }
        srcIdx = (g_planeCount.load(std::memory_order_acquire) > 1) ? ResolvePlaneIdxForActor(plane) : 0;
        if (g_planeCount.load(std::memory_order_acquire) > 1) {
            int locIdx = ResolveActiveLocalPlaneIdx();
            if (srcIdx != -1 && srcIdx != locIdx) {
                shake = 0.0f;
            }
        }
    }
    int prevJolt = tls_joltPlaneIdx;
    tls_joltPlaneIdx = srcIdx;
    g_origJoltCabin(plane, impulse, shake);
    tls_joltPlaneIdx = prevJolt;
}

// Deliverable 3: Verified ATJGameState::MultiShake_Implementation (0x04a490b0) â€” isolates camera shake per plane
// and applies smooth (Speed/60)^2 takeoff rumble ONLY to the local player's active plane!
void __fastcall Hook_MultiShake(void* gs, float amount) {
    if (!g_origMultiShake) return;
    if (g_hostModActive.load(std::memory_order_acquire)) {
        const int srcIdx = (tls_joltPlaneIdx == 0 || tls_joltPlaneIdx == 1)
            ? tls_joltPlaneIdx
            : tls_tickingPlaneIdx;
        if (srcIdx == 0 || srcIdx == 1) {
            const int locIdx = ResolveActiveLocalPlaneIdx();
            const bool locAirborne = (locIdx == 0 || locIdx == 1) ? g_planeAirborneSnap[locIdx].load(std::memory_order_acquire) : false;
            const float locSpeed   = (locIdx == 0 || locIdx == 1) ? g_planeSpeedSnap[locIdx].load(std::memory_order_acquire) : 0.0f;
            if (!apbu::ShouldApplyPlaneShakeToLocalPlayer(srcIdx, locIdx, locAirborne, locSpeed)) {
                return;
            }
            if (!locAirborne) {
                const float maxTakeoff = apbu::ComputeTakeoffShakeIntensity(locSpeed, 0.0f, false);
                if (maxTakeoff <= 0.002f) return;
                amount = std::min(amount, maxTakeoff);
            }
        }
    }
    g_origMultiShake(gs, amount);
}

// Fix4B Remediation: ATJItem::OnRep_ClosetSlot (0x04a53440) writes Plane #1 world ClosetTransform (+0x480)!
// Translate ClosetTransform AND item position to the owning plane's live origin so Plane #2 tools populate
// Plane #2's rack instead of doubling onto Plane #1's shelf!
void __fastcall Hook_ItemOnRepClosetSlot(void* item) {
    if (!g_origItemOnRepCloset) return;
    g_origItemOnRepCloset(item);
    if (!g_hostModActive.load(std::memory_order_acquire) || !item) return;

    const int ownerIdx = (g_planeCount.load(std::memory_order_acquire) > 1)
        ? ResolvePlaneIdxForActor(item)
        : 0;
    if (ownerIdx != 0 && ownerIdx != 1) return;

    const uintptr_t pa = g_planeActors[ownerIdx].load(std::memory_order_acquire);
    if (!pa) return;
    double px = 0.0, py = 0.0, pz = 0.0;
    if (!SafeGetActorWorldPos(reinterpret_cast<const void*>(pa), px, py, pz)) return;
    if (std::abs(px) < 0.1 && std::abs(py) < 0.1 && std::abs(pz) < 0.1) return;

    int32_t closetSlot = -1;
    SafeReadI32(reinterpret_cast<const uint8_t*>(item) + kOff_Item_ClosetSlot, closetSlot);
    if (!apbu::IsValidClosetSlot(closetSlot)) return;

    double tx = 0.0, ty = 0.0, tz = 0.0;
    if (SafeReadVec3d(reinterpret_cast<const uint8_t*>(item) + kOff_Item_ClosetTrans, tx, ty, tz)) {
        // Only translate if vanilla wrote Plane #1-origin coords (|ty| < 500 cm)
        if (std::abs(ty) < 500.0) {
            apbu::Vec3d ct{tx, ty, tz};
            apbu::ShiftClosetTranslation(ct, {px, py, pz});
            SafeWriteVec3d(reinterpret_cast<uint8_t*>(item) + kOff_Item_ClosetTrans, ct.x, ct.y, ct.z);
            SafeSetActorLocKeepRot(item, ct.x, ct.y, ct.z, true);
        }
    }
}

// Fix4B Remediation: Pin tls_activeItemPlaneIdx throughout ATJItem::Tick so GetPlane/SpawnHazard route to owning plane!
void __fastcall Hook_ItemTick(void* item, float dt) {
    if (!g_origItemTick) return;
    int prevItemPlane = tls_activeItemPlaneIdx;
    if (g_hostModActive.load(std::memory_order_acquire) &&
        g_planeCount.load(std::memory_order_acquire) > 1 && item) {
        int ownerIdx = LookupMappedPlane(reinterpret_cast<uintptr_t>(item));
        if (ownerIdx == 0 || ownerIdx == 1) {
            tls_activeItemPlaneIdx = ownerIdx;
        }
    }
    g_origItemTick(item, dt);
    tls_activeItemPlaneIdx = prevItemPlane;
}

// Deliverable 11: Detour ATJPlane::RebuildBreaches (0x04a9e1f0) to stop cross-plane breach injection inside
// g_origPlaneTick and translate Plane #2's TArray<FVector> Breaches (+0x4e8, stride 0x18) to Plane #2 coords!
void __fastcall Hook_RebuildBreaches(void* plane) {
    if (!g_origRebuildBreaches) return;
    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1 || !plane) {
        g_origRebuildBreaches(plane);
        return;
    }
    const int thisIdx = ResolvePlaneIdxForActor(plane);
    if (thisIdx != 0 && thisIdx != 1) {
        g_origRebuildBreaches(plane);
        return;
    }
    if (!IsPlaneDecompressedLive(plane, thisIdx)) {
        auto* pb = reinterpret_cast<uint8_t*>(plane);
        SafeWriteI32(pb + kOff_Plane_BreachesNum, 0);
        SafeWriteF32(pb + kOff_Plane_SuctionStr, 0.0f);
        return;
    }
    int prevTick = tls_tickingPlaneIdx;
    tls_tickingPlaneIdx = thisIdx;
    g_origRebuildBreaches(plane);
    tls_tickingPlaneIdx = prevTick;

    // Strictly filter & compact Breaches (+0x4e8, stride 0x18) and parallel BreachStrengths (+0x4f0)
    // to retain ONLY openings near THIS plane's live origin (zero cross-plane suction even when BOTH planes decompress!)
    {
        double myX = 0.0, myY = 0.0, myZ = 0.0;
        if (SafeGetActorWorldPos(plane, myX, myY, myZ)) {
            const apbu::Vec3d myOrig{myX, myY, myZ};
            void* dataPtr = nullptr;
            void* strPtr = nullptr;
            int32_t num = 0;
            auto* pb = reinterpret_cast<uint8_t*>(plane);
            if (SafeReadPtr(pb + kOff_Plane_BreachesData, dataPtr) && dataPtr &&
                SafeReadI32(pb + kOff_Plane_BreachesNum, num) && num > 0 && num <= 256) {
                SafeReadPtr(pb + kOff_Plane_BreachStrData, strPtr);
                auto* elems = reinterpret_cast<uint8_t*>(dataPtr);
                auto* strs  = reinterpret_cast<float*>(strPtr);
                int32_t writeIdx = 0;
                for (int32_t i = 0; i < num; ++i) {
                    double bx = 0.0, by = 0.0, bz = 0.0;
                    if (SafeReadVec3d(elems + static_cast<size_t>(i) * 0x18, bx, by, bz) &&
                        apbu::IsBreachNearPlaneOrigin({bx, by, bz}, myOrig)) {
                        if (writeIdx != i) {
                            SafeWriteVec3d(elems + static_cast<size_t>(writeIdx) * 0x18, bx, by, bz);
                            if (strs) {
                                float sv = 1.0f;
                                if (SafeReadF32(strs + i, sv)) {
                                    SafeWriteF32(strs + writeIdx, sv);
                                }
                            }
                        }
                        writeIdx++;
                    }
                }
                SafeWriteI32(pb + kOff_Plane_BreachesNum, writeIdx);
            }
        }
    }
}

// Deliverable 4: Plane-local HullLadder (Kind == 34) geometry translation for Plane #2 [E] prompt & climbing!
// Verified binary ABI: returns `float` in XMM0 (s >= 0.0f on hit, -1.0f on miss), NOT uint8_t!
float __fastcall Hook_HitTestHullLadder(const double* rayOrigin, const double* rayDir, float maxDist, float hitRadius) {
    if (!g_origHitTestHullLadder) return -1.0f;
    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1 || !rayOrigin || !rayDir) {
        return g_origHitTestHullLadder(rayOrigin, rayDir, maxDist, hitRadius);
    }
    apbu::Vec3d origins[2]{};
    int cnt = 0;
    double ox = 0.0, oy = 0.0, oz = 0.0;
    if (!SafeGetPlaneOriginsSnapshot(origins, cnt) || !SafeReadVec3d(rayOrigin, ox, oy, oz)) {
        return g_origHitTestHullLadder(rayOrigin, rayDir, maxDist, hitRadius);
    }
    int pidx = apbu::SelectHullLadderPlaneIdx({ox, oy, oz}, origins, cnt);
    tls_lastLadderPlaneIdx = pidx;
    apbu::Vec3d localOrig = apbu::WorldToHullLadderLocal({ox, oy, oz}, origins[pidx]);
    double lArr[3] = { localOrig.x, localOrig.y, localOrig.z };
    return g_origHitTestHullLadder(lArr, rayDir, maxDist, hitRadius);
}

float __fastcall Hook_ProjectPointOntoHullLadder(const double* worldPos, float offset) {
    if (!g_origProjectHullLadder) return 0.0f;
    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1 || !worldPos) {
        return g_origProjectHullLadder(worldPos, offset);
    }
    apbu::Vec3d origins[2]{};
    int cnt = 0;
    double wx = 0.0, wy = 0.0, wz = 0.0;
    if (!SafeGetPlaneOriginsSnapshot(origins, cnt) || !SafeReadVec3d(worldPos, wx, wy, wz)) {
        return g_origProjectHullLadder(worldPos, offset);
    }
    int pidx = apbu::SelectHullLadderPlaneIdx({wx, wy, wz}, origins, cnt);
    tls_lastLadderPlaneIdx = pidx;
    apbu::Vec3d localPos = apbu::WorldToHullLadderLocal({wx, wy, wz}, origins[pidx]);
    double lArr[3] = { localPos.x, localPos.y, localPos.z };
    tls_inProjectHullLadder++;
    float res = g_origProjectHullLadder(lArr, offset);
    tls_inProjectHullLadder--;
    return res;
}

double* __fastcall Hook_EvalHullLadderPoint(double* outPos, float s, float offset) {
    if (!g_origEvalHullLadder) return outPos;
    double* ret = g_origEvalHullLadder(outPos, s, offset);
    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1 ||
        tls_inProjectHullLadder > 0 || !ret) {
        return ret;
    }
    apbu::Vec3d origins[2]{};
    int cnt = 0;
    if (!SafeGetPlaneOriginsSnapshot(origins, cnt)) return ret;
    int pidx = (tls_lastLadderPlaneIdx == 0 || tls_lastLadderPlaneIdx == 1)
        ? tls_lastLadderPlaneIdx
        : ResolveActiveLocalPlaneIdx();
    if (pidx < 0 || pidx >= cnt) pidx = 0;
    double lx = 0.0, ly = 0.0, lz = 0.0;
    if (SafeReadVec3d(ret, lx, ly, lz)) {
        apbu::Vec3d worldOut = apbu::HullLadderLocalToWorld({lx, ly, lz}, origins[pidx]);
        SafeWriteVec3d(ret, worldOut.x, worldOut.y, worldOut.z);
    }
    return ret;
}

// Deliverable 10: Intercept ALL 7 native ATJHazard spawns (incl. Vomit=4 & Puddle/Coffee=3 from ATJItem::Splash!)
void* __fastcall Hook_SpawnHazard(void* world, uint8_t kind, const double* loc, int32_t slot, float level) {
    if (!g_origSpawnHazard) return nullptr;
    int ownerIdx = -1;
    double shiftedLoc[3] = {0.0, 0.0, 0.0};
    const double* callLoc = loc;

    if (g_hostModActive.load(std::memory_order_acquire)) {
        if (tls_activePaxPlaneIdx == 0 || tls_activePaxPlaneIdx == 1) {
            ownerIdx = tls_activePaxPlaneIdx;
        } else if (tls_tickingPlaneIdx == 0 || tls_tickingPlaneIdx == 1) {
            ownerIdx = tls_tickingPlaneIdx;
        } else if (tls_activeItemPlaneIdx == 0 || tls_activeItemPlaneIdx == 1) {
            ownerIdx = tls_activeItemPlaneIdx;
        } else if (g_planeCount.load(std::memory_order_acquire) > 1 && loc) {
            apbu::Vec3d origins[2]{};
            int cnt = 0;
            double lx = 0.0, ly = 0.0, lz = 0.0;
            if (SafeGetPlaneOriginsSnapshot(origins, cnt) && cnt >= 2 && SafeReadVec3d(loc, lx, ly, lz)) {
                ownerIdx = apbu::ResolvePlaneIdxByPosition(
                    lx, ly, lz, origins[0].x, origins[0].y, origins[0].z, origins[1].x, origins[1].y, origins[1].z);
            }
        } else if (g_planeCount.load(std::memory_order_acquire) == 1) {
            ownerIdx = 0;
        }
        // Parked plane passengers MUST NEVER vomit from the other flying plane!
        if (kind == 4u && (ownerIdx == 0 || ownerIdx == 1)) {
            if (!g_planeAirborneSnap[ownerIdx].load(std::memory_order_acquire) &&
                g_planeSpeedSnap[ownerIdx].load(std::memory_order_acquire) < 2.0f) {
                return nullptr;
            }
        }
        // Translate Plane #1-local hazard coords (Ice/Overflow/Vomit) to Plane #2 when ownerIdx == 1
        // without EVER subtracting a receded treadmill Plane #1 position!
        if (ownerIdx == 1 && loc && g_planeCount.load(std::memory_order_acquire) > 1) {
            apbu::Vec3d origins[2]{};
            int cnt = 0;
            double lx = 0.0, ly = 0.0, lz = 0.0;
            if (SafeGetPlaneOriginsSnapshot(origins, cnt) && cnt >= 2 && SafeReadVec3d(loc, lx, ly, lz)) {
                const apbu::Vec3d tr = apbu::TranslatePlane2HazardLoc({lx, ly, lz}, origins[0], origins[1]);
                shiftedLoc[0] = tr.x;
                shiftedLoc[1] = tr.y;
                shiftedLoc[2] = tr.z;
                callLoc = shiftedLoc;
            }
        }
    }

    void* hz = g_origSpawnHazard(world, kind, callLoc, slot, level);
    if (hz && g_hostModActive.load(std::memory_order_acquire) && (ownerIdx == 0 || ownerIdx == 1)) {
        uintptr_t hzAddr = reinterpret_cast<uintptr_t>(hz);
        {
            std::lock_guard<std::mutex> mlk(g_mapMu);
            g_objToPlane[hzAddr] = ownerIdx;
        }
        {
            std::lock_guard<std::mutex> hlk(g_hazardAttachMu);
            if (g_pendingHazardAttachments.size() < 64) {
                g_pendingHazardAttachments.emplace_back(hzAddr, ownerIdx);
            }
        }
    }
    return hz;
}

// Deliverable 10/11/12: Per-plane CountHazards(ctx, kind) isolation (prevents cross-plane fire/breach counts!)
int32_t __fastcall Hook_CountHazards(void* ctx, uint8_t kind) {
    int wantPlane = -1;
    if (g_hostModActive.load(std::memory_order_acquire) &&
        g_planeCount.load(std::memory_order_acquire) > 1) {
        wantPlane = ResolvePlaneIdxForContext(ctx);
        if (wantPlane == -1) {
            void* ret = _ReturnAddress();
            if (IsHudReturnAddress(ret) || IsOutsideWorldReturnAddress(ret) || IsPcReturnAddress(ret)) {
                wantPlane = ResolveActiveLocalPlaneIdx();
            }
        }
    }
    return CountHazardsForPlaneSafe(ctx, kind, wantPlane);
}

// Deliverable 11: Strict per-plane decompression suction physics isolation!
double* __fastcall Hook_ComputeWindAndSuction(void* plane, double* outForce, const double* worldPos) {
    if (!g_origComputeSuction) return outForce;
    if (g_hostModActive.load(std::memory_order_acquire) && plane && outForce && worldPos) {
        const int planeCnt = g_planeCount.load(std::memory_order_acquire);
        const int thisIdx = (planeCnt > 1) ? ResolvePlaneIdxForActor(plane) : 0;
        int posIdx = thisIdx;
        if (planeCnt > 1) {
            apbu::Vec3d origins[2]{};
            int cnt = 0;
            double wx = 0.0, wy = 0.0, wz = 0.0;
            if (SafeGetPlaneOriginsSnapshot(origins, cnt) && cnt >= 2 && SafeReadVec3d(worldPos, wx, wy, wz)) {
                posIdx = apbu::ResolvePlaneIdxByPosition(
                    wx, wy, wz, origins[0].x, origins[0].y, origins[0].z, origins[1].x, origins[1].y, origins[1].z);
            }
        }
        const bool insideCabin = (Hook_IsPointInsideCabin(plane, worldPos) != 0);
        const bool decomp = IsPlaneDecompressedLive(plane, thisIdx);
        if (!apbu::ShouldApplySuctionForce(thisIdx, posIdx, insideCabin, decomp)) {
            SafeWriteVec3d(outForce, 0.0, 0.0, 0.0);
            return outForce;
        }
    }
    return g_origComputeSuction(plane, outForce, worldPos);
}

// Deliverables 8, 11, 12: Per-plane wind/alarm audio isolation & silencing outside flight!
void __fastcall Hook_SetLoopVol(void* ow, void* audioComp, float targetVol, float pitch, float dt) {
    if (!audioComp || !g_origSetLoopVol) return;
    if (g_hostModActive.load(std::memory_order_acquire) && ow) {
        const auto* ob = reinterpret_cast<const uint8_t*>(ow);
        void* wind1 = nullptr; void* wind2 = nullptr;
        void* almMaster = nullptr; void* almFire = nullptr; void* almStall = nullptr;
        SafeReadPtr(ob + kOff_Outside_WindLoop1,   wind1);
        SafeReadPtr(ob + kOff_Outside_WindLoop2,   wind2);
        SafeReadPtr(ob + kOff_Outside_AlarmMaster, almMaster);
        SafeReadPtr(ob + kOff_Outside_AlarmFire,   almFire);
        SafeReadPtr(ob + kOff_Outside_AlarmStall,  almStall);

        const bool isWind  = (audioComp == wind1 || audioComp == wind2);
        const bool isAlarm = (audioComp == almMaster || audioComp == almFire || audioComp == almStall);

        // Deliverable 12: Silence vanilla uncapped alarm_fire_loop so our 38%-volume 2-play Airbus CRC is authoritative!
        if (audioComp == almFire) {
            targetVol = 0.0f;
        }
        // Deliverable 8: Silence all vanilla alarms & wind loops when not airborne or in Boarding/Results/GameOver!
        const uint8_t phaseNow = g_gamePhaseSnap.load(std::memory_order_acquire);
        const bool anyAirNow   = g_anyPlaneAirborneSnap.load(std::memory_order_acquire);
        if ((isAlarm || isWind) && apbu::ShouldSilenceWarningsForPhase(phaseNow, anyAirNow)) {
            targetVol = 0.0f;
        } else if (isWind) {
            // Deliverable 11: Sealed local plane has ZERO wind/decompression audio even if the other plane has open doors/breaches!
            const int locIdx = ResolveActiveLocalPlaneIdx();
            const bool locAir = (locIdx == 0 || locIdx == 1) ? g_planeAirborneSnap[locIdx].load(std::memory_order_acquire) : false;
            const bool locDec = (locIdx == 0 || locIdx == 1) ? g_planeDecompressedSnap[locIdx].load(std::memory_order_acquire) : false;
            bool locOutside = false;
            uintptr_t pawn = g_localPawnPtr.load(std::memory_order_acquire);
            uintptr_t locPlane = (locIdx == 0 || locIdx == 1) ? g_planeActors[locIdx].load(std::memory_order_acquire) : 0;
            if (pawn && locPlane) {
                double px = 0.0, py = 0.0, pz = 0.0;
                if (SafeGetActorWorldPos(reinterpret_cast<const void*>(pawn), px, py, pz)) {
                    double pArr[3] = { px, py, pz };
                    locOutside = (Hook_IsPointInsideCabin(reinterpret_cast<void*>(locPlane), pArr) == 0);
                }
            }
            if (!apbu::ShouldPlayDecompressionWindAudio(locDec, locOutside, locAir)) {
                targetVol = 0.0f;
            }
        }
    }
    g_origSetLoopVol(ow, audioComp, targetVol, pitch, dt);
}

// Deliverable 11: Isolate 3D spatial breach/door-rush/suction one-shots (k_door_rush, c06_breach, suction_loop) per plane!
void __fastcall Hook_PlaySoundAtLoc(void* ctx, const wchar_t* soundName, const double* loc, float vol, float pitch) {
    if (!ctx || !g_origPlaySoundAtLoc) return;
    if (g_hostModActive.load(std::memory_order_acquire) &&
        g_planeCount.load(std::memory_order_acquire) > 1 && soundName) {
        std::wstring sName;
        if (SafeReadWString(soundName, sName) && apbu::IsBreachOrWindSoundName(sName)) {
            int srcIdx = ResolvePlaneIdxForContext(ctx);
            if (srcIdx == -1 && loc) {
                apbu::Vec3d origins[2]{};
                int cnt = 0;
                double sx = 0.0, sy = 0.0, sz = 0.0;
                if (SafeGetPlaneOriginsSnapshot(origins, cnt) && cnt >= 2 && SafeReadVec3d(loc, sx, sy, sz)) {
                    srcIdx = apbu::ResolvePlaneIdxByPosition(
                        sx, sy, sz, origins[0].x, origins[0].y, origins[0].z, origins[1].x, origins[1].y, origins[1].z);
                }
            }
            if (srcIdx != -1 && srcIdx != ResolveActiveLocalPlaneIdx()) {
                return; // Sealed local plane hears ZERO k_door_rush / c06_breach / suction_loop from the other plane!
            }
        }
    }
    g_origPlaySoundAtLoc(ctx, soundName, loc, vol, pitch);
}

uint8_t __fastcall Hook_IsPointInsideCabin(void* plane, const double* pos) {
    double wx = 0.0, wy = 0.0, wz = 0.0;
    if (!SafeReadVec3d(pos, wx, wy, wz)) return 0;

    double rampXConst = -1150.0;
    uintptr_t base = g_exeBase.load(std::memory_order_relaxed);
    if (base) {
        double liveConst = -1150.0;
        if (SafeReadF64(reinterpret_cast<const void*>(base + kRva_RampXConst), liveConst)) {
            rampXConst = liveConst;
        }
    }

    auto testOnePlane = [&](void* pl, bool subtractPos) -> bool {
        if (!pl) return false;
        uint8_t rampOpen = 0;
        SafeReadU8(reinterpret_cast<const uint8_t*>(pl) + kOff_Plane_RampOpen, rampOpen);
        double px = 0.0, py = 0.0, pz = 0.0;
        if (subtractPos) {
            if (!SafeGetActorWorldPos(pl, px, py, pz)) return false;
        }
        double yaw=0.0;
        if (subtractPos && !SafeGetActorYawDeg(pl,yaw)) return false;
        auto q=apbu::CabinFrame({px,py,pz},yaw).local({wx,wy,wz});
        return apbu::IsLocalPointInsideCabin(q.x, q.y, q.z, rampOpen != 0, rampXConst);
    };

    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1) {
        return testOnePlane(plane, false) ? 1 : 0;
    }

    if (testOnePlane(plane, true)) return 1;
    if (IsGlobalContainmentCaller(_ReturnAddress())) {
        for (int i = 0; i < 2; ++i) {
            uintptr_t pa = g_planeActors[i].load(std::memory_order_acquire);
            if (pa && reinterpret_cast<void*>(pa) != plane && testOnePlane(reinterpret_cast<void*>(pa), true)) {
                return 1;
            }
        }
    }
    return 0;
}

uint8_t __fastcall Hook_IsPointOnWing(void* plane, const double* pos) {
    double wx = 0.0, wy = 0.0, wz = 0.0;
    if (!SafeReadVec3d(pos, wx, wy, wz)) return 0;

    auto testOnePlane = [&](void* pl, bool subtractPos) -> bool {
        double px = 0.0, py = 0.0, pz = 0.0;
        if (subtractPos) {
            if (!pl || !SafeGetActorWorldPos(pl, px, py, pz)) return false;
        }
        double yaw=0.0;
        if (subtractPos && !SafeGetActorYawDeg(pl,yaw)) return false;
        auto q=apbu::CabinFrame({px,py,pz},yaw).local({wx,wy,wz});
        return apbu::IsLocalPointOnWing(q.x, q.y, q.z);
    };

    if (!g_hostModActive.load(std::memory_order_acquire) ||
        g_planeCount.load(std::memory_order_acquire) <= 1) {
        return testOnePlane(plane, false) ? 1 : 0;
    }

    if (testOnePlane(plane, true)) return 1;
    if (IsGlobalContainmentCaller(_ReturnAddress())) {
        for (int i = 0; i < 2; ++i) {
            uintptr_t pa = g_planeActors[i].load(std::memory_order_acquire);
            if (pa && reinterpret_cast<void*>(pa) != plane && testOnePlane(reinterpret_cast<void*>(pa), true)) {
                return 1;
            }
        }
    }
    return 0;
}

void* __fastcall Hook_FindStation(void* ctx, uint8_t kind, int32_t side) {
    void* reg = SafeCallGetObj(g_fnGetReg, ctx);
    if (!reg) return nullptr;
    void* dataPtr = nullptr;
    int32_t num = 0;
    if (!SafeReadPtr(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_StationsData, dataPtr) || !dataPtr) return nullptr;
    if (!SafeReadI32(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_StationsNum, num) || num <= 0 || num > 4096) return nullptr;

    int wantPlane = -1;
    if (g_hostModActive.load(std::memory_order_acquire) &&
        g_planeCount.load(std::memory_order_acquire) > 1 && !IsAirportOnlyStationKind(kind)) {
        if (tls_standUpPlaneIdx == 0 || tls_standUpPlaneIdx == 1) {
            wantPlane = tls_standUpPlaneIdx;
        } else if (tls_activePaxPlaneIdx == 0 || tls_activePaxPlaneIdx == 1) {
            wantPlane = tls_activePaxPlaneIdx;
        } else {
            wantPlane = ResolvePlaneIdxForContext(ctx);
        }
    }

    auto* arr = reinterpret_cast<uint8_t*>(dataPtr);
    for (int32_t i = 0; i < num; ++i) {
        void* weak = arr + static_cast<size_t>(i) * 8;
        if (!SafeWeakIsValid(weak)) continue;
        void* st = SafeWeakGet(weak);
        if (!st) continue;
        // Auto-capture ATJStation vtable on first valid station so spatial fallback works even before CAPTURE_VTBL
        if (g_vtblStation.load(std::memory_order_relaxed) == 0) {
            uintptr_t sv = 0;
            if (SafeReadVtbl(st, sv)) g_vtblStation.store(sv, std::memory_order_release);
        }
        uint8_t k = 0;
        if (!SafeReadU8(reinterpret_cast<uint8_t*>(st) + kOff_Station_Kind, k) || k != kind) continue;
        if (side >= 0) {
            int32_t s = -1;
            if (!SafeReadI32(reinterpret_cast<uint8_t*>(st) + kOff_Station_Side, s) || s != side) continue;
        }
        if (wantPlane >= 0) {
            // Strict per-plane match: unmapped/out-of-range stations (-1) NEVER cross-match the other plane!
            if (ResolvePlaneIdxForActor(st) != wantPlane) continue;
        }
        if (kind == 34u && (wantPlane == 0 || wantPlane == 1)) {
            tls_lastLadderPlaneIdx = wantPlane;
        }
        return st;
    }
    return nullptr;
}

void* __fastcall Hook_FindHazard(void* ctx, uint8_t kind, int32_t side) {
    void* reg = SafeCallGetObj(g_fnGetReg, ctx);
    if (!reg) return nullptr;
    void* dataPtr = nullptr;
    int32_t num = 0;
    if (!SafeReadPtr(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_HazardsData, dataPtr) || !dataPtr) return nullptr;
    if (!SafeReadI32(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_HazardsNum, num) || num <= 0 || num > 4096) return nullptr;

    int wantPlane = -1;
    if (g_hostModActive.load(std::memory_order_acquire) &&
        g_planeCount.load(std::memory_order_acquire) > 1) {
        wantPlane = ResolvePlaneIdxForContext(ctx);
        if (wantPlane == -1 && IsHudReturnAddress(_ReturnAddress())) {
            wantPlane = ResolveActiveLocalPlaneIdx();
        }
    }

    auto* arr = reinterpret_cast<uint8_t*>(dataPtr);
    for (int32_t i = 0; i < num; ++i) {
        void* weak = arr + static_cast<size_t>(i) * 8;
        if (!SafeWeakIsValid(weak)) continue;
        void* hz = SafeWeakGet(weak);
        if (!hz) continue;
        if (g_vtblHazard.load(std::memory_order_relaxed) == 0) {
            uintptr_t hv = 0;
            if (SafeReadVtbl(hz, hv)) g_vtblHazard.store(hv, std::memory_order_release);
        }
        uint8_t k = 0;
        if (!SafeReadU8(reinterpret_cast<uint8_t*>(hz) + kOff_Hazard_Kind, k) || k != kind) continue;
        int32_t s = -1;
        if (!SafeReadI32(reinterpret_cast<uint8_t*>(hz) + kOff_Hazard_Side, s) || s != side) continue;
        if (wantPlane >= 0) {
            if (ResolvePlaneIdxForActor(hz) != wantPlane) continue;
        }
        return hz;
    }
    return nullptr;
}

uint8_t __fastcall Hook_ComputeObjective(void* gs, void* world, void* plane) {
    if (g_hostModActive.load(std::memory_order_acquire) &&
        g_planeCount.load(std::memory_order_acquire) > 1) {
        int activeIdx = ResolveActiveLocalPlaneIdx();
        uintptr_t activePlane = g_planeActors[activeIdx].load(std::memory_order_acquire);
        if (activePlane) plane = reinterpret_cast<void*>(activePlane);
    }
    return g_origComputeObjective ? g_origComputeObjective(gs, world, plane) : 0;
}

bool SafeCallAreAllDoorsClosed(void* plane) {
    if (!g_fnAreAllDoorsClosed || !plane) return true;
    __try {
        return g_fnAreAllDoorsClosed(plane) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

void SyncPlaneDoorBits(void* plane, bool doorOpen) {
    if (!plane) return;
    __try {
        auto* base = reinterpret_cast<uint8_t*>(plane);
        base[kOff_Plane_Flags1]       = apbu::SetDoorOpenFlagBit(base[kOff_Plane_Flags1], doorOpen);
        base[kOff_Plane_VisualFlags1] = apbu::SetDoorOpenFlagBit(base[kOff_Plane_VisualFlags1], doorOpen);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void ShatterPlaneWindows(void* plane, bool leftSide, bool rightSide) {
    if (!plane || (!leftSide && !rightSide)) return;
    __try {
        uint8_t* ptr = reinterpret_cast<uint8_t*>(plane) + kOff_Plane_BlownWindows;
        uint16_t mask = 0;
        std::memcpy(&mask, ptr, 2);
        if (leftSide)  mask |= 0x0155; // bits 0,2,4,6,8
        if (rightSide) mask |= 0x02AA; // bits 1,3,5,7,9
        std::memcpy(ptr, &mask, 2);
        if (g_fnRefreshWindows) g_fnRefreshWindows(plane);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool SafeReadBytes9(const uint8_t* p, uint8_t out[9]) {
    __try {
        std::memcpy(out, p, 9);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadBytesN(const uint8_t* p, uint8_t* out, size_t n) {
    __try {
        std::memcpy(out, p, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool PatchInteractHatchSide1(uint8_t* base) {
    if (!base) return false;
    // ATJStation::Interact (0x04b1d48b): when interacting with Kind 8 Side != 0, vanilla bypassed
    // FindStation and scanned UTJReg::Stations raw, grabbing Plane #1's Kind 8 Side 0 hatch even on Plane #2!
    // Replace with: mov rcx, rdi; mov dl, 8; xor r8d, r8d; call FindStation (0x04b18b50); mov r15, rax; jmp 0x04b1d4f4
    uint8_t* p = base + kRva_InteractHatchSide1;
    const uint8_t expected[16] = {0x48,0x8b,0xcf,0xe8,0xad,0x8b,0xef,0xff,0x48,0x85,0xc0,0x74,0x5c,0x48,0x8b,0x98};
    uint8_t actual[16]{};
    if (!SafeReadBytesN(p, actual, sizeof(actual))) {
        LogLine("PATCHED_HATCH_SIDE1 ok=0 reason=SEH_read");
        return false;
    }
    if (std::memcmp(actual, expected, sizeof(expected)) != 0) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "PATCHED_HATCH_SIDE1 ok=0 reason=sig_mismatch bytes=%02X%02X%02X%02X%02X%02X%02X%02X",
                      actual[0], actual[1], actual[2], actual[3], actual[4], actual[5], actual[6], actual[7]);
        LogLine(buf);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(p, 18, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogLine("PATCHED_HATCH_SIDE1 ok=0 reason=VirtualProtect");
        return false;
    }
    // rel32 = 0x04b18b50 - (0x04b1d48b + 8 + 5)
    int32_t relCall = static_cast<int32_t>(
        static_cast<int64_t>(kRva_FindStation) - static_cast<int64_t>(kRva_InteractHatchSide1 + 13));
    uint8_t patch[18];
    patch[0] = 0x48; patch[1] = 0x8B; patch[2] = 0xCF;       // mov rcx, rdi
    patch[3] = 0xB2; patch[4] = 0x08;                         // mov dl, 8
    patch[5] = 0x45; patch[6] = 0x31; patch[7] = 0xC0;       // xor r8d, r8d
    patch[8] = 0xE8;                                          // call rel32 (FindStation)
    std::memcpy(patch + 9, &relCall, 4);
    patch[13] = 0x4C; patch[14] = 0x8B; patch[15] = 0xF8;    // mov r15, rax
    patch[16] = 0xEB; patch[17] = 0x57;                      // jmp +0x57 -> 0x04b1d4f4
    std::memcpy(p, patch, sizeof(patch));
    VirtualProtect(p, 18, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), p, 18);
    LogLine("PATCHED_HATCH_SIDE1 ok=1 rva=0x04b1d48b (Kind 8 Side 1 now routes through per-plane FindStation)");
    return true;
}

bool PatchComputeObjective(uint8_t* base) {
    if (!base) return false;
    // 0x04b6e990(ATJGameState*, UWorld*, ATJPlane*): caller 0x04b9e97d passes ATJGameState::PlanePtr (+0x400, Plane #1).
    // Detour with 16-byte non-RIP-relative trampoline so objective step 5 ("Close doors") follows local player's active plane!
    uint8_t* p = base + kRva_ComputeObjective;
    const uint8_t expected[16] = {
        0x40, 0x56, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x68,
        0x41, 0xF6, 0x80, 0x5D, 0x04, 0x00, 0x00, 0x22
    };
    uint8_t actual[16]{};
    if (!SafeReadBytesN(p, actual, sizeof(actual))) {
        LogLine("PATCHED_OBJECTIVE_STEP ok=0 reason=SEH_read");
        return false;
    }
    if (std::memcmp(actual, expected, sizeof(expected)) != 0) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "PATCHED_OBJECTIVE_STEP ok=0 reason=sig_mismatch bytes=%02X%02X%02X%02X%02X%02X%02X%02X",
                      actual[0], actual[1], actual[2], actual[3], actual[4], actual[5], actual[6], actual[7]);
        LogLine(buf);
        return false;
    }
    auto* tramp = reinterpret_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) {
        LogLine("PATCHED_OBJECTIVE_STEP ok=0 reason=VirtualAlloc");
        return false;
    }
    std::memcpy(tramp, expected, 16);
    tramp[16] = 0xFF; tramp[17] = 0x25;
    tramp[18] = 0x00; tramp[19] = 0x00; tramp[20] = 0x00; tramp[21] = 0x00;
    uint64_t resumeAddr = reinterpret_cast<uint64_t>(p + 16);
    std::memcpy(tramp + 22, &resumeAddr, 8);
    FlushInstructionCache(GetCurrentProcess(), tramp, 30);
    g_origComputeObjective = reinterpret_cast<FnComputeObjective>(tramp);

    DWORD oldProt = 0;
    if (!VirtualProtect(p, 16, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogLine("PATCHED_OBJECTIVE_STEP ok=0 reason=VirtualProtect");
        return false;
    }
    uint8_t stub[16];
    stub[0] = 0xFF; stub[1] = 0x25;
    stub[2] = 0x00; stub[3] = 0x00; stub[4] = 0x00; stub[5] = 0x00;
    uint64_t dst = reinterpret_cast<uint64_t>(&Hook_ComputeObjective);
    std::memcpy(stub + 6, &dst, 8);
    stub[14] = 0x90; stub[15] = 0x90;
    std::memcpy(p, stub, 16);
    VirtualProtect(p, 16, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), p, 16);
    LogLine("PATCHED_OBJECTIVE_STEP ok=1 rva=0x04b6e990 (HUD objective door step tracks local active plane)");
    return true;
}

bool PatchAllowZeroPassengerTakeoff(uint8_t* base) {
    if (!base) return false;
    uint8_t* p = base + kRva_ZeroPaxGate;
    const uint8_t expected[9] = {0x40, 0x84, 0xF6, 0x0F, 0x84, 0x52, 0x01, 0x00, 0x00};
    uint8_t actual[9]{};
    if (!SafeReadBytes9(p, actual)) {
        LogLine("PATCHED_ZERO_PAX_TAKEOFF ok=0 reason=SEH_read");
        return false;
    }
    if (std::memcmp(actual, expected, 9) != 0) {
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "PATCHED_ZERO_PAX_TAKEOFF ok=0 reason=sig_mismatch bytes=%02X%02X%02X%02X%02X%02X%02X%02X%02X",
                      actual[0], actual[1], actual[2], actual[3], actual[4],
                      actual[5], actual[6], actual[7], actual[8]);
        LogLine(buf);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(p + 3, 6, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogLine("PATCHED_ZERO_PAX_TAKEOFF ok=0 reason=VirtualProtect");
        return false;
    }
    const uint8_t patch[6] = {0xE9, 0x53, 0x01, 0x00, 0x00, 0x90}; // jmp 0x4a94ab2; nop
    std::memcpy(p + 3, patch, 6);
    VirtualProtect(p + 3, 6, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), p + 3, 6);
    LogLine("PATCHED_ZERO_PAX_TAKEOFF ok=1 rva=0x04a94957 (doors still required, 0-pax takeoff enabled)");
    return true;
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

void ReadFlightFromActor(void* plane, apbu::FlightState& st) {
    if (!plane) return;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(plane);
        uint8_t* F = base + kOff_Plane_Flight;
        std::memcpy(&st.X,            F + 0x00, 4);
        std::memcpy(&st.Y,            F + 0x04, 4);
        std::memcpy(&st.Alt,          F + 0x08, 4);
        std::memcpy(&st.Heading,      F + 0x0c, 4);
        std::memcpy(&st.APHeading,    F + 0x10, 4);
        std::memcpy(&st.APAltitude,   F + 0x14, 4);
        std::memcpy(&st.Pitch,        F + 0x18, 4);
        std::memcpy(&st.Roll,         F + 0x1c, 4);
        std::memcpy(&st.Speed,        F + 0x20, 4);
        std::memcpy(&st.VS,           F + 0x24, 4);
        std::memcpy(&st.Throttle,     F + 0x28, 4);
        std::memcpy(&st.Fuel,         F + 0x2c, 4);
        std::memcpy(&st.Hull,         F + 0x30, 4);
        std::memcpy(&st.Turb,         F + 0x34, 4);
        std::memcpy(&st.GLoad,        F + 0x38, 4);
        std::memcpy(&st.GFeel,        F + 0x3c, 4);
        std::memcpy(&st.IceL,         F + 0x40, 4);
        std::memcpy(&st.IceR,         F + 0x44, 4);
        std::memcpy(&st.YokeX,        F + 0x48, 4);
        std::memcpy(&st.YokeY,        F + 0x4c, 4);
        std::memcpy(&st.DestX,        F + 0x50, 4);
        st.Weather = F[0x54];
        std::memcpy(&st.WeatherPower, F + 0x58, 4);
        uint8_t f0 = base[kOff_Plane_Flags0];
        uint8_t f1 = base[kOff_Plane_Flags1];
        st.bAirborne = (f0 & 0x01) != 0;
        st.bGear     = (f0 & 0x02) != 0;
        st.bFlaps    = (f0 & 0x04) != 0;
        st.bAP       = (f0 & 0x08) != 0;
        st.bBelt     = (f0 & 0x10) != 0;
        st.bPower    = (f0 & 0x20) != 0;
        st.bEng0     = (f0 & 0x40) != 0;
        st.bEng1     = (f0 & 0x80) != 0;
        st.bStall    = (f1 & 0x01) != 0;
        st.bCrashed  = (f1 & 0x02) != 0;
        st.bLanded   = (f1 & 0x04) != 0;
        st.bDoorOpen = (f1 & 0x10) != 0;
        st.bDitched  = (f1 & 0x20) != 0;
        st.bBoost       = (f1 & 0x40) != 0;
        st.bVanillaGpws = (f1 & 0x80) != 0;
        st.bGpws        = st.bVanillaGpws;
        float terrAlt = 0.0f;
        std::memcpy(&terrAlt, base + kOff_Plane_TerrainAlt, 4);
        if (std::isfinite(terrAlt)) st.terrainAltM = terrAlt;
        if (st.ridgeAlt <= 0.0f) {
            float rx = 0.0f, ra = 0.0f;
            std::memcpy(&rx, base + kOff_Plane_RidgeX, 4);
            std::memcpy(&ra, base + kOff_Plane_RidgeAlt, 4);
            if (std::isfinite(rx) && std::isfinite(ra) && ra > 0.0f) {
                st.ridgeX = rx;
                st.ridgeAlt = ra;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void WriteFlightToActor(void* plane, const apbu::FlightState& st) {
    if (!plane) return;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(plane);
        auto writeStruct = [&](uint8_t* dst) {
            std::memcpy(dst + 0x00, &st.X,        4);
            std::memcpy(dst + 0x04, &st.Y,        4);
            std::memcpy(dst + 0x08, &st.Alt,      4);
            std::memcpy(dst + 0x0c, &st.Heading,  4);
            std::memcpy(dst + 0x10, &st.APHeading,4);
            std::memcpy(dst + 0x14, &st.APAltitude,4);
            std::memcpy(dst + 0x18, &st.Pitch,    4);
            std::memcpy(dst + 0x1c, &st.Roll,     4);
            std::memcpy(dst + 0x20, &st.Speed,    4);
            std::memcpy(dst + 0x24, &st.VS,       4);
            std::memcpy(dst + 0x28, &st.Throttle, 4);
            std::memcpy(dst + 0x2c, &st.Fuel,     4);
            std::memcpy(dst + 0x30, &st.Hull,     4);
            std::memcpy(dst + 0x34, &st.Turb,     4);
            std::memcpy(dst + 0x38, &st.GLoad,    4);
            std::memcpy(dst + 0x3c, &st.GFeel,    4);
            std::memcpy(dst + 0x40, &st.IceL,     4);
            std::memcpy(dst + 0x44, &st.IceR,     4);
            std::memcpy(dst + 0x48, &st.YokeX,    4);
            std::memcpy(dst + 0x4c, &st.YokeY,    4);
            std::memcpy(dst + 0x50, &st.DestX,    4);
            dst[0x54] = st.Weather;
            std::memcpy(dst + 0x58, &st.WeatherPower, 4);
        };
        // Write to BOTH authoritative FTJFlight (+0x2cc) AND visual/HUD/OutsideWorld copy (+0x3f8)
        // so ATJOutsideWorld::Tick and DrawHUD observe BET state on the exact same frame (zero 1-frame jitter!).
        writeStruct(base + kOff_Plane_Flight);
        writeStruct(base + kOff_Plane_VisualFlight);
        std::memcpy(base + kOff_Plane_PrevVS, &st.VS, 4);
        uint8_t f0 = base[kOff_Plane_Flags0];
        uint8_t f1 = base[kOff_Plane_Flags1];
        f0 = st.bAirborne ? (f0 | 0x01) : (f0 & ~0x01);
        f0 = st.bAP       ? (f0 | 0x08) : (f0 & ~0x08); // sync AP bit so cockpit AUTO light reflects alarm auto-disconnect!
        f1 = st.bStall    ? (f1 | 0x01) : (f1 & ~0x01);
        f1 = st.bCrashed  ? (f1 | 0x02) : (f1 & ~0x02);
        f1 = st.bLanded   ? (f1 | 0x04) : (f1 & ~0x04);
        f1 = apbu::SetDoorOpenFlagBit(f1, st.bDoorOpen);
        f1 = st.bBoost    ? (f1 | 0x40) : (f1 & ~0x40);
        // Keep authoritative Flags1 (+0x331) bit 0x80 pure vanilla so bVanillaGpws never self-latches;
        // mirror combined mod+vanilla GPWS onto VisualFlags1 (+0x45d) for HUD/cockpit display!
        uint8_t vf1 = st.bGpws ? (f1 | 0x80) : (f1 & ~0x80);
        base[kOff_Plane_Flags0]       = f0;
        base[kOff_Plane_Flags1]       = f1;
        base[kOff_Plane_VisualFlags0] = f0;
        base[kOff_Plane_VisualFlags1] = vf1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool CheckEngineFireSafe(void* plane, uint8_t side) {
    if (!plane) return false;
    return Hook_FindHazard(plane, 0, static_cast<int32_t>(side)) != nullptr;
}

// Checks ANY active ETJHazard::Fire (Kind == 0, regardless of Slot) belonging to this plane (engine or cabin!)
bool CheckAnyPlaneFireSafe(void* plane) {
    if (!plane || !g_fnGetReg) return false;
    void* reg = SafeCallGetObj(g_fnGetReg, plane);
    if (!reg) return false;
    void* dataPtr = nullptr;
    int32_t num = 0;
    if (!SafeReadPtr(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_HazardsData, dataPtr) || !dataPtr) return false;
    if (!SafeReadI32(reinterpret_cast<uint8_t*>(reg) + kOff_Reg_HazardsNum, num) || num <= 0 || num > 4096) return false;
    int wantPlane = (g_planeCount.load(std::memory_order_acquire) > 1) ? ResolvePlaneIdxForActor(plane) : -1;
    auto* arr = reinterpret_cast<uint8_t*>(dataPtr);
    for (int32_t i = 0; i < num; ++i) {
        void* weak = arr + static_cast<size_t>(i) * 8;
        if (!SafeWeakIsValid(weak)) continue;
        void* hz = SafeWeakGet(weak);
        if (!hz) continue;
        uint8_t k = 255;
        if (!SafeReadU8(reinterpret_cast<uint8_t*>(hz) + kOff_Hazard_Kind, k) || k != 0) continue;
        if (wantPlane >= 0 && ResolvePlaneIdxForActor(hz) != wantPlane) continue;
        return true;
    }
    return false;
}

float SafeGetTerrainHeight(void* plane, float x, float y) {
    if (!plane || !g_fnGetTerrainHeight) return 0.0f;
    __try {
        float h = g_fnGetTerrainHeight(plane, x, y, nullptr);
        return std::isfinite(h) ? h : 0.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0.0f;
    }
}

// =========================================================================
// HOOK 1: ATJCrew::ServerPilot_Implementation (vtable +0xa48)
//   Routes input to the aircraft owning Crew->Seat, runs weighted average,
//   and triggers Airbus DUAL INPUT strictly on conflicting WASD yoke inputs.
// =========================================================================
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
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void SafeWritePilotCache(void* actor, double yx, double yy, float tVal, uint8_t bBoost) {
    __try {
        uint8_t* p = reinterpret_cast<uint8_t*>(actor);
        std::memcpy(p + kOff_Plane_YokeX, &yx, 8);
        std::memcpy(p + kOff_Plane_YokeY, &yy, 8);
        std::memcpy(p + kOff_Plane_Throttle, &tVal, 4);
        p[kOff_Plane_bBoostHeld] = bBoost;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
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

bool SafeReadVisualYoke(void* plane, double& yx, double& yy) {
    yx = 0.0; yy = 0.0;
    if (!plane) return false;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(plane);
        std::memcpy(&yx, p + kOff_Plane_VisualYoke, 8);
        std::memcpy(&yy, p + kOff_Plane_VisualYoke + 8, 8);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void SafeWriteVisualYoke(void* plane, double yx, double yy) {
    if (!plane) return;
    __try {
        uint8_t* p = reinterpret_cast<uint8_t*>(plane);
        std::memcpy(p + kOff_Plane_VisualYoke, &yx, 8);
        std::memcpy(p + kOff_Plane_VisualYoke + 8, &yy, 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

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
apbu::YokeMixer g_sharedWeights; // Settings only. Each plane retains its own input samples.
bool g_weightsActive = false;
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

    if (kind != 1 && kind != 2) return;

    double now = NowSec();
    apbu::MixedPilotOutput mix{};
    void* targetPlaneActor = nullptr;
    bool isPrimaryPlane = true;

    int resolvedSeatPlane = ResolvePlaneIdxForActor(reinterpret_cast<void*>(seatPtr));
    {
        std::lock_guard<std::mutex> lk(g_stateMu);
        int pidx = (resolvedSeatPlane == 0 || resolvedSeatPlane == 1)
            ? resolvedSeatPlane
            : g_fleet.FindPlaneForSeat(seatPtr);
        auto* fp = g_fleet.GetPlane(pidx);
        if (fp) {
            if (g_captain.crew && fp->actorPtr==g_captain.plane) {
                if (!g_captain.seated()) {
                    fp->mixer.Clear();
                    g_captain={};
                } else if (reinterpret_cast<uintptr_t>(crew)!=g_captain.crew || seatPtr!=g_captain.seat) {
                    SafeWriteCrewPilotInput(crew,0.0,0.0);
                    return;
                }
            }
            if (fp->mixer.GetEffectiveWeight(seatPtr, reinterpret_cast<uintptr_t>(crew)) <= apbu::kWeightEpsilon) {
                yx = yy = 0;
                throttle = 0;
                bBoost = 0;
            }
            SafeWriteCrewPilotInput(crew,yx,yy);
            const bool active = std::abs(yx)>fp->mixer.yokeDeadzone || std::abs(yy)>fp->mixer.yokeDeadzone ||
                                std::abs(throttle)>fp->mixer.throttleDeadzone || bBoost;
            if (active) fp->mixer.SubmitInput(seatPtr, reinterpret_cast<uintptr_t>(crew), yx, yy, throttle, bBoost != 0, now);
            else fp->mixer.RemoveSeat(seatPtr);
            mix = fp->mixer.Compute(now);
            // A neutral packet must not take ownership of the plane's active input cache.
            if (!active && mix.totalWeight > apbu::kWeightEpsilon) return;
            targetPlaneActor = reinterpret_cast<void*>(fp->actorPtr);
            isPrimaryPlane = (pidx == g_fleet.PrimaryIndex());
        }
        // Update DUAL INPUT warning state immediately across active planes
        auto w = g_audio.GetActiveWarnings();
        w.dualInput = mix.bDualInput;
        g_audio.SetActiveWarnings(w);
    }

    if (g_origServerPilot) {
        // Feed weighted-average result into vanilla path for BOTH Plane #1 and Plane #2!
        // With Hook_GetPlane active, Plane #2 resolves to its own ATJPlane and runs native ApplyPilotInput.
        double outVec[2] = {mix.yokeX, mix.yokeY};
        float outThr = static_cast<float>(mix.throttle);
        g_origServerPilot(crew, outVec, outThr, mix.bBoost ? 1 : 0);
        // Also overwrite the active-pilot input cache directly on targetPlaneActor so weighted blend always wins
        if (targetPlaneActor) {
            float tVal = mix.hasDragThrottle ? 0.0f : std::clamp(outThr, -1.0f, 1.0f);
            SafeWritePilotCache(targetPlaneActor, mix.yokeX, mix.yokeY, tVal, mix.bBoost ? 1 : 0);
        }
    }
}

// =========================================================================
// HOOK 2: ATJPlayerController::ServerPA_Implementation (vtable +0xfb8)
//   Allows ANY cockpit / pilot-seat occupant on ANY plane to broadcast PA
//   simultaneously; multiple speakers mix/overlay together; respects high-
//   priority Airbus warning preemption.
// =========================================================================
void __fastcall Hook_ServerPA(void* pc, uint8_t bOn) {
    if (!g_hostModActive.load(std::memory_order_acquire)) {
        if (g_origServerPA) g_origServerPA(pc, bOn);
        return;
    }
    double now = NowSec();
    int planeIdx = 0;
    {
        std::lock_guard<std::mutex> lk(g_stateMu);
        auto w = g_audio.GetActiveWarnings();
        g_paMixer.preemptOnHighPriorityWarning = g_paPreempt;
        g_paMixer.SetSpeakerActive(reinterpret_cast<uintptr_t>(pc), planeIdx, bOn != 0, now, w);
        int active = g_paMixer.GetActiveSpeakerCount(now, w);
        if (bOn && active == 0 && g_paPreempt && w.IsHighPriorityWarningActive()) {
            // High-priority Airbus warning preempts PA
            if (g_origServerPA) g_origServerPA(pc, 0);
            return;
        }
    }
    if (g_origServerPA) {
        g_origServerPA(pc, bOn);
    }
}

// =========================================================================
// HOOK 3A: ATJPlane::BeginPlay (vtable +0x378)
//   Protects global singletons UTJReg+0xb0 and ATJGameState+0x400 so spawning
//   Plane #2 never hijacks the terminal screen, checkpoints, or passenger hall!
//   IMPORTANT: Query the LIVE world's GetPlane() instead of stale g_fleet so
//   a Menu->Lobby world transition ALWAYS registers the new Lobby's Plane #1!
// =========================================================================
void __fastcall Hook_PlaneBeginPlay(void* plane) {
    if (!g_hostModActive.load(std::memory_order_acquire)) {
        if (g_origPlaneBeginPlay) g_origPlaneBeginPlay(plane);
        return;
    }
    void* existingPlane = CallOrigGetPlane(plane);
    bool isSecondary = (existingPlane != nullptr && existingPlane != plane);
    uintptr_t pPtr = reinterpret_cast<uintptr_t>(plane);

    if (!isSecondary) {
        if (g_origPlaneBeginPlay) g_origPlaneBeginPlay(plane);
        return;
    }

    void* regObj = SafeCallGetObj(g_fnGetReg, plane);
    void* gsObj  = SafeCallGetObj(g_fnGetGameState, plane);
    uint64_t savedRegPlane = 0, savedGsPlane = 0;
    bool hasReg = false, hasGs = false;
    if (regObj) hasReg = SafeReadU64(reinterpret_cast<uint8_t*>(regObj) + kOff_Reg_PlaneWeak, savedRegPlane);
    if (gsObj)  hasGs  = SafeReadU64(reinterpret_cast<uint8_t*>(gsObj)  + kOff_GS_PlanePtr,  savedGsPlane);

    if (g_origPlaneBeginPlay) g_origPlaneBeginPlay(plane);

    bool restoredReg = false, restoredGs = false;
    if (hasReg && regObj && savedRegPlane != 0) {
        SafeWriteU64(reinterpret_cast<uint8_t*>(regObj) + kOff_Reg_PlaneWeak, savedRegPlane);
        restoredReg = true;
    }
    if (hasGs && gsObj && savedGsPlane != 0) {
        SafeWriteU64(reinterpret_cast<uint8_t*>(gsObj) + kOff_GS_PlanePtr, savedGsPlane);
        restoredGs = true;
    }
    LogLine("PROTECTED_BEGINPLAY secondary plane=" + std::to_string(pPtr) +
            " restored reg=" + std::to_string(restoredReg ? 1 : 0) +
            " gs=" + std::to_string(restoredGs ? 1 : 0));
}

// =========================================================================
// HOOK 3B: ATJPlane::Tick (vtable +0x4f8)
//   Runs Flight Physics Lab BET + Goman-Khrabrov + VLM/FEA aeroelastic
//   model per plane independently; checks Engine Fire / Stall / Overspeed /
//   Bank Angle / Dual Input warnings; handles Fleet Survival & Settlement.
// =========================================================================
// The two planes change reference frames together. Snapshot *both* before moving
// either. Standing characters are not attached to a seat. Never shift an apron
// player with whichever plane happens to be nearest.
// The native crew tick (27809580) turns on client absolute position
// acceptance every frame outside the post-warp server correction window.
// Extend that same game-time deadline only for remote walking crew on
// the moving relative cabin. It expires on its own when they step off.
void HoldMovingFloorReference(void* crew) {
    auto* base=reinterpret_cast<const uint8_t*>(g_exeBase.load(std::memory_order_acquire));
    if (!base) return;
    __try {
        static constexpr uint8_t stamp[]={0xf3,0x0f,0x11,0x8b,0x5c,0x0f,0x00,0x00};
        if (std::memcmp(base+0x49e7689,stamp,sizeof stamp)!=0) return;
        using GetWorldFn=void*(__fastcall*)(void*);
        auto* world=static_cast<uint8_t*>(reinterpret_cast<GetWorldFn>(
            reinterpret_cast<uintptr_t>(base)+0x25e7430)(crew));
        if (!world) return;
        auto* deadline=static_cast<uint8_t*>(crew)+0xf5c;
        double t=0; float old=0;
        if (SafeReadF64(world+0x858,t) && t>=0 && t<1e7 && SafeReadF32(deadline,old)
            && old<t+0.10) SafeWriteF32(deadline,static_cast<float>(t+0.20));
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// The same force model also drives loose items and exterior crew. Only
// separate the inertial component at TJCrew::Tick's cabin input call.
// Leave hull suction, vertical impulses and CharacterMovement input alone.
double* __fastcall Hook_RiderAcceleration(void* plane,double* output,const double* pos,uint8_t turbulence) {
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    auto* result=g_originalRiderAcceleration(plane,output,pos,turbulence);
    if (caller!=g_exeBase.load(std::memory_order_relaxed)+0x49fc74c ||
        !g_hostModActive.load(std::memory_order_acquire) || !result || !plane || !pos ||
        !Hook_IsPointInsideCabin(plane,pos)) return result;
    double suction[3]{};
    Hook_ComputeWindAndSuction(plane,suction,pos);
    result[0]=suction[0];
    result[1]=suction[1];
    return result;
}

struct CabinRider { void* actor; void* plane; double x, y, z; };
bool ActiveCrew(void* actor, void*& seat) {
    uintptr_t vt = 0;
    uint8_t lost = 0;
    auto* ptr = static_cast<uint8_t*>(actor);
    return SafeReadVtbl(actor, vt) && vt && vt == g_vtblCrew.load(std::memory_order_acquire)
        && SafeReadPtr(ptr + kOff_Crew_Seat, seat)
        && SafeReadU8(ptr + kOff_Crew_bLost, lost) && !lost;
}
// Stock clients sometimes submit a position on the preceding replicated
// floor even when their entire walk vector is zero. Record just the last
// uninterrupted grounded sample per pawn. Never retain a UObject reference.
struct Footing { void* plane; double x,y,px,py,pz,step; };
bool AtRestOnFloor(void* actor) {
    void* cm=nullptr;
    auto* crew=static_cast<uint8_t*>(actor);
    if (!SafeReadPtr(crew+0x330,cm) || !cm) return false;
    auto* c=static_cast<uint8_t*>(cm);
    uint8_t mode=0,rag=0;
    double vx,vy,vz,ax,ay,az;
    return SafeReadU8(c+0x241,mode) && mode==1 && SafeReadU8(crew+0x6f2,rag) && !rag &&
        SafeReadVec3d(c+0xd8,vx,vy,vz) && SafeReadVec3d(c+0x338,ax,ay,az) &&
        vx*vx+vy*vy+vz*vz<1.0 && ax*ax+ay*ay+az*az<0.01;
}
std::vector<CabinRider> CaptureCabinRiders(void* local, void* other,bool airborne) {
    static thread_local std::unordered_map<void*,Footing> previous, current;
    static thread_local double last=0;
    const double now=NowSec();
    if (now-last>0.25 || !airborne) previous.clear();
    last=now;
    current.clear();
    std::vector<uintptr_t> crew;
    { std::lock_guard<std::mutex> lk(g_mapMu); crew = g_liveCrew; }
    std::vector<CabinRider> riders;
    for (void* plane : {local, other}) {
        double px,py,pz,yaw;
        if (!SafeGetActorWorldPos(plane, px,py,pz) || !SafeGetActorYawDeg(plane, yaw)) continue;
        double co = std::cos(yaw*0.0174532925199433), si = std::sin(yaw*0.0174532925199433);
        for (auto& addr : crew) {
            void* a = reinterpret_cast<void*>(addr);
            double x,y,z;
            void* seat = nullptr;
            if (!a || !ActiveCrew(a,seat) || !SafeGetActorWorldPos(a,x,y,z)) continue;
            double u = (x-px)*co + (y-py)*si, v = (y-py)*co - (x-px)*si;
            if (u >= -1510 && u <= 1310 && std::abs(v) <= 221 && z-pz >= -39 && z-pz <= 267) {
                // ATJCrew accumulates 0.6s outside the original map in +0xe60 and
                // then respawns the pawn at the terminal. A translated cabin is valid.
                // Leave the original out-of-bounds protection intact everywhere else.
                SafeWriteF32(static_cast<uint8_t*>(a) + 0xe60, 0.0f);
                if (!seat && g_hasRemotePlayers.load(std::memory_order_acquire)
                    && (airborne || (plane==other && (std::abs(px)>0.5 || std::abs(pz)>0.5 || std::abs(yaw)>0.1))))
                    HoldMovingFloorReference(a);
                if (!seat && plane==other && airborne && AtRestOnFloor(a)) {
                    double step=0;
                    auto it=previous.find(a);
                    if (it!=previous.end() && it->second.plane==plane) {
                        const auto& p=it->second;
                        step=std::hypot(px-p.px,py-p.py);
                        // Two plane ticks may run between owner packets. Suppress
                        // only corrections commensurate with recent floor travel.
                        double travel=(std::max)(step,p.step);
                        double drift=std::hypot(u-p.x,v-p.y);
                        if (travel>0.1 && drift>0.01 && drift<=travel*3.1+3.0) {
                            u=p.x; v=p.y;
                        }
                    }
                    current.emplace(a,Footing{plane,u,v,px,py,pz,step});
                }
                if (!seat) riders.push_back({a, plane, u, v, z-pz});
                addr = 0;
            }
        }
    }
    previous.swap(current);
    return riders;
}
void RebaseRiders(const std::vector<CabinRider>& riders, void* plane) {
    double px,py,pz,yaw;
    if (riders.empty() || !SafeGetActorWorldPos(plane, px,py,pz) || !SafeGetActorYawDeg(plane,yaw)) return;
    const double co = std::cos(yaw*0.0174532925199433), si = std::sin(yaw*0.0174532925199433);
    for (const auto& r : riders) {
        void* seat = nullptr;
        if (r.plane != plane || !ActiveCrew(r.actor,seat) || seat) continue;
        const double tx=px+r.x*co-r.y*si, ty=py+r.x*si+r.y*co, tz=pz+r.z;
        // Attached riders have already moved with their parent this frame.
        double x,y,z;
        if (SafeGetActorWorldPos(r.actor,x,y,z) &&
            (std::abs(tx-x)>0.01 || std::abs(ty-y)>0.01 || std::abs(tz-z)>0.01))
            SafeSetActorLocKeepRot(r.actor,tx,ty,tz);
    }
}

void __fastcall Hook_PlaneTick(void* plane, float dt) {
    // Let vanilla run its animations, networking, gauges, sound volumes first â€”
    // pin tls_tickingPlaneIdx lock-free so RebuildBreaches, SpawnHazard & MultiShake route to THIS plane!
    uintptr_t pPtr = reinterpret_cast<uintptr_t>(plane);
    int prevTickIdx = tls_tickingPlaneIdx;
    if (g_hostModActive.load(std::memory_order_acquire) && plane) {
        if (pPtr == g_planeActors[0].load(std::memory_order_acquire)) tls_tickingPlaneIdx = 0;
        else if (pPtr == g_planeActors[1].load(std::memory_order_acquire)) tls_tickingPlaneIdx = 1;
    }
    if (g_origPlaneTick) {
        g_origPlaneTick(plane, dt);
    }
    tls_tickingPlaneIdx = prevTickIdx;

    if (!g_hostModActive.load(std::memory_order_acquire)) {
        if (g_audio.GetActiveWarnings().AnyActive()) {
            g_audio.ClearAllWarnings();
        }
        return;
    }

    double now = NowSec();
    g_lastPlaneTickSec.store(now);

    // Snapshot for lock-free 60 FPS treadmill update after releasing g_stateMu
    bool doTreadmill = false, keepOtherVisible = false, docked = false;
    int tmLocalIdx = 0;
    void* tmLocalActor = nullptr;
    void* tmOtherActor = nullptr;
    apbu::Vec3d tmOrigins[2]{};
    apbu::FlightState tmF0{}, tmF1{};

    {
    std::lock_guard<std::mutex> lk(g_stateMu);
    // Drain any newly spawned native ATJHazard attachment commands from Hook_SpawnHazard
    {
        std::lock_guard<std::mutex> hlk(g_hazardAttachMu);
        for (const auto& kv : g_pendingHazardAttachments) {
            std::ostringstream oss;
            oss << "ATTACH_HAZARD " << std::hex << kv.first << " " << std::dec << kv.second;
            g_pendingCmdQueue.Enqueue(oss.str());
        }
        g_pendingHazardAttachments.clear();
    }

    int idx = g_fleet.FindPlaneByActor(pPtr);
    if (idx < 0) return;

    auto* fp = g_fleet.GetPlane(idx);
    if (!fp) return;

    // Update live ETJPhase snapshot directly from ATJGameState (+0x0311) for warning silence & reset checks
    void* gsLive = SafeCallGetObj(g_fnGetGameState, plane);
    uint8_t livePhase = g_gamePhaseSnap.load(std::memory_order_acquire);
    if (gsLive) {
        uint8_t gsP = 0;
        if (SafeReadU8(reinterpret_cast<const uint8_t*>(gsLive) + kOff_GS_Phase, gsP)) {
            livePhase = gsP;
            g_gamePhaseSnap.store(gsP, std::memory_order_release);
        }
    }

    // All seven airports reuse the two cabin origins. The native airport
    // pivot may be kilometres away during map scrolling. Never take a new
    // berth from that pivot or apply the last leg's delta to a parked cabin.
    docked = livePhase == 5 || livePhase == 6 || livePhase == 7;
    // Capture fixed parked apron origin ONCE per plane before any treadmill displacement
    if (idx >= 0 && idx < 2 && !g_parkedOriginValid[idx]) {
        double ax = 0.0, ay = 0.0, az = 0.0;
        if (idx == 0 && SafeGetActorWorldPos(plane, ax, ay, az)) {
            g_parkedOriginsCm[0] = {ax, ay, az};
            g_parkedOriginValid[0] = true;
        } else if (idx == 1) {
            if (g_parkedOriginValid[0]) {
                g_parkedOriginsCm[1] = {
                    g_parkedOriginsCm[0].x,
                    g_parkedOriginsCm[0].y + fp->baseLateralOffsetM * 100.0,
                    g_parkedOriginsCm[0].z
                };
                g_parkedOriginValid[1] = true;
            } else if (SafeGetActorWorldPos(plane, ax, ay, az)) {
                g_parkedOriginsCm[1] = {ax, ay, az};
                g_parkedOriginValid[1] = true;
            }
        }
    }

    // One-time initialization so Plane #2 stays completely independent on the ground & in flight
    uint8_t prevCrashed = fp->state.bCrashed ? 1 : 0;
    if (!fp->initialized) {
        ReadFlightFromActor(plane, fp->state);
        if (idx != g_fleet.PrimaryIndex()) {
            if (const auto* prim = g_fleet.GetPlane(g_fleet.PrimaryIndex())) {
                fp->state.DestX = prim->state.DestX;
            }
            // Keep FTJFlight.Y bay-relative (0 when parked) so ATJOutsideWorld has 0 cm shift on plane switch!
            fp->state.Y = 0.0f;
            fp->state.bCrashed = false;
            fp->state.bLanded = false;
            fp->state.Hull = 100.0f;
            fp->state.GFeel = 0.0f;
            fp->state.GLoad = 1.0f;
            fp->state.Turb = 0.0f;
            fp->aero.Reset();
            WriteFlightToActor(plane, fp->state);
        }
        fp->prevAP = fp->state.bAP;
        fp->wasAirborneLastTick = fp->state.bAirborne;
        fp->lastAirborneRoll = fp->state.Roll;
        fp->groundRollPitchDeg = fp->state.bAirborne ? 0.0f : fp->state.Pitch;
        fp->initialized = true;
    } else {
        ReadFlightFromActor(plane, fp->state);
        // Deliverable 3: Preserve low-Vr airborne climb across vanilla ATJPlane::Tick below 60 m/s
        // so vanilla never drags Alt/VS negative or resets bAirborne=0 (eliminates 10x LOW_VR_LIFTOFF oscillation!)
        if (fp->lowVrAirborneLatched) {
            if (fp->state.bCrashed || fp->state.bLanded ||
                fp->state.Speed >= 65.0f || fp->lastBetAltM > 40.0f) {
                fp->lowVrAirborneLatched = false;
                if (idx == 0 || idx == 1) g_planeLowVrLatched[idx].store(false, std::memory_order_release);
            } else if (apbu::ShouldSuppressVanillaTouchdownBelow60(
                           true, fp->state.bCrashed, fp->state.bLanded,
                           fp->state.Speed, fp->lastBetAltM, fp->lastBetVsMps,
                           fp->lastBetPitchDeg, fp->state.X, fp->state.DestX)) {
                fp->state.bAirborne = true;
                fp->state.Alt = std::max(fp->state.Alt, std::max(0.35f, fp->lastBetAltM));
                if (fp->state.VS < fp->lastBetVsMps - 2.0f) {
                    fp->state.VS = fp->lastBetVsMps;
                }
                if (fp->state.Pitch < fp->lastBetPitchDeg - 2.0f) {
                    fp->state.Pitch = fp->lastBetPitchDeg;
                }
            }
        }
        // Strictly clamp Alt >= 0.0f (Deliverable 7: never sink underground!)
        fp->state.Alt = std::max(0.0f, fp->state.Alt);
        // Preserve BET 360-deg Roll across g_origPlaneTick so vanilla self-leveling never fights inverted flight!
        if (fp->wasAirborneLastTick && fp->state.bAirborne && !fp->state.bCrashed && !fp->state.bLanded) {
            fp->state.Roll = fp->lastAirborneRoll;
        }
        // Keep secondary plane's DestX & Ridge synced with primary plane while still parked/on the ground
        if (idx != g_fleet.PrimaryIndex() && !fp->state.bAirborne) {
            if (const auto* prim = g_fleet.GetPlane(g_fleet.PrimaryIndex())) {
                if (prim->state.DestX > 500.0f && std::abs(fp->state.DestX - prim->state.DestX) > 1.0f) {
                    fp->state.DestX = prim->state.DestX;
                    auto* b = reinterpret_cast<uint8_t*>(plane);
                    SafeWriteF32(b + kOff_Plane_Flight + 0x50, fp->state.DestX);
                    SafeWriteF32(b + kOff_Plane_VisualFlight + 0x50, fp->state.DestX);
                }
                if (prim->state.ridgeAlt > 0.0f && fp->state.ridgeAlt <= 0.0f) {
                    fp->state.ridgeX = prim->state.ridgeX;
                    fp->state.ridgeAlt = prim->state.ridgeAlt;
                }
            }
        }
    }
    // Authoritative 60 FPS per-plane door sync: recompute strictly from THIS plane's own doors
    // (Kind 7, 9, 10, 8/0) and mirror to BOTH +0x331 (authoritative) AND +0x45d (HUD visual copy)!
    {
        bool doorOpen = !SafeCallAreAllDoorsClosed(plane);
        fp->state.bDoorOpen = doorOpen;
        SyncPlaneDoorBits(plane, doorOpen);
    }
    // Deliverable 11: Update per-plane decompression snapshot & clear stale Breaches/Suction on sealed planes!
    const bool thisPlaneDecomp = IsPlaneDecompressedLive(plane, idx);
    if (idx == 0 || idx == 1) {
        g_planeDecompressedSnap[idx].store(thisPlaneDecomp, std::memory_order_release);
    }
    if (!thisPlaneDecomp) {
        auto* pb = reinterpret_cast<uint8_t*>(plane);
        SafeWriteI32(pb + kOff_Plane_BreachesNum, 0);
        SafeWriteF32(pb + kOff_Plane_SuctionStr, 0.0f);
    }
    fp->state.bEngineFireL = CheckEngineFireSafe(plane, 0) || (now < fp->collisionFireGraceUntilL);
    fp->state.bEngineFireR = CheckEngineFireSafe(plane, 1) || (now < fp->collisionFireGraceUntilR);
    fp->state.bCabinFire   = CheckAnyPlaneFireSafe(plane);

    // Blend lightweight real-time occupant CG target smoothly into FlightState
    if (idx >= 0 && static_cast<size_t>(idx) < g_cgTargets.size() && g_cgTargets[idx].valid) {
        const auto& t = g_cgTargets[idx];
        constexpr double kCgAlpha = 0.25;
        fp->state.occupantMassKg += (t.massKg - fp->state.occupantMassKg) * kCgAlpha;
        fp->state.cgShiftXM      += (t.cgX    - fp->state.cgShiftXM)      * kCgAlpha;
        fp->state.cgShiftYM      += (t.cgY    - fp->state.cgShiftYM)      * kCgAlpha;
        fp->state.occupantCount   = t.count;
    }

    // Compute weighted-average pilot mix & drive smooth VisualYoke (+0x460) independently per plane
    // (ATJStation::Tick now resolves its own plane via Hook_GetPlane!)
    auto mix = fp->mixer.Compute(now);
    if (mix.activeYokeCount > 0) {
        double vx = 0.0, vy = 0.0;
        SafeReadVisualYoke(plane, vx, vy);
        double alpha = std::clamp(static_cast<double>(dt) * 12.0, 0.0, 1.0);
        vx += (mix.yokeX - vx) * alpha;
        vy += (mix.yokeY - vy) * alpha;
        SafeWriteVisualYoke(plane, vx, vy);
    }

    // Ground roll vs airborne:
    // On ground (!bAirborne): strictly enforce GFeel=0, GLoad=1, Turb=0 (zero idle cabin bouncing / floating),
    // and run lowered Vr (~25 m/s flaps / ~30 m/s clean) S-key rotation + liftoff assist so vanilla (0x4aa044b)
    // does not trap the nose down below 50/60 m/s!
    if (!apbu::ShouldStepBetAero(fp->state)) {
        if (idx == 0 || idx == 1) {
            g_lastWeatherSample[idx] = {};
        }
        if (!fp->state.bAirborne) {
            fp->aero.Reset();
            fp->state.GFeel = 0.0f;
            fp->state.GLoad = 1.0f;
            fp->state.Turb  = 0.0f;
            auto* b = reinterpret_cast<uint8_t*>(plane);
            SafeWriteF32(b + kOff_Plane_Flight + 0x34, 0.0f);
            SafeWriteF32(b + kOff_Plane_Flight + 0x38, 1.0f);
            SafeWriteF32(b + kOff_Plane_Flight + 0x3c, 0.0f);
            SafeWriteF32(b + kOff_Plane_VisualFlight + 0x34, 0.0f);
            SafeWriteF32(b + kOff_Plane_VisualFlight + 0x38, 1.0f);
            SafeWriteF32(b + kOff_Plane_VisualFlight + 0x3c, 0.0f);

            // Keep open-door plane from rolling even if the other plane already shifted ATJGameState->Phase to 2/3
            if (fp->state.bDoorOpen && fp->state.Speed < 2.0f && fp->state.Throttle > 0.01f) {
                fp->state.Throttle = 0.0f;
                SafeWriteF32(b + kOff_Plane_Flight + 0x28, 0.0f);
                SafeWriteF32(b + kOff_Plane_VisualFlight + 0x28, 0.0f);
            }

            // Read S-key pitch pull from multi-pilot mix OR vanilla ground input cache (+0x7dc / YokeY)
            float vanillaPull = 0.0f;
            SafeReadF32(b + kOff_Plane_GroundPitchIn, vanillaPull);
            double pull01 = (mix.activeYokeCount > 0)
                ? std::max(0.0, mix.yokeY)
                : std::max(0.0, std::max(static_cast<double>(fp->state.YokeY), static_cast<double>(vanillaPull)));

            auto assist = apbu::ComputeGroundRollLiftoffAssist(
                fp->state, fp->groundRollPitchDeg, pull01, dt, g_fleet.aeroConfig);
            fp->groundRollPitchDeg = assist.pitchDeg;
            fp->state.Pitch = assist.pitchDeg;
            if (assist.liftedOff) {
                fp->state.bAirborne = true;
                fp->state.bLanded = false;
                fp->state.VS = assist.liftoffVsMps;
                fp->state.Alt = assist.liftoffAltM;
                fp->state.GFeel = 0.0f;
                fp->state.GLoad = 1.0f;
                fp->state.Turb = 0.0f;
                fp->lowVrAirborneLatched = true;
                fp->lastBetAltM = fp->state.Alt;
                fp->lastBetVsMps = fp->state.VS;
                fp->lastBetSpeedMps = fp->state.Speed;
                fp->lastBetPitchDeg = fp->state.Pitch;
                if (idx == 0 || idx == 1) g_planeLowVrLatched[idx].store(true, std::memory_order_release);
                WriteFlightToActor(plane, fp->state);
                LogLine("LOW_VR_LIFTOFF idx=" + std::to_string(idx) +
                        " spd=" + std::to_string(fp->state.Speed) +
                        " pitch=" + std::to_string(fp->state.Pitch) +
                        " flaps=" + std::to_string(fp->state.bFlaps ? 1 : 0));
            } else {
                SafeWriteF32(b + kOff_Plane_Flight + 0x18, assist.pitchDeg);
                SafeWriteF32(b + kOff_Plane_VisualFlight + 0x18, assist.pitchDeg);
            }
        }
    } else {
        fp->groundRollPitchDeg = 0.0f;
        if (mix.activeYokeCount > 0) {
            fp->state.YokeX = static_cast<float>(mix.yokeX);
            fp->state.YokeY = static_cast<float>(mix.yokeY);
        }

        // Sample TrashJet live procedural 3D terrain ahead along heading for Smart AP & EGPWS TERRAIN AHEAD
        if (g_fnGetTerrainHeight) {
            const float hdgRadF = fp->state.Heading * (3.14159265358979323846f / 180.0f);
            const float fwdX = std::cos(hdgRadF);
            const float fwdY = std::sin(hdgRadF);
            const float spdHoriz = std::max(30.0f, fp->state.Speed);
            fp->state.terrainAltM = SafeGetTerrainHeight(plane, fp->state.X, fp->state.Y);
            float maxNear = 0.0f;
            float maxFar  = 0.0f;
            const float nearTimes[4] = { 2.5f, 5.0f, 7.5f, 10.5f };
            for (float tSec : nearTimes) {
                float d = std::max(120.0f, spdHoriz * tSec);
                maxNear = std::max(maxNear, SafeGetTerrainHeight(plane, fp->state.X + fwdX * d, fp->state.Y + fwdY * d));
            }
            const float farTimes[4] = { 14.0f, 19.0f, 24.0f, 30.0f };
            for (float tSec : farTimes) {
                float d = std::max(900.0f, spdHoriz * tSec);
                maxFar = std::max(maxFar, SafeGetTerrainHeight(plane, fp->state.X + fwdX * d, fp->state.Y + fwdY * d));
            }
            fp->state.terrainAheadNearM = maxNear;
            fp->state.terrainAheadFarM  = std::max(maxNear, maxFar);
        }

        // Deliverable 3A: Shared physical world 3D clouds / thunderstorms / turbulence / air pockets / icing.
        // Every airborne plane samples the SAME fixed physical (geoX, geoY, altM) weather map!
        if (!g_weatherField.IsInitialized()) {
            const double destM = (fp->state.DestX > 1000.0f) ? static_cast<double>(fp->state.DestX) : g_activeContractDestX;
            g_weatherField.BuildForContract(
                g_activeContractSeed, destM, fp->state.ridgeX, fp->state.ridgeAlt, g_activeContractDanger);
            g_eventScheduler.Reset(g_weatherField.ContractSeed());
            LogLine("WEATHER_FIELD_BUILT seed=" + std::to_string(g_weatherField.ContractSeed()) +
                    " cells=" + std::to_string(g_weatherField.Cells().size()) +
                    " destX=" + std::to_string(destM));
        }

        const double geoX = static_cast<double>(fp->state.X);
        const double geoY = fp->baseLateralOffsetM + static_cast<double>(fp->state.Y);
        const double altM = static_cast<double>(fp->state.Alt);
        const apbu::WeatherSample wx = g_weatherField.SampleAt(geoX, geoY, altM);
        if (idx == 0 || idx == 1) {
            g_lastWeatherSample[idx] = wx;
        }

        // Drive THIS plane's weather & ATJOutsideWorld visual copy (+0x44c / +0x450) from the sampled cell.
        // Soften takeoff / calm-air Turb scaling so takeoff & calm cruise never violently shake VFX!
        fp->state.Weather = wx.weather;
        fp->state.WeatherPower = wx.weatherPower;
        const float weatherTurb = wx.turbulenceIntensity * 0.65f;
        const float calmTakeoffDamp = (fp->state.Alt < 160.0f && wx.turbulenceIntensity < 0.15f) ? 0.25f : 1.0f;
        const float decayedVanillaTurb = (wx.turbulenceIntensity < 0.08f) ? (fp->state.Turb * 0.20f) : (fp->state.Turb * 0.55f);
        fp->state.Turb = std::clamp(std::max(decayedVanillaTurb, weatherTurb) * calmTakeoffDamp, 0.0f, 0.85f);

        const float clampedDt = std::clamp(dt, 0.001f, 0.05f);
        // Apply physical icing accumulation / low-altitude melt independently per plane
        if (wx.icingRatePerSec > 0.0f) {
            fp->state.IceL = std::min(1.0f, fp->state.IceL + wx.icingRatePerSec * clampedDt);
            fp->state.IceR = std::min(1.0f, fp->state.IceR + wx.icingRatePerSec * 0.96f * clampedDt);
        } else if (fp->state.Alt < 600.0f && (fp->state.IceL > 0.0f || fp->state.IceR > 0.0f)) {
            fp->state.IceL = std::max(0.0f, fp->state.IceL - 0.015f * clampedDt);
            fp->state.IceR = std::max(0.0f, fp->state.IceR - 0.015f * clampedDt);
        }

        // Apply physical turbulence & air-pocket downdraft gusts scaled by sampled cell intensity (360-deg roll wrap)
        if (wx.turbulenceIntensity > 0.05f || std::abs(wx.verticalGustMps) > 0.05f) {
            const double phase = geoX * 0.023 + geoY * 0.017 + now * 3.1;
            const double rollGust = std::sin(phase) * std::cos(phase * 0.57) * static_cast<double>(wx.turbulenceIntensity) * 9.5;
            const double pitchGust = std::cos(phase * 0.83) * static_cast<double>(wx.turbulenceIntensity) * 4.2;
            fp->state.Roll  = static_cast<float>(apbu::AeroBetEngine::WrapRollDeg180(static_cast<double>(fp->state.Roll) + rollGust * clampedDt));
            fp->state.Pitch = static_cast<float>(std::clamp(static_cast<double>(fp->state.Pitch) + pitchGust * clampedDt, -45.0, 45.0));
            if (std::abs(wx.verticalGustMps) > 0.05f) {
                fp->state.VS = static_cast<float>(std::clamp(
                    static_cast<double>(fp->state.VS) + static_cast<double>(wx.verticalGustMps) * 0.45 * clampedDt, -35.0, 35.0));
            }
        }

        int prevBounce = fp->state.bounceCount;
        fp->aero.Step(fp->state, dt, g_fleet.aeroConfig);
        fp->state.Alt = std::max(0.0f, fp->state.Alt);
        fp->lastBetAltM = fp->state.Alt;
        fp->lastBetVsMps = fp->state.VS;
        fp->lastBetSpeedMps = fp->state.Speed;
        fp->lastBetPitchDeg = fp->state.Pitch;
        if (fp->lowVrAirborneLatched && (fp->state.Alt > 40.0f || fp->state.Speed >= 65.0f || fp->state.bCrashed || fp->state.bLanded)) {
            fp->lowVrAirborneLatched = false;
            if (idx == 0 || idx == 1) g_planeLowVrLatched[idx].store(false, std::memory_order_release);
        }
        if (fp->state.bApAutoDisconnected) {
            LogLine("AP_AUTO_DISCONNECT idx=" + std::to_string(idx) +
                    " fire=" + std::to_string((fp->state.bEngineFireL || fp->state.bEngineFireR || fp->state.bCabinFire) ? 1 : 0) +
                    " fuel=" + std::to_string(fp->state.Fuel) +
                    " eng=" + std::to_string((fp->state.bEng0 ? 1 : 0) + (fp->state.bEng1 ? 2 : 0)) +
                    " stall=" + std::to_string(fp->state.bStall ? 1 : 0) +
                    " spin=" + std::to_string(fp->state.bSpin ? 1 : 0) +
                    " pullup=" + std::to_string(fp->state.bPullUp ? 1 : 0));
        }
        if (fp->state.bounceCount > prevBounce) {
            LogLine("TOUCHDOWN_BOUNCE idx=" + std::to_string(idx) +
                    " count=" + std::to_string(fp->state.bounceCount) +
                    " vs=" + std::to_string(fp->state.lastTouchdownVsMps) +
                    " porpoise=" + std::to_string(fp->state.bPorpoising ? 1 : 0) +
                    " hull=" + std::to_string(fp->state.Hull));
        }

        // Deliverable 3B: Independent asynchronous per-plane random hazard scheduler (zero cross-plane bleed!)
        if (auto ev = g_eventScheduler.StepPlane(
                idx, true, fp->state.bAirborne, fp->state.bCrashed, fp->state.bLanded,
                fp->state.Alt, fp->state.Speed, wx, clampedDt)) {
            g_pendingCmdQueue.Enqueue(
                "SPAWN_HAZARD " + std::to_string(ev->planeIdx) + " " +
                std::to_string(static_cast<int>(ev->kind)) + " " +
                std::to_string(ev->side));
            if (ev->fromLightning) {
                g_pendingCmdQueue.Enqueue("STORM_LIGHTNING " + std::to_string(ev->planeIdx));
            }
            LogLine(std::string(ev->fromLightning ? "STORM_LIGHTNING_HAZARD" : "ASYNC_PLANE_HAZARD") +
                    " plane=" + std::to_string(ev->planeIdx) +
                    " kind=" + std::to_string(static_cast<int>(ev->kind)) +
                    " side=" + std::to_string(ev->side) +
                    " geoX=" + std::to_string(static_cast<int>(geoX)) +
                    " geoY=" + std::to_string(static_cast<int>(geoY)) +
                    " alt=" + std::to_string(static_cast<int>(altM)));
        }

        // Deliverable 9: Exact IsValidSurvivor crash rule:
        // Continue day, evacuate crashed-plane players (regardless of distance), & switch treadmill ONLY if
        // another plane satisfies !bCrashed && occupantCrewCount >= 1 && (bAirborne || Speed >= 4.0f);
        // otherwise allow normal GameOver / Next Day + full twin reset!
        apbu::FlightState writeBack = fp->state;
        if (fp->state.bCrashed) {
            const int validSurvIdx = g_fleet.FindValidSurvivor(idx);
            if (validSurvIdx >= 0) {
                writeBack.bCrashed = false;
                if (!fp->evacuated) {
                    fp->evacuated = true;
                    g_otherPlaneHidden.store(false, std::memory_order_release);
                    if (ResolveActiveLocalPlaneIdx() == idx) {
                        g_localPlaneIdx.store(validSurvIdx, std::memory_order_release);
                    }
                    // Immediately snap surviving plane + its items back to its parked treadmill origin
                    // BEFORE Lua teleports evacuated players, so they never land 3 km away!
                    if (auto* sp = g_fleet.GetPlane(validSurvIdx); sp && sp->actorPtr && g_parkedOriginValid[validSurvIdx]) {
                        double sox = 0.0, soy = 0.0, soz = 0.0;
                        void* survActor = reinterpret_cast<void*>(sp->actorPtr);
                        const auto& dstOrig = g_parkedOriginsCm[validSurvIdx];
                        if (SafeGetActorWorldPos(survActor, sox, soy, soz)) {
                            double sdx = dstOrig.x - sox, sdy = dstOrig.y - soy, sdz = dstOrig.z - soz;
                            if ((sdx * sdx + sdy * sdy + sdz * sdz) > (5.0 * 5.0)) {
                                SafeSetActorLocRot(survActor, dstOrig.x, dstOrig.y, dstOrig.z, 0.0, true);
                                ShiftPlaneItemsByDelta(validSurvIdx, sdx, sdy, sdz);
                            }
                        }
                    }
                    g_pendingCmdQueue.Enqueue("EVAC_PLANE " + std::to_string(idx) + " " + std::to_string(validSurvIdx));
                    LogLine("VALID_SURVIVOR_EVAC crashed=" + std::to_string(idx) +
                            " survivor=" + std::to_string(validSurvIdx));
                }
            } else {
                // No valid survivor -> end day cleanly, silence warnings, mirror crash to Plane #1 if Plane #2 crashed!
                g_audio.ClearAllWarnings();
                if (!fp->evacuated) {
                    fp->evacuated = true;
                    g_pendingCmdQueue.Enqueue("NEXT_DAY_CRASH_END " + std::to_string(idx));
                    LogLine("NO_VALID_SURVIVOR_CRASH_END crashed=" + std::to_string(idx));
                    if (idx != 0) {
                        if (auto* p0 = g_fleet.GetPlane(0); p0 && p0->actorPtr != 0) {
                            p0->state.bCrashed = true;
                            p0->state.Hull = 0.0f;
                            WriteFlightToActor(reinterpret_cast<void*>(p0->actorPtr), p0->state);
                        }
                    }
                }
            }
        }
        WriteFlightToActor(plane, writeBack);
    }

    // Update lock-free per-plane airborne/speed snapshots & smooth (Speed/60)^2 takeoff shake
    if (idx == 0 || idx == 1) {
        g_planeAirborneSnap[idx].store(fp->state.bAirborne, std::memory_order_release);
        g_planeSpeedSnap[idx].store(fp->state.Speed, std::memory_order_release);
    }
    fp->takeoffShakeIntensity = apbu::ComputeTakeoffShakeIntensity(fp->state.Speed, fp->state.Alt, fp->state.bAirborne);
    if (!fp->state.bAirborne &&
        fp->takeoffShakeIntensity > 0.005f &&
        gsLive && g_origMultiShake &&
        apbu::ShouldApplyPlaneShakeToLocalPlayer(idx, ResolveActiveLocalPlaneIdx(), fp->state.bAirborne, fp->state.Speed) &&
        (now - g_lastTakeoffShakeSec.load(std::memory_order_relaxed)) >= 0.05) {
        g_lastTakeoffShakeSec.store(now, std::memory_order_relaxed);
        g_origMultiShake(gsLive, fp->takeoffShakeIntensity * 0.45f);
    }

    // Track airborne Roll continuity & play quiet spacious Airbus AP disconnect chime on EVERY bAP true->false transition
    // (both manual disconnect and alarm auto-disconnect, without disrupting higher-priority active stall/fire alerts!)
    fp->wasAirborneLastTick = fp->state.bAirborne;
    if (fp->state.bAirborne) {
        fp->lastAirborneRoll = fp->state.Roll;
    }
    if (fp->prevAP && !fp->state.bAP && !fp->state.bCrashed &&
        SafeCallGetObj(g_fnGetGameState, plane) != nullptr &&
        (g_fleet.PlaneCount() <= 1 || idx == ResolveActiveLocalPlaneIdx())) {
        g_audio.TriggerOneShot(apbu::WarningId::ApDisconnect);
        LogLine("AP_DISCONNECT_CHIME idx=" + std::to_string(idx) +
                " auto=" + std::to_string(fp->state.bApAutoDisconnected ? 1 : 0));
    }
    fp->prevAP = fp->state.bAP;

    // Update lock-free active-plane index for ATJGameMode::Tick (Phase 1->2->3 transition)
    int localIdxNow = ResolveActiveLocalPlaneIdx();
    {
        auto makeSummary = [&](int i) {
            apbu::PlanePhaseSummary s{};
            if (const auto* pl = g_fleet.GetPlane(i)) {
                s.valid = pl->active && pl->actorPtr != 0;
                s.airborne = pl->state.bAirborne;
                s.crashed = pl->state.bCrashed;
                s.landed = pl->state.bLanded;
                s.speed = pl->state.Speed;
                s.throttle = pl->state.Throttle;
                s.alt = pl->state.Alt;
            }
            return s;
        };
        int gmIdx = apbu::SelectGameModeActivePlaneIdx(makeSummary(0), makeSummary(1), localIdxNow);
        g_gmActivePlaneIdx.store(gmIdx, std::memory_order_release);
    }

    // Prepare 60 FPS treadmill snapshot (drive ONLY the OTHER plane; NEVER teleport the local plane!)
    if (g_fleet.PlaneCount() >= 2 && g_parkedOriginValid[0] && g_parkedOriginValid[1]) {
        const auto* p0 = g_fleet.GetPlane(0);
        const auto* p1 = g_fleet.GetPlane(1);
        if (p0 && p1 && p0->initialized && p1->initialized && p0->actorPtr && p1->actorPtr) {
            doTreadmill = true;
            // Do not lower an occupied, parked cabin through the airport's kill volume
            // when the host boards the other plane. The cockpit/HUD still uses localIdxNow.
            const apbu::FleetPlane* fleet[2] = {p0,p1};
            bool occupied[2]{};
            for (int i=0;i<2;++i) {
                if (fleet[i]->occupantCrewCount>0) g_lastOccupantAt[i] = now;
                occupied[i] = !fleet[i]->state.bCrashed && now - g_lastOccupantAt[i] < 2.0;
            }
            tmLocalIdx = localIdxNow;
            const int altIdx = 1-localIdxNow;
            const auto& other = fleet[altIdx]->state;
            const auto& local = fleet[localIdxNow]->state;
            if (occupied[altIdx] && ((!other.bAirborne && other.Speed < 1.0f &&
                  (local.bAirborne || local.Speed >= 1.0f)) || local.Alt > other.Alt + 5.0f))
                tmLocalIdx = altIdx;
            if (g_hasRemotePlayers.load(std::memory_order_acquire)) tmLocalIdx=0;
            keepOtherVisible = occupied[1-tmLocalIdx] || tmLocalIdx != localIdxNow;
            tmLocalActor = reinterpret_cast<void*>((tmLocalIdx == 0) ? p0->actorPtr : p1->actorPtr);
            tmOtherActor = reinterpret_cast<void*>((tmLocalIdx == 0) ? p1->actorPtr : p0->actorPtr);
            tmOrigins[0] = g_parkedOriginsCm[0];
            tmOrigins[1] = g_parkedOriginsCm[1];
            tmF0 = p0->state;
            tmF1 = p1->state;
        }
    }

    // Inter-aircraft collision physics (Hull damage, high-impulse Engine Fire, Glass Window shatter)
    auto colls = docked ? std::vector<apbu::CollisionEvent>{} : g_fleet.CheckInterPlaneCollisions(now);
    for (const auto& ev : colls) {
        auto* pA = g_fleet.GetPlane(ev.planeA);
        auto* pB = g_fleet.GetPlane(ev.planeB);
        if (pA && pA->actorPtr) {
            WriteFlightToActor(reinterpret_cast<void*>(pA->actorPtr), pA->state);
            if (ev.shatterLeft_A || ev.shatterRight_A) {
                ShatterPlaneWindows(reinterpret_cast<void*>(pA->actorPtr), ev.shatterLeft_A, ev.shatterRight_A);
                g_pendingCmdQueue.Enqueue("SHATTER_WINDOW " + std::to_string(ev.planeA) + " " + (ev.shatterRight_A ? "1" : "0"));
            }
            if (ev.igniteEngineL_A) { pA->collisionFireGraceUntilL = now + 1.5; g_pendingCmdQueue.Enqueue("ENGINE_FIRE " + std::to_string(ev.planeA) + " 0"); }
            if (ev.igniteEngineR_A) { pA->collisionFireGraceUntilR = now + 1.5; g_pendingCmdQueue.Enqueue("ENGINE_FIRE " + std::to_string(ev.planeA) + " 1"); }
        }
        if (pB && pB->actorPtr) {
            WriteFlightToActor(reinterpret_cast<void*>(pB->actorPtr), pB->state);
            if (ev.shatterLeft_B || ev.shatterRight_B) {
                ShatterPlaneWindows(reinterpret_cast<void*>(pB->actorPtr), ev.shatterLeft_B, ev.shatterRight_B);
                g_pendingCmdQueue.Enqueue("SHATTER_WINDOW " + std::to_string(ev.planeB) + " " + (ev.shatterRight_B ? "1" : "0"));
            }
            if (ev.igniteEngineL_B) { pB->collisionFireGraceUntilL = now + 1.5; g_pendingCmdQueue.Enqueue("ENGINE_FIRE " + std::to_string(ev.planeB) + " 0"); }
            if (ev.igniteEngineR_B) { pB->collisionFireGraceUntilR = now + 1.5; g_pendingCmdQueue.Enqueue("ENGINE_FIRE " + std::to_string(ev.planeB) + " 1"); }
        }
        LogLine("INTERPLANE_COLLISION dmg=" + std::to_string(ev.hullDamage) +
                " relSpd=" + std::to_string(ev.relSpeedMps) +
                " fireA=" + std::to_string((ev.igniteEngineL_A || ev.igniteEngineR_A) ? 1 : 0) +
                " fireB=" + std::to_string((ev.igniteEngineL_B || ev.igniteEngineR_B) ? 1 : 0) +
                " winA=" + std::to_string((ev.shatterLeft_A || ev.shatterRight_A) ? 1 : 0) +
                " winB=" + std::to_string((ev.shatterLeft_B || ev.shatterRight_B) ? 1 : 0));
    }

    // Any-plane arrival settlement (even with 0 passengers or if Plane #1 stayed parked!)
    if (livePhase >= 2 && livePhase <= 5 && g_fleet.TryLatchArrival(idx)) {
        g_pendingCmdQueue.Enqueue("SETTLE_WINNER " + std::to_string(idx));
        LogLine("SETTLE_WINNER idx=" + std::to_string(idx) + " x=" + std::to_string(fp->state.X) +
                " dest=" + std::to_string(fp->state.DestX));
        // Mirror arrival/landed state onto Plane #1 actor so native TrashJet settlement UI fires
        if (idx != g_fleet.PrimaryIndex()) {
            if (auto* prim = g_fleet.GetPlane(g_fleet.PrimaryIndex()); prim && prim->actorPtr != 0) {
                prim->state.X = prim->state.DestX;
                prim->state.Alt = 0.0f;
                prim->state.Speed = 0.0f;
                prim->state.VS = 0.0f;
                prim->state.bLanded = true;
                prim->state.bAirborne = false;
                prim->state.bCrashed = false;
                WriteFlightToActor(reinterpret_cast<void*>(prim->actorPtr), prim->state);
            }
        }
    }

    // Deliverables 8 & 12: Aggregate Airbus FWC warnings strictly during live airborne flight!
    // Call g_audio.ClearAllWarnings() whenever no plane is airborne OR in Lobby/Boarding/Landed/Results/GameOver!
    bool anyAirborneNow = false;
    for (size_t i = 0; i < g_fleet.PlaneCount(); ++i) {
        const auto* pl = g_fleet.GetPlane(static_cast<int>(i));
        if (pl && pl->active && !pl->state.bCrashed && pl->state.bAirborne) {
            anyAirborneNow = true;
            break;
        }
    }
    g_anyPlaneAirborneSnap.store(anyAirborneNow, std::memory_order_release);

    if (gsLive == nullptr || apbu::ShouldSilenceWarningsForPhase(livePhase, anyAirborneNow)) {
        if (g_audio.GetActiveWarnings().AnyActive() || g_audio.HasPendingOneShot() || g_audio.GetFireChimeCount() > 0) {
            g_audio.ClearAllWarnings();
        }
    } else {
        apbu::ActiveWarnings warn{};
        // Per-plane alert focus: local active plane drives cockpit warnings so a sealed/parked plane never gets cross-plane alarms
        const int warnPlaneIdx = (g_fleet.PlaneCount() > 1) ? localIdxNow : 0;
        if (const auto* pl = g_fleet.GetPlane(warnPlaneIdx); pl && pl->active && !pl->state.bCrashed && pl->state.bAirborne) {
            if (pl->state.bEngineFireL || pl->state.bEngineFireR || pl->state.bCabinFire) warn.engineFire = true;
            if (pl->state.bStall) warn.stall = true;
            if (pl->state.bPullUp) warn.pullUp = true;
            if (pl->state.bTerrainAhead) warn.terrainAhead = true;
            if (pl->state.bSinkRate) warn.sinkRate = true;
            if (pl->state.bTooLowGear) warn.tooLowGear = true;
            if (pl->state.bTooLowFlaps) warn.tooLowFlaps = true;
            if (pl->state.bOverspeed) warn.overspeed = true;
            if (pl->state.bBankAngle) warn.bankAngle = true;
        }
        warn.dualInput = g_audio.GetActiveWarnings().dualInput;
        g_audio.SetActiveWarnings(warn);
    }

    if (!prevCrashed && fp->state.bCrashed) {
        LogLine("PLANE_CRASHED idx=" + std::to_string(idx) + " survivors=" + std::to_string(g_fleet.SurvivingCount()));
    }

    } // unlock g_stateMu before UE5 SetActorLocationAndRotation!

    if (doTreadmill && tmLocalActor && tmOtherActor) {
        int tmOtherIdx = 1 - tmLocalIdx;
        const auto riders = CaptureCabinRiders(tmLocalActor, tmOtherActor, tmF0.bAirborne || tmF1.bAirborne || tmF0.Speed>1 || tmF1.Speed>1);
        bool prevHidden = g_otherPlaneHidden.load(std::memory_order_acquire);
        auto poseLocal = apbu::ComputeTreadmillWorldPos(tmLocalIdx, tmLocalIdx, tmOrigins, tmF0, tmF1, prevHidden);
        auto poseOther = apbu::ComputeTreadmillWorldPos(tmLocalIdx, tmOtherIdx, tmOrigins, tmF0, tmF1, prevHidden);
        // Actor movement replication drives both the secondary hull and its
        // collision components. Keep the two spawn points only after docking.
        if (docked) {
            poseOther.shouldHide = false;
            poseOther.distM = std::hypot(tmOrigins[1].x-tmOrigins[0].x,tmOrigins[1].y-tmOrigins[0].y)/100.;
            poseOther.worldX = tmOrigins[tmOtherIdx].x;
            poseOther.worldY = tmOrigins[tmOtherIdx].y;
            poseOther.worldZ = tmOrigins[tmOtherIdx].z;
            poseOther.relYawDeg = 0.0;
        }

        // Local player's plane stays stationary at parked origin (0 cm jumping!).
        // Only restore if drifted > 5 cm after switching active plane mid-flight / evac.
        double lx = 0.0, ly = 0.0, lz = 0.0;
        if (SafeGetActorWorldPos(tmLocalActor, lx, ly, lz)) {
            double dlx = poseLocal.worldX - lx, dly = poseLocal.worldY - ly, dlz = poseLocal.worldZ - lz;
            double yaw = 0;
            if ((dlx * dlx + dly * dly + dlz * dlz) > (5.0 * 5.0) ||
                (SafeGetActorYawDeg(tmLocalActor,yaw) && std::abs(yaw) > 0.1)) {
                SafeSetActorLocRot(tmLocalActor, poseLocal.worldX, poseLocal.worldY, poseLocal.worldZ, 0.0, true);
                ShiftPlaneItemsByDelta(tmLocalIdx, dlx, dly, dlz);
                RebaseRiders(riders, tmLocalActor);
            }
        }

        // Smoothly position ONLY the OTHER plane & its unheld ATJItems at 60 FPS relative to the local plane!
        double ox = 0.0, oy = 0.0, oz = 0.0;
        if (SafeGetActorWorldPos(tmOtherActor, ox, oy, oz)) {
            double dox = poseOther.worldX - ox, doy = poseOther.worldY - oy, doz = poseOther.worldZ - oz;
            double yaw = 0;
            if ((dox * dox + doy * doy + doz * doz) > (0.25 * 0.25) || (SafeGetActorYawDeg(tmOtherActor,yaw) && std::abs(apbu::WrapAngleDeg180(yaw-poseOther.relYawDeg)) > 0.1)) {
                SafeSetActorLocRot(tmOtherActor, poseOther.worldX, poseOther.worldY, poseOther.worldZ, poseOther.relYawDeg, true);
                ShiftPlaneItemsByDelta(tmOtherIdx, dox, doy, doz);
                RebaseRiders(riders, tmOtherActor);
            }
        }

        g_treadmillLocalIdx.store(tmLocalIdx, std::memory_order_release);
        g_otherPlaneHidden.store(poseOther.shouldHide && !keepOtherVisible, std::memory_order_release);
        g_otherPlaneDistM.store(poseOther.distM, std::memory_order_release);
    }
}

// =========================================================================
// APBUTabLite owns room capacity across all editions.
void LoadConfigIni() {
    std::filesystem::path cfgPath = g_modDir / L"config.ini";
    std::ifstream f(cfgPath);
    if (!f.is_open()) return;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        auto trim = [](std::string& s) {
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.erase(s.begin());
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
        };
        trim(k); trim(v);
        try {
            if (k == "WarningVolume") { g_audioVolume = std::clamp(std::stof(v), 0.0f, 1.0f); g_audio.SetVolume(g_audioVolume); }
            else if (k == "PaPreemptOnHighWarning") g_paPreempt = (v == "1" || v == "true");
            else if (k == "VmoOverspeedMps") g_fleet.aeroConfig.vmoOverspeedMps = std::stod(v);
            else if (k == "VfeFlapsOverspeedMps") g_fleet.aeroConfig.vfeFlapsOverspeedMps = std::clamp(std::stod(v), 50.0, 140.0);
            else if (k == "StallSpeedCleanMps") g_fleet.aeroConfig.stallSpeedCleanMps = std::clamp(std::stod(v), 12.0, 80.0);
            else if (k == "StallSpeedFlapsMps") g_fleet.aeroConfig.stallSpeedFlapsMps = std::clamp(std::stod(v), 10.0, 70.0);
            else if (k == "BankAngleWarnDeg") g_fleet.aeroConfig.bankAngleWarnDeg = std::stod(v);
            else if (k == "EnableBetAero") g_fleet.aeroConfig.enabled = (v == "1" || v == "true");
            else if (k == "AutoTrim") g_fleet.aeroConfig.autoTrimEnabled = (v == "1" || v == "true");
            else if (k == "CgShiftScale") g_fleet.aeroConfig.cgShiftScale = std::clamp(std::stod(v), 0.0, 5.0);
            else if (k == "TailStaticIncidenceDeg") g_fleet.aeroConfig.tailStaticIncidenceDeg = std::clamp(std::stod(v), -8.0, 4.0);
            else if (k == "ThrustPitchArmM") g_fleet.aeroConfig.thrustPitchArmM = std::clamp(std::stod(v), -2.0, 3.0);
            else if (k == "ApproachWarnDistNm") g_fleet.aeroConfig.approachWarnDistNm = std::clamp(std::stod(v), 0.5, 10.0);
            else if (k == "TooLowGearAltM") g_fleet.aeroConfig.tooLowGearAltM = std::clamp(std::stod(v), 50.0, 600.0);
            else if (k == "TooLowFlapsAltM") g_fleet.aeroConfig.tooLowFlapsAltM = std::clamp(std::stod(v), 30.0, 450.0);
            else if (k == "LandingBounceEnabled") g_fleet.aeroConfig.landingBounceEnabled = (v == "1" || v == "true");
            else if (k == "HardLandingBounceVsMps") g_fleet.aeroConfig.hardLandingBounceVsMps = std::clamp(std::stod(v), 1.0, 8.0);
        } catch (...) {}
    }
}

void ClearFleetStateLocked() {
    {
        std::lock_guard<std::mutex> mlk(g_mapMu);
        g_objToPlane.clear();
        g_liveCrew.clear();
        g_mappedStations.clear();
        g_stationAddrs.clear();
        g_planeItems[0].clear();
        g_planeItems[1].clear();
        g_toiletSeatMap.clear();
    }
    {
        std::lock_guard<std::mutex> hlk(g_hazardAttachMu);
        g_pendingHazardAttachments.clear();
    }
    {
        std::lock_guard<std::mutex> tlk(g_tugMu);
        g_tugPrevPoses.clear();
    }
    {
        std::lock_guard<std::mutex> plk(g_paxRouteMu);
        g_paxRoutes.clear();
    }
    for (int i = 0; i < 2; ++i) {
        g_planeLowVrLatched[i].store(false, std::memory_order_release);
        g_planeAirborneSnap[i].store(false, std::memory_order_release);
        g_planeSpeedSnap[i].store(0.0f, std::memory_order_release);
        g_planeDecompressedSnap[i].store(false, std::memory_order_release);
    }
    g_anyPlaneAirborneSnap.store(false, std::memory_order_release);
    g_gamePhaseSnap.store(0, std::memory_order_release);
    g_localPawnPtr.store(0, std::memory_order_release);
    g_localPlaneIdx.store(0, std::memory_order_release);
    g_gmActivePlaneIdx.store(0, std::memory_order_release);
    g_treadmillLocalIdx.store(0, std::memory_order_release);
    g_hasRemotePlayers.store(false, std::memory_order_release);
    g_lastOccupantAt[0] = g_lastOccupantAt[1] = -100.0;
    g_otherPlaneHidden.store(false, std::memory_order_release);
    g_otherPlaneDistM.store(0.0, std::memory_order_release);
    g_planeCount.store(0, std::memory_order_release);
    g_planeActors[0].store(0, std::memory_order_release);
    g_planeActors[1].store(0, std::memory_order_release);
    std::lock_guard<std::mutex> lk(g_stateMu);
    g_captain={};
    g_parkedOriginsCm[0] = {};
    g_parkedOriginsCm[1] = {};
    g_parkedOriginValid[0] = false;
    g_parkedOriginValid[1] = false;
    g_fleet.Reset();
    g_sharedWeights.ResetAllWeights();
    g_weightsActive = false;
    g_cgTargets = {};
    g_weatherField.Clear();
    g_pendingContractCells.clear();
    g_activeContractSeed = 0;
    g_activeContractDestX = 12000.0;
    g_activeContractRidgeX = 0.0;
    g_activeContractRidgeAlt = 0.0;
    g_activeContractDanger = 2;
    g_lastWeatherSample[0] = {};
    g_lastWeatherSample[1] = {};
    g_eventScheduler.Reset(0xA3201001u);
    g_pendingCmdQueue.ClearForReset();
    g_lastPlaneTickSec.store(0.0);
    g_paMixer.Clear();
    g_audio.ClearAllWarnings();
}

// Ignore in-flight updates from the old level until Lua observes a passive world.
bool g_travelling=false; // guarded by g_ipcMu
// Caller MUST hold g_ipcMu!
void ProcessIncomingIpcLocked() {
    static bool s_loggedPassive = false;

    const std::filesystem::path tmpInPath = g_ipcDir / L"from_lua.tmp";
    const std::filesystem::path inPath    = g_ipcDir / L"from_lua.txt";

    // Atomically promote any complete staged snapshot from Lua before reading
    apbu::PromoteTempSnapshotAtomic(tmpInPath, inPath);

    uint64_t seq = 0;
    std::vector<std::string> inLines;
    if (!apbu::ReadCompleteSnapshot(inPath, seq, inLines)) return;
    if (seq == g_lastIpcSeq) return;
    g_lastIpcSeq = seq;

    for (const std::string& line : inLines) {
        if (line.empty()) continue;
        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;
        if (g_travelling) {
            if (line != "SET_HOST_MODE 0") continue;
            g_travelling=false;
        }
        if (cmd == "HOOK_CREW") {
            uintptr_t ptr = 0;
            iss >> std::hex >> ptr;
            void* vtbl = nullptr;
            if (ptr && !g_crewVtbl && SafeReadPtr(reinterpret_cast<void*>(ptr), vtbl) && vtbl) {
                g_crewVtbl = reinterpret_cast<void**>(vtbl);
                g_vtblCrew.store(reinterpret_cast<uintptr_t>(vtbl), std::memory_order_release);
                if (PatchVtableSlot(g_crewVtbl, kVtbl_Crew_ServerPilot, reinterpret_cast<void*>(&Hook_ServerPilot), reinterpret_cast<void**>(&g_origServerPilot))) {
                    LogLine("HOOKED ATJCrew::ServerPilot_Implementation orig=" + std::to_string(reinterpret_cast<uintptr_t>(g_origServerPilot)));
                }
            }
        } else if (cmd == "HOOK_PC") {
            uintptr_t ptr = 0;
            iss >> std::hex >> ptr;
            void* vtbl = nullptr;
            if (ptr && !g_pcVtbl && SafeReadPtr(reinterpret_cast<void*>(ptr), vtbl) && vtbl) {
                g_pcVtbl = reinterpret_cast<void**>(vtbl);
                if (PatchVtableSlot(g_pcVtbl, kVtbl_PC_ServerPA, reinterpret_cast<void*>(&Hook_ServerPA), reinterpret_cast<void**>(&g_origServerPA))) {
                    LogLine("HOOKED ATJPlayerController::ServerPA_Implementation orig=" + std::to_string(reinterpret_cast<uintptr_t>(g_origServerPA)));
                }
            }
        } else if (cmd == "HOOK_PLANE") {
            uintptr_t ptr = 0;
            double lat = 0.0;
            iss >> std::hex >> ptr >> std::dec >> lat;
            if (ptr) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                bool isNew = (g_fleet.FindPlaneByActor(ptr) < 0);
                const auto oldCount = g_fleet.PlaneCount();
                int idx = g_fleet.RegisterPlane(ptr, lat);
                if (g_weightsActive && g_fleet.PlaneCount() != oldCount) {
                    if (auto* fp = g_fleet.GetPlane(idx)) fp->mixer.CopyWeightsFrom(g_sharedWeights);
                }
                if (idx >= 0 && idx < 2) {
                    g_planeActors[idx].store(ptr, std::memory_order_release);
                    int cnt = static_cast<int>(g_fleet.PlaneCount());
                    if (cnt > 2) cnt = 2;
                    g_planeCount.store(cnt, std::memory_order_release);
                }
                if (isNew) {
                    LogLine("REGISTERED_PLANE idx=" + std::to_string(idx) + " lat=" + std::to_string(lat));
                }
                void* vtbl = nullptr;
                if (!g_planeVtbl && SafeReadPtr(reinterpret_cast<void*>(ptr), vtbl) && vtbl) {
                    g_planeVtbl = reinterpret_cast<void**>(vtbl);
                    g_vtblPlane.store(reinterpret_cast<uintptr_t>(vtbl), std::memory_order_release);
                    if (PatchVtableSlot(g_planeVtbl, kVtbl_Plane_BeginPlay, reinterpret_cast<void*>(&Hook_PlaneBeginPlay), reinterpret_cast<void**>(&g_origPlaneBeginPlay))) {
                        LogLine("HOOKED ATJPlane::BeginPlay orig=" + std::to_string(reinterpret_cast<uintptr_t>(g_origPlaneBeginPlay)));
                    }
                    if (PatchVtableSlot(g_planeVtbl, kVtbl_Plane_Tick, reinterpret_cast<void*>(&Hook_PlaneTick), reinterpret_cast<void**>(&g_origPlaneTick))) {
                        LogLine("HOOKED ATJPlane::Tick orig=" + std::to_string(reinterpret_cast<uintptr_t>(g_origPlaneTick)));
                    }
                }
            }
        } else if (cmd == "MAP_SEAT") {
            uintptr_t seat = 0;
            int pidx = 0;
            double w = 1.0;
            iss >> std::hex >> seat >> std::dec >> pidx >> w;
            if (seat && (pidx == 0 || pidx == 1)) {
                uintptr_t v = 0;
                if (!g_vtblStation.load(std::memory_order_relaxed) && SafeReadVtbl(reinterpret_cast<void*>(seat), v)) {
                    g_vtblStation.store(v, std::memory_order_release);
                }
                {
                    std::lock_guard<std::mutex> mlk(g_mapMu);
                    g_objToPlane[seat] = pidx;
                    g_mappedStations[seat] = pidx;
                    g_stationAddrs.insert(seat);
                }
            }
            std::lock_guard<std::mutex> lk(g_stateMu);
            g_fleet.MapSeatToPlane(seat, pidx);
            if (!g_weightsActive) if (auto* fp = g_fleet.GetPlane(pidx)) fp->mixer.SetSeatWeight(seat, w);
        } else if (cmd == "MAP_STATION") {
            uintptr_t stPtr = 0;
            int pidx = 0;
            iss >> std::hex >> stPtr >> std::dec >> pidx;
            if (stPtr && (pidx == 0 || pidx == 1)) {
                uintptr_t v = 0;
                if (!g_vtblStation.load(std::memory_order_relaxed) && SafeReadVtbl(reinterpret_cast<void*>(stPtr), v)) {
                    g_vtblStation.store(v, std::memory_order_release);
                }
                std::lock_guard<std::mutex> mlk(g_mapMu);
                g_objToPlane[stPtr] = pidx;
                g_mappedStations[stPtr] = pidx;
                g_stationAddrs.insert(stPtr);
            }
        } else if (cmd == "LOCAL_PAWN") {
            uintptr_t pawnPtr = 0;
            int pidx = 0;
            iss >> std::hex >> pawnPtr >> std::dec >> pidx;
            g_localPawnPtr.store(pawnPtr, std::memory_order_release);
            g_localPlaneIdx.store((pidx == 1) ? 1 : 0, std::memory_order_release);
        } else if (cmd == "MAP_PAX") {
            uintptr_t pxPtr = 0;
            int pidx = -1;
            iss >> std::hex >> pxPtr >> std::dec >> pidx;
            if (pxPtr) {
                std::lock_guard<std::mutex> mlk(g_mapMu);
                if (pidx == 0 || pidx == 1) g_objToPlane[pxPtr] = pidx;
                else g_objToPlane.erase(pxPtr);
            }
        } else if (cmd == "PAX_ROUTE") {
            uintptr_t pxPtr = 0;
            int targetPlane = 0, nWps = 0;
            iss >> std::hex >> pxPtr >> std::dec >> targetPlane >> nWps;
            if (pxPtr && nWps > 0 && nWps <= 16) {
                PaxRoute rt{};
                rt.targetPlane = targetPlane;
                rt.idx = 0;
                for (int wi = 0; wi < nWps; ++wi) {
                    double wx = 0, wy = 0, wz = 0;
                    if (iss >> wx >> wy >> wz) {
                        rt.wps.push_back({wx, wy, wz});
                    }
                }
                if (!rt.wps.empty()) {
                    std::lock_guard<std::mutex> plk(g_paxRouteMu);
                    g_paxRoutes[pxPtr] = std::move(rt);
                }
            }
        } else if (cmd == "PAX_ROUTE_CLEAR") {
            uintptr_t pxPtr = 0;
            iss >> std::hex >> pxPtr;
            if (pxPtr) {
                std::lock_guard<std::mutex> plk(g_paxRouteMu);
                g_paxRoutes.erase(pxPtr);
            }
        } else if (cmd == "CAPTURE_VTBL") {
            std::string kind;
            uintptr_t objPtr = 0;
            iss >> kind >> std::hex >> objPtr;
            uintptr_t v = 0;
            if (objPtr && SafeReadVtbl(reinterpret_cast<void*>(objPtr), v)) {
                uintptr_t prev = 0;
                if (kind == "item") prev = g_vtblItem.exchange(v, std::memory_order_acq_rel);
                else if (kind == "hazard") prev = g_vtblHazard.exchange(v, std::memory_order_acq_rel);
                else if (kind == "pax") prev = g_vtblPax.exchange(v, std::memory_order_acq_rel);
                else if (kind == "station") prev = g_vtblStation.exchange(v, std::memory_order_acq_rel);
                else if (kind == "crew") prev = g_vtblCrew.exchange(v, std::memory_order_acq_rel);
                else if (kind == "plane") prev = g_vtblPlane.exchange(v, std::memory_order_acq_rel);
                if (prev == 0) {
                    LogLine("CAPTURED_VTBL kind=" + kind + " vtbl=" + std::to_string(v));
                }
            }
        } else if (cmd == "CG") {
            int pidx = 0, occCount = 0;
            double massKg = 0.0, cgX = 0.0, cgY = 0.0;
            if (iss >> pidx >> massKg >> cgX >> cgY >> occCount) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                if (pidx >= 0 && static_cast<size_t>(pidx) < g_cgTargets.size()) {
                    g_cgTargets[pidx] = {massKg, cgX, cgY, occCount, true};
                }
            }
        } else if (cmd == "TRIM") {
            double delta = 0.0;
            if (iss >> delta) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                for (size_t i = 0; i < g_fleet.PlaneCount(); ++i) {
                    if (auto* fp = g_fleet.GetPlane(static_cast<int>(i))) {
                        fp->state.manualPitchTrimDeg = std::clamp(fp->state.manualPitchTrimDeg + delta, -8.0, 8.0);
                    }
                }
                LogLine("MANUAL_TRIM delta=" + std::to_string(delta));
            }
        } else if (cmd == "TRIM_RESET") {
            std::lock_guard<std::mutex> lk(g_stateMu);
            for (size_t i = 0; i < g_fleet.PlaneCount(); ++i) {
                if (auto* fp = g_fleet.GetPlane(static_cast<int>(i))) {
                    fp->state.manualPitchTrimDeg = 0.0;
                }
            }
            LogLine("MANUAL_TRIM reset=0.0");
        } else if (cmd == "CMD_ACK") {
            uint64_t ackId = 0;
            if (iss >> ackId) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                g_pendingCmdQueue.AckUpTo(ackId);
            }
        } else if (cmd == "CONTRACT_WEATHER_BEGIN") {
            std::lock_guard<std::mutex> lk(g_stateMu);
            g_pendingContractCells.clear();
        } else if (cmd == "MAP_HAZARD") {
            uintptr_t hzPtr = 0;
            int pidx = -1;
            iss >> std::hex >> hzPtr >> std::dec >> pidx;
            if (hzPtr && (pidx == 0 || pidx == 1)) {
                uintptr_t hv = 0;
                if (!g_vtblHazard.load(std::memory_order_relaxed) && SafeReadVtbl(reinterpret_cast<void*>(hzPtr), hv)) {
                    g_vtblHazard.store(hv, std::memory_order_release);
                }
                std::lock_guard<std::mutex> mlk(g_mapMu);
                g_objToPlane[hzPtr] = pidx;
            }
        } else if (cmd == "REMOTE_PLAYERS") {
            int present = 0;
            if (iss >> present) {
                const bool next = (present != 0);
                if (g_hasRemotePlayers.exchange(next, std::memory_order_acq_rel) != next)
                    LogLine(next ? "REMOTE_CABINS native airport frame" : "REMOTE_CABINS local frame restored");
            }
        } else if (cmd == "CREW_ROSTER") {
            std::vector<uintptr_t> live;
            uintptr_t addr = 0;
            while (iss >> std::hex >> addr) if (addr) live.push_back(addr);
            std::lock_guard<std::mutex> mlk(g_mapMu);
            g_liveCrew.swap(live);
        } else if (cmd == "MAP_ITEM") {
            uintptr_t itPtr = 0;
            int pidx = -1;
            iss >> std::hex >> itPtr >> std::dec >> pidx;
            if (itPtr) {
                if (pidx == 0 || pidx == 1) {
                    uintptr_t iv = 0;
                    if (!g_vtblItem.load(std::memory_order_relaxed) && SafeReadVtbl(reinterpret_cast<void*>(itPtr), iv)) {
                        g_vtblItem.store(iv, std::memory_order_release);
                    }
                    std::lock_guard<std::mutex> mlk(g_mapMu);
                    g_objToPlane[itPtr] = pidx;
                    g_planeItems[1 - pidx].erase(itPtr);
                    g_planeItems[pidx].insert(itPtr);
                } else {
                    std::lock_guard<std::mutex> mlk(g_mapMu);
                    g_objToPlane.erase(itPtr);
                    g_planeItems[0].erase(itPtr);
                    g_planeItems[1].erase(itPtr);
                }
            }
        } else if (cmd == "MAP_TOILET") {
            uintptr_t stPtr = 0;
            iss >> std::hex >> stPtr;
            if (stPtr) {
                std::lock_guard<std::mutex> mlk(g_mapMu);
                g_toiletSeatMap[stPtr] = true;
            }
        } else if (cmd == "CREW_COUNTS") {
            int c0 = 0, c1 = 0;
            if (iss >> c0 >> c1) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                g_fleet.SetOccupantCrewCount(0, c0);
                g_fleet.SetOccupantCrewCount(1, c1);
            }
        } else if (cmd == "GAME_PHASE") {
            int ph = 0;
            if (iss >> ph) {
                uint8_t uPh = static_cast<uint8_t>(std::clamp(ph, 0, 255));
                g_gamePhaseSnap.store(uPh, std::memory_order_release);
                if (apbu::ShouldSilenceWarningsForPhase(uPh, g_anyPlaneAirborneSnap.load(std::memory_order_acquire))) {
                    g_audio.ClearAllWarnings();
                }
            }
        } else if (cmd == "AIRPORT_READY") {
            int day=-1, here=-1;
            if (!(iss >> day >> here)) continue;
            std::lock_guard<std::mutex> lk(g_stateMu);
            const int phase=g_gamePhaseSnap.load();
            if (phase!=5 && phase!=6) continue;
            // The game zeroes only its chosen native actor after arrival.
            // Drop stale route coordinates for BOTH. Fuel, hull, door state,
            // seat ownership, passengers and the recorded winner stay intact.
            for (int i=0; i<2; ++i) {
                auto* p=g_fleet.GetPlane(i);
                if (!p || !p->actorPtr || p->state.bCrashed) continue;
                auto& f=p->state;
                f.X=f.Y=f.Alt=f.DestX=f.Heading=f.Pitch=f.Roll=0;
                f.VS=f.Speed=f.Throttle=f.ridgeX=f.ridgeAlt=0;
                f.bAirborne=false;
                f.bAP=false;
                p->lowVrAirborneLatched=false;
                p->wasAirborneLastTick=false;
                p->aero.Reset();
                WriteFlightToActor(reinterpret_cast<void*>(p->actorPtr), f);
            }
            g_pendingContractCells.clear();
            g_weatherField.Clear();
            g_lastWeatherSample[0]={};g_lastWeatherSample[1]={};
            g_activeContractRidgeX=g_activeContractRidgeAlt=0;
            LogLine("AIRPORT_READY day="+std::to_string(day)+" biome="+std::to_string(here)+
                    " winner="+std::to_string(g_fleet.SettlementWinner()));
        } else if (cmd == "NEXT_DAY_RESET") {
            for (int i = 0; i < 2; ++i) {
                g_planeLowVrLatched[i].store(false, std::memory_order_release);
                g_planeAirborneSnap[i].store(false, std::memory_order_release);
                g_planeSpeedSnap[i].store(0.0f, std::memory_order_release);
                g_planeDecompressedSnap[i].store(false, std::memory_order_release);
            }
            g_anyPlaneAirborneSnap.store(false, std::memory_order_release);
            g_otherPlaneHidden.store(false, std::memory_order_release);
            g_otherPlaneDistM.store(0.0, std::memory_order_release);
            g_localPlaneIdx.store(0, std::memory_order_release);
            g_gmActivePlaneIdx.store(0, std::memory_order_release);
            g_treadmillLocalIdx.store(0, std::memory_order_release);
            {
                std::lock_guard<std::mutex> hlk(g_hazardAttachMu);
                g_pendingHazardAttachments.clear();
            }
            {
                std::lock_guard<std::mutex> plk(g_paxRouteMu);
                g_paxRoutes.clear();
            }
            {
                // Prune destroyed item/hazard entries from g_objToPlane while preserving stations/seats!
                std::lock_guard<std::mutex> mlk(g_mapMu);
                g_planeItems[0].clear();
                g_planeItems[1].clear();
                for (auto it = g_objToPlane.begin(); it != g_objToPlane.end(); ) {
                    if (g_stationAddrs.find(it->first) == g_stationAddrs.end()) {
                        it = g_objToPlane.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
            std::lock_guard<std::mutex> lk(g_stateMu);
            g_fleet.ResetForNextDay();
            g_lastOccupantAt[0] = g_lastOccupantAt[1] = -100.0;
            g_activeContractSeed=0;
            g_activeContractDestX=12000.0;
            g_activeContractRidgeX=g_activeContractRidgeAlt=0;
            g_activeContractDanger=2;
            g_cgTargets = {};
            g_weatherField.Clear();
            g_pendingContractCells.clear();
            g_lastWeatherSample[0] = {};
            g_lastWeatherSample[1] = {};
            g_eventScheduler.Reset(0xA3201001u);
            g_pendingCmdQueue.ClearForReset();
            g_paMixer.Clear();
            g_audio.ClearAllWarnings();
            for (size_t i = 0; i < g_fleet.PlaneCount(); ++i) {
                if (auto* pl = g_fleet.GetPlane(static_cast<int>(i)); pl && pl->actorPtr != 0) {
                    WriteFlightToActor(reinterpret_cast<void*>(pl->actorPtr), pl->state);
                    auto* pb = reinterpret_cast<uint8_t*>(pl->actorPtr);
                    // Restore FULL Flags0 (0xE2: bGear=1|bPower=1|bEng0=1|bEng1=1) and Flags1 (0x00) to both copies!
                    SafeWriteU8(pb + kOff_Plane_Flags0, 0xE2u);
                    SafeWriteU8(pb + kOff_Plane_Flags1, 0x00u);
                    SafeWriteU8(pb + kOff_Plane_VisualFlags0, 0xE2u);
                    SafeWriteU8(pb + kOff_Plane_VisualFlags1, 0x00u);
                    SafeWriteI32(pb + kOff_Plane_BreachesNum, 0);
                    SafeWriteU16(pb + kOff_Plane_BlownWindows, 0);
                    SafeWriteU16(pb + kOff_Plane_PatchedWindows, 0);
                    SafeWriteF32(pb + kOff_Plane_SuctionStr, 0.0f);
                    SafeCallVoid(g_fnRefreshWindows, pb);
                }
            }
            LogLine("NEXT_DAY_RESET completed cleanly (twin states, fuel/hull/flags, weather, event timers, warnings & fire chime count reset)");
        } else if (cmd == "CONTRACT_CELL") {
            double cx = 0.0, cy = 0.0, cr = 0.0;
            int ctype = 0;
            float cpow = 0.5f;
            if (iss >> cx >> cy >> cr >> ctype >> cpow) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                apbu::WeatherCell3D cell{};
                cell.xM = cx;
                cell.yM = cy;
                cell.radiusM = cr;
                cell.halfHeightM = 0.0; // auto-filled by BuildForContract per weather type
                cell.type = static_cast<apbu::TJWeather>(std::clamp(ctype, 0, 4));
                cell.power = std::clamp(cpow, 0.1f, 1.0f);
                g_pendingContractCells.push_back(cell);
            }
        } else if (cmd == "CONTRACT_WEATHER") {
            uint32_t seed = 0;
            double destX = 12000.0, ridgeX = 0.0, ridgeAlt = 0.0;
            int danger = 2;
            if (iss >> seed >> destX >> ridgeX >> ridgeAlt >> danger) {
                std::lock_guard<std::mutex> lk(g_stateMu);
                g_activeContractSeed = seed;
                g_activeContractDestX = destX;
                g_activeContractRidgeX = ridgeX;
                g_activeContractRidgeAlt = ridgeAlt;
                g_activeContractDanger = danger;
                g_weatherField.BuildForContract(seed, destX, ridgeX, ridgeAlt, danger, g_pendingContractCells);
                g_eventScheduler.Reset(g_weatherField.ContractSeed());
                size_t nativeCnt = g_pendingContractCells.size();
                g_pendingContractCells.clear();
                LogLine("CONTRACT_WEATHER_SYNCED seed=" + std::to_string(g_weatherField.ContractSeed()) +
                        " nativeCells=" + std::to_string(nativeCnt) +
                        " totalCells=" + std::to_string(g_weatherField.Cells().size()) +
                        " destX=" + std::to_string(static_cast<int>(destX)) +
                        " ridgeX=" + std::to_string(static_cast<int>(ridgeX)) +
                        " ridgeAlt=" + std::to_string(static_cast<int>(ridgeAlt)));
            }
        } else if (cmd == "RIDGE") {
            float rx = 0.0f, ralt = 0.0f;
            iss >> rx >> ralt;
            std::lock_guard<std::mutex> lk(g_stateMu);
            for (size_t i = 0; i < g_fleet.PlaneCount(); ++i) {
                if (auto* fp = g_fleet.GetPlane(static_cast<int>(i))) {
                    fp->state.ridgeX = rx;
                    fp->state.ridgeAlt = ralt;
                }
            }
        } else if (cmd == "TEST_WARN") {
            int id = -1;
            iss >> id;
            if (id >= 0 && id < apbu::AirbusAudioMixer::kNumWarnings) {
                g_audio.TriggerOneShot(static_cast<apbu::WarningId>(id));
                LogLine("TEST_WARN triggered id=" + std::to_string(id));
            }
        } else if (cmd == "SET_HOST_MODE") {
            int act = 0;
            iss >> act;
            if (act != 0) {
                s_loggedPassive = false;
                if (!g_hostModActive.exchange(true, std::memory_order_acq_rel)) {
                    LogLine("HOST_MODE active=1");
                }
            } else {
                bool wasActive = g_hostModActive.exchange(false, std::memory_order_acq_rel);
                ClearFleetStateLocked();
                if (wasActive || !s_loggedPassive) {
                    s_loggedPassive = true;
                    LogLine("HOST_MODE active=0 (VANILLA_PASSIVE: menu or non-host client)");
                }
            }
        } else if (cmd == "RESET_FLEET") {
            ClearFleetStateLocked();
            LogLine("FLEET_RESET");
        }
    }
    TryInstallStationTickHook();
    TryInstallPaxTickHook();
}

// Caller MUST hold g_ipcMu!
void WriteOutgoingIpcLocked(bool drainPendingCmds) {
    const std::filesystem::path outPath = g_ipcDir / L"to_lua.txt";
    size_t mappedStationCount = 0;
    {
        std::lock_guard<std::mutex> mlk(g_mapMu);
        mappedStationCount = g_mappedStations.size();
    }

    std::lock_guard<std::mutex> lk(g_stateMu);
    auto w = g_audio.GetActiveWarnings();

    apbu::IpcAckState ack{};
    ack.alive = true;
    ack.hostActive = g_hostModActive.load(std::memory_order_acquire);
    ack.hookCrew = (g_crewVtbl != nullptr);
    ack.hookPC = (g_pcVtbl != nullptr);
    ack.hookPlane = (g_planeVtbl != nullptr);
    ack.fleetCount = g_fleet.PlaneCount();
    ack.mappedStations = mappedStationCount;

    std::ostringstream oss;
    oss << apbu::FormatAckHeader(ack);
    oss << "WARN stall=" << w.stall << " fire=" << w.engineFire
        << " terrain=" << w.terrainAhead << " pullup=" << w.pullUp
        << " sinkrate=" << w.sinkRate << " gear=" << w.tooLowGear
        << " flaps_warn=" << w.tooLowFlaps << " overspeed=" << w.overspeed
        << " bank=" << w.bankAngle << " dual=" << w.dualInput << "\n";
    oss << "FLEET count=" << g_fleet.PlaneCount()
        << " primary=" << g_fleet.PrimaryIndex()
        << " surv=" << g_fleet.SurvivingCount()
        << " settle=" << g_fleet.IsSettlementTriggered()
        << " winner=" << g_fleet.SettlementWinner()
        << " allcrashed=" << g_fleet.AreAllCrashed() << "\n";
    oss << "TREADMILL local=" << g_treadmillLocalIdx.load(std::memory_order_acquire)
        << " otherHide=" << (g_otherPlaneHidden.load(std::memory_order_acquire) ? 1 : 0)
        << " otherDist=" << g_otherPlaneDistM.load(std::memory_order_acquire) << "\n";
    oss << "WEATHER wxCells=" << g_weatherField.Cells().size() << "\n";
    for (size_t i = 0; i < g_fleet.PlaneCount(); ++i) {
        const auto* fp = g_fleet.GetPlane(static_cast<int>(i));
        if (!fp) continue;
        double dx = 0, dy = 0, dz = 0;
        g_fleet.GetRelativeOffsetM(static_cast<int>(i), dx, dy, dz);
        const apbu::WeatherSample& wxs = (i < 2) ? g_lastWeatherSample[i] : apbu::WeatherSample{};
        oss << "PLANE " << i << " spd=" << fp->state.Speed
            << " alt=" << fp->state.Alt << " pitch=" << fp->state.Pitch
            << " roll=" << fp->state.Roll << " g=" << fp->state.GLoad
            << " dx=" << dx << " dy=" << dy << " dz=" << dz
            << " cgx=" << fp->state.cgShiftXM << " cgy=" << fp->state.cgShiftYM
            << " trim=" << fp->state.manualPitchTrimDeg
            << " flaps=" << fp->state.flapDeploy
            << " deepstall=" << fp->state.bDeepStall
            << " spin=" << fp->state.bSpin
            << " spinrate=" << fp->state.spinRateDegS
            << " airborne=" << (fp->state.bAirborne ? 1 : 0)
            << " bounce=" << fp->state.bounceCount
            << " porpoise=" << (fp->state.bPorpoising ? 1 : 0)
            << " stall=" << fp->state.bStall << " crash=" << fp->state.bCrashed
            << " door=" << (fp->state.bDoorOpen ? 1 : 0)
            << " wx=" << static_cast<int>(wxs.weather)
            << " wxp=" << wxs.weatherPower << "\n";
    }
    oss << g_pendingCmdQueue.FormatCmdLines();
    (void)drainPendingCmds;

    auto tmp = outPath;
    tmp += L".tmp";
    std::ofstream of(tmp, std::ios::binary | std::ios::trunc);
    if (of.is_open()) {
        const std::string payload = oss.str();
        of.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        of.flush();
        of.close();
        MoveFileExW(tmp.c_str(), outPath.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    bool anyDeepStall = false, anySpin = false, anyFlaps = false;
    double primCgX = 0.0, primCgY = 0.0, primTrim = 0.0;
    if (const auto* pp = g_fleet.GetPlane(g_fleet.PrimaryIndex())) {
        primCgX = pp->state.cgShiftXM;
        primCgY = pp->state.cgShiftYM;
        primTrim = pp->state.manualPitchTrimDeg;
    }
    for (size_t i = 0; i < g_fleet.PlaneCount(); ++i) {
        if (const auto* pl = g_fleet.GetPlane(static_cast<int>(i)); pl && pl->active && !pl->state.bCrashed) {
            if (pl->state.bDeepStall) anyDeepStall = true;
            if (pl->state.bSpin) anySpin = true;
            if (pl->state.flapDeploy > 0.25) anyFlaps = true;
        }
    }

    char stBuf[512]{};
    if (g_hostModActive.load(std::memory_order_acquire) && g_fleet.PlaneCount()) {
        std::snprintf(stBuf, sizeof(stBuf),
                      "Planes %zu (%d active)    Auto trim %s    CG %+.2f, %+.2f m    Trim %+.1f%s\nWarnings%s%s%s%s%s%s%s%s%s%s%s%s",
                      g_fleet.PlaneCount(), g_fleet.SurvivingCount(),
                      g_fleet.aeroConfig.autoTrimEnabled ? "ON" : "OFF",
                      primCgX, primCgY, primTrim,
                      anyFlaps ? " FLAPS" : "",
                      w.stall ? " STALL" : "",
                      w.engineFire ? " FIRE" : "",
                      anyDeepStall ? " DS" : "",
                      anySpin ? " SPIN" : "",
                      w.terrainAhead ? " TERRAIN" : "",
                      w.pullUp ? " PULLUP" : "",
                      w.sinkRate ? " SINK" : "",
                      w.tooLowGear ? " GEAR" : "",
                      w.tooLowFlaps ? " WFLAPS" : "",
                      w.overspeed ? " OVERSPD" : "",
                      w.bankAngle ? " BANK" : "",
                      w.dualInput ? " DUAL" : "");
    }
    g_tabFlight.Update(stBuf);
}

void SyncFlushIpcNow() {
    if (!g_coreInitialized.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> ipcLk(g_ipcMu);
    ProcessIncomingIpcLocked();
    WriteOutgoingIpcLocked(false);
}

// IPC loop reading from_lua.txt and emitting telemetry/cmds to to_lua.txt
void IpcWorker() {
    while (g_running.load()) {
        TryInstallStationTickHook();
        TryInstallPaxTickHook();

        {
            std::lock_guard<std::mutex> ipcLk(g_ipcMu);
            ProcessIncomingIpcLocked();

            // Drain any SpawnHazard attachment commands even if no plane ticked yet
            {
                std::vector<std::pair<uintptr_t, int>> drained;
                {
                    std::lock_guard<std::mutex> hlk(g_hazardAttachMu);
                    drained.swap(g_pendingHazardAttachments);
                }
                if (!drained.empty()) {
                    std::lock_guard<std::mutex> lk(g_stateMu);
                    for (const auto& kv : drained) {
                        std::ostringstream oss;
                        oss << "ATTACH_HAZARD " << std::hex << kv.first << " " << std::dec << kv.second;
                        g_pendingCmdQueue.Enqueue(oss.str());
                    }
                }
            }

            // Zero-menu-leak watchdog: silence warnings & hide cabin gauges immediately if no plane ticked in >1.0s
            {
                std::lock_guard<std::mutex> lk(g_stateMu);
                double lastTick = g_lastPlaneTickSec.load();
                if (g_fleet.PlaneCount() == 0 || !g_hostModActive.load(std::memory_order_acquire) || (lastTick > 0.0 && (NowSec() - lastTick) > 1.0)) {
                    if (g_audio.GetActiveWarnings().AnyActive()) {
                        g_audio.ClearAllWarnings();
                        g_paMixer.Clear();
                        LogLine("AUDIO_WATCHDOG silenced stale warnings (menu/lobby/client)");
                    }
                }
            }

            WriteOutgoingIpcLocked(true);
        }

        Sleep(50);
    }
}

void InitCore(HINSTANCE hInst) {
    g_hInst = hInst;
    wchar_t modPath[32768]{};
    GetModuleFileNameW(hInst, modPath, 32768);
    g_modDir = std::filesystem::path(modPath).parent_path();
    g_ipcDir = g_modDir / L"ipc";
    CreateDirectoryW(g_ipcDir.c_str(), nullptr);
    g_logPath = g_modDir / L"AirbusChaosMod_core.log";
    g_startTimeSec = NowSec();

    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    g_exeBase.store(reinterpret_cast<uintptr_t>(base), std::memory_order_release);
    if (base) {
        g_fnCheckFire         = reinterpret_cast<FnCheckFire>(base + kRva_CheckEngineFire);
        g_fnGetReg            = reinterpret_cast<FnGetObjCtx>(base + kRva_GetReg);
        g_fnGetGameState      = reinterpret_cast<FnGetObjCtx>(base + kRva_GetGameState);
        g_fnGetPlane          = reinterpret_cast<FnGetObjCtx>(base + kRva_GetPlane);
        g_fnGetTerrainHeight  = reinterpret_cast<FnGetTerrainHeight>(base + kRva_GetTerrainHeight);
        g_fnAreAllDoorsClosed = reinterpret_cast<FnAreAllDoorsClosed>(base + kRva_AreAllDoorsClosed);
        g_fnRefreshWindows    = reinterpret_cast<FnVoidPlane>(base + kRva_RefreshWindows);
        g_fnApplyTugVisuals   = reinterpret_cast<FnVoidPlane>(base + kRva_ApplyTugVisuals);
        g_fnGetActorRotation  = reinterpret_cast<FnGetActorRot>(base + kRva_GetActorRotation);
        g_fnSetActorLocRot    = reinterpret_cast<FnSetActorLocRot>(base + kRva_SetActorLocRot);
        g_fnWeakIsValid       = reinterpret_cast<FnWeakIsValid>(base + kRva_WeakIsValid);
        g_fnWeakGet           = reinterpret_cast<FnWeakGet>(base + kRva_WeakGet);
    }

    LoadConfigIni();
    if (base) {
        PatchAllowZeroPassengerTakeoff(base);
        const uint8_t sigGetPlane[4]    = {0x48, 0x83, 0xEC, 0x28};
        const uint8_t sigFindStation[4] = {0x48, 0x89, 0x5C, 0x24};
        const uint8_t sigFindHazard[4]  = {0x48, 0x89, 0x5C, 0x24};
        InstallInlineDetour14(base + kRva_GetPlane,    sigGetPlane,    reinterpret_cast<void*>(&Hook_GetPlane),    "PATCHED_GETPLANE");
        InstallInlineDetour14(base + kRva_FindStation, sigFindStation, reinterpret_cast<void*>(&Hook_FindStation), "PATCHED_FINDSTATION");
        InstallInlineDetour14(base + kRva_FindHazard,  sigFindHazard,  reinterpret_cast<void*>(&Hook_FindHazard),  "PATCHED_FINDHAZARD");
        PatchInteractHatchSide1(base);
        PatchComputeObjective(base);
        const uint8_t sigInsideCabin[4] = {0xF2, 0x0F, 0x10, 0x12};
        const uint8_t sigOnWing[4]      = {0xF2, 0x0F, 0x10, 0x42};
        InstallInlineDetour14(base + kRva_IsPointInsideCabin, sigInsideCabin, reinterpret_cast<void*>(&Hook_IsPointInsideCabin), "PATCHED_INSIDE_CABIN");
        InstallInlineDetour14(base + kRva_IsPointOnWing,      sigOnWing,      reinterpret_cast<void*>(&Hook_IsPointOnWing),      "PATCHED_ON_WING");

        // APBU-Fix4B verified binary detours (Deliverables 2, 3, 4, 10, 11, 12)
        const uint8_t sigInCabinXY[4]      = {0xF2, 0x0F, 0x10, 0x0A};
        const uint8_t sigOutsideAirframe[4]= {0x40, 0x53, 0x48, 0x83};
        const uint8_t sigCountHazards[4]   = {0x48, 0x89, 0x6C, 0x24};
        InstallInlineDetour14(base + kRva_IsInCabinXY,       sigInCabinXY,       reinterpret_cast<void*>(&Hook_IsInCabinXY),       "PATCHED_IN_CABIN_XY");
        InstallInlineDetour14(base + kRva_IsOutsideAirframe, sigOutsideAirframe, reinterpret_cast<void*>(&Hook_IsOutsideOnAirframe),"PATCHED_OUTSIDE_AIRFRAME");
        InstallInlineDetour14(base + kRva_CountHazards,      sigCountHazards,    reinterpret_cast<void*>(&Hook_CountHazards),      "PATCHED_COUNT_HAZARDS");

        const uint8_t proStandUp[19] = {
            0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x18, 0x55,
            0x48, 0x8D, 0x68, 0xA1, 0x48, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00
        };
        InstallTrampolineDetour(base + kRva_CrewStandUp, proStandUp, sizeof(proStandUp), 0,
                                reinterpret_cast<void*>(&Hook_CrewStandUp),
                                reinterpret_cast<void**>(&g_origCrewStandUp), "PATCHED_CREW_STANDUP");

        const uint8_t proFindSafe[23] = {0x48,0x8b,0xc4,0x55,0x57,0x41,0x55,0x41,0x56,0x48,0x8d,0xa8,0x98,0xfe,0xff,0xff,0x48,0x81,0xec,0x48,0x02,0x00,0x00};
        InstallTrampolineDetour(base + kRva_FindSafeCabinSpot, proFindSafe, sizeof(proFindSafe), 0,
                                reinterpret_cast<void*>(&Hook_FindSafeCabinSpot),
                                reinterpret_cast<void**>(&g_origFindSafeCabinSpot), "PATCHED_FIND_SAFE_SPOT");

        const uint8_t proTouchdown[23] = {
            0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48,
            0x89, 0x78, 0x10, 0x55, 0x48, 0x8D, 0x68, 0xA1,
            0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00
        };
        InstallTrampolineDetour(base + kRva_PlaneTouchdown, proTouchdown, sizeof(proTouchdown), 0,
                                reinterpret_cast<void*>(&Hook_PlaneTouchdown),
                                reinterpret_cast<void**>(&g_origPlaneTouchdown), "PATCHED_PLANE_TOUCHDOWN");

        const uint8_t riderPrologue[]={0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18};
        const uint8_t crewCall[]={0xe8,0xc4,0xcf,0x08,0x00,0xeb,0x0d,0x0f,0x11,0x45};
        if (std::memcmp(base+0x49fc747,crewCall,sizeof crewCall)==0)
            InstallTrampolineDetour(base+0x4a89710,riderPrologue,sizeof riderPrologue,0,
                reinterpret_cast<void*>(&Hook_RiderAcceleration),reinterpret_cast<void**>(&g_originalRiderAcceleration),
                "PATCHED_CABIN_MOTION");
        const uint8_t proJoltCabin[19] = {
            0x48, 0x8B, 0xC4, 0x55, 0x41, 0x55, 0x41, 0x57,
            0x48, 0x8D, 0x68, 0xB8, 0x48, 0x81, 0xEC, 0x30, 0x01, 0x00, 0x00
        };
        InstallTrampolineDetour(base + kRva_JoltCabin, proJoltCabin, sizeof(proJoltCabin), 0,
                                reinterpret_cast<void*>(&Hook_JoltCabin),
                                reinterpret_cast<void**>(&g_origJoltCabin), "PATCHED_JOLT_CABIN");

        // Verified ATJGameState::MultiShake_Implementation (0x04a490b0, 20 non-RIP prologue bytes)
        const uint8_t proMultiShake[20] = {
            0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10,
            0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x40
        };
        InstallTrampolineDetour(base + kRva_MultiShake, proMultiShake, sizeof(proMultiShake), 0,
                                reinterpret_cast<void*>(&Hook_MultiShake),
                                reinterpret_cast<void**>(&g_origMultiShake), "PATCHED_MULTI_SHAKE");

        // Verified ATJItem::OnRep_ClosetSlot (0x04a53440, 15 non-RIP prologue bytes)
        const uint8_t proItemCloset[15] = {
            0x40, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00,
            0x8B, 0x81, 0xF8, 0x02, 0x00, 0x00
        };
        InstallTrampolineDetour(base + kRva_ItemOnRepCloset, proItemCloset, sizeof(proItemCloset), 0,
                                reinterpret_cast<void*>(&Hook_ItemOnRepClosetSlot),
                                reinterpret_cast<void**>(&g_origItemOnRepCloset), "PATCHED_ITEM_CLOSET");

        // Verified ATJItem::Tick (0x04a55920, 18 non-RIP prologue bytes)
        const uint8_t proItemTick[18] = {
            0x48, 0x89, 0x5C, 0x24, 0x20, 0x55, 0x48, 0x8D, 0x6C, 0x24, 0xB0,
            0x48, 0x81, 0xEC, 0x50, 0x01, 0x00, 0x00
        };
        InstallTrampolineDetour(base + kRva_ItemTick, proItemTick, sizeof(proItemTick), 0,
                                reinterpret_cast<void*>(&Hook_ItemTick),
                                reinterpret_cast<void**>(&g_origItemTick), "PATCHED_ITEM_TICK");

        // Verified ATJPlane::RebuildBreaches (0x04a9e1f0, 20 non-RIP prologue bytes)
        const uint8_t proRebuildBreaches[20] = {
            0x48, 0x89, 0x5C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x54, 0x41,
            0x55, 0x41, 0x57, 0x48, 0x81, 0xEC, 0xF0, 0x00, 0x00, 0x00
        };
        InstallTrampolineDetour(base + kRva_RebuildBreaches, proRebuildBreaches, sizeof(proRebuildBreaches), 0,
                                reinterpret_cast<void*>(&Hook_RebuildBreaches),
                                reinterpret_cast<void**>(&g_origRebuildBreaches), "PATCHED_REBUILD_BREACHES");

        const uint8_t proHitLadder[14] = {
            0x48, 0x8B, 0xC4, 0x48, 0x81, 0xEC, 0xA8, 0x00, 0x00, 0x00, 0xF2, 0x0F, 0x10, 0x01
        };
        InstallTrampolineDetour(base + kRva_HitTestHullLadder, proHitLadder, sizeof(proHitLadder), 0,
                                reinterpret_cast<void*>(&Hook_HitTestHullLadder),
                                reinterpret_cast<void**>(&g_origHitTestHullLadder), "PATCHED_HULL_LADDER_HIT");

        const uint8_t proEvalLadder[15] = {
            0x48, 0x8B, 0xC4, 0x53, 0x48, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00, 0x0F, 0x29, 0x70, 0xE8
        };
        InstallTrampolineDetour(base + kRva_EvalHullLadder, proEvalLadder, sizeof(proEvalLadder), 0,
                                reinterpret_cast<void*>(&Hook_EvalHullLadderPoint),
                                reinterpret_cast<void**>(&g_origEvalHullLadder), "PATCHED_HULL_LADDER_EVAL");

        const uint8_t proProjLadder[15] = {
            0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x70, 0x18, 0x48, 0x89, 0x78, 0x20
        };
        InstallTrampolineDetour(base + kRva_ProjectHullLadder, proProjLadder, sizeof(proProjLadder), 0,
                                reinterpret_cast<void*>(&Hook_ProjectPointOntoHullLadder),
                                reinterpret_cast<void**>(&g_origProjectHullLadder), "PATCHED_HULL_LADDER_PROJ");

        const uint8_t proSpawnHazard[19] = {
            0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20,
            0x55, 0x57, 0x41, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0x90
        };
        InstallTrampolineDetour(base + kRva_SpawnHazard, proSpawnHazard, sizeof(proSpawnHazard), 0,
                                reinterpret_cast<void*>(&Hook_SpawnHazard),
                                reinterpret_cast<void**>(&g_origSpawnHazard), "PATCHED_SPAWN_HAZARD");

        const uint8_t proComputeSuction[15] = {
            0x48, 0x8B, 0xC4, 0x53, 0x56, 0x57, 0x41, 0x57, 0x48, 0x81, 0xEC, 0xE8, 0x00, 0x00, 0x00
        };
        InstallTrampolineDetour(base + kRva_ComputeSuction, proComputeSuction, sizeof(proComputeSuction), 0,
                                reinterpret_cast<void*>(&Hook_ComputeWindAndSuction),
                                reinterpret_cast<void**>(&g_origComputeSuction), "PATCHED_COMPUTE_SUCTION");

        // SetLoopVol: first 9 bytes are `if (!rdx) return;` (checked in Hook_SetLoopVol), copyOffset=9 copies `push rbx; sub rsp, 0x50`!
        const uint8_t proSetLoopVol[14] = {
            0x48, 0x85, 0xD2, 0x0F, 0x84, 0xEE, 0x00, 0x00, 0x00, 0x53, 0x48, 0x83, 0xEC, 0x50
        };
        InstallTrampolineDetour(base + kRva_SetLoopVol, proSetLoopVol, sizeof(proSetLoopVol), 9,
                                reinterpret_cast<void*>(&Hook_SetLoopVol),
                                reinterpret_cast<void**>(&g_origSetLoopVol), "PATCHED_SET_LOOP_VOL");

        // PlaySoundAtLoc: first 9 bytes are `if (!rcx) return;` (checked in Hook_PlaySoundAtLoc), copyOffset=9 copies 13 non-RIP bytes!
        const uint8_t proPlaySound[22] = {
            0x48, 0x85, 0xC9, 0x0F, 0x84, 0x00, 0x01, 0x00, 0x00,
            0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00
        };
        InstallTrampolineDetour(base + kRva_PlaySoundAtLoc, proPlaySound, sizeof(proPlaySound), 9,
                                reinterpret_cast<void*>(&Hook_PlaySoundAtLoc),
                                reinterpret_cast<void**>(&g_origPlaySoundAtLoc), "PATCHED_PLAY_SOUND_LOC");
    }
    int loaded = g_audio.LoadEmbedded();
    bool audioOk = g_audio.Start();

    // Clear stale IPC snapshots from any prior game session before accepting live commands
    {
        std::lock_guard<std::mutex> ipcLk(g_ipcMu);
        DeleteFileW((g_ipcDir / L"from_lua.tmp").c_str());
        DeleteFileW((g_ipcDir / L"from_lua.txt").c_str());
        DeleteFileW((g_ipcDir / L"to_lua.tmp").c_str());
        DeleteFileW((g_ipcDir / L"to_lua.txt").c_str());
        g_lastIpcSeq = 0;
        WriteOutgoingIpcLocked(false);
    }
    g_coreInitialized.store(true, std::memory_order_release);

    LogLine("BUILD 27809580 layout verified");
    LogLine(std::string("APBU_AirbusCore initialized!") +
            " wavsLoaded=" + std::to_string(loaded) + "/" + std::to_string(apbu::AirbusAudioMixer::kNumWarnings) +
            " waveOut=" + std::to_string(audioOk ? 1 : 0) +
            " autoTrim=" + std::to_string(g_fleet.aeroConfig.autoTrimEnabled ? 1 : 0) +
            " cgScale=" + std::to_string(g_fleet.aeroConfig.cgShiftScale) +
            " tab=shared");

    if (!g_running.exchange(true)) {
        g_ipcThread = std::thread(IpcWorker);
    }
}

void ShutdownCore() {
    if (g_running.exchange(false)) {
        if (g_ipcThread.joinable()) g_ipcThread.join();
    }
    g_audio.Stop();
    LogLine("APBU_AirbusCore shutdown cleanly.");
}

void ShutdownForProcessExit() {
    g_running.store(false);
    if (g_ipcThread.joinable()) g_ipcThread.detach();
    g_audio.DetachForProcessExit();
}

} // namespace

// Clean Lua 5.4 C module entrypoint (returns 0; zero Lua symbol dependencies!)
extern "C" __declspec(dllexport) void apbu_prepare_travel() {
    std::lock_guard<std::mutex> lock(g_ipcMu);
    if (!g_hostModActive.exchange(false)) return;
    g_travelling=true;
    ClearFleetStateLocked();
    LogLine("Before menu travel: released fleet references");
}
extern "C" __declspec(dllexport) bool apbu_tab_flight_summary(char* out, size_t cap) {
    return g_hostModActive.load(std::memory_order_acquire) && g_tabFlight.Copy(out,cap);
}

extern "C" __declspec(dllexport) int apbu_set_weights(const char* spec) {
    if (!spec) return 0;
    apbu::YokeMixer settings;
    settings.ApplyWeights(spec);
    std::lock_guard<std::mutex> lk(g_stateMu);
    g_captain = {};
    g_weightsActive = *spec != 0;
    g_sharedWeights = std::move(settings);
    for (size_t i = 0; i < g_fleet.PlaneCount(); ++i)
        g_fleet.GetPlane(static_cast<int>(i))->mixer.CopyWeightsFrom(g_sharedWeights);
    return 1;
}

extern "C" __declspec(dllexport) int apbu_set_captain(uintptr_t crew,uintptr_t seat,uintptr_t plane) {
    std::lock_guard<std::mutex> lock(g_stateMu);
    Captain next{crew,seat,plane};
    auto* target=plane ? g_fleet.GetPlane(g_fleet.FindPlaneByActor(plane)) : nullptr;
    if (crew && (!target || target->actorPtr!=plane || !g_hostModActive.load() || !g_origServerPilot || !next.seated())) return 0;
    if (g_captain.plane) {
        if (auto* old=g_fleet.GetPlane(g_fleet.FindPlaneByActor(g_captain.plane))) old->mixer.Clear();
    }
    if (target) target->mixer.Clear();
    g_captain=next;
    LogLine(crew ? "CAPTAIN active 100%" : "CAPTAIN released");
    return 1;
}

extern "C" __declspec(dllexport) int luaopen_APBU_AirbusCore(void* /*L*/) {
    return 0;
}

// Synchronous in-process Lua->C++ IPC flush (zero Lua ABI dependencies!):
// Atomically promotes from_lua.tmp -> from_lua.txt, processes all commands immediately,
// and refreshes to_lua.txt before returning to Lua.
extern "C" __declspec(dllexport) int apbu_sync_flush(void* /*L*/) {
    SyncFlushIpcNow();
    return 0;
}

extern "C" __declspec(dllexport) int apbu_core_ping() {
    return 20261231;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        if (!apbu_build::Compatible()) return FALSE;
        DisableThreadLibraryCalls(hModule);
        // Spawn init off loader lock
        std::thread([hModule]() { InitCore(hModule); }).detach();
    } else if (reason == DLL_PROCESS_DETACH) {
        ShutdownForProcessExit();
    }
    return TRUE;
}
