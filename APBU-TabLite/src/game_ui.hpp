#pragma once
#include "names.hpp"
// All operations run on the game thread. No Steam subsystem hooks.
namespace gameui {
inline auto base=reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
inline bool supported(){
    auto nt=reinterpret_cast<IMAGE_NT_HEADERS64*>(base+reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    return nt->FileHeader.TimeDateStamp==0xd8dca62a && nt->OptionalHeader.SizeOfImage==0xa6e2000;
}
// One presentation call and two desktop button actions. No edits on disk.
template<class T>
inline bool route(unsigned char* site,T callback) noexcept {
    unsigned char* jump=nullptr;
    auto start=reinterpret_cast<uintptr_t>(base);
    for(uintptr_t off=0x0b000000;off<0x70000000 && !jump;off+=0x10000){
        jump=static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(start+off),64,
            MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    }
    if(!jump)return false;
    unsigned char code[14]={0xff,0x25,0,0,0,0};
    
    memcpy(code+6,&callback,8);memcpy(jump,code,sizeof(code));
    DWORD old;
    if(!VirtualProtect(jump,64,PAGE_EXECUTE_READ,&old)||
       !FlushInstructionCache(GetCurrentProcess(),jump,sizeof(code))||
       !VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old)){
        VirtualFree(jump,0,MEM_RELEASE);return false;
    }
    int delta=int(reinterpret_cast<uintptr_t>(jump)-reinterpret_cast<uintptr_t>(site+5));
    memcpy(site+1,&delta,4);DWORD unused;
    VirtualProtect(site,5,old,&unused);
    FlushInstructionCache(GetCurrentProcess(),site,5);
    return true;
}

inline bool installNames() noexcept {
    if(roomnames::format)return true;
    if(!supported())return false;
    auto site=base+0x4b90106;
    const unsigned char expect[]={0x48,0x0f,0x45,0x95,0x18,0x03,0,0,0xe8,0x45,0xdc,0xdb,0xff,0x4c,0x8d,0x85,0x78,0x02,0,0};
    if(memcmp(site-8,expect,sizeof(expect)))return false;
    roomnames::format=reinterpret_cast<roomnames::Print>(base+0x494dd50);
    if(route(site,&roomnames::row))return true;
    roomnames::format=nullptr;
    return false;
}
// FOnlineSessionSettings: NumPublicConnections is passed to CreateSession
// before the new map (and AGameSession) exists. Both privacy modes use the
// same field. No changes to another owner's results or join permissions.
inline bool installSlots(int slots) noexcept {
    if(!supported() || slots<1 || slots>250)return false;
    auto site=base+0x4a2349f;
    if(memcmp(site,"\x48\xc7\x45\x98\x06\x00\x00\x00\x45\x33\xed\xe8\x71\x33\x00\x00",16))return false;
    DWORD old,unused;
    if(!VirtualProtect(site+4,4,PAGE_EXECUTE_READWRITE,&old))return false;
    memcpy(site+4,&slots,4);
    VirtualProtect(site+4,4,old,&unused);
    FlushInstructionCache(GetCurrentProcess(),site,8);
    return true;
}
using GameQuit=void(*)(void*,void*,int,int);
using GameInstanceFromHUD=void*(*)(void*);
using Leave=void(*)(void*,const void*);
inline void (*onLeave)()=nullptr;
inline void* instance=nullptr; // TJGameInstance spans map travel. Never retain a controller.
inline ULONGLONG requested=0,menuSince=0,lastAttempt=0;
inline void releaseFleet(){
    auto core=GetModuleHandleW(L"APBU_AirbusCore.dll");
    if(core)if(auto release=reinterpret_cast<void(*)()>(GetProcAddress(core,"apbu_prepare_travel")))release();
}
inline void returnToMenu(void* gi,const void* reason){
    releaseFleet();
    reinterpret_cast<Leave>(base+0x4a28470)(gi,reason);
}
inline void desktop(void* hud,void* pc,int pref,int ignore){
    if(requested)return;
    void* gi=reinterpret_cast<GameInstanceFromHUD>(base+0x4a24ef0)(hud);
    if(!gi || pref || ignore){
        reinterpret_cast<GameQuit>(base+0x2b65f40)(hud,pc,pref,ignore);return;
    }
    requested=GetTickCount64();
    instance=gi;
    onLeave();
    // Run the game's "Quit to Menu" path first, including its session
    // cleanup. Only on a later game tick will we ask the engine to exit.
    uintptr_t empty[2]{};
    returnToMenu(gi,empty);
}
inline bool installQuit(void(*begin)()) noexcept {
    if(!supported())return false;
    auto a=base+0x4b3f058;
    auto b=base+0x4b6ffd8;
    if(memcmp(a,"\xe8\xe3\x6e\x02\xfe\x48\x8b\x5c\x24\x30",10) ||
       memcmp(b,"\xe8\x63\x5f\xff\xfd\x48\x8b\x9c\x24\xf0\x00\x00",12) ||
       memcmp(base+0x4a28470,"\x48\x89\x5c\x24\x10\x48\x89\x74\x24\x18",10) ||
       memcmp(base+0x4a24ef0,"\x40\x53\x48\x83\xec\x20\x48\x85\xc9\x74",10) ||
       memcmp(base+0x2b65f40,"\x48\x89\x5c\x24\x10\x48\x89\x6c\x24\x18",10))return false;
    if(memcmp(base+0x4b6f2d9,"\xe8\x92\x91\xeb\xff\x48\x8b\x4c\x24\x20",10) ||
       memcmp(base+0x4b6ff55,"\xe8\x16\x85\xeb\xff\x48\x8b\x4c\x24\x20",10))return false;
    onLeave=begin;
    return route(a,&desktop) && route(b,&desktop) &&
           route(base+0x4b6f2d9,&returnToMenu) && route(base+0x4b6ff55,&returnToMenu);
}
inline bool finish(bool menu){
    const auto now=GetTickCount64();
    if(!requested)return false;
    if(!menu)menuSince=0;
    else if(!menuSince)menuSince=now;
    const bool settled=menuSince && now-menuSince>=750;
    // If the server never acknowledges leave, keep the native desktop
    // option functional. No forced process termination or hidden reports.
    if((!settled && now-requested<12000) || (lastAttempt && now-lastAttempt<3000))return false;
    // Pass null for PC so QuitGame resolves the new local controller.
    lastAttempt=now;
    reinterpret_cast<GameQuit>(base+0x2b65f40)(instance,nullptr,0,0);
    return true;
}
}

