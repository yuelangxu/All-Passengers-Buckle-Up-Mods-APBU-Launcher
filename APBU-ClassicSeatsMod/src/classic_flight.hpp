#pragma once

constexpr size_t kOff_Plane_TerrainAlt=0x03a8, kOff_Plane_RidgeX=0x0824, kOff_Plane_RidgeAlt=0x0828;
constexpr size_t kOff_Plane_VisualFlags0=0x045c, kOff_Plane_VisualFlags1=0x045d, kOff_Plane_PrevVS=0x0798;
#include "flight_actor.hpp"

namespace classic_flight {
using Tick=void(__fastcall*)(void*,float);
Tick original=nullptr;
int options=0, phase=0, lastWarning=-1;
bool stepping=false, ready=false, silent=false;
apbu::AeroBetEngine engine;
apbu::AeroConfig config;
apbu::FlightState state;
apbu::AirbusAudioMixer audio;

void resetFlight() {
    engine.Reset(); state={}; stepping=false;
    audio.ClearAllWarnings(); lastWarning=-1;
}
void resetRoom() {
    options=0;phase=0;resetFlight();
}

int setOptions(int requested) {
    std::lock_guard<std::mutex> lock(g_stateMu);
    if (requested<0) return options;
    if (!g_hostModActive.load() || !original || !g_planeActor.load()) return -1;
    if ((requested&2) && !(options&2)) {
        if (!ready) {
            int n=audio.LoadEmbedded();
            if(n!=apbu::AirbusAudioMixer::kNumWarnings){LogLine("Missing flight warning audio");return -2;}
            silent=wcsstr(GetCommandLineW(),L"-NoSound")!=nullptr;
            audio.SetVolume(.85f);
            ready=true;
        }
        if(!silent && !audio.Start()){LogLine("Flight warning device unavailable");return -2;}
    }
    if ((options^requested)&1) {engine.Reset();state={};stepping=false;}
    if(!(requested&2)) {audio.ClearAllWarnings();lastWarning=-1;}
    options=requested&3;
    LogLine("FLIGHT settings bet="+std::to_string(options&1)+" alerts="+std::to_string((options>>1)&1));
    return options;
}

void __fastcall tick(void* plane,float dt) {
    original(plane,dt);
    if(!plane || reinterpret_cast<uintptr_t>(plane)!=g_planeActor.load() || !g_hostModActive.load())return;
    std::lock_guard<std::mutex> lock(g_stateMu);
    if(!options || reinterpret_cast<uintptr_t>(plane)!=g_planeActor.load() || !g_hostModActive.load())return;
    float roll=state.Roll;
    ReadFlightFromActor(plane,state);
    if(phase<2||phase>4||!apbu::ShouldStepBetAero(state)){
        if(stepping||lastWarning!=-1||audio.HasPendingOneShot())resetFlight();
        return;
    }
    auto& s=state;
    if((options&1) && dt>0 && std::isfinite(dt)){
        if(stepping)s.Roll=roll;
        engine.Step(s,dt,config);
        s.Alt=std::max(0.f,s.Alt);
        WriteFlightToActor(plane,s);
        if(!stepping)LogLine("BET active lift="+std::to_string(s.liftN)+" drag="+std::to_string(s.dragN));
        stepping=true;
    }
    if(!(options&2))return;
    apbu::ActiveWarnings warnings{};
    if(!s.bCrashed && !s.bLanded && s.bAirborne){
        const bool bet=options&1;
        warnings.stall=s.bStall || (!bet && s.Speed<(s.bFlaps?kClassicStallFlapsMps:kClassicStallCleanMps));
        warnings.overspeed=bet?s.bOverspeed:s.Speed>(s.bFlaps?kClassicVfeMps:kClassicVmoMps);
        warnings.bankAngle=bet?s.bBankAngle:std::abs(s.Roll)>config.bankAngleWarnDeg;
        warnings.sinkRate=bet?s.bSinkRate:s.VS < -26.25f || (s.Alt<750 && s.VS < -18.75f);
        warnings.terrainAhead=bet?s.bTerrainAhead:s.bVanillaGpws;
        warnings.pullUp=bet?s.bPullUp:(s.Alt<350 && s.VS < -37.5f);
        const bool approach=s.DestX>500 && s.DestX-s.X<config.approachWarnDistNm*1852.;
        warnings.tooLowGear=bet?s.bTooLowGear:approach && !s.bGear && s.Alt<config.tooLowGearAltM;
        warnings.tooLowFlaps=bet?s.bTooLowFlaps:approach && !s.bFlaps && s.Alt<config.tooLowFlapsAltM;
        if(bet && s.bApAutoDisconnected)audio.TriggerOneShot(apbu::WarningId::ApDisconnect);
    }
    audio.SetActiveWarnings(warnings);
    int id=audio.SelectPriorityWarning(warnings,false,true);
    if(id!=lastWarning){
        lastWarning=id;
        LogLine("Flight warning priority="+std::to_string(id)+" speed="+std::to_string(s.Speed));
    }
}
void attach(uintptr_t p){
    std::lock_guard<std::mutex> lock(g_stateMu);
    resetFlight();
    uintptr_t table=0;
    if(!original && p && SafeReadVtbl(reinterpret_cast<void*>(p),table) && table>0x10000) {
        bool ok=PatchVtableSlot(reinterpret_cast<void**>(table),0x04f8,reinterpret_cast<void*>(&tick),reinterpret_cast<void**>(&original));
        LogLine(ok?"Classic flight controls ready":"Classic plane tick unavailable");
    }
}
}
