// APBU Mod Launcher — Native Win32 x64 Edition Switcher & Launcher
// Supports 4 modes for ALL PASSENGERS BUCKLE UP Demo:
//   1. Vanilla (No Mods)
//   2. Vanilla + Tab (Player List and Friends)
//   3. Classic Edition (Single Plane + Special Seats)
//   4. Full Chaos Edition (Twin Planes)
// Also supports headless CLI: --status, --apply vanilla|lite|classic|full, --game-dir <path>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <commctrl.h>
#include <objidl.h>
#include <algorithm>
namespace Gdiplus {using std::min;using std::max;}
#include <gdiplus.h>
#pragma comment(lib,"gdiplus.lib")
#include <shellapi.h>

#include "discovery.hpp"
#include "../../APBU-TabLite/src/panel_settings.hpp"
#include <shobjidl.h>
#include <windowsx.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>
#include <cmath>
#include <array>
#include <cstdint>

#pragma comment(linker,"\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fs = std::filesystem;
using namespace apbu_launcher;
#include "asset_pack.hpp"

bool zh=false;
bool offlineDesigner=false;
const wchar_t* tr(const wchar_t* en,const wchar_t* cn){return zh?cn:en;}
#if defined(APBU_SETUP)||defined(APBU_MANAGED)
#include "install.hpp"
#endif
#ifdef APBU_MANAGED
constexpr bool managed=true;
#else
constexpr bool managed=false;
#endif
#ifdef APBU_SETUP
constexpr bool setup=true;
#else
constexpr bool setup=false;
#endif

namespace {
constexpr wchar_t key[]=L"Software\\APBU";
enum {Vanilla=101,Lite,Classic,Full,Launch=201,Refresh=203,OpenMods,Browse,PathBox,Language,Back,Shortcut,Info,Headline,Hint,FolderLabel,MaxPlayers,LimitLabel,LimitHint,KeyBox,KeyLabel,Manage,DesignMode=221};
const LaunchMode modes[]={LaunchMode::Vanilla,LaunchMode::Lite,LaunchMode::Classic,LaunchMode::FullChaos};
const wchar_t* title(){return setup?tr(L"APBU Setup",L"APBU 安装向导"):tr(L"APBU Mod Launcher",L"APBU 模组启动器");}
const wchar_t* modeName(int i){
    switch(i){
    case 0:return tr(L"Vanilla",L"原版");
    case 1:return tr(L"Lite  ·  Standard cockpit",L"轻量版  ·  原版驾驶舱");
    case 2:return tr(L"Classic  ·  Single plane",L"经典版  ·  单架飞机");
    default:return tr(L"Full Chaos  ·  Twin planes",L"完整版  ·  双机");
    }
}
HWND mainWindow;
HFONT normal,bold,heading;
GamePaths game;
LauncherState state;
int page=0;
ULONGLONG grace=0;
float position=1.f,startPos=1.f;
ULONGLONG slideStart=0;
bool initializing=false;
HWND ctrl(int id){return GetDlgItem(mainWindow,id);}
void put(int id,const std::wstring& s){SetWindowTextW(ctrl(id),s.c_str());}
std::wstring get(int id){
    std::wstring out(GetWindowTextLengthW(ctrl(id))+1,0);
    out.resize(GetWindowTextW(ctrl(id),out.data(),static_cast<int>(out.size())));
    return out;
}
#include "appearance.hpp"
void show(int id,bool visible){ShowWindow(ctrl(id),visible?SW_SHOWNA:SW_HIDE);}
void enable(int id,bool on){EnableWindow(ctrl(id),on);}
int selected(){for(int i=0;i<4;++i)if(IsDlgButtonChecked(mainWindow,Vanilla+i)==BST_CHECKED)return i;return -1;}
#ifndef APBU_SETUP
#include "offline.hpp"
#include "editor.hpp"
#endif
fs::path PathInput(){return ResolveLocation(get(PathBox));}

int normalizedLimit(){
    auto text=get(MaxPlayers);
    int value=1;
    if(!text.empty()&&text.size()<=4&&text.find_first_not_of(L"0123456789")==std::wstring::npos)
        value=std::clamp(std::stoi(text),1,250);
    put(MaxPlayers,std::to_wstring(value));
    return value;
}
int chosenKey(){
    int index=(int)SendMessageW(ctrl(KeyBox),CB_GETCURSEL,0,0);
    return index<0?VK_TAB:(int)SendMessageW(ctrl(KeyBox),CB_GETITEMDATA,index,0);
}
bool applySelection(LaunchMode mode,int limit,std::wstring& why){
    if(mode==LaunchMode::Vanilla)return ApplyMode(game,mode,why);
    if(IsGameProcessRunning(game)){why=tr(L"Close the game first.",L"请先退出游戏。");return false;}
    const auto file=game.liteModDir/apbu_panel::filename;
    std::string prior;
    bool existed=FileExists(file);
    if(existed&&!ReadTextFile(file,prior)){
        why=tr(L"Cannot read room settings.",L"无法读取房间设置。");return false;
    }
    const auto next=std::to_string(limit)+"\n"+std::to_string(chosenKey())+"\n";
    bool changed=prior!=next;
    if(changed&&!UpdateModsTxtAtomic(file,next,why))return false;
    if(ApplyMode(game,mode,why))return true;
    std::wstring error;
    if(changed&&!(existed?UpdateModsTxtAtomic(file,prior,error):DeleteFileW(file.c_str())!=0))
        why+=tr(L" Could not restore the previous limit.",L" 未能恢复原人数上限。");
    return false;
}
bool linkedToSteam(const fs::path& path){
    auto registered=Discover(false,true);
    std::error_code ec;
    if(!registered.empty())return registered.size()==1&&fs::equivalent(registered.front(),path,ec);
    auto apps=path.parent_path().parent_path();
    return FileExists(apps/L"appmanifest_5734740.acf")&&fs::equivalent(LibraryGame(apps),path,ec);
}

void render(bool choose=false) {
    const bool finished=setup&&page==2;
    const bool choosing=setup&&page==0;
    const bool options=!finished&&!choosing;
    const bool localReady=offlineDesigner&&!game.modsDir.empty();
    SetWindowTextW(mainWindow,title());
    put(Headline,finished?tr(L"Installation complete",L"安装完成"):choosing?tr(L"Find your game",L"选择游戏位置"):setup?tr(L"Choose the starting mode",L"选择初始模式"):title());
    put(Hint,finished?tr(L"3 of 3    •    Use the launcher whenever you want to change modes.",L"3 / 3    ·    以后可以随时通过启动器切换模式。"):
        choosing?tr(L"1 of 3    •    Select the folder that contains TrashJet.exe.",L"1 / 3    ·    选择包含 TrashJet.exe 的游戏目录。"):
        setup?tr(L"2 of 3    •    All four modes will be available in the launcher.",L"2 / 3    ·    安装后可通过启动器使用全部四种模式。"):
        tr(L"Launch with your current Steam account",L"使用当前登录的 Steam 账户启动"));
    if(offlineDesigner){
        put(Headline,tr(L"Offline cabin design",L"离线客舱设计"));
        put(Hint,tr(L"Classic and Full save separately on this PC.",L"经典版和完整版的设计将分别保存在本机。"));
    }
    show(DesignMode,!setup&&(!offlineDesigner||state.supportedBuild));
    put(DesignMode,offlineDesigner?tr(L"Back to game",L"返回游戏"):tr(L"Offline design",L"离线设计"));
    put(FolderLabel,tr(L"Game folder",L"游戏目录"));
    put(Browse,tr(L"Browse…",L"浏览…"));
    put(Refresh,tr(L"Find game",L"自动查找"));
    put(OpenMods,offlineDesigner?tr(L"Design files",L"设计文件"):tr(L"Open Mods",L"模组目录"));
    put(Shortcut,tr(L"Create a desktop shortcut for the launcher",L"在桌面创建启动器快捷方式"));
    put(Back,finished?tr(L"Close",L"关闭"):tr(L"Back",L"上一步"));
    put(Launch,choosing?tr(L"Next",L"下一步"):finished?tr(L"Open launcher",L"打开启动器"):setup?tr(L"Install",L"安装"):tr(L"Play on Steam",L"启动游戏"));
    show(Back,setup&&!choosing);show(OpenMods,!setup);
    show(Manage,managed&&!setup);put(Manage,tr(L"Game setup",L"配置游戏"));
    show(Shortcut,options&&setup&&!managed);show(Refresh,!setup||choosing);
    show(Browse,!setup||choosing);enable(PathBox,!setup||choosing);
    show(400,!options);show(401,!options);show(402,!options);
    if(!options){
        put(400,finished?tr(L"APBU is ready.",L"APBU 已就绪。"):tr(L"Before you install",L"安装前须知"));
        put(401,finished?tr(L"Your selected mode is active. Open the player panel with Tab in any modded mode. You can change the key in the launcher.",L"已应用所选模式。在非原版模式下，默认按 Tab 打开玩家面板。可在启动器更改快捷键。"):tr(L"Close the game. Choose a detected Steam library or browse to a custom installation on any drive. Only Steam build 27809580 is supported.",L"请先关闭游戏。可选择检测到的 Steam 库，也可以浏览任意盘符下的自定义安装目录。仅支持 Steam 版本 27809580。"));
        put(402,finished?tr(L"To play without mods, choose Vanilla in the launcher.",L"若要关闭所有模组，请在启动器中选择原版。"):tr(L"Setup installs UE4SS, the APBU modules and the launcher into this game folder. Existing compatible settings are preserved.",L"向导将把 UE4SS、APBU 模组和启动器安装到此游戏目录，并保留已有的兼容设置。"));
    }
    if(managed&&setup&&choosing)put(402,tr(L"The launcher and all mod files are installed together. Connect a compatible game to load the mods. No additional download is required.",L"启动器与模组已安装在同一文件夹。选择兼容的游戏目录即可接入，无需额外下载。"));
    const bool installed[]={true,state.liteInstalled,state.classicInstalled,state.fullInstalled};
    const wchar_t* descriptions[]={
        tr(L"Disable the loader and play the original game.",L"停用加载器，游玩原版游戏。"),
        tr(L"Player list, Steam friends and room controls.",L"保留原版驾驶舱，提供玩家名单、Steam 好友和房主管理。"),
        tr(L"Cabin designer, extra pilot seats and control weights.",L"客舱设计、附加驾驶位和操纵权重。"),
        tr(L"Preview only. Features are incomplete and may break.",L"双机功能尚未完成，运行不稳定，仅供体验。")};
    const bool busy=state.gameRunning||GetTickCount64()<grace;
    const bool valid=!offlineDesigner&&state.gameDirValid&&!busy&&state.currentMode!=LaunchMode::Conflict;
    int active=-1;
    for(int i=0;i<4;i++){
        if(modes[i]==state.currentMode)active=i;
        show(Vanilla+i,options);show(300+i,false);
        auto text=std::wstring(modeName(i));
        if(!setup&&!offlineDesigner&&!installed[i])text+=tr(L"   (not installed)",L"   （未安装）");
        if(i==3)text+=tr(L"  |  Experimental · Unstable",L"  |  实验性 · 不稳定");
        put(Vanilla+i,text);put(300+i,descriptions[i]);
        if(offlineDesigner){
            put(300+i,i<2?tr(L"This mode has no custom cabin layout.",L"此模式不支持自定义客舱布局。"):
                i==2?tr(L"Edit the single-plane layout and preview it in 3D.",L"编辑单机客舱布局并进行三维预览。"):
                     tr(L"Edit one layout shared by both aircraft.",L"编辑两架飞机共用的客舱布局。"));
        }
        enable(Vanilla+i,offlineDesigner?(localReady&&i>=2):valid&&(setup||installed[i])&&(i==0||state.supportedBuild));
    }
    if(choose) {
        int idx=active>=0?active:0;
        if(!state.supportedBuild||(!setup&&!installed[idx]))idx=0;
        if(setup&&!state.liteInstalled&&!state.dwmapiDisabledExists&&!state.dwmapiActiveExists)idx=1;
        if(offlineDesigner)idx=selected()==3?3:2;
        CheckRadioButton(mainWindow,Vanilla,Full,Vanilla+idx);
    }
    show(KeyBox,!setup);show(KeyLabel,!setup);put(KeyLabel,tr(L"Panel key",L"面板快捷键"));
    show(MaxPlayers,!setup);show(LimitLabel,!setup);show(LimitHint,!setup);
    put(LimitLabel,tr(L"Max players",L"人数上限"));
    put(LimitHint,offlineDesigner?tr(L"In game mode only",L"仅启动游戏时使用"):selected()==0?tr(L"Mods only",L"模组专用"):
        tr(L"1–250 incl. host",L"1–250，含房主"));
    enable(MaxPlayers,!setup&&valid&&selected()>0&&state.supportedBuild);
    enable(KeyBox,IsWindowEnabled(ctrl(MaxPlayers))!=FALSE);
    std::wstring info;
    if(offlineDesigner){
        if(!localReady)info=tr(L"Cannot create the local design folders. Check access.",L"无法创建设计目录，请检查本机目录权限。");
        else if(state.supportedBuild)info=tr(L"Local drafts are separate from game layouts.",L"离线草稿与游戏布局分开保存。");
        else if(state.gameDirValid)info=tr(L"Unsupported game build. Offline editing is available.",L"游戏版本不兼容，可继续离线编辑。");
        else info=tr(L"Optional. Browse to a game folder to enable play.",L"可选。选择游戏目录后可启用游戏功能。");
    }else if(finished)info=tr(L"Verified the installed files.",L"已验证安装文件。");
    else if(!state.gameDirValid)info=tr(L"Choose a game folder or paste its full path above.",L"请选择游戏目录，或在上方粘贴完整路径。");
    else if(busy)info=tr(L"Close the running game to change modes or install.",L"请先退出游戏，再切换模式或安装。");
    else if(!state.supportedBuild)info=tr(L"Unsupported game version. Mods require Steam build 27809580.",L"游戏版本不兼容。模组需要 Steam 版本 27809580。");
    else if(state.currentMode==LaunchMode::Conflict)info=tr(L"Two loaders found. Check dwmapi.dll and its disabled copy.",L"加载器冲突，请检查 dwmapi.dll 和停用副本。");
    else if(setup)info=tr(L"Compatible game found    ·    Steam build 27809580",L"已找到兼容游戏    ·    Steam 版本 27809580");
    else info=std::wstring(tr(L"Current mode    ",L"当前模式    "))+(active>=0?modeName(active):tr(L"Custom",L"自定义"));
    put(Info,info);
    bool allow=valid&&(!setup||state.supportedBuild)&&(choosing||selected()>=0);
    enable(Launch,finished||allow);enable(OpenMods,FileExists(game.modsDir));
#ifndef APBU_SETUP
    cabin::sync(mainWindow,selected(),game,localReady||(valid&&state.supportedBuild));
    if(offlineDesigner&&cabin::compact)put(OpenMods,tr(L"Design cabin",L"客舱设计"));
#endif
    RedrawWindow(mainWindow,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

void readFolder(){
    auto root=PathInput();
    game=GamePaths::FromRoot(root);
    state=root.empty()?LauncherState{}:DetectState(game);
#ifndef APBU_SETUP
    offlineDesigner=!state.gameDirValid||!state.supportedBuild;
    if(offlineDesigner){
        game=GamePaths{};
        prepareDesigns(game);
        put(MaxPlayers,L"");
        SendMessageW(ctrl(KeyBox),CB_SETCURSEL,-1,0);
        render(true);
        return;
    }
#endif
    if(!setup){
        auto settings=state.gameDirValid?apbu_panel::read(game.liteModDir):apbu_panel::Settings{};
        put(MaxPlayers,std::to_wstring(settings.limit));
        auto keyText=apbu_panel::keyName(settings.shortcut);
        SendMessageW(ctrl(KeyBox),CB_SETCURSEL,SendMessageW(ctrl(KeyBox),CB_FINDSTRINGEXACT,-1,(LPARAM)keyText.c_str()),0);
    }
    render(true);
}
void choosePath(const fs::path& path){
    initializing=true;
    put(PathBox,path.wstring());
    initializing=false;
    readFolder();
}
#ifdef APBU_MANAGED
constexpr wchar_t linkKey[]=L"Software\\APBU\\Launcher";
std::wstring preference(const wchar_t* field){
    wchar_t value[32768]{};DWORD size=sizeof(value);
    if(RegGetValueW(HKEY_CURRENT_USER,linkKey,field,RRF_RT_REG_SZ,nullptr,value,&size)!=ERROR_SUCCESS)return {};
    return value;
}
void rememberGame(const fs::path& root){
    auto save=[](const wchar_t* field,const std::wstring& s){
        return RegSetKeyValueW(HKEY_CURRENT_USER,linkKey,field,REG_SZ,s.c_str(),static_cast<DWORD>((s.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
    };
    if(!save(L"Bundle",L"")||!save(L"Game",root.wstring())||!save(L"Bundle",payloadVersion))
        MessageBoxW(mainWindow,tr(L"Installed, but Windows could not save your game folder.",L"已安装，但 Windows 无法保存游戏目录。"),title(),MB_OK|MB_ICONWARNING);
}
bool openConfiguration(){
    auto root=ThisFolder();auto path=root/L"APBU-GameSetup.exe";
    return (INT_PTR)ShellExecuteW(mainWindow,L"open",path.c_str(),nullptr,root.c_str(),SW_SHOWNORMAL)>32;
}
fs::path linkedGame(){
    fs::path path=preference(L"Game");
    if(path.empty()||!path.is_absolute()||!RealGame(path))return {};
    return path;
}
bool managedCurrent(const GamePaths& paths,const LauncherState& st,bool verifyHashes){
    std::error_code ec;
    const auto linked=linkedGame();
    return !linked.empty()&&fs::equivalent(linked,paths.gameRoot,ec)&&!ec&&
           preference(L"Bundle")==payloadVersion&&DeploymentCurrent(paths,st,verifyHashes);
}
#endif
void findGame(bool expand=false){
    auto candidates=Discover(expand);
#ifdef APBU_MANAGED
    auto linked=linkedGame();
    if(!linked.empty()&&!expand){
        auto same=[&](const fs::path& p){std::error_code ec;return fs::equivalent(p,linked,ec);};
        candidates.erase(std::remove_if(candidates.begin(),candidates.end(),same),candidates.end());
        candidates.insert(candidates.begin(),linked);
    }
#endif
    initializing=true;
    SendMessageW(ctrl(PathBox),CB_RESETCONTENT,0,0);
    for(auto& p:candidates)SendMessageW(ctrl(PathBox),CB_ADDSTRING,0,(LPARAM)p.c_str());
    initializing=false;
    choosePath(candidates.empty()?fs::path{}:candidates.front());
    if(candidates.size()>1 && state.supportedBuild && !state.gameRunning)
        put(Info,tr(L"Recommended copy shown. Other installations are in the list.",L"已显示推荐位置，也可从下拉列表选择其他副本。"));
    if(!offlineDesigner&&candidates.empty())put(Info,tr(L"No game found. Browse to the folder containing TrashJet.exe.",L"未找到游戏，请手动选择包含 TrashJet.exe 的文件夹。"));
}
void browse(){
    IFileOpenDialog* dlg=nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg))))return;
    dlg->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR);
    if(SUCCEEDED(dlg->Show(mainWindow))){
        IShellItem* item=nullptr;
        if(SUCCEEDED(dlg->GetResult(&item))){
            PWSTR str=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&str))){choosePath(str);CoTaskMemFree(str);}
            item->Release();
        }
    }
    dlg->Release();
}



void CliWriteLine(const std::string& s) {
    std::string line = s + "\r\n";
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD fileType = (hOut && hOut != INVALID_HANDLE_VALUE) ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
    if (fileType == FILE_TYPE_PIPE || fileType == FILE_TYPE_DISK) {
        DWORD written = 0;
        WriteFile(hOut, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        return;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        if (fp) {
            std::fputs(line.c_str(), fp);
            std::fflush(fp);
        }
    } else if (hOut && hOut != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hOut, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

std::string NarrowUtf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string FormatStatusLine(const LauncherState& st) {
    std::ostringstream oss;
    const char* dwm = (st.dwmapiActiveExists && st.dwmapiDisabledExists) ? "CONFLICT"
                    : st.dwmapiActiveExists ? "ACTIVE"
                    : st.dwmapiDisabledExists ? "DISABLED" : "MISSING";
    oss << "MODE=" << ModeToCliName(st.currentMode)
        << " DWMAPI=" << dwm
        << " CLASSIC=" << (st.classicEnabled ? 1 : 0)
        << " FULL=" << (st.fullEnabled ? 1 : 0)
        << " CLASSIC_INSTALLED=" << (st.classicInstalled ? 1 : 0)
        << " FULL_INSTALLED=" << (st.fullInstalled ? 1 : 0)
        << " BUILD=" << (st.supportedBuild ? "27809580" : "UNSUPPORTED")
        << " RUNNING=" << (st.gameRunning ? 1 : 0)
        << " LITE=" << (st.liteEnabled ? 1 : 0)
        << " LITE_INSTALLED=" << (st.liteInstalled ? 1 : 0);
    return oss.str();
}

int RunCli(int argc, LPWSTR* argv) {
    bool wantStatus = false;
    bool wantApply = false;
    LaunchMode targetMode = LaunchMode::Unknown;
    constexpr bool skipProcCheck=false;
    bool install=false;
    std::wstring gameRootOverride;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--status") {
            wantStatus = true;
        } else if (a == L"--apply" && i + 1 < argc) {
            wantApply = true;
            if (!ParseCliMode(argv[++i], targetMode)) {
                CliWriteLine("ERROR=Invalid mode (expected vanilla|lite|classic|full)");
                return 2;
            }
        } else if (a == L"--game-dir" && i + 1 < argc) {
            gameRootOverride = argv[++i];
        } else if (setup && a == L"--install") {
            install=true;
        } else {
            CliWriteLine("ERROR=Unknown argument");
            return 2;
        }
    }

    fs::path root = gameRootOverride.empty() ? game.gameRoot : fs::path(gameRootOverride);
    GamePaths p = GamePaths::FromRoot(root);

    if(!RealGame(root)){CliWriteLine("ERROR=Game folder not found");return 1;}
#ifdef APBU_SETUP
    if(install){
        if(gameRootOverride.empty()){CliWriteLine("ERROR=Specify --game-dir");return 2;}
        auto before=DetectState(p);
        auto mode=before.currentMode;
        if(!wantApply&&(mode==LaunchMode::Unknown||mode==LaunchMode::Conflict||
           (mode==LaunchMode::Vanilla&&before.dwmapiActiveExists))){
            CliWriteLine("ERROR=Select an explicit --apply mode for this custom installation");return 2;
        }
        std::wstring why;
        if(!Install(p,wantApply?targetMode:mode,why)){CliWriteLine("ERROR="+NarrowUtf8(why));return 1;}
        CliWriteLine("INSTALLED=1 "+FormatStatusLine(DetectState(p)));return 0;
    }
#endif
    if (wantApply) {
        std::wstring err;
        if (!ApplyMode(p, targetMode, err, skipProcCheck)) {
            CliWriteLine("ERROR=" + NarrowUtf8(err));
            return 1;
        }
        LauncherState after = DetectState(p, skipProcCheck);
        CliWriteLine("APPLIED=1 " + FormatStatusLine(after));
        return 0;
    }

    if (wantStatus) {
        LauncherState st = DetectState(p, skipProcCheck);
        CliWriteLine(FormatStatusLine(st)+" MAX_PLAYERS="+std::to_string(apbu_panel::read(p.liteModDir).limit)+" KEY="+NarrowUtf8(apbu_panel::keyName(apbu_panel::read(p.liteModDir).shortcut))+" STEAM_LINK="+(linkedToSteam(p.gameRoot)?"1":"0"));
        return 0;
    }
    return 0;
}


void runSelection(bool launch){
    if(offlineDesigner){
        if(!launch)render();
        return;
    }
    KillTimer(mainWindow,2);
    if(setup&&page==2){
        auto home=managed?ThisFolder():game.gameRoot;
        if((INT_PTR)ShellExecuteW(mainWindow,L"open",(home/L"APBUModLauncher.exe").c_str(),nullptr,home.c_str(),SW_SHOWNORMAL)>32)
            DestroyWindow(mainWindow);
        else put(Info,tr(L"Could not open the launcher.",L"无法打开启动器。"));
        return;
    }
    auto path=PathInput();
    if(path.empty()||path!=game.gameRoot){readFolder();return;}
    if(setup&&page==0){page=1;render(true);SetFocus(ctrl(Launch));return;}
    int i=selected();
    if(i<0||!IsWindowEnabled(ctrl(Vanilla+i)))return;
    std::wstring why;
    enable(Launch,false);
#ifdef APBU_SETUP
    put(Info,tr(L"Installing and verifying files…",L"正在安装并验证文件…"));
    UpdateWindow(mainWindow);
    if(!Install(game,modes[i],why)){
        MessageBoxW(mainWindow,why.c_str(),title(),MB_OK|MB_ICONERROR);
        readFolder();return;
    }
#ifdef APBU_MANAGED
    rememberGame(path);
#endif
    bool shortcut=managed||IsDlgButtonChecked(mainWindow,Shortcut)!=BST_CHECKED||DesktopLink(path);
    page=2;readFolder();
    if(!shortcut)put(Info,tr(L"Installed. Could not create the desktop shortcut.",L"安装成功，未能创建桌面快捷方式。"));
    SetFocus(ctrl(Launch));
#else
    int limit=normalizedLimit();
    if(launch&&!linkedToSteam(path)){
        render();put(Info,tr(L"Choose the active Steam library to play.",L"请选择当前 Steam 库中的游戏再启动。"));return;
    }
#ifdef APBU_MANAGED
    // A second game folder or a deferred update needs verification before playing.
    if(modes[i]!=LaunchMode::Vanilla&&!managedCurrent(game,state,false)){
        if(!Install(game,modes[i],why)){
            MessageBoxW(mainWindow,why.c_str(),title(),MB_OK|MB_ICONERROR);readFolder();return;
        }
        rememberGame(path);
    }
#endif
    if(!applySelection(modes[i],limit,why)){
        MessageBoxW(mainWindow,why.c_str(),title(),MB_OK|MB_ICONERROR);readFolder();return;
    }
    readFolder();
    if(!launch)return;
    // Steam selects the active account. Never read account files or pass identity arguments.
    auto dest=L"steam://rungameid/"+game.steamAppId;
    if((INT_PTR)ShellExecuteW(mainWindow,L"open",dest.c_str(),nullptr,path.c_str(),SW_SHOWNORMAL)<=32){
        put(Info,tr(L"Mode saved. Could not launch the game. Check Steam.",L"模式已保存，无法启动游戏，请检查 Steam。"));return;
    }
    grace=GetTickCount64()+10000;render();
#endif
}

void buildUI(){
    auto font=[](int height,int weight){
        return CreateFontW(-height,0,0,0,weight,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    };
    normal=font(15,400);bold=font(16,600);heading=font(26,600);style::detail=font(14,400);
    auto item=[](int id,LPCWSTR cls,DWORD style,int x,int y,int w,int h,HFONT f){
        HWND el=CreateWindowExW(0,cls,L"",WS_CHILD|WS_VISIBLE|style,x,y,w,h,mainWindow,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
        SendMessageW(el,WM_SETFONT,(WPARAM)f,TRUE);
        if(!wcscmp(cls,L"COMBOBOX"))SetWindowSubclass(el,style::dropdown,1,0);
        if(!wcscmp(cls,L"BUTTON"))SetWindowSubclass(el,style::drawn,1,0);
    };
    auto text=[&](int id,int x,int y,int w,int h,HFONT f){item(id,L"STATIC",SS_NOPREFIX,x,y,w,h,f);};
    auto button=[&](int id,int x,int y,int w,int h=44){item(id,L"BUTTON",WS_TABSTOP|BS_PUSHBUTTON,x,y,w,h,normal);};
    text(Headline,96,17,setup?436:300,34,heading);
    text(Hint,97,53,setup?432:300,24,style::detail);
    if(!setup)button(DesignMode,401,28,132,37);
    button(Language,541,29,110,36);
    put(Language,L"中 / EN");
    text(FolderLabel,30,91,120,23,bold);
    text(Info,155,92,496,22,style::detail);
    item(PathBox,L"COMBOBOX",CBS_DROPDOWN|CBS_AUTOHSCROLL|WS_TABSTOP|WS_VSCROLL,37,126,478,220,normal);
    SendMessageW(ctrl(PathBox),CB_LIMITTEXT,32767,0);
    SendMessageW(ctrl(PathBox),CB_SETDROPPEDWIDTH,611,0);
    button(Browse,534,117,118,41);
    for(int i=0;i<4;++i){
        item(Vanilla+i,L"BUTTON",BS_AUTORADIOBUTTON|(i==0?WS_GROUP|WS_TABSTOP:0),27,172+69*i,626,64,bold);
        text(300+i,0,0,1,1,normal);
    }
    text(400,90,206,522,29,bold);text(401,56,262,563,78,normal);text(402,56,353,563,90,normal);
    text(LimitLabel,48,475,165,23,bold);
    item(MaxPlayers,L"EDIT",WS_TABSTOP|WS_GROUP|ES_CENTER|ES_NUMBER,235,487,62,22,bold);
    SendMessageW(ctrl(MaxPlayers),EM_SETLIMITTEXT,4,0);
    text(LimitHint,48,500,168,21,style::detail);
    text(KeyLabel,352,485,146,24,bold);
    item(KeyBox,L"COMBOBOX",WS_GROUP|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,515,485,113,260,normal);
    for(int k=1;k<256;++k){
        auto text=apbu_panel::keyName(k);
        if(text.empty())continue;
        auto index=SendMessageW(ctrl(KeyBox),CB_ADDSTRING,0,(LPARAM)text.c_str());
        SendMessageW(ctrl(KeyBox),CB_SETITEMDATA,index,k);
    }
    item(Shortcut,L"BUTTON",WS_GROUP|WS_TABSTOP|BS_AUTOCHECKBOX,27,466,626,62,normal);
    CheckDlgButton(mainWindow,Shortcut,BST_CHECKED);
    button(Refresh,27,571,122);button(OpenMods,157,571,129);button(Back,27,571,122);
    button(Manage,294,571,149);
    button(Launch,460,570,193,46);
    if(offlineDesigner)choosePath(game.gameRoot);
    else findGame();
    SetTimer(mainWindow,1,2200,nullptr);
}
LRESULT CALLBACK WindowProc(HWND window,UINT msg,WPARAM wp,LPARAM lp){
    try{
        switch(msg){
        case WM_CREATE:mainWindow=window;buildUI();return 0;
#ifndef APBU_SETUP
        case WM_GETMINMAXINFO:{
            auto info=reinterpret_cast<MINMAXINFO*>(lp);
            RECT r{0,0,680,638};AdjustWindowRect(&r,DWORD(GetWindowLongPtrW(window,GWL_STYLE)),FALSE);
            info->ptMinTrackSize={r.right-r.left,r.bottom-r.top};
            return 0;
        }
        case WM_SIZE:
            if(wp!=SIZE_MINIMIZED&&mainWindow&&ctrl(Launch))cabin::arrange();
            return 0;
        case WM_EXITSIZEMOVE:
            cabin::arrange();return 0;
#endif
        case WM_ERASEBKGND:return 1;
        case WM_PRINTCLIENT:style::backgroundPaint((HDC)wp);return 0;
        case WM_PAINT:{
            PAINTSTRUCT ps{};auto dc=BeginPaint(window,&ps);
            style::backgroundPaint(dc);EndPaint(window,&ps);return 0;
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC:{
            int id=GetDlgCtrlID((HWND)lp);auto dc=(HDC)wp;
            bool white=(id>=400&&id<=402)||id==LimitLabel||id==LimitHint||id==KeyLabel;
            if(id!=MaxPlayers&&!white&&id!=Headline&&id!=Hint&&id!=Info&&id!=FolderLabel)break;
            SetTextColor(dc,id==Info?style::blue:id==Hint||id==LimitHint||id==401||id==402?style::note:style::ink);
            SetBkColor(dc,white?style::paper:style::bg);
            return (LRESULT)(white?GetStockObject(WHITE_BRUSH):style::background);
        }
        case WM_LBUTTONDOWN:if(GetFocus()==ctrl(MaxPlayers))SetFocus(window);return 0;
        case WM_CLOSE:
            if(!setup&&GetFocus()==ctrl(MaxPlayers))SetFocus(window);
            DestroyWindow(window);return 0;
        case WM_COMMAND:{
            int id=LOWORD(wp),code=HIWORD(wp);
            if(id==PathBox&&!initializing&&(code==CBN_EDITCHANGE||code==CBN_SELCHANGE)){
                enable(Launch,false);SetTimer(window,2,240,nullptr);return 0;
            }
            if(!setup&&((id==MaxPlayers&&code==EN_KILLFOCUS)||(id==IDOK&&GetFocus()==ctrl(MaxPlayers))||
                (id==KeyBox&&code==CBN_SELCHANGE))){
                if(!initializing&&IsWindowEnabled(ctrl(Launch))&&IsWindowEnabled(ctrl(MaxPlayers))){
                    initializing=true;
                    normalizedLimit();runSelection(false);initializing=false;
                }
                return 0;
            }
            if(code!=BN_CLICKED)break;
            if(id==Language){
                zh=!zh;DWORD val=zh?1:0;
                RegSetKeyValueW(HKEY_CURRENT_USER,key,L"Chinese",REG_DWORD,&val,sizeof(val));
                startPos=position;slideStart=GetTickCount64();SetTimer(window,3,16,nullptr);
                render();
            }
#ifdef APBU_MANAGED
            else if(id==Manage){
                if(openConfiguration())DestroyWindow(window);
                else put(Info,tr(L"Repair the installation using the MSI.",L"请使用 MSI 修复安装。"));
            }
#endif
#ifndef APBU_SETUP
            else if(id==DesignMode){
                KillTimer(window,2);
                if(offlineDesigner)readFolder();
                else {
                    GamePaths local;
                    if(!prepareDesigns(local)){
                        put(Info,tr(L"Cannot create local design folders.",L"无法创建本机设计目录。"));
                        return 0;
                    }
                    // Keep the linked path in the picker, separate from the local workspace.
                    game=std::move(local);
                    offlineDesigner=true;
                    put(MaxPlayers,L"");
                    SendMessageW(ctrl(KeyBox),CB_SETCURSEL,-1,0);
                    render(true);
                }
            }
#endif
            else if(id==Refresh)findGame(true);
            else if(id==Browse)browse();
            else if(id==Launch||id==IDOK)runSelection(true);
            else if(id==Back){if(page==2)DestroyWindow(window);else {page=0;render();}}
#ifndef APBU_SETUP
            else if(id==OpenMods&&cabin::compact){cabin::openCompact();}
#endif
            else if(id==OpenMods)ShellExecuteW(window,L"open",game.modsDir.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            else if(id==IDCANCEL)SendMessageW(window,WM_CLOSE,0,0);
            else if(id>=Vanilla&&id<=Full){if(setup)render();else runSelection(false);}
            return 0;
        }
        case WM_TIMER:
            if(wp==2){KillTimer(window,2);readFolder();}
            else if(wp==3){
                float t=std::min(1.f,(GetTickCount64()-slideStart)/155.f);
                position=startPos+((zh?0.f:1.f)-startPos)*t*t*(3-2*t);
                if(t>=1)KillTimer(window,3);
                InvalidateRect(ctrl(Language),nullptr,FALSE);
            }else if(!offlineDesigner&&state.gameDirValid&&page!=2){
                if(grace&&GetTickCount64()>=grace){grace=0;readFolder();}
                else if(IsGameProcessRunning(game)!=state.gameRunning)readFolder();
            }
            return 0;
        case WM_DESTROY:
            DeleteObject(style::detail);DeleteObject(normal);DeleteObject(bold);DeleteObject(heading);PostQuitMessage(0);return 0;
        }
    }catch(const std::exception&){initializing=false;put(Info,tr(L"Check the selected folder.",L"请检查所选目录。"));enable(Launch,false);return 0;}
    return DefWindowProcW(window,msg,wp,lp);
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int showCmd){
    DWORD value=0,bytes=sizeof(value);
    zh=RegGetValueW(HKEY_CURRENT_USER,key,L"Chinese",RRF_RT_REG_DWORD,nullptr,&value,&bytes)==ERROR_SUCCESS&&value==1;
    position=zh?0.f:1.f;
    int argc=0;LPWSTR* argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    offlineDesigner=!setup&&argc==2&&argv&&!_wcsicmp(argv[1],L"--designer");
    if(argc>1&&!offlineDesigner){
        int rc=1;
        try {
            auto dirs=Discover();
#ifdef APBU_MANAGED
            auto linked=linkedGame();
            if(!linked.empty())dirs.insert(dirs.begin(),linked);
#endif
            if(!dirs.empty())game=GamePaths::FromRoot(dirs.front());
            rc=RunCli(argc,argv);
        }catch(...){CliWriteLine("ERROR=Invalid path or inaccessible files");}
        LocalFree(argv);return rc;
    }
    if(argv)LocalFree(argv);
#if defined(APBU_MANAGED) && !defined(APBU_SETUP)
    // Only auto-connect an explicit previous choice or a single compatible local installation.
    bool configure=false;
    std::wstring why;
    if(!offlineDesigner){
        try{
            fs::path target=linkedGame();
            if(target.empty()){
                auto candidates=Discover();
                if(candidates.empty())offlineDesigner=true;
                else if(candidates.size()==1||!DetectState(GamePaths::FromRoot(candidates.front()),true).supportedBuild)
                    target=candidates.front();
            }
            auto paths=GamePaths::FromRoot(target);
            auto st=target.empty()?LauncherState{}:DetectState(paths);
            if(!target.empty()&&!st.supportedBuild){
                offlineDesigner=true;
                game=paths;
            }
            if(!offlineDesigner&&!st.gameRunning){
                auto mode=st.currentMode;
                configure=target.empty()||!st.supportedBuild||mode==LaunchMode::Unknown||mode==LaunchMode::Conflict||
                          (mode==LaunchMode::Vanilla&&st.dwmapiActiveExists);
                if(!configure&&!managedCurrent(paths,st,true)){
                    if(!st.dwmapiActiveExists&&!st.dwmapiDisabledExists){
                        // Never activate an existing custom UE4SS configuration by guessing a mode.
                        if(st.modsTxtExists||fs::exists(paths.win64Dir/L"ue4ss"))configure=true;
                        else mode=LaunchMode::Lite;
                    }
                    if(!configure){
                        if(Install(paths,mode,why))rememberGame(target);
                        else configure=true;
                    }
                }
            }
        }catch(const std::exception&){
            configure=true;
            why=tr(L"Could not verify the game installation. Check the game folder and permissions.",L"无法验证游戏安装，请检查游戏目录和访问权限。");
        }
    }
    if(configure){
        if(!why.empty())MessageBoxW(nullptr,why.c_str(),title(),MB_OK|MB_ICONERROR);
        if(openConfiguration())return 0;
        MessageBoxW(nullptr,tr(L"Run MSI repair to restore game setup.",L"请使用 MSI 修复游戏配置工具。"),title(),MB_OK|MB_ICONERROR);
        return 1;
    }
#endif
    RECT usable{};
    if(SystemParametersInfoW(SPI_GETWORKAREA,0,&usable,0)&&usable.bottom-usable.top<686)SetProcessDPIAware();
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ULONG_PTR gdip=0;Gdiplus::GdiplusStartupInput input;
    if(Gdiplus::GdiplusStartup(&gdip,&input,nullptr)!=Gdiplus::Ok)return 1;
    style::background=CreateSolidBrush(style::bg);
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_STANDARD_CLASSES};InitCommonControlsEx(&cc);
    WNDCLASSW wc{};wc.lpszClassName=setup?L"APBUSetupWnd":L"APBUModLauncherWnd";
    wc.hInstance=instance;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=style::appIcon();wc.hbrBackground=style::background;
    wc.lpfnWndProc=WindowProc;RegisterClassW(&wc);
    DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
    if(!setup)style|=WS_THICKFRAME|WS_MAXIMIZEBOX;
    RECT r{0,0,680,638};AdjustWindowRect(&r,style,FALSE);
    HWND wnd=CreateWindowW(wc.lpszClassName,title(),style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,instance,nullptr);
    if(!wnd)return 1;
    ShowWindow(wnd,showCmd);UpdateWindow(wnd);
    MSG m{};
    while(GetMessageW(&m,nullptr,0,0)>0){
#ifndef APBU_SETUP
        // Handle the designer shortcut before dialog navigation. Native text
        // controls retain their own undo stack while they have focus.
        if(m.message==WM_KEYDOWN&&m.wParam=='Z'&&GetKeyState(VK_CONTROL)<0&&
           cabin::panel&&IsWindowVisible(cabin::panel)&&
           (m.hwnd==wnd||IsChild(wnd,m.hwnd))&&IsWindowEnabled(wnd)){
            wchar_t cls[64]{};GetClassNameW(m.hwnd,cls,64);
            if(_wcsicmp(cls,L"Edit")&&_wcsicmp(cls,L"ComboBox")){
                if(!(m.lParam&(1L<<30)))cabin::act(cabin::Undo);
                continue;
            }
        }
#endif
        if(!IsDialogMessageW(wnd,&m)){TranslateMessage(&m);DispatchMessageW(&m);}
    }
    DestroyIcon(wc.hIcon);DeleteObject(style::background);Gdiplus::GdiplusShutdown(gdip);CoUninitialize();return 0;
}

