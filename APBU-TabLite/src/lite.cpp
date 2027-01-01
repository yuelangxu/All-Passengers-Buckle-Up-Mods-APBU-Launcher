#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "steam.hpp"
#include "panel_settings.hpp"
#include "game_ui.hpp"
#include "captain.hpp"
#include <objidl.h>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#ifdef small
#undef small
#endif
#include <commctrl.h>
#include <windowsx.h>
#include <cstdio>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <filesystem>
#include <fstream>
#include <cwctype>
#include <cstring>
#include <utility>
#pragma comment(lib,"comctl32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"gdiplus.lib")
namespace {
HMODULE module=nullptr;
HWND game=nullptr,panel=nullptr;
bool attached=false,ready=false;
int panelKey=VK_TAB;
std::filesystem::path logfile;
void record(const std::string& line){
    if(logfile.empty())return;
    std::ofstream stream(logfile,std::ios::app);
    stream<<GetTickCount64()<<" "<<line<<"\n";
}
// UE4SS v4's exported Lua wrapper. The DLL does not export the Lua C API.
struct Bridge {
    struct Text { wchar_t* ptr{};int num{},max{}; };
    using Ctor=void*(*)(void*,void*);
    using Dtor=void(*)(void*);
    using GetStr=void*(*)(void*,std::string_view*,int);
    using PushInt=void(*)(void*,int64_t);
    using PushStr=void(*)(void*,const char*,size_t);
    using Prop=void*(*)(void*,const wchar_t*);
    using ExportText=void(*)(void*,Text*,void*,void*,void*,int,void*);
    Ctor ctor{};Dtor dtor{},freeString{};GetStr get{};
    PushInt pushInt{};PushStr pushStr{};
    Prop prop{};ExportText toText{};
    bool init(){
        HMODULE m=GetModuleHandleW(L"UE4SS.dll");
        ctor=symbol<Ctor>(m,"??0Lua@LuaMadeSimple@RC@@QEAA@PEAUlua_State@@@Z");
        dtor=symbol<Dtor>(m,"??1Lua@LuaMadeSimple@RC@@QEAA@XZ");
        get=symbol<GetStr>(m,"?get_string@Lua@LuaMadeSimple@RC@@QEBA?AV?$basic_string_view@DU?$char_traits@D@std@@@std@@H@Z");
        pushInt=symbol<PushInt>(m,"?set_integer@Lua@LuaMadeSimple@RC@@QEBAX_J@Z");
        pushStr=symbol<PushStr>(m,"?set_string@Lua@LuaMadeSimple@RC@@QEBAXPEBD_K@Z");
        prop=symbol<Prop>(m,"?GetPropertyByNameInChain@UObject@Unreal@RC@@QEAAPEAVFProperty@23@PEB_W@Z");
        toText=symbol<ExportText>(m,"?ExportTextItem_InContainer@FProperty@Unreal@RC@@QEBAXAEAVFString@23@PEBX1PEAVUObject@23@H2@Z");
        freeString=symbol<Dtor>(m,"??1FString@Unreal@RC@@QEAA@XZ");
        return ctor&&dtor&&get&&prop&&toText&&freeString;
    }
    std::string message(void* state){
        alignas(16) unsigned char wrapper[512]{};
        ctor(wrapper,state);
        std::string_view str;
        get(wrapper,&str,1);
        std::string copy(str);
        dtor(wrapper);
        return copy;
    }
    void replyInt(void* state,int command){
        if(!pushInt)return;
        alignas(16) unsigned char wrapper[512]{};
        ctor(wrapper,state);
        pushInt(wrapper,command);
        dtor(wrapper);
    }
    void replyStr(void* state,const std::string& s){
        if(!pushStr)return;
        alignas(16) unsigned char wrapper[512]{};
        ctor(wrapper,state);
        pushStr(wrapper,s.data(),s.size());
        dtor(wrapper);
    }
    Id steamId(void* ps,bool& exported){
        Text text{};
        Id id=0;
        void* field=prop(ps,L"UniqueId");
        if(field){
            toText(field,&text,ps,nullptr,ps,0,nullptr);
            if(text.ptr && text.num>0 && text.num<=text.max && text.num<4096){
                exported=true;
                id=steamNumber({text.ptr,(size_t)text.num-1});
            }
            freeString(&text);
        }
        return id;
    }
} bridge;
social::Api steam;
struct Data {
    std::vector<Person> rows;
    uintptr_t world=0;
    bool overlay=false,online=false;
    size_t players=0;
    int first=0,selected=0,hover=-1;
    Id pressedSteam=0;
    Op pressedOp=Op::None;
    uintptr_t pressedPs=0;
    int pressedRow=-1, pressedRowBtn=0; // 1=chk, 2=steam, 3=L, 4=R, 5=Kick, 6=Ban
    ULONGLONG last=0;
    bool failed=false;
} data;
constexpr int Head=94,Row=46;
int W=660,Foot=40;
bool hasSummary=false;
bool chinese=false;
std::wstring flightLine,warningLine;
bool readFlightSummary(){
    flightLine.clear();warningLine.clear();
    auto summarize=symbol<bool(*)(char*,size_t)>(GetModuleHandleW(L"APBU_AirbusCore.dll"),"apbu_tab_flight_summary");
    char value[512]{};
    if(!summarize || !summarize(value,sizeof(value)))return false;
    auto text=utf8(value);
    auto line=text.find(L'\n');
    flightLine=text.substr(0,line);
    if(line!=std::wstring::npos)warningLine=text.substr(line+1);
    if(warningLine==L"Warnings")warningLine=L"No active warnings";
    if(chinese){
        static const std::pair<const wchar_t*,const wchar_t*> terms[]={
            {L"Planes ",L"飞机 "},{L" active)",L" 架运行中)"},{L"Max ",L"人数上限 "},{L"Auto trim ",L"自动配平 "},
            {L"OFF",L"关"},{L"ON",L"开"},{L"CG ",L"重心 "},{L"Trim ",L"配平 "},{L" FLAPS",L" 襟翼"},
            {L"No active warnings",L"暂无警报"},{L"Warnings",L"警报"},{L" STALL",L" 失速"},{L" FIRE",L" 火警"},
            {L" DS",L" 深失速"},{L" SPIN",L" 尾旋"},{L" TERRAIN",L" 前方地形"},{L" PULLUP",L" 拉起"},
            {L" SINK",L" 下沉率"},{L" GEAR",L" 起落架"},{L" WFLAPS",L" 襟翼过低"},{L" OVERSPD",L" 超速"},
            {L" BANK",L" 坡度"},{L" DUAL",L" 双重输入"}};
        for(auto& term:terms)for(auto* line:{&flightLine,&warningLine}){
            auto at=line->find(term.first);
            if(at!=std::wstring::npos)line->replace(at,wcslen(term.first),term.second);
        }
    }
    return !flightLine.empty();
}
int countVisible=7,H=Head+Row*7+Foot;
// Apple macOS Dark Mode color palette (warm neutral charcoal + Apple systemBlue & systemGreen)
constexpr COLORREF ink=RGB(245,245,247),muted=RGB(152,152,157),accent=RGB(10,132,255),
    greenOn=RGB(48,209,88),bg=RGB(28,28,30),cardBg=RGB(40,40,43),paper=RGB(44,44,46),
    recess=RGB(22,22,24),sep=RGB(58,58,62),active=RGB(56,56,62),
    amberBg=RGB(74,52,24),amberFg=RGB(255,179,64),redBg=RGB(78,32,34),redFg=RGB(255,105,97);
HFONT big=nullptr,normal=nullptr,small=nullptr,bold=nullptr;
std::wstring num(size_t i){return std::to_wstring(i);}
float languagePosition=1;
ULONGLONG slideStart=0;
float slideFrom=1;
const wchar_t* tr(const wchar_t* en,const wchar_t* zh){return chinese?zh:en;}
std::wstring headline(){return tr(L"Room Players",L"房间玩家");}
constexpr wchar_t prefKey[]=L"Software\\APBU";
void loadLanguage(){
    DWORD value=0,n=sizeof(value);
    if(RegGetValueW(HKEY_CURRENT_USER,prefKey,L"Chinese",RRF_RT_REG_DWORD,nullptr,&value,&n)==ERROR_SUCCESS)
        chinese=value==1;
    languagePosition=chinese?0.f:1.f;
}
RECT langRect(){return {W-162,14,W-58,48};}
void ensureGdiplus(){
    static ULONG_PTR token=0;
    if(!token){Gdiplus::GdiplusStartupInput in{};Gdiplus::GdiplusStartup(&token,&in,nullptr);}
}
Gdiplus::Color gpCol(COLORREF c,BYTE a=255){return Gdiplus::Color(a,GetRValue(c),GetGValue(c),GetBValue(c));}
void addRoundPath(Gdiplus::GraphicsPath& path,float x,float y,float w,float h,float r){
    float d=std::min(r*2.0f,std::min(w,h));
    if(d<=0.5f){path.AddRectangle(Gdiplus::RectF(x,y,w,h));return;}
    path.AddArc(x,y,d,d,180.0f,90.0f);
    path.AddArc(x+w-d,y,d,d,270.0f,90.0f);
    path.AddArc(x+w-d,y+h-d,d,d,0.0f,90.0f);
    path.AddArc(x,y+h-d,d,d,90.0f,90.0f);
    path.CloseFigure();
}
void roundBox(HDC dc,RECT r,float radius,COLORREF fill,COLORREF stroke=0,float strokeW=0.0f){
    ensureGdiplus();
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    float x=static_cast<float>(r.left),y=static_cast<float>(r.top);
    float w=std::max(1.0f,static_cast<float>(r.right-r.left));
    float h=std::max(1.0f,static_cast<float>(r.bottom-r.top));
    Gdiplus::GraphicsPath path;
    addRoundPath(path,x,y,w-0.5f,h-0.5f,radius);
    Gdiplus::SolidBrush br(gpCol(fill));
    g.FillPath(&br,&path);
    if(strokeW>0.0f){
        Gdiplus::Pen pen(gpCol(stroke),strokeW);
        g.DrawPath(&pen,&path);
    }
}
void fillCircle(HDC dc,float cx,float cy,float rad,COLORREF fill,COLORREF stroke=0,float strokeW=0.0f){
    ensureGdiplus();
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::SolidBrush br(gpCol(fill));
    g.FillEllipse(&br,cx-rad,cy-rad,rad*2.0f,rad*2.0f);
    if(strokeW>0.0f){
        Gdiplus::Pen pen(gpCol(stroke),strokeW);
        g.DrawEllipse(&pen,cx-rad,cy-rad,rad*2.0f,rad*2.0f);
    }
}
void drawIosSwitch(HDC dc,RECT r,bool on){
    float h=static_cast<float>(r.bottom-r.top);
    float rad=h*0.5f;
    roundBox(dc,r,rad,on?greenOn:RGB(58,58,62),on?RGB(48,209,88):RGB(76,76,82),1.0f);
    float cy=(r.top+r.bottom)*0.5f;
    float kr=rad-2.5f;
    float cx=on?(r.right-rad):(r.left+rad);
    fillCircle(dc,cx,cy,kr,RGB(255,255,255),RGB(210,210,216),0.6f);
}
void drawAppleSlider(HDC dc,RECT r,double val,bool enabled,bool isActive){
    val=std::clamp(val,0.0,1.0);
    const int pad=9;
    const int cy=(r.top+r.bottom)/2;
    const int x0=r.left+pad,x1=r.right-pad;
    const int kx=x0+static_cast<int>(std::round((x1-x0)*val));
    roundBox(dc,{x0,cy-2,x1,cy+3},2.5f,RGB(58,58,64));
    if(kx>x0)roundBox(dc,{x0,cy-2,kx,cy+3},2.5f,enabled?accent:RGB(86,86,92));
    fillCircle(dc,static_cast<float>(kx),static_cast<float>(cy+0.5f),isActive?8.0f:7.0f,
        enabled?RGB(255,255,255):RGB(130,130,136),isActive?accent:RGB(90,90,96),isActive?1.5f:0.8f);
}
void box(HDC dc,RECT r,COLORREF c){
    SetDCBrushColor(dc,c);
    FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
}
void label(HDC dc,const std::wstring& text,HFONT font,COLORREF color,RECT r,UINT how=DT_LEFT){
    SelectObject(dc,font);SetTextColor(dc,color);SetBkMode(dc,TRANSPARENT);
    DrawTextW(dc,text.c_str(),(int)text.size(),&r,DT_SINGLELINE|DT_NOPREFIX|DT_VCENTER|DT_END_ELLIPSIS|how);
}
#include "host_controls.hpp"

Op operation(const Person& p){
    if(!data.online)return Op::None;
    auto op=friendAction(p);
    return op!=Op::None && !data.overlay ? Op::Profile : op;
}
std::wstring button(const Person& p){
    auto op=operation(p);
    if(p.self)return tr(L"You",L"自己");
    if(op==Op::None)return L"\u2014";
    if(op==Op::Accept)return tr(L"Accept",L"接受");
    if(op==Op::Add)return tr(L"Add",L"添加");
    if(p.relation==3)return tr(L"Friends",L"好友");
    if(p.relation==4)return tr(L"Pending",L"待确认");
    return tr(L"Profile",L"资料");
}
RECT rowCheckRect(int i){ int y=Head+(i-data.first)*Row; return {26,y+12,48,y+Row-12}; }
RECT rowSteamRect(int i){
    int y=Head+(i-data.first)*Row;
    return hostpanel::ui.host() ? RECT{484,y+9,564,y+Row-9} : RECT{W-142,y+9,W-26,y+Row-9};
}
RECT rowLeftRect(int i){ int y=Head+(i-data.first)*Row; return {576,y+9,612,y+Row-9}; }
RECT rowRightRect(int i){ int y=Head+(i-data.first)*Row; return {614,y+9,650,y+Row-9}; }
RECT rowKickRect(int i){ int y=Head+(i-data.first)*Row; return {664,y+9,736,y+Row-9}; }
RECT rowBanRect(int i){ int y=Head+(i-data.first)*Row; return {744,y+9,W-26,y+Row-9}; }

bool PtInRect2(RECT r,POINT p){return PtInRect(&r,p)!=FALSE;}
int hitRowBtn(int i,POINT pt){
    if(i<0||i>=(int)data.rows.size())return 0;
    const auto& p=data.rows[i];
    if(hostpanel::ui.host()){
        if(p.ps && !p.self && !p.host && PtInRect2(rowCheckRect(i),pt)) return 1;
        if(PtInRect2(rowSteamRect(i),pt) && operation(p)!=Op::None) return 2;
        if(p.ps && hostpanel::ui.hasSeating() && PtInRect2(rowLeftRect(i),pt)) return 3;
        if(p.ps && hostpanel::ui.hasSeating() && PtInRect2(rowRightRect(i),pt)) return 4;
        if(p.ps && !p.self && !p.host && PtInRect2(rowKickRect(i),pt)) return 5;
        if(p.ps && !p.self && !p.host && PtInRect2(rowBanRect(i),pt)) return 6;
    }else{
        if(PtInRect2(rowSteamRect(i),pt) && operation(p)!=Op::None) return 2;
    }
    return 0;
}

void clampSelection(){
    int n=(int)data.rows.size();
    data.selected=std::clamp(data.selected,0,std::max(0,n-1));
    if(data.selected<data.first)data.first=data.selected;
    if(data.selected>=data.first+countVisible)data.first=data.selected-countVisible+1;
    data.first=std::clamp(data.first,0,std::max(0,n-countVisible));
}
std::wstring seatSuffix(int role){
    switch(role){
    case 1: return tr(L" \u00b7 Pilot",L" · 正驾驶");
    case 2: return tr(L" \u00b7 Co-pilot",L" · 副驾驶");
    case 3: return tr(L" \u00b7 Other",L" · 其他座椅");
    case 4: return tr(L" \u00b7 Seated",L" · 已就座");
    default: return L"";
    }
}
void draw(HDC dc) {
    auto saved=SaveDC(dc);
    const bool isHost=hostpanel::ui.host();
    box(dc,{0,0,W,H},bg);
    roundBox(dc,{0,0,W,H},0.0f,bg,sep,1.0f);

    // Clean Apple title header
    label(dc,headline(),big,ink,{22,14,184,46});
    RECT badge={186,20,276,42};
    roundBox(dc,badge,11.0f,RGB(44,44,48),sep,1.0f);
    const auto& room=hostpanel::ui.room;
    if(isHost){
        auto n=room.actual>0?num(room.actual):std::wstring(L"…");
        label(dc,num(room.floor)+L" / "+n,small,muted,badge,DT_CENTER);
        label(dc,tr(L"Max players",L"人数上限"),small,ink,{293,17,387,45},DT_CENTER);
        hostpanel::drawPillButton(dc,hostpanel::IdMinus,L"−");
        hostpanel::drawPillButton(dc,hostpanel::IdLimit,room.editing?(room.draft?num(room.draft):L"│"):num(room.displayed()),room.editing);
        hostpanel::drawPillButton(dc,hostpanel::IdPlus,L"+");
    }else label(dc,num(data.players)+(chinese?L" 人":data.players==1?L" player":L" players"),small,muted,badge,DT_CENTER);

    std::wstring netLabel=data.overlay?tr(L"Steam Online",L"Steam 在线"):data.online?tr(L"Steam Profiles",L"Steam 资料"):tr(L"Local Room",L"本地房间");
    if(isHost&&!room.synced)netLabel=tr(L"Steam pending",L"Steam 待同步");
    label(dc,netLabel,small,!room.synced?amberFg:data.online?greenOn:muted,{W-284,18,W-170,44},DT_RIGHT);
    label(dc,L"中",bold,chinese?ink:muted,{W-161,16,W-135,46},DT_CENTER);
    label(dc,L"EN",bold,chinese?muted:ink,{W-87,16,W-58,46},DT_CENTER);
    roundBox(dc,{W-132,20,W-90,42},11.f,accent);
    fillCircle(dc,W-121.f+20.f*languagePosition,31.f,8.3f,RGB(255,255,255));
    fillCircle(dc,static_cast<float>(W-32),31.0f,13.0f,RGB(48,48,52),sep,1.0f);
    label(dc,L"\u00d7",normal,muted,{W-45,17,W-19,44},DT_CENTER);

    std::wstring note=data.failed?tr(L"Could not open Steam. Check your Steam overlay.",L"无法打开 Steam，请检查游戏内界面设置。"):
        
        data.overlay?tr(L"Select a player to open a Steam friend confirmation.",L"选择玩家后可打开 Steam 好友确认窗口。"):
        data.online?tr(L"Steam overlay is off. Open a profile to add a friend.",L"Steam 游戏内界面已关闭，可在个人资料页添加好友。"):tr(L"Steam friend requests are unavailable in this session.",L"本局无法发送 Steam 好友请求。");
    if(isHost && !data.failed){
        const auto& u=hostpanel::ui;
        auto id=u.hovered;
        if(room.editing||id>=hostpanel::IdMinus)note=std::wstring(tr(L"Host only. Enter ",L"仅房主可改。请输入 "))+num(room.floor)+tr(L"–250. Enter or click outside to save. Includes host. This room only.",L" 到 250，按回车或点击其他位置保存。仅对本局生效，人数包含房主。");
        else if(!room.synced)note=tr(L"Steam lobby limit is unconfirmed. The badge shows the game server. Retrying…",L"Steam 大厅上限尚未确认，正在重试。左侧显示游戏服务器读数。");
        else if(id==hostpanel::IdBet)note=tr(L"Airborne only. Switch live between original and blade element physics.",L"仅在离地后生效。飞行中可随时切换原版与叶素理论模型。");
        else if(id==hostpanel::IdAlerts)note=tr(L"Local stall, overspeed, bank angle and approach alerts. Independent of flight model.",L"本机播放失速、超速、坡度和进近等警告。可独立于飞行模型开启。");
        else if(id==hostpanel::IdResetAll)note=tr(L"Clears rules and lists, resets weights to 0.50 and restores the launch limit. Keeps room bans.",L"关闭规则、清空名单，权重恢复为 0.50，人数恢复开局值。保留本局封禁。");
        else if(id==hostpanel::IdCopyAllRules)note=tr(L"Copies this list and its filter to Doors, Seats and Tools. Switches stay as they are.",L"复制当前名单及黑白名单模式到舱门、座位和工具，不改变开关状态。");
        else if(id>=hostpanel::IdSliderLeft&&id<=hostpanel::IdResetPlayerWeight)
            note=tr(L"0 disables input. Personal weight 0.50 follows the seat. Other values override it. Other Seats covers every added seat.",L"权重为 0 时忽略输入。个人权重为 0.50 时跟随座位，其他值优先。其他座椅统一控制所有新增座椅。");
        else if(id==hostpanel::IdMaintain)
            note=tr(L"Repair, de-ice, extinguish fires, clean and restow items. Surplus tools are removed.",L"修复、除冰、灭火、清洁并归放行李和工具。工具架放不下的多余工具会被清除。");
        else if(id>=hostpanel::IdSwapLR && id<=hostpanel::IdEjectRight)
            note=tr(L"Cockpit only. Pilot sits on the left, co-pilot on the right. Eject makes the player stand up.",L"仅限驾驶舱。正驾驶在左，副驾驶在右。离座只会让人站起来，仍留在房间内。");
        else note=std::wstring(hostpanel::ruleName(u.editRule))+tr(L"  ·  ",L"  ·  ")+
            (u.rules[u.editRule].mode==hostpanel::ModeWhitelist?tr(L"Checked players are exempt.",L"勾选的玩家豁免。"):tr(L"Only checked players are targeted.",L"有勾选时仅限制勾选的玩家。"))+
            tr(L"  Empty Doors or Seats lists affect all guests. The host is exempt.",L"  锁门和强制就座在未勾选时对全部访客生效，房主始终豁免。");
    }
    label(dc,note,small,muted,{22,48,W-22,68});

    if(isHost){
        label(dc,tr(L"Player",L"玩家"),small,muted,{64,71,264,92});
        label(dc,tr(L"Role",L"角色"),small,muted,{268,71,406,92});
        label(dc,tr(L"Weight",L"权重"),small,muted,{408,71,476,92},DT_CENTER);
        label(dc,L"Steam",small,muted,{484,71,564,92},DT_CENTER);
        label(dc,tr(L"Cockpit",L"驾驶舱"),small,muted,{576,71,650,92},DT_CENTER);
        label(dc,tr(L"Session",L"房间管理"),small,muted,{664,71,W-26,92},DT_CENTER);
    }else{
        label(dc,tr(L"Player",L"玩家"),small,muted,{28,71,330,92});
        label(dc,tr(L"Status",L"状态"),small,muted,{344,71,500,92});
        label(dc,L"Steam",small,muted,{W-142,71,W-26,92},DT_CENTER);
    }

    if(data.rows.empty())label(dc,tr(L"Waiting for room players...",L"等待玩家加入…"),normal,muted,{24,Head,W-24,H-Foot},DT_CENTER);
    for(int i=data.first;i<std::min((int)data.rows.size(),data.first+countVisible);++i){
        auto& p=data.rows[i];int y=Head+(i-data.first)*Row;
        bool sel=(i==data.selected), hov=(i==data.hover);
        RECT rowR={16,y+2,W-16,y+Row-3};
        roundBox(dc,rowR,9.0f,sel?active:hov?RGB(50,50,54):paper,sel?RGB(88,150,235):RGB(54,54,58),1.0f);
        if(isHost){
            if(p.ps && !p.self && !p.host){
                RECT cr=rowCheckRect(i);
                bool checked=hostpanel::ui.rules[hostpanel::ui.editRule].checked.count(p.ps)!=0;
                roundBox(dc,cr,6.0f,checked?accent:RGB(34,34,38),checked?accent:RGB(86,86,92),1.0f);
                if(checked)label(dc,L"\u2713",bold,ink,cr,DT_CENTER);
            }else{
                label(dc,L"\u2605",small,accent,{24,y,50,y+Row},DT_CENTER);
            }
            label(dc,p.name,normal,ink,{62,y,264,y+Row});
            std::wstring role=(p.lobbyOnly?tr(L"Lobby",L"大厅"):p.host?tr(L"Host",L"房主"):p.spec?tr(L"Spec",L"旁观"):tr(L"Crew",L"机组"))+seatSuffix(p.seatRole);
            label(dc,role,small,p.host?accent:muted,{268,y,406,y+Row});
            bool custom=false;
            double wt=hostpanel::displayPlayerWeight(p,custom);
            label(dc,hostpanel::fmtW(wt)+(custom?L"*":L""),bold,custom?accent:muted,{408,y,476,y+Row},DT_CENTER);

            RECT sr=rowSteamRect(i);
            auto op=operation(p);
            if(op!=Op::None)roundBox(dc,sr,7.0f,op==Op::Profile?RGB(56,56,62):accent);
            label(dc,button(p),small,op==Op::None?muted:ink,sr,DT_CENTER);

            if(p.ps && hostpanel::ui.hasSeating()){
                RECT pairOuter={574,y+7,652,y+Row-7};
                roundBox(dc,pairOuter,7.0f,recess,RGB(54,54,60),1.0f);
                RECT lr=rowLeftRect(i), rr=rowRightRect(i);
                if(p.seatRole==1)roundBox(dc,lr,5.0f,accent);
                label(dc,tr(L"P",L"正"),bold,p.seatRole==1?ink:muted,lr,DT_CENTER);
                if(p.seatRole==2)roundBox(dc,rr,5.0f,accent);
                label(dc,tr(L"Co",L"副"),bold,p.seatRole==2?ink:muted,rr,DT_CENTER);
            }
            if(p.ps && !p.self && !p.host){
                RECT kr=rowKickRect(i), br=rowBanRect(i);
                roundBox(dc,kr,7.0f,amberBg,RGB(120,84,38),1.0f);
                label(dc,tr(L"Kick",L"踢出"),bold,amberFg,kr,DT_CENTER);
                roundBox(dc,br,7.0f,redBg,RGB(130,52,56),1.0f);
                label(dc,tr(L"Ban",L"本局封禁"),bold,redFg,br,DT_CENTER);
            }else if(p.self || p.host){
                label(dc,tr(L"Protected",L"受保护"),small,muted,{664,y,W-26,y+Row},DT_CENTER);
            }
        }else{
            label(dc,num(i+1),small,muted,{24,y,52,y+Row},DT_CENTER);
            label(dc,p.name,normal,ink,{58,y,336,y+Row});
            std::wstring role=p.lobbyOnly?tr(L"Steam Lobby",L"Steam 大厅"):p.host?(p.spec?tr(L"Host \u00b7 Spec",L"房主 · 旁观"):tr(L"Host",L"房主")):p.spec?tr(L"Spectator",L"旁观者"):tr(L"Player",L"玩家");
            label(dc,role,small,p.host?accent:muted,{344,y,500,y+Row});
            RECT r=rowSteamRect(i);
            auto op=operation(p);
            if(op!=Op::None)roundBox(dc,r,7.0f,op==Op::Profile?RGB(56,56,62):accent);
            label(dc,button(p),bold,op==Op::None?muted:ink,r,DT_CENTER);
        }
    }
    if((int)data.rows.size()>countVisible){
        int y=Head+Row*countVisible*data.first/(int)data.rows.size();
        int h=Row*countVisible*countVisible/(int)data.rows.size();
        roundBox(dc,{W-10,y,W-6,y+std::max(10,h)},2.0f,RGB(98,98,106));
    }
    if(hasSummary){
        int sy=H-Foot+4;
        label(dc,flightLine,small,ink,{22,sy,W-22,sy+18});
        label(dc,warningLine,small,(warningLine==L"No active warnings"||warningLine==L"暂无警报")?greenOn:amberFg,{22,sy+18,W-22,sy+36});
    }
    hostpanel::draw(dc);
    std::wstring footLeft=(isHost && !hostpanel::ui.message.empty())
        ? hostpanel::ui.message
        : (data.online ? tr(L"\u2191\u2193 Select   \u00b7   Enter Steam   \u00b7   P Profile",L"↑↓ 选择   ·   回车打开 Steam   ·   P 查看资料") : tr(L"\u2191\u2193 Select player",L"↑↓ 选择玩家"));
    if(isHost && hostpanel::ui.message.empty())footLeft=tr(L"Click a name for weight. P assigns the pilot seat, Co the co-pilot seat.",L"点击姓名调权重，勾选名单编辑规则。正 / 副分别分配正驾驶和副驾驶位。");
    label(dc,footLeft,small,(isHost && !hostpanel::ui.message.empty())?ink:muted,{22,H-36,W-180,H-6});
    label(dc,apbu_panel::keyName(panelKey)+tr(L" / Esc  Close",L" / Esc  关闭"),small,muted,{W-176,H-36,W-22,H-6},DT_RIGHT);
    RestoreDC(dc,saved);
}
// The game and this popup share the input queue. Visibility counts are thread-local.
// Balance only our own changes and leave a game-restored count alone.
struct PointerScope {
    int raised=0;
    ULONGLONG overlayDeadline=0;
    bool overlaySeen=false;

    void release(){
        if(panel)KillTimer(panel,43);
        if(raised){
            int level=ShowCursor(TRUE)-1;
            ShowCursor(FALSE);
            while(raised>0&&level>-originalDepth) {level=ShowCursor(FALSE);--raised;}
        }
        raised=originalDepth=0;
        overlayDeadline=0;overlaySeen=false;
    }
    int originalDepth=0;
    void ensure(bool initial){
        const bool popup=panel&&IsWindowVisible(panel);
        const bool overlay=steam.overlayListener.overlayActive.load();
        if(overlay)overlaySeen=true;
        if(!popup&&(!overlayDeadline||(!overlay&&(overlaySeen||GetTickCount64()>=overlayDeadline)))){
            release();return;
        }
        HWND owner=popup?panel:game;
        if(!owner||GetActiveWindow()!=owner)return;
        if(game&&GetCapture()==game)ReleaseCapture();
        if(GetForegroundWindow()==owner){
            RECT clip{};
            if(GetClipCursor(&clip)&&
               (clip.right-clip.left<GetSystemMetrics(SM_CXVIRTUALSCREEN)||
                clip.bottom-clip.top<GetSystemMetrics(SM_CYVIRTUALSCREEN)))ClipCursor(nullptr);
        }
        CURSORINFO state{sizeof(state)};
        if(initial||!GetCursorInfo(&state)||!(state.flags&CURSOR_SHOWING)){
            int level=ShowCursor(TRUE);
            if(level>0)ShowCursor(FALSE);
            else {
                int extra=1;
                while(level<0&&extra<32){level=ShowCursor(TRUE);++extra;}
                raised=std::max(raised,extra);
                originalDepth=std::max(originalDepth,extra);
            }
        }
        if(initial||!GetCursor())SetCursor(LoadCursorW(nullptr,IDC_ARROW));
    }
    void start(bool forSteam){
        overlaySeen=false;
        overlayDeadline=forSteam?GetTickCount64()+3500:0;
        ensure(true);
        SetTimer(panel,43,33,nullptr);
        record(std::string(forSteam?"Steam":"panel")+" pointer immediate="+
               (GetCursor()?"1":"0")+" restoredLevels="+std::to_string(raised));
    }
} pointerScope;
void toggle();
void hide(bool focus){
    if(!panel||!IsWindowVisible(panel))return;
    hostpanel::ui.room.submit();
    bool ours=GetForegroundWindow()==panel;
    if(GetCapture()==panel)ReleaseCapture();
    pointerScope.release();
    ShowWindow(panel,SW_HIDE);
    if(focus&&ours&&game&&IsWindow(game))SetForegroundWindow(game);
    hostpanel::ui.pressed=hostpanel::ui.hovered=hostpanel::ui.draggingSlider=0;
    data.pressedSteam=0;data.pressedRow=-1;data.pressedRowBtn=0;data.hover=-1;
    record("closed");
}
void actSteam(int index,Op op){
    if(index<0||index>=(int)data.rows.size()||op==Op::None||GetTickCount64()-data.last>3000)return;
    Person p=data.rows[index];
    if(operation(p)==Op::None||p.self)return;
    if(op!=Op::Profile && op!=operation(p))return;
    const bool inGame=steam.hasOverlay();
    if(inGame){
        // Activate the game first. A late focus change can dismiss Steam's pointer.
        hide(true);
        pointerScope.start(true);
    }
    if(steam.request(p.steam,op)){
        record("requested Steam confirmation/profile");
        if(!inGame)hide(false);
        else pointerScope.ensure(true);
    }
    else if(inGame){pointerScope.release();toggle();data.failed=true;InvalidateRect(panel,nullptr,FALSE);}
    else {data.failed=true;InvalidateRect(panel,nullptr,FALSE);}
}
int hitRow(int x,int y){
    if(y<Head||y>=Head+Row*countVisible||x<14||x>=W-14)return -1;
    int i=data.first+(y-Head)/Row;
    return i<(int)data.rows.size()?i:-1;
}
void layoutWindow(){
    W=hostpanel::panelWidth();
    hasSummary=readFlightSummary();
    Foot=(hasSummary?84:40)+(hostpanel::ui.host()?hostpanel::Height+hostpanel::flightHeight():0);
    MONITORINFO mi{sizeof(mi)};
    if(game&&IsWindow(game))GetMonitorInfoW(MonitorFromWindow(game,MONITOR_DEFAULTTONEAREST),&mi);
    else mi.rcWork={0,0,1920,1080};
    RECT a=mi.rcWork;
    const int roomFor=std::clamp<int>((a.bottom-a.top-Head-Foot-40)/Row,3,7);
    countVisible=std::clamp<int>(static_cast<int>(data.rows.size()),2,roomFor);
    H=Head+Row*countVisible+Foot;
}
LRESULT CALLBACK panelProc(HWND h,UINT msg,WPARAM w,LPARAM l){
    POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    switch(msg){
    case WM_SETCURSOR:
        if(LOWORD(l)==HTCLIENT){
            POINT p{};GetCursorPos(&p);ScreenToClient(h,&p);
            int id=hostpanel::hit(p);
            auto cursor=id==hostpanel::IdLimit?IDC_IBEAM:
                (PtInRect2(langRect(),p)||hostpanel::ui.enabled(id)||hitRow(p.x,p.y)>=0)?IDC_HAND:IDC_ARROW;
            SetCursor(LoadCursorW(nullptr,cursor));return TRUE;
        }
        break;
    case WM_TIMER:
        if(w==43){pointerScope.ensure(false);return 0;}
        if(w==42){
            float t=std::min(1.f,(GetTickCount64()-slideStart)/155.f);
            languagePosition=slideFrom+((chinese?0.f:1.f)-slideFrom)*t*t*(3-2*t);
            if(t>=1.f)KillTimer(h,42);
            InvalidateRect(h,nullptr,FALSE);
            return 0;
        }
        break;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps{};HDC dst=BeginPaint(h,&ps);
        HDC mem=CreateCompatibleDC(dst);auto bm=CreateCompatibleBitmap(dst,W,H);auto old=SelectObject(mem,bm);
        draw(mem);BitBlt(dst,0,0,W,H,mem,0,0,SRCCOPY);
        SelectObject(mem,old);DeleteObject(bm);DeleteDC(mem);EndPaint(h,&ps);return 0;}
    case WM_PRINTCLIENT:draw(reinterpret_cast<HDC>(w));return 0;
    case WM_KILLFOCUS:hostpanel::ui.room.submit();return 0;
    case WM_ACTIVATE:if(LOWORD(w)==WA_INACTIVE)hide(false);return 0;
    case WM_CLOSE:hide(true);return 0;
    case WM_MOUSEMOVE:{
        if(PtInRect2(langRect(),pt))SetCursor(LoadCursor(nullptr,IDC_HAND));
        if(hostpanel::ui.draggingSlider){
            int sid=hostpanel::ui.draggingSlider;
            hostpanel::applySliderValue(sid,hostpanel::sliderValAt(hostpanel::bounds(sid),pt.x));
            InvalidateRect(h,nullptr,FALSE);
            return 0;
        }
        int id=hostpanel::hit(pt);
        if(id!=hostpanel::ui.hovered){
            hostpanel::ui.hovered=id;InvalidateRect(h,nullptr,FALSE);
            if(id){TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,h,0};TrackMouseEvent(&track);}
        }
        if(id==hostpanel::IdLimit)SetCursor(LoadCursorW(nullptr,IDC_IBEAM));
        else if(hostpanel::ui.enabled(id))SetCursor(LoadCursor(nullptr,IDC_HAND));
        int i=hitRow(pt.x,pt.y);if(i!=data.hover){data.hover=i;InvalidateRect(h,nullptr,FALSE);}
        if(i>=0 && hitRowBtn(i,pt)!=0)SetCursor(LoadCursor(nullptr,IDC_HAND));
        return 0;}
    case WM_MOUSELEAVE:hostpanel::ui.hovered=0;data.hover=-1;InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_CAPTURECHANGED:hostpanel::ui.pressed=0;hostpanel::ui.draggingSlider=0;InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_LBUTTONDOWN:{
        if(!IsWindowVisible(h))return 0;
        if(hostpanel::hit(pt)<hostpanel::IdMinus)hostpanel::ui.room.submit();
        if(PtInRect2(langRect(),pt)){
            chinese = pt.x<W-132 ? true : pt.x>W-90 ? false : !chinese;
            DWORD v=chinese?1:0;
            RegSetKeyValueW(HKEY_CURRENT_USER,prefKey,L"Chinese",REG_DWORD,&v,sizeof(v));
            slideFrom=languagePosition;slideStart=GetTickCount64();
            if(!SetTimer(h,42,16,nullptr))languagePosition=chinese?0.f:1.f;
            hostpanel::ui.message.clear();
            if(hasSummary)readFlightSummary();
            SetWindowTextW(h,headline().c_str());
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        data.pressedSteam=0;data.pressedRow=-1;data.pressedRowBtn=0;
        int id=hostpanel::hit(pt);

        if(id){
            if(hostpanel::ui.enabled(id)){
                if(id==hostpanel::IdSliderLeft||id==hostpanel::IdSliderRight||id==hostpanel::IdSliderCabin||id==hostpanel::IdSliderPlayer){
                    hostpanel::ui.draggingSlider=id;
                    hostpanel::applySliderValue(id,hostpanel::sliderValAt(hostpanel::bounds(id),pt.x));
                    SetCapture(h);
                    InvalidateRect(h,nullptr,FALSE);
                }else{
                    hostpanel::ui.pressed=id;SetCapture(h);InvalidateRect(h,nullptr,FALSE);
                }
            }
            return 0;
        }
        if(pt.y>=8&&pt.y<=50&&pt.x>=W-54){hide(true);return 0;}
        int i=hitRow(pt.x,pt.y);
        if(i>=0){
            data.selected=i;
            int rb=hitRowBtn(i,pt);
            data.pressedRow=i;data.pressedRowBtn=rb;data.pressedPs=data.rows[i].ps;
            if(rb==2){data.pressedSteam=data.rows[i].steam;data.pressedOp=operation(data.rows[i]);}
            InvalidateRect(h,nullptr,FALSE);
        }return 0;}
    case WM_LBUTTONUP:{
        if(hostpanel::ui.draggingSlider){
            hostpanel::ui.draggingSlider=0;
            if(GetCapture()==h)ReleaseCapture();
            InvalidateRect(h,nullptr,FALSE);
            return 0;
        }
        int id=std::exchange(hostpanel::ui.pressed,0);
        if(id){
            if(GetCapture()==h)ReleaseCapture();
            if(id==hostpanel::hit(pt))hostpanel::activate(id,pt);
            return 0;
        }
        int ri=std::exchange(data.pressedRow,-1);
        int rb=std::exchange(data.pressedRowBtn,0);
        auto clickedSteam=std::exchange(data.pressedSteam,0);
        int i=hitRow(pt.x,pt.y);
        if(ri>=0 && ri==i && ri<(int)data.rows.size() && data.pressedPs==data.rows[i].ps && rb==hitRowBtn(i,pt)){
            const auto& p=data.rows[i];
            if(rb==1 && p.ps){hostpanel::togglePlayerCheckbox(p.ps);InvalidateRect(h,nullptr,FALSE);}
            else if(rb==2 && clickedSteam && clickedSteam==p.steam)actSteam(i,data.pressedOp);
            else if(rb==3 && p.ps){hostpanel::queueCmd("board_left "+hostpanel::hexStr(p.ps),std::wstring(tr(L"Assigning pilot…",L"正在分配正驾驶位…")));InvalidateRect(h,nullptr,FALSE);}
            else if(rb==4 && p.ps){hostpanel::queueCmd("board_right "+hostpanel::hexStr(p.ps),std::wstring(tr(L"Assigning co-pilot…",L"正在分配副驾驶位…")));InvalidateRect(h,nullptr,FALSE);}
            else if(rb==5 && p.ps && !p.self && !p.host){hostpanel::queueCmd("kick "+hostpanel::hexStr(p.ps),tr(L"Kicking player…",L"正在移出玩家…"));InvalidateRect(h,nullptr,FALSE);}
            else if(rb==6 && p.ps && !p.self && !p.host){hostpanel::queueCmd("ban "+hostpanel::hexStr(p.ps),tr(L"Banning for this room…",L"正在执行本局封禁…"));InvalidateRect(h,nullptr,FALSE);}
        }
        return 0;}
    case WM_MOUSEWHEEL:{
        ScreenToClient(h,&pt);
        int id=hostpanel::hit(pt);
        double delta=GET_WHEEL_DELTA_WPARAM(w)>0?0.05:-0.05;
        if(id==hostpanel::IdSliderLeft){hostpanel::applySliderValue(id,hostpanel::ui.leftSeatWeight+delta);InvalidateRect(h,nullptr,FALSE);return 0;}
        if(id==hostpanel::IdSliderRight){hostpanel::applySliderValue(id,hostpanel::ui.rightSeatWeight+delta);InvalidateRect(h,nullptr,FALSE);return 0;}
        if(id==hostpanel::IdSliderCabin){hostpanel::applySliderValue(id,hostpanel::ui.cabinWeight+delta);InvalidateRect(h,nullptr,FALSE);return 0;}
        if(id==hostpanel::IdSliderPlayer && data.selected>=0 && data.selected<(int)data.rows.size()){
            bool c=false;double cur=hostpanel::displayPlayerWeight(data.rows[data.selected],c);
            hostpanel::applySliderValue(id,cur+delta);InvalidateRect(h,nullptr,FALSE);return 0;
        }
        data.selected+=GET_WHEEL_DELTA_WPARAM(w)>0?-1:1;clampSelection();InvalidateRect(h,nullptr,FALSE);return 0;}
    case WM_KEYDOWN:
        if(w!=panelKey&&hostpanel::editLimit(w)){InvalidateRect(h,nullptr,FALSE);return 0;}
        if(w==panelKey||w==VK_ESCAPE){if(!(l&(1ll<<30)))hide(true);return 0;}
        if(w==VK_UP)--data.selected;
        else if(w==VK_DOWN)++data.selected;
        else if(w==VK_PRIOR)data.selected-=countVisible;
        else if(w==VK_NEXT)data.selected+=countVisible;
        else if(w==VK_HOME)data.selected=0;
        else if(w==VK_END)data.selected=(int)data.rows.size()-1;
        else if((w==VK_RETURN||w=='P')&&!(l&(1ll<<30))&&!data.rows.empty()){
            actSteam(data.selected,w=='P'?Op::Profile:operation(data.rows[data.selected]));return 0;
        }
        clampSelection();InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_DESTROY:pointerScope.release();panel=nullptr;return 0;
    }
    return DefWindowProcW(h,msg,w,l);
}

void toggle(){
    if(!data.world||GetTickCount64()-data.last>3000)return;
    if(panel&&IsWindowVisible(panel)){hide(true);return;}
    if(!game||!IsWindow(game)||steam.overlayListener.overlayActive.load())return;
    pointerScope.release();
    if(GetCapture()==game)ReleaseCapture();
    RECT r{};GetWindowRect(game,&r);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(game,MONITOR_DEFAULTTONEAREST),&mi);
    RECT a=mi.rcWork;
    layoutWindow();
    if(!panel){
        WNDCLASSW cls{};cls.hInstance=module;cls.lpfnWndProc=panelProc;
        cls.hCursor=LoadCursor(nullptr,IDC_ARROW);cls.lpszClassName=L"APBUTabLiteRoster";
        RegisterClassW(&cls);
        panel=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,L"Room players",WS_POPUP,
            0,0,W,H,game,nullptr,module,nullptr);
        if(!panel){record("panel error "+std::to_string(GetLastError()));return;}
        if(!big){
            auto font=[](int h,int weight){return CreateFontW(-h,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");};
            big=font(24,600);bold=font(14,600);normal=font(16,500);small=font(13,400);
        }
    }
    int x=std::clamp<long>((r.left+r.right-W)/2,a.left,std::max(a.left,a.right-W));
    int y=std::clamp<long>((r.top+r.bottom-H)/2,a.top,std::max(a.top,a.bottom-H));
    data.failed=false;data.hover=-1;clampSelection();
    SetWindowTextW(panel,headline().c_str());
    SetWindowPos(panel,HWND_TOP,x,y,W,H,SWP_SHOWWINDOW);
    SetForegroundWindow(panel);SetFocus(panel);
    pointerScope.start(false);
    InvalidateRect(panel,nullptr,FALSE);
    record("open rows="+std::to_string(data.rows.size()));
}
LRESULT CALLBACK gameProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(msg==WM_KEYDOWN && w==panelKey && data.world && !(GetKeyState(VK_MENU)&0x8000)
        && !(GetKeyState(VK_CONTROL)&0x8000) && !(GetKeyState(VK_SHIFT)&0x8000)){
        if(!(l&(1ll<<30)))toggle();return 0;
    }
    if(msg==WM_DESTROY){pointerScope.release();steam.stop();hide(false);}
    if(msg==WM_NCDESTROY){
        RemoveWindowSubclass(h,gameProc,id);attached=false;game=nullptr;
    }
    return DefSubclassProc(h,msg,w,l);
}
void hookWindow(){
    if(game&&IsWindow(game))return;
    game=nullptr;attached=false;
    EnumWindows([](HWND h,LPARAM)->BOOL {
        DWORD pid=0;GetWindowThreadProcessId(h,&pid);
        if(pid!=GetCurrentProcessId()||GetWindow(h,GW_OWNER))return TRUE;
        wchar_t buf[128]{};
        GetClassNameW(h,buf,128);
        if(!wcsstr(buf,L"UnrealWindow"))return TRUE;
        game=h;return FALSE;
    },0);
    if(game) {
        attached=SetWindowSubclass(game,gameProc,801,0)!=FALSE;
        record(std::string(attached?"game window panel key=":"using UE4SS key=")+std::to_string(panelKey));
    }
}
void pulse(void* state){
    if(!ready){
        wchar_t path[32768]{};
        GetModuleFileNameW(module,path,32768);
        logfile=std::filesystem::path(path).parent_path()/L"APBU_TabLite.log";
        {std::ofstream clear(logfile,std::ios::trunc);}
        loadLanguage();
        if(!bridge.init()){record("Unsupported UE4SS build");return;}
        HMODULE pinned=nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&pulse),&pinned);
        ready=true;
        if(!bridge.pushStr)record("Host controls unavailable: unsupported UE4SS string response API");
        auto settings=apbu_panel::read(logfile.parent_path());
        hostpanel::startupLimit=settings.limit;
        panelKey=settings.shortcut;
        record(gameui::installSlots(hostpanel::startupLimit)?"host session slots="+std::to_string(hostpanel::startupLimit):"unsupported host session signature");
        record(gameui::installQuit([]{
            steam.stop();hide(false);data=Data{};hostpanel::ui.resetAll();apbu_weights::syncWeights("",false);
            record("desktop requested, stopped roster and leaving session");
        })?"desktop shutdown active":"unsupported desktop signature");
        record(gameui::installNames()?"started, Departures Unicode active":"started, unsupported Departures signature");
    }
    hookWindow();
    auto snapshot=bridge.message(state);
    if(gameui::requested){
        if(gameui::finish(snapshot=="0 menu"))record(gameui::menuSince ?
            "menu loaded, native quit submitted":"session timeout, native quit submitted");
        return;
    }
    const bool apiAvailable=steam.attached||steam.ready();
    std::istringstream stream(snapshot);
    uintptr_t world=0,planePtr=0,leftSeat=0,rightSeat=0;
    std::string firstLine;
    std::getline(stream,firstLine);
    std::istringstream header(firstLine);
    int access=0,current=0,present=0;
    header>>std::hex>>world>>std::dec>>access>>current>>present>>std::hex>>planePtr>>leftSeat>>rightSeat;
    if(!bridge.pushStr)access&=1;
    if(world!=data.world){
        hide(false);data=Data{};hostpanel::ui.resetAll();data.world=world;
        apbu_weights::syncWeights("",false);
        record(world?"room entered":"room left");
    }
    if(!world)return;
    if(access!=hostpanel::ui.access){
        if(hostpanel::ui.host())apbu_weights::syncWeights("",false);
        hide(false);hostpanel::ui.resetAll();hostpanel::ui.access=access;
        record("host control access="+std::to_string(access));
    }
    int rear=0;
    header>>rear;
    bool layoutChanged=(hostpanel::ui.hasRear!=(rear!=0));
    hostpanel::ui.hasRear=rear!=0;
    hostpanel::ui.otherCockpits.clear();
    uintptr_t l=0,r=0;
    while(header>>std::hex>>l>>r)hostpanel::ui.otherCockpits.emplace_back(l,r);
    hostpanel::ui.planePtr=planePtr;
    hostpanel::ui.leftSeatPtr=leftSeat;
    hostpanel::ui.rightSeatPtr=rightSeat;

    std::vector<Person> rows;
    rows.reserve(data.rows.size());
    uintptr_t psAddr=0,crewAddr=0;
    int myself=0,host=0,spec=0,seatRole=0;
    size_t ids=0,exports=0,locals=0;
    while(stream>>std::hex>>psAddr>>crewAddr>>std::dec>>myself>>host>>spec>>seatRole) {
        stream.get();std::string username;std::getline(stream,username);
        if(!psAddr)continue;
        bool exported=false;
        auto account=apiAvailable?bridge.steamId(reinterpret_cast<void*>(psAddr),exported):0;
        rows.push_back({displayName(utf8(username)),account,myself!=0,host!=0,spec!=0,0,false,psAddr,crewAddr,seatRole});
        ids+=account?1:0;exports+=exported?1:0;locals+=myself!=0;
    }
    size_t players=rows.size();
    steam.enrich(rows);
    bool wasOnline=data.online,wasOverlay=data.overlay;
    data.online=individual(steam.me());data.overlay=data.online&&steam.hasOverlay();
    if(hostpanel::ui.host())layoutChanged|=hostpanel::updateCapacity(current,std::max(present,int(players)));
    data.last=GetTickCount64();
    if(data.players!=players || data.rows.size()!=rows.size())
        record("roster players="+std::to_string(players)+" local="+std::to_string(locals)+
               " exported="+std::to_string(exports)+" ids="+std::to_string(ids)+
               " lobbyExtras="+std::to_string(rows.size()-players));
    bool changed=data.rows.size()!=rows.size();
    if(!changed)for(size_t i=0;i<rows.size();i++){
        const auto& a=rows[i];const auto& b=data.rows[i];
        if(a.ps!=b.ps||a.crew!=b.crew||a.seatRole!=b.seatRole||a.steam!=b.steam||
           a.name!=b.name||a.spec!=b.spec||a.self!=b.self||a.host!=b.host||a.relation!=b.relation)changed=true;
    }
    if(changed){
        data.pressedSteam=0;data.failed=false;
        if(data.selected>=0 && data.selected<(int)data.rows.size()){
            const uintptr_t oldPs=data.rows[data.selected].ps;
            const Id oldSteam=data.rows[data.selected].steam;
            auto it=rows.end();
            if(oldPs)it=std::find_if(rows.begin(),rows.end(),[oldPs](const auto& p){return p.ps==oldPs;});
            if(it==rows.end()&&oldSteam)it=std::find_if(rows.begin(),rows.end(),[oldSteam](const auto& p){return p.steam==oldSteam;});
            if(it==rows.end() && hostpanel::ui.draggingSlider==hostpanel::IdSliderPlayer){
                hostpanel::ui.draggingSlider=0;
                if(GetCapture()==panel)ReleaseCapture();
            }
            data.selected=it==rows.end()?0:static_cast<int>(it-rows.begin());
        }
    }
    data.players=players;data.rows=std::move(rows);clampSelection();
    if(changed)hostpanel::pruneDepartedPlayers();
    if(hostpanel::ui.host())hostpanel::pushWeightsNow();
    if(panel&&IsWindowVisible(panel)){
        bool dirty=false;
        if(hasSummary){
            auto oldLine=flightLine, oldWarning=warningLine;
            readFlightSummary();
            dirty=flightLine!=oldLine || warningLine!=oldWarning;
        }
        if(dirty||changed||layoutChanged||wasOnline!=data.online||wasOverlay!=data.overlay)
            InvalidateRect(panel,nullptr,FALSE);
    }
}
} // namespace
extern "C" __declspec(dllexport) int apbu_tab_captain(void* state){
    if(!ready||!bridge.pushInt)return 0;
    int result=0;
    try { result=apbuCaptain(bridge.message(state)); } catch(...) {}
    bridge.replyInt(state,result);
    return 1;
}
extern "C" __declspec(dllexport) int apbu_tab_roster(void* state){
    try {
        pulse(state);
        if(hostpanel::ui.host() && bridge.pushStr){
            std::string pkt=hostpanel::buildSyncPacket();
            if(!pkt.empty()){ bridge.replyStr(state,pkt); return 1; }
        }
    } catch(...) {hide(false);data=Data{};hostpanel::ui.resetAll();apbu_weights::syncWeights("",false);record("roster exception");}
    return 0;
}
extern "C" __declspec(dllexport) int apbu_tab_timers(void*){ return 0; }
extern "C" __declspec(dllexport) int apbu_tab_result(void* state){
    try {
        if(ready&&hostpanel::ui.host())hostpanel::result(bridge.message(state));
    }catch(...){record("host response exception");}
    return 0;
}
extern "C" __declspec(dllexport) int apbu_tab_key(void*){
    if(ready&&!attached&&game&&GetForegroundWindow()==game &&
       !(GetAsyncKeyState(VK_SHIFT)&0x8000)&&!(GetAsyncKeyState(VK_MENU)&0x8000))toggle();
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE h,DWORD reason,void*){
    if(reason==DLL_PROCESS_ATTACH){module=h;DisableThreadLibraryCalls(h);}
    return TRUE;
}

