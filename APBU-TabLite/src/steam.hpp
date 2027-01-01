#pragma once
// Use only the game's initialized Steamworks session. Never run callbacks,
// initialize another Steam session or send invitations automatically.
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <atomic>
#include <algorithm>
#include <cstdint>
#include <string_view>
#include "names.hpp"
using Id=uint64_t;
inline bool individual(Id value) {
    constexpr Id publicIndividual=76561197960265728ull;
    return value > publicIndividual && value <= publicIndividual + 0xffffffffull;
}
inline Id steamNumber(std::wstring_view text) {
    // Accept a single public individual ID. No matching by display name,
    // score, player index, UE player number or partial ID.
    Id out=0;
    for(size_t i=0;i<text.size();) {
        if(text[i]<L'0'||text[i]>L'9'){++i;continue;}
        size_t from=i;
        Id v=0;
        while(i<text.size() && text[i]>=L'0'&&text[i]<=L'9'){
            v=v*10+(text[i++]-L'0');
        }
        if(i-from==17 && individual(v)) {
            if(out && out!=v)return 0;
            out=v;
        }
    }
    return out;
}
inline std::wstring utf8(std::string_view s) {
    if(s.empty())return {};
    int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
    std::wstring w(n,L' ');
    if(n)MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),w.data(),n);
    return w;
}
inline std::wstring displayName(std::wstring w){return roomnames::normalize(std::move(w));}
struct Person {
    std::wstring name;
    Id steam=0;
    bool self=false,host=false,spec=false;
    int relation=0;
    bool lobbyOnly=false;
    uintptr_t ps=0;
    uintptr_t crew=0;
    int seatRole=0; // 0=standing, 1=L-Pilot, 2=R-Pilot, 3=CabinPilot, 4=PaxSeat
};
enum class Op {None,Add,Accept,Profile};
inline Op friendAction(const Person& person) {
    if(person.self || !individual(person.steam))return Op::None;
    if(person.relation==2)return Op::Accept;
    if(person.relation==0)return Op::Add;
    return Op::Profile;
}
inline const char* promptFor(Op op) {
    return op==Op::Add?"friendadd":op==Op::Accept?"friendrequestaccept":op==Op::Profile?"steamid":nullptr;
}
template<class T> T symbol(HMODULE m,const char* name){
    return reinterpret_cast<T>(m?GetProcAddress(m,name):nullptr);
}
namespace social {
using Access=void*(*)();
struct Session {
    Id game;uint32_t ipv4;uint16_t port,query;Id lobby;
};
struct EnterLobby {
    Id lobby;uint32_t permissions; bool locked;unsigned char pad[3]; uint32_t result;uint32_t tail;
};
// Steamworks Windows x64 client callbacks for the lobby and overlay.
struct OverlayEvent {
    uint8_t active; bool userInitiated; uint16_t pad; uint32_t app,pid;
};
struct Listener {
    virtual void Run(void* arg) {
        if(callback==331){
            if(arg)overlayActive.store(static_cast<OverlayEvent*>(arg)->active!=0);
            return;
        }
        auto* e=static_cast<EnterLobby*>(arg);
        if(e && e->result==1)room.store(e->lobby);
    }
    virtual void Run(void* arg,bool fail,Id) { if(!fail)Run(arg); }
    virtual int GetCallbackSizeBytes(){return callback==331?sizeof(OverlayEvent):sizeof(EnterLobby);}
    uint8_t flags=0;
    int callback=504;
    std::atomic<Id> room{0};
    std::atomic<bool> overlayActive{false};
};
struct Api {
    HMODULE library{};
    Listener listener,overlayListener;
    bool attached=false;
    Access user{},friends{},utils{},match{};
    Id (*myId)(void*){};
    int (*relationship)(void*,Id){};
    void (*launch)(void*,const char*,Id){};
    bool (*overlay)(void*){};
    bool (*gamePlayed)(void*,Id,Session*){};
    int (*count)(void*,Id){};
    Id (*member)(void*,Id,int){};
    int (*lobbyLimit)(void*,Id){};
    bool (*setLimit)(void*,Id,int){};
    const char* (*lobbyData)(void*,Id,const char*){};
    bool (*setData)(void*,Id,const char*,const char*){};
    Id (*owner)(void*,Id){};
    const char* (*persona)(void*,Id){};
    int (*active)(){};
    void (*subscribe)(Listener*,int){};
    void (*unsubscribe)(Listener*){};
    bool stopped=false;
    void stop(){
        stopped=true;
        if(attached && unsubscribe && library==GetModuleHandleW(L"steam_api64.dll") && active && active()){
            unsubscribe(&listener);unsubscribe(&overlayListener);
        }
        overlayListener.overlayActive.store(false);
        attached=false;
        listener.room.store(0);
    }
    bool ready(){
        if(stopped)return false;
        if(!library) {
            library=GetModuleHandleW(L"steam_api64.dll");
            if(!library)return false;
#define GET(field,api) field=symbol<decltype(field)>(library,"SteamAPI_" #api)
            GET(active,GetHSteamUser);
            GET(user,SteamUser_v023); GET(friends,SteamFriends_v018); GET(utils,SteamUtils_v010);
            GET(match,SteamMatchmaking_v009);
            GET(myId,ISteamUser_GetSteamID); GET(relationship,ISteamFriends_GetFriendRelationship);
            GET(launch,ISteamFriends_ActivateGameOverlayToUser); GET(overlay,ISteamUtils_IsOverlayEnabled);
            GET(gamePlayed,ISteamFriends_GetFriendGamePlayed);
            GET(count,ISteamMatchmaking_GetNumLobbyMembers); GET(member,ISteamMatchmaking_GetLobbyMemberByIndex);
            GET(lobbyLimit,ISteamMatchmaking_GetLobbyMemberLimit); GET(setLimit,ISteamMatchmaking_SetLobbyMemberLimit);
            GET(lobbyData,ISteamMatchmaking_GetLobbyData); GET(setData,ISteamMatchmaking_SetLobbyData);
            GET(owner,ISteamMatchmaking_GetLobbyOwner); GET(persona,ISteamFriends_GetFriendPersonaName);
            GET(subscribe,RegisterCallback); GET(unsubscribe,UnregisterCallback);
#undef GET
        }
        if(!active||!active()||!user||!friends||!user()||!friends()||!myId||!relationship)return false;
        if(!attached && subscribe && unsubscribe) {
            overlayListener.callback=331;
            subscribe(&listener,504);subscribe(&overlayListener,331);attached=true;
        }
        return true;
    }
    Id me() {return ready()?myId(user()):0;}
    bool hasOverlay(){return launch && utils && overlay && utils() && overlay(utils());}
    struct HostedLobby { void* api{}; Id id{}; int present{}; };
    HostedLobby hostedLobby(){
        const Id self=me();
        if(!individual(self)||!match||!count||!owner)return {};
        auto* m=match();
        if(!m)return {};
        Id id=listener.room.load();
        Session session{};
        if(gamePlayed && gamePlayed(friends(),self,&session) && session.lobby)id=session.lobby;
        if(!id||owner(m,id)!=self)return {};
        const int n=count(m,id);
        if(n<1||n>250)return {};
        return {m,id,n};
    }
    bool syncLimit(const HostedLobby& lobby,int limit){
        auto [m,id,n]=lobby;
        if(!m||!setLimit||!lobbyLimit||limit<n||limit>250)return false;
        if(lobbyLimit(m,id)!=limit){
            if(owner(m,id)!=me()||count(m,id)>limit||!setLimit(m,id,limit)||lobbyLimit(m,id)!=limit)return false;
        }
        // Update only the numeric public-slot fields already advertised by Unreal.
        if(!lobbyData||!setData)return true;
        auto update=[&](const char* field,int value){
            const char* raw=lobbyData(m,id,field);
            if(!raw||!*raw)return true;
            std::string prior(raw),next=std::to_string(value);
            return prior==next || prior.find_first_not_of("0123456789")!=std::string::npos ||
                   setData(m,id,field,next.c_str());
        };
        return update("NUMPUBCONN",limit)&&update("NUMOPENPUB",limit-n);
    }
    std::vector<Id> roster(Id self, Id& host){
        if(!individual(self)||!match||!match()||!count||!member||!persona||!owner)return {};
        auto* m=match();
        Id lobby=listener.room.load();
        Session s{};
        if(gamePlayed && gamePlayed(friends(),self,&s) && s.lobby)lobby=s.lobby;
        if(!lobby)return {};
        int n=count(m,lobby);
        if(n<1||n>512)return {};
        std::vector<Id> ids;
        for(int i=0;i<n;i++){
            Id id=member(m,lobby,i);
            if(individual(id) && std::find(ids.begin(),ids.end(),id)==ids.end())ids.push_back(id);
        }
        if(std::find(ids.begin(),ids.end(),self)==ids.end())return {};
        host=owner(m,lobby);
        return ids;
    }
    void enrich(std::vector<Person>& rows){
        const Id self=me();
        if(!individual(self))return;
        Id host=0;

        bool missing=false;
        for(auto& p:rows){
            if(p.self)p.steam=self;
            if(p.steam==self)p.self=true;
            if(!individual(p.steam))missing=true;
            else {
                p.relation=relationship(friends(),p.steam);
                // Only query a name for an already verified Steam ID. Names are never identity keys.
                if(persona && (p.name.empty() || p.name.find(L'\ufffd')!=std::wstring::npos ||
                               p.name.find_first_not_of(L" ?\t\u200b\ufeff")==std::wstring::npos)){
                    const char* real=persona(friends(),p.steam);
                    if(real && *real)p.name=displayName(utf8(real));
                }
            }
        }
        // When a server strips ID replication, provide separate *verified* Steam
        // members instead of guessing which two people with the same name match.
        if(missing)for(auto id:roster(self,host)) {
            if(std::any_of(rows.begin(),rows.end(),[id](const Person& p){return p.steam==id;}))continue;
            const char* who=persona(friends(),id);
            Person p{who&&*who?displayName(utf8(who)):L"Steam member",id,id==self,id==host,false,relationship(friends(),id),true};
            rows.push_back(p);
        }
    }
    bool request(Id id,Op op){
        Id local=me();
        if(!individual(local)||!individual(id)||id==local||!promptFor(op))return false;
        if(hasOverlay()){
            launch(friends(),promptFor(op),id);return true;
        }
        // Visible "Profile" action only when overlay prompts are unavailable.
        if(op!=Op::Profile)return false;
        auto link=L"steam://url/SteamIDPage/"+std::to_wstring(id);
        auto r=ShellExecuteW(nullptr,L"open",link.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        if(reinterpret_cast<INT_PTR>(r)>32)return true;
        link=L"https://steamcommunity.com/profiles/"+std::to_wstring(id);
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",link.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32;
    }
};
}


