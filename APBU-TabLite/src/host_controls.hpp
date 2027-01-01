#pragma once
// Included inside anonymous namespace in lite.cpp (standard & GDI+ headers already included at top of lite.cpp).

// Host control panel embedded inside the Tab roster window (Host-only; guests never see it).
// The selected row edits one pilot's weight. Checkboxes edit the active rule.
namespace hostpanel {

constexpr int Height = 294;
using FlightFn=int(*)(int);
inline FlightFn flight(){
    auto core=GetModuleHandleW(L"APBU_ClassicCore.dll");
    return core?reinterpret_cast<FlightFn>(GetProcAddress(core,"apbu_flight_modes")):nullptr;
}
inline int flightHeight(){return flight()?48:0;}

enum RuleIdx { RuleDoors = 0, RuleSeat = 1, RuleTools = 2, RuleCount = 3 };
enum FilterMode { ModeAll = 0, ModeWhitelist = 1, ModeBlacklist = 2 };

inline const wchar_t* ruleName(int i) {
    return i==RuleDoors ? tr(L"Doors",L"舱门") : i==RuleSeat ? tr(L"Seats",L"座位") : tr(L"Tools",L"工具");
}
constexpr const char* kRuleKeys[RuleCount] = { "doors", "seat", "tools" };

enum ControlId {
    IdNone = 0,
    IdScopeDoors = 1, IdScopeSeat, IdScopeTools, IdModeWL, IdModeBL, IdSelectToggle, IdCopyAllRules,
    IdMaintain, IdResetAll, IdToggleDoors, IdToggleSeat, IdToggleTools,
    IdSwapLR, IdEjectLeft, IdEjectRight, IdSliderLeft, IdSliderRight, IdSliderCabin,
    IdSliderPlayer, IdResetPlayerWeight,
    IdBet, IdAlerts, IdMinus, IdLimit, IdPlus,
    IdMax = IdPlus
};

struct RuleState {
    bool enabled = false;
    int mode = ModeWhitelist; // Default: Whitelist with 0 checked (= all non-host players affected!)
    std::unordered_set<uintptr_t> checked;
};

inline int startupLimit=200;
struct RoomSize {
    int limit=startupLimit, draft=startupLimit, requested=0, floor=1, actual=0;
    bool editing=false, replace=false, synced=true;
    ULONGLONG nextCheck=0;
    void cancel(){editing=replace=false;draft=limit;}
    int displayed()const{return requested?std::max(floor,std::min(requested,250)):limit;}
    void step(int direction){
        draft=std::clamp((editing?draft:displayed())+direction,std::min(floor,250),250);
        editing=true;replace=false;
    }
    void submit(){
        if(editing){requested=std::max(1,draft);cancel();}
    }
};

struct State {
    RoomSize room;
    int access = 0;
    int editRule = RuleDoors;
    int hovered = 0;
    int pressed = 0;
    int draggingSlider = 0;
    uintptr_t planePtr = 0;
    uintptr_t leftSeatPtr = 0;
    uintptr_t rightSeatPtr = 0;
    bool hasRear = false;
    std::vector<std::pair<uintptr_t,uintptr_t>> otherCockpits;
    double cabinWeight = 0.5;
    std::string lastWeights;
    ULONGLONG weightSyncAt = 0;
    double leftSeatWeight = 0.5;
    double rightSeatWeight = 0.5;
    std::unordered_map<uintptr_t, double> customWeights; // ps -> [0.0..1.0], != 0.50 overrides seat
    std::array<RuleState, RuleCount> rules{};
    std::vector<std::string> pendingCmds;
    std::wstring message;

    bool host() const { return (access & 1) != 0; }
    bool hasCabin() const { return (access & 2) != 0; }
    bool hasSeating() const { return (access & 4) != 0; }

    bool enabled(int id) const {
        if (!host() || id <= 0 || id > IdMax) return false;
        if (id==IdBet||id==IdAlerts) return flight()!=nullptr;
        if (id == IdMaintain || id == IdToggleDoors || id == IdToggleTools)
            return hasCabin();
        if (id == IdToggleSeat || (id >= IdSwapLR && id <= IdEjectRight))
            return hasSeating();
        if (id == IdSliderCabin) return hasRear;
        if (id == IdSliderPlayer || id == IdResetPlayerWeight)
            return data.selected >= 0 && data.selected < int(data.rows.size()) && data.rows[data.selected].ps;
        return true;
    }

    void resetAll() {
        *this = State{};
    }
} ui;

inline bool updateCapacity(int current,int present) {
    auto& room=ui.room;
    const auto now=GetTickCount64();
    const auto lobby=data.online?steam.hostedLobby():social::Api::HostedLobby{};
    const int lower=std::max({1,present,lobby.present});
    const int request=std::exchange(room.requested,0);
    const bool change=lower!=room.floor||current!=room.actual||request;
    room.floor=lower;
    room.actual=current;
    const bool wasSynced=room.synced;
    // Commit against this game-thread snapshot, including anyone joining during the edit.
    room.limit=std::max(lower,request?std::min(request,250):room.limit);
    if(!data.online)room.synced=true;
    else if(change||now>=room.nextCheck){
        room.synced=lobby.api&&steam.syncLimit(lobby,room.limit);
        room.nextCheck=now+2000;
    }
    if(change||room.synced!=wasSynced)
        record("capacity server="+std::to_string(current)+" target="+std::to_string(room.limit)+
               " present="+std::to_string(lower)+" steam="+(!data.online?"offline":room.synced?"synced":"pending"));
    return change||wasSynced!=room.synced;
}
inline bool editLimit(WPARAM w) {
    auto& r=ui.room;
    if(!ui.host()||!r.editing)return false;
    if(w>=VK_NUMPAD0&&w<=VK_NUMPAD9)w=w-VK_NUMPAD0+'0';
    if(w>='0'&&w<='9'){
        if(r.replace)r.draft=0;
        if(r.draft<100)r.draft=r.draft*10+int(w-'0');
        r.replace=false;
    }else if(w==VK_BACK||w==VK_DELETE){r.draft=r.replace||w==VK_DELETE?0:r.draft/10;r.replace=false;}
    else if(w==VK_RETURN)r.submit();
    else if(w==VK_UP||w==VK_ADD||w==VK_OEM_PLUS)r.step(1);
    else if(w==VK_DOWN||w==VK_SUBTRACT||w==VK_OEM_MINUS)r.step(-1);
    else if(w==VK_ESCAPE)r.cancel();
    return true;
}
inline int panelWidth() { return ui.host() ? 840 : 660; }
inline int top() { return H - 40 - Height; }

inline std::wstring fmtW(double w) {
    wchar_t buf[32]{};
    swprintf_s(buf, L"%.2f", std::clamp(w, 0.0, 1.0));
    return buf;
}

inline std::string hexStr(uintptr_t v) {
    char buf[32]{};
    sprintf_s(buf, "%llx", static_cast<unsigned long long>(v));
    return buf;
}

inline size_t nonHostCount() {
    size_t n = 0;
    for (const auto& p : data.rows) if (p.ps && !p.self && !p.host) ++n;
    return n;
}

inline bool allNonHostChecked() {
    size_t total = nonHostCount();
    if (total == 0) return false;
    const auto& s = ui.rules[ui.editRule].checked;
    for (const auto& p : data.rows) {
        if (p.ps && !p.self && !p.host && !s.count(p.ps)) return false;
    }
    return true;
}

inline bool isPlayerAffected(int ruleIdx, uintptr_t ps, bool isSelfOrHost) {
    if (isSelfOrHost || !ps || ruleIdx < 0 || ruleIdx >= RuleCount) return false;
    const auto& r = ui.rules[ruleIdx];
    if (ruleIdx != RuleTools && r.checked.empty()) return true;
    bool inSet = r.checked.count(ps) != 0;
    return (r.mode == ModeBlacklist) ? inSet : !inSet;
}

// Strict precedence: personal weight != 0.50 overrides seat; == 0.50 follows cockpit Left/Co-pilot!
inline double displayPlayerWeight(const Person& p, bool& isCustom) {
    isCustom = false;
    if (p.ps) {
        auto it = ui.customWeights.find(p.ps);
        if (it != ui.customWeights.end() && std::abs(it->second - 0.5) >= 0.005) {
            isCustom = true;
            return it->second;
        }
    }
    if (p.seatRole == 1) return ui.leftSeatWeight;
    if (p.seatRole == 2) return ui.rightSeatWeight;
    if (p.seatRole == 3) return ui.cabinWeight;
    return 0.5;
}

inline std::string buildWeightSpec() {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4);
    if (ui.hasRear) oss << "B " << ui.cabinWeight << " ";
    if (ui.planePtr) oss << "P " << hexStr(ui.planePtr) << " ";
    if (ui.leftSeatPtr) oss << "L " << hexStr(ui.leftSeatPtr) << " " << std::clamp(ui.leftSeatWeight, 0.0, 1.0) << " ";
    if (ui.rightSeatPtr) oss << "R " << hexStr(ui.rightSeatPtr) << " " << std::clamp(ui.rightSeatWeight, 0.0, 1.0) << " ";
    for (auto [left,right] : ui.otherCockpits) {
        if (left) oss << "L " << hexStr(left) << " " << ui.leftSeatWeight << " ";
        if (right) oss << "R " << hexStr(right) << " " << ui.rightSeatWeight << " ";
    }
    if (ui.customWeights.empty()) return oss.str();
    for (const auto& p : data.rows) {
        if (!p.ps || !p.crew) continue;
        auto it = ui.customWeights.find(p.ps);
        if (it != ui.customWeights.end() && std::abs(it->second - 0.5) >= 0.005) {
            oss << "C " << hexStr(p.crew) << " " << std::clamp(it->second, 0.0, 1.0) << " ";
        }
    }
    return oss.str();
}

inline void pushWeightsNow() {
    static bool loggedBackend = false;
    if (!ui.host() || !data.world) {
        apbu_weights::syncWeights("", false);
        loggedBackend = false;
        return;
    }
    const auto spec = buildWeightSpec();
    const auto now = GetTickCount64();
    if (spec == ui.lastWeights && now < ui.weightSyncAt) return;
    int ok = apbu_weights::syncWeights(spec, true);
    if (ok) { ui.lastWeights = spec; ui.weightSyncAt = now + 2000; }
    else ui.message = tr(L"Pilot weights unavailable. Reinstall matching modules.",L"驾驶权重不可用，请重新安装匹配的组件。");
    if (!loggedBackend) {
        loggedBackend = true;
        bool hasClassic = GetModuleHandleW(L"APBU_ClassicCore.dll") != nullptr;
        bool hasFull = GetModuleHandleW(L"APBU_AirbusCore.dll") != nullptr;
        record(std::string("weights backend=") + (hasClassic ? "classic" : hasFull ? "full" : "lite") +
               " ok=" + std::to_string(ok));
    }
}

inline void queueCmd(const std::string& cmd, const std::wstring& status = L"") {
    if (ui.pendingCmds.size() < 12) ui.pendingCmds.push_back(cmd);
    if (!status.empty()) ui.message = status;
    record("host queued " + cmd.substr(0,cmd.find(' ')));
}

inline RECT bounds(int id) {
    const int y = top();
    switch (id) {
    case IdBet:        return flight()?RECT{28,y-42,415,y-4}:RECT{};
    case IdAlerts:     return flight()?RECT{425,y-42,812,y-4}:RECT{};
    case IdMinus:      return { 392, 17, 422, 45 };
    case IdLimit:      return { 426, 17, 481, 45 };
    case IdPlus:       return { 485, 17, 515, 45 };
    case IdScopeDoors:   return { 28,  y + 18, 100, y + 48 };
    case IdScopeSeat:    return { 100, y + 18, 172, y + 48 };
    case IdScopeTools:   return { 172, y + 18, 244, y + 48 };
    case IdModeWL:       return { 258, y + 18, 356, y + 48 };
    case IdModeBL:       return { 356, y + 18, 454, y + 48 };
    case IdSelectToggle: return { 468, y + 18, 586, y + 48 };
    case IdCopyAllRules: return { 596, y + 18, 812, y + 48 };
    case IdMaintain:     return { 28, y + 58, 415, y + 92 };
    case IdResetAll:     return { 425, y + 58, 812, y + 92 };
    case IdToggleDoors:  return { 28,  y + 100, 282, y + 138 };
    case IdToggleSeat:   return { 294, y + 100, 546, y + 138 };
    case IdToggleTools:  return { 558, y + 100, 812, y + 138 };
    case IdSwapLR:       return { 28,  y + 166, 282, y + 196 };
    case IdEjectLeft:    return { 294, y + 166, 546, y + 196 };
    case IdEjectRight:   return { 558, y + 166, 812, y + 196 };
    case IdSliderLeft:   return { 105, y + 208, ui.hasRear ? 235 : 356, y + 236 };
    case IdSliderRight:  return { ui.hasRear ? 371 : 506, y + 208, ui.hasRear ? 499 : 762, y + 236 };
    case IdSliderCabin:  return ui.hasRear ? RECT{ 648, y + 208, 765, y + 236 } : RECT{};
    case IdSliderPlayer:      return { 170, y + 246, 566, y + 274 };
    case IdResetPlayerWeight: return { 688, y + 246, 812, y + 274 };
    default: return { 0, 0, 0, 0 };
    }
}

inline int hit(POINT p) {
    if (!ui.host()) return 0;
    for (int i = 1; i <= IdMax; ++i) {
        auto r = bounds(i);
        if (PtInRect(&r, p)) return i;
    }
    return 0;
}

inline double sliderValAt(RECT r, int px) {
    const int pad = 9;
    int span = std::max(1, static_cast<int>((r.right - r.left) - 2 * pad));
    double t = static_cast<double>(px - (r.left + pad)) / static_cast<double>(span);
    t = std::clamp(t, 0.0, 1.0);
    return std::round(t * 100.0) / 100.0;
}

inline void applySliderValue(int sliderId, double val) {
    val = std::round(std::clamp(val, 0.0, 1.0) * 100.0) / 100.0;
    if (sliderId == IdSliderLeft) {
        ui.leftSeatWeight = val;
        ui.message = tr(L"Pilot weight  ",L"正驾驶权重  ") + fmtW(val);
    } else if (sliderId == IdSliderRight) {
        ui.rightSeatWeight = val;
        ui.message = tr(L"Co-pilot weight  ",L"副驾驶权重  ") + fmtW(val);
    } else if (sliderId == IdSliderCabin && ui.hasRear) {
        ui.cabinWeight = val;
        ui.message = tr(L"Other Seats  ",L"其他座椅权重  ") + fmtW(val);
    } else if (sliderId == IdSliderPlayer) {
        if (data.selected >= 0 && data.selected < static_cast<int>(data.rows.size())) {
            const auto& p = data.rows[data.selected];
            if (p.ps) {
                if (std::abs(val - 0.5) < 0.005) {
                    ui.customWeights.erase(p.ps);
                    ui.message = p.name + tr(L" follows seat weight",L" 跟随座位权重");
                } else {
                    ui.customWeights[p.ps] = val;
                    ui.message = p.name + tr(L"   Personal weight  ",L"   个人权重  ") + fmtW(val);
                }
            }
        }
    }
    pushWeightsNow();
}

inline void drawPillButton(HDC dc, int id, const std::wstring& text, bool primary = false) {
    RECT r = bounds(id);
    const bool en = ui.enabled(id);
    const bool over = en && ui.hovered == id;
    const bool down = en && ui.pressed == id;
    COLORREF fill = !en ? RGB(34, 34, 37)
        : down ? accent
        : primary ? (over ? RGB(30, 148, 255) : accent)
        : over ? RGB(68, 68, 74) : RGB(52, 52, 56);
    COLORREF border = !en ? RGB(46, 46, 50)
        : (primary || down) ? RGB(56, 160, 255) : RGB(72, 72, 78);
    COLORREF fg = !en ? muted : ink;
    roundBox(dc, r, 8.0f, fill, border, 1.0f);
    label(dc, text, bold, fg, r, DT_CENTER);
}

inline void drawSwitchCard(HDC dc, int id, const std::wstring& title, bool isOn) {
    RECT r = bounds(id);
    const bool en = ui.enabled(id);
    const bool over = en && ui.hovered == id;
    const bool down = en && ui.pressed == id;
    COLORREF fill = down ? RGB(58, 58, 64) : over ? RGB(54, 54, 59) : RGB(48, 48, 52);
    COLORREF border = isOn ? RGB(48, 160, 82) : RGB(66, 66, 72);
    roundBox(dc, r, 9.0f, fill, border, 1.0f);
    label(dc, title, bold, en ? ink : muted, { r.left + 14, r.top, r.right - 56, r.bottom }, DT_LEFT);
    RECT sw = { r.right - 48, (r.top + r.bottom) / 2 - 11, r.right - 10, (r.top + r.bottom) / 2 + 11 };
    drawIosSwitch(dc, sw, isOn && en);
}

inline void draw(HDC dc) {
    if (!ui.host()) return;
    const int y = top();
    const int w = panelWidth();

    if(auto fn=flight()){
        int mode=fn(-1);
        drawSwitchCard(dc,IdBet,tr(L"Realistic aerodynamics",L"真实空气动力学"),mode&1);
        drawSwitchCard(dc,IdAlerts,tr(L"Flight warnings",L"飞行语音警告"),mode&2);
    }
    // Card 1: Rules, Maintenance & Latching Toggles
    roundBox(dc, { 16, y + 8, w - 16, y + 148 }, 12.0f, cardBg, sep, 1.0f);

    // Row A-1: Scope Segmented Control [ Doors | Seat | Tools ]
    RECT scopeOuter = { 28, y + 18, 244, y + 48 };
    roundBox(dc, scopeOuter, 8.0f, recess, RGB(50, 50, 55), 1.0f);
    RECT scopeThumb = bounds(IdScopeDoors + ui.editRule);
    InflateRect(&scopeThumb, -2, -2);
    roundBox(dc, scopeThumb, 6.0f, RGB(64, 64, 70), RGB(86, 86, 94), 1.0f);
    for (int i = 0; i < RuleCount; ++i) {
        RECT sr = bounds(IdScopeDoors + i);
        bool sel = (ui.editRule == i);
        label(dc, ruleName(i), sel ? bold : small, sel ? ink : muted, sr, DT_CENTER);
        if (ui.rules[i].enabled) {
            fillCircle(dc, static_cast<float>(sr.right - 10), static_cast<float>(sr.top + 8), 3.0f, greenOn);
        }
    }

    // Row A-2: Whitelist / Blacklist Sliding Toggle Switch (one capsule, jumping thumb left <-> right!)
    const auto& curRule = ui.rules[ui.editRule];
    const bool isBL = (curRule.mode == ModeBlacklist);
    RECT modeOuter = { 258, y + 18, 454, y + 48 };
    roundBox(dc, modeOuter, 8.0f, recess, RGB(50, 50, 55), 1.0f);
    RECT modeThumb = bounds(isBL ? IdModeBL : IdModeWL);
    InflateRect(&modeThumb, -2, -2);
    roundBox(dc, modeThumb, 6.0f, isBL ? RGB(78, 50, 28) : accent,
             isBL ? RGB(150, 96, 46) : RGB(56, 160, 255), 1.0f);
    label(dc, tr(L"Whitelist",L"白名单"), !isBL ? bold : small, !isBL ? ink : muted, bounds(IdModeWL), DT_CENTER);
    label(dc, tr(L"Blacklist",L"黑名单"), isBL ? bold : small, isBL ? amberFg : muted, bounds(IdModeBL), DT_CENTER);

    drawPillButton(dc, IdSelectToggle, allNonHostChecked() ? tr(L"Deselect All",L"取消全选") : tr(L"Select All",L"全选"));
    drawPillButton(dc, IdCopyAllRules, tr(L"Copy List to All Rules",L"将此名单用于全部规则"));
    drawPillButton(dc, IdMaintain, tr(L"Repair & Clean",L"一键修复与清洁"),true);
    drawPillButton(dc, IdResetAll, tr(L"Reset All Settings",L"重置全部设置"));
    const wchar_t* titles[] = {tr(L"Lock Doors",L"锁定舱门"),tr(L"Force Seated",L"强制就座"),tr(L"Return Tools",L"归还工具")};
    for(int i=0;i<RuleCount;++i){
        auto& r=ui.rules[i];
        auto n=r.checked.size();
        std::wstring scope;
        if(!n && (i!=RuleTools || r.mode!=ModeBlacklist)) scope=tr(L"All",L"全员");
        else if(r.mode==ModeBlacklist) scope=tr(L"Only ",L"仅限 ")+num(n);
        else scope=tr(L"Except ",L"豁免 ")+num(n);
        drawSwitchCard(dc,IdToggleDoors+i,std::wstring(titles[i])+L"  ·  "+scope,r.enabled);
    }
    roundBox(dc,{16,y+156,w-16,y+286},12.0f,cardBg,sep,1.0f);
    drawPillButton(dc,IdSwapLR,tr(L"Swap Pilots",L"正副驾驶互换"));
    drawPillButton(dc,IdEjectLeft,tr(L"Eject Pilot",L"正驾驶离座"));
    drawPillButton(dc,IdEjectRight,tr(L"Eject Co-pilot",L"副驾驶离座"));
    auto weight = [&](int id, const wchar_t* title,double v){
        RECT r=bounds(id);
        label(dc,title,bold,ink,{r.left-(id==IdSliderCabin ? 95 : 77),r.top,r.left-2,r.bottom},DT_CENTER);
        drawAppleSlider(dc,r,v,true,ui.draggingSlider==id||ui.hovered==id);
        label(dc,fmtW(v),bold,accent,{r.right,r.top,r.right+47,r.bottom},DT_CENTER);
    };
    weight(IdSliderLeft,tr(L"Pilot",L"正驾驶"),ui.leftSeatWeight);
    weight(IdSliderRight,tr(L"Co-pilot",L"副驾驶"),ui.rightSeatWeight);
    if(ui.hasRear) weight(IdSliderCabin,tr(L"Other Seats",L"其他座椅"),ui.cabinWeight);

    const bool hasSel = data.selected >= 0 && data.selected < static_cast<int>(data.rows.size()) && data.rows[data.selected].ps != 0;
    std::wstring selName = hasSel ? data.rows[data.selected].name : tr(L"Select player",L"选择玩家");
    bool isCustom = false;
    double pWeight = hasSel ? displayPlayerWeight(data.rows[data.selected], isCustom) : 0.5;
    label(dc, selName, bold, hasSel ? ink : muted, { 28, y + 246, 164, y + 274 });
    drawAppleSlider(dc, bounds(IdSliderPlayer), pWeight, hasSel,
                    ui.draggingSlider == IdSliderPlayer || ui.hovered == IdSliderPlayer);
    label(dc, fmtW(pWeight) + (isCustom ? tr(L" Custom",L" 个人") : tr(L" Seat",L" 座位")), bold,
          isCustom ? accent : muted, { 570, y + 246, 682, y + 274 }, DT_CENTER);
    drawPillButton(dc, IdResetPlayerWeight, tr(L"Use Seat",L"跟随座位"));
}

inline void activate(int id, POINT pt) {
    if (!panel || !IsWindowVisible(panel) || !ui.enabled(id) || !data.world || GetTickCount64() - data.last > 3000) return;
    if (id==IdBet||id==IdAlerts){
        auto fn=flight();
        int mode=fn?fn(fn(-1)^(id==IdBet?1:2)):-1;
        if(mode<0)ui.message=mode==-2?tr(L"Check audio device and warning files.",L"请检查音频设备和警告音文件。"):tr(L"Waiting for the host aircraft.",L"等待房主飞机就绪。");
        else if(id==IdBet)ui.message=mode&1?tr(L"BET active after liftoff.",L"已开启真实空气动力学，离地后生效。"):tr(L"Original flight model.",L"已切回原版飞行模型。");
        else ui.message=mode&2?tr(L"Flight alerts enabled on this PC.",L"本机飞行语音警告已开启。"):tr(L"Flight alerts off.",L"已关闭飞行语音警告。");
    } else if (id >= IdScopeDoors && id <= IdScopeTools) {
        ui.editRule = id - IdScopeDoors;
        ui.message.clear();
    } else if (id == IdModeWL) {
        ui.rules[ui.editRule].mode = ModeWhitelist;
        ui.message = tr(L"Checked players are exempt.",L"勾选的玩家不受此规则限制。");
    } else if (id == IdModeBL) {
        ui.rules[ui.editRule].mode = ModeBlacklist;
        ui.message = tr(L"Only checked players are affected. Check the scope on each switch.",L"勾选后仅限制名单内的玩家。开关旁显示当前范围。");
    } else if (id == IdSelectToggle) {
        auto& s = ui.rules[ui.editRule].checked;
        if (allNonHostChecked()) {
            s.clear();
            ui.message = tr(L"Selection cleared",L"已清空勾选");
        } else {
            s.clear();
            for (const auto& p : data.rows) if (p.ps && !p.self && !p.host) s.insert(p.ps);
            ui.message = tr(L"Selected all guests (",L"已全选访客 (") + num(s.size()) + L")";
        }
    } else if (id == IdCopyAllRules) {
        const auto src = ui.rules[ui.editRule];
        for (int i = 0; i < RuleCount; ++i) {
            ui.rules[i].mode = src.mode;
            ui.rules[i].checked = src.checked;
        }
        ui.message = tr(L"Copied the list and filter to Doors, Seats and Tools. Switches are unchanged.",L"已复制名单和筛选模式到舱门、座位和工具，开关状态保持不变。");
    } else if (id == IdMaintain) {
        queueCmd("service",tr(L"Servicing aircraft and restowing items…",L"正在维护飞机并归放物品…"));
    } else if (id>=IdToggleDoors && id<=IdToggleTools) {
        auto i=id-IdToggleDoors;
        ui.rules[i].enabled=!ui.rules[i].enabled;
        ui.message=std::wstring(ruleName(i))+(ui.rules[i].enabled?tr(L" on",L" 已开启"):tr(L" off",L" 已关闭"));
    } else if (id == IdSwapLR) {
        queueCmd("swap_lr", tr(L"Swapping pilots…",L"正在交换驾驶员…"));
    } else if (id == IdEjectLeft) {
        queueCmd("eject_left",tr(L"Unseating pilot…",L"正驾驶正在离座…"));
    } else if (id == IdEjectRight) {
        queueCmd("eject_right",tr(L"Unseating co-pilot…",L"副驾驶正在离座…"));
    } else if (id >= IdSliderLeft && id <= IdSliderPlayer) {
        applySliderValue(id, sliderValAt(bounds(id), pt.x));
    } else if (id == IdMinus||id == IdPlus) {
        ui.room.step(id==IdPlus?1:-1);
        ui.room.submit();
    } else if (id == IdLimit) {
        ui.room.editing=ui.room.replace=true;
        ui.room.draft=ui.room.displayed();
    } else if (id == IdResetAll) {
        if(auto fn=flight())fn(0);
        ui.room.cancel();
        ui.room.requested=std::max(startupLimit,ui.room.floor);
        ui.rules = {};
        ui.editRule = RuleDoors;
        ui.pendingCmds.clear();
        ui.leftSeatWeight = ui.rightSeatWeight = ui.cabinWeight = 0.5;
        ui.customWeights.clear();
        data.selected = data.first = 0;
        pushWeightsNow();
        ui.message = tr(L"Rules off, lists cleared, weights reset to 0.50.",L"已关闭全部规则、清空名单，所有权重已恢复为 0.50。");
    } else if (id == IdResetPlayerWeight) {
        if (data.selected >= 0 && data.selected < static_cast<int>(data.rows.size()) && data.rows[data.selected].ps) {
            ui.customWeights.erase(data.rows[data.selected].ps);
            pushWeightsNow();
            ui.message = data.rows[data.selected].name + tr(L" follows seat weight",L" 跟随座位权重");
        }
    }
    InvalidateRect(panel, nullptr, FALSE);
}

inline void togglePlayerCheckbox(uintptr_t ps) {
    if (!ps) return;
    auto& r = ui.rules[ui.editRule];
    if (r.checked.count(ps)) r.checked.erase(ps);
    else r.checked.insert(ps);
    ui.message.clear();
}

inline void pruneDepartedPlayers() {
    std::unordered_set<uintptr_t> alive;
    for (const auto& p : data.rows) if (p.ps) alive.insert(p.ps);
    for (auto& r : ui.rules) {
        for (auto it = r.checked.begin(); it != r.checked.end(); ) {
            if (!alive.count(*it)) it = r.checked.erase(it);
            else ++it;
        }
    }
    for (auto it = ui.customWeights.begin(); it != ui.customWeights.end(); ) {
        if (!alive.count(it->first)) it = ui.customWeights.erase(it);
        else ++it;
    }
}

inline std::string buildSyncPacket() {
    if (!ui.host() || !data.world) return {};
    std::ostringstream oss;
    oss << "LIMIT " << ui.room.limit << "\n";
    if(GetModuleHandleW(L"APBU_ClassicCore.dll"))oss<<"EDITION classic\n";
    else if(GetModuleHandleW(L"APBU_AirbusCore.dll"))oss<<"EDITION full\n";
    oss << "TOGGLES "
        << (ui.rules[RuleDoors].enabled ? 1 : 0) << " "
        << (ui.rules[RuleSeat].enabled ? 1 : 0) << " "
        << (ui.rules[RuleTools].enabled ? 1 : 0) << "\n";
    for (int i = 0; i < RuleCount; ++i) {
        oss << "FILTER " << kRuleKeys[i] << " " << ((i!=RuleTools && ui.rules[i].checked.empty()) ? ModeAll : ui.rules[i].mode);
        for (uintptr_t ps : ui.rules[i].checked) {
            oss << " " << hexStr(ps);
        }
        oss << "\n";
    }
    for (const auto& cmd : ui.pendingCmds) {
        oss << "CMD " << cmd << "\n";
    }
    ui.pendingCmds.clear();
    return oss.str();
}

inline void result(const std::string& text) {
    if (!ui.host() || !data.world || text.empty()) return;
    auto message = utf8(text);
    if(chinese) {
        auto has=[&](const wchar_t* word){return message.find(word)!=std::wstring::npos;};
        if(has(L"Invalid cabin layout"))message=L"布局无效，请在启动器中检查机舱设计。";
        else if(has(L"No luggage racks enabled"))message=L"已维护飞机，未启用行李架，行李保留在原处。";
        else if(has(L" | ")) message=has(L"racks are full")?L"维护已完成，头顶行李架已满。":L"维护完成，已处理散落的行李与工具。";
        else if(has(L"Host cannot")) message=L"房主受保护，操作已跳过。";
        else if(has(L"Could not") || has(L"failed") || has(L"unavailable") || has(L"not found") || has(L"busy")) message=L"操作未完成，请检查玩家、座位或房间状态。";
        else if(has(L"Force seated OFF")) message=L"已解除就座限制。";
        else if(has(L"Force seated ON")) message=L"已按当前名单执行强制就座。";
        else if(has(L"Closed") || has(L"doors closed")) message=L"舱门已关闭，房主及豁免玩家仍可操作。";
        else if(has(L"Tools:")) message=has(L"still held")?L"部分工具仍被持有。":L"已处理受限玩家的工具。";
        else if(has(L"empty")) message=L"该驾驶位无人就座。";
        else if(has(L"Already in")) message=L"玩家已在此驾驶位。";
        else if(has(L"No active aircraft")) message=L"没有可用飞机。";
        else if(has(L"Swapped")) message=L"正副驾驶已互换。";
        else if(has(L"partially")) message=L"驾驶位仅部分交换成功，请检查座位。";
        else if(has(L"boarded")) message=L"已分配驾驶位。";
        else if(has(L"Ejected")||has(L"left the cockpit seat")) message=L"已将驾驶员移出座位。";
        else if(has(L"Session-banned")) message=L"已封禁该玩家，直至本房间关闭。";
        else if(has(L"Kicked")) message=L"已移出该玩家，允许重新加入。";
    }
    if (ui.message == message) return;
    record("host result received");
    ui.message = std::move(message);
    if (panel && IsWindowVisible(panel)) InvalidateRect(panel, nullptr, FALSE);
}

} // namespace hostpanel
