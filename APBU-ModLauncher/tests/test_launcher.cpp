#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "discovery.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
#include <vector>
namespace cabin {
#include "layout_model.hpp"
}

namespace fs = std::filesystem;
using namespace apbu_launcher;

static int g_pass = 0;
static int g_fail = 0;

static void Check(bool cond, const char* name) {
    if (cond) {
        g_pass++;
    } else {
        g_fail++;
        std::printf("FAIL: %s\n", name);
    }
}

static void WriteFile(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

static std::string ReadFileStr(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

static int CountSubstr(const std::string& hay, const std::string& needle) {
    int c = 0;
    size_t pos = 0;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        c++;
        pos += needle.size();
    }
    return c;
}

int main() {
    {
        using namespace cabin;
        Object bottom{207,160,14,270},top{207,166,14,270,30};
        Check(!serviceShape(bottom,2).hits(serviceShape(top,2)),"Ovens touching at 30 cm");
        top.z=29;
        Check(serviceShape(bottom,2).hits(serviceShape(top,2)),"Ovens overlap by one cm");
        top.z=30;top.roll=20;
        Check(serviceShape(top,2).hits(serviceShape(bottom,2)),"Tilt projects depth into height");
        Check(clearOf({10,0,2,0},{10,0,1,0,18}),"Track and rack at contact");
        Check(!clearOf({10,0,2,0},{10,0,1,0,17}),"Track and rack interfering");
        Check(!seatShape({0,0,18,0}).hits(serviceShape({0,0,14,0,158},2)),"Appliance over seat");
        Plan p,q;
        p.custom=true;p.bins.fill(-1);
        Object first{207,160,14,270};
        Check(stackPosition(p,first)==StackResult::Floor&&first.z==0,"Initial placement at floor");
        p.extras.push_back(first);
        for(auto [kind,z]:{std::pair{14,33},{11,66},{22,111},{11,162}}){
            Object o{225,155,kind,270};
            Check(stackPosition(p,o)==StackResult::Added&&o.x==207&&o.z==z&&o.y<=160,"Mixed stack with partial overlap");
            p.extras.push_back(o);
        }
        Object high{207,160,14,270};
        Check(stackPosition(p,high)==StackResult::TooHigh,"Ceiling rejects overflow");
        Check(decode(encode(p),q)&&q.extras.size()==5&&q.extras[3].z==111,"Elevated bowl round trip");
        Object edge{980,-185,14,0};
        Check(stackPosition(p,edge)==StackResult::Floor&&edge.x<=970&&edge.y>=-160,"Keep whole item inside cabin");
        Object side{520,185,14,270};
        p.fixtures[4]={565,140,17,270};
        Check(stackPosition(p,side)==StackResult::Added&&side.x==565&&side.y==140&&side.z==80,"Recenter on overlap after wall correction");
        Object counter{866,154,11,270};
        Check(stackPosition(p,counter)==StackResult::Added&&counter.z==128,"Counter height plus stock microwave");
        Object bowl{-650,137,22,0};
        Check(stackPosition(p,bowl)==StackResult::Added&&bowl.z==51,"Use stock bowl as base");
        Check(!decode("APBU_CABIN 1\nA 22 0 0 0\nR A 1 30 0 33\n",q),"No tilted bowl");
        Check(!decode("APBU_CABIN 1\nA 22 0 0 0\nR A 1 0 0 158\n",q),"No bowl outside cabin");
        p.extras[0].pitch=15;Check(stackPosition(p,high)==StackResult::Blocked,"Reject unstable base");
        const std::string hdr="APBU_CABIN 1\n";
        {
            Plan a,b;
            std::string sample="APBU_CABIN 1\nS 410 60 18 0\nA 14 400 0 90\nA 22 -100 0 0\nF A 1 1\nF S 1 2\nF G 1 3\nF O 1 1\nF A 2 2\nW 2\nV A 1\n";
            Check(decode(sample,a)&&decode(encode(a),b)&&b.extras.size()==2&&b.extras[0].flip==1&&
                b.extras[0].hidden&&b.extras[0].yaw==90&&b.extras[1].flip==2&&!b.extras[1].canSit&&
                b.seats[0].flip==2&&b.fixtures[1].flip==3&&b.cockpit[0].flip==1,"Independent local model flips");
            for(auto bad:{"F A 1 3","F A 0 1","F A 3 1","F S 1 0","F O 2 4","F G 6 1","F C 3 1"})
                Check(!decode(sample+bad+"\n",a),"Reject malformed or duplicate flip");
        }
        Check(decode(hdr+"A 35 310 110 90\nA 22 100 50 0\nW 2\n",p)&&decode(encode(p),q)&&q.extras.size()==2&&q.extras[0].kind==35&&!q.extras[1].canSit,"Cart dock round trip alongside toilet");
        Check(!decode(hdr+"A 35 0 300 90\n",p)&&!decode(hdr+"A 35 0 0 90\nR A 1 0 0 5\n",p),"Cart stays on cabin floor");
        std::string full=hdr;
        for(int i=0;i<16;++i)full+="A 35 "+std::to_string(i*105-950)+" 0 90\n";
        Check(decode(full,p)&&p.extras.size()==16&&!roomFor(p,35)&&!decode(full+"A 35 803 70 0\n",q),"16 extra fixtures with bounded additions");
        Check(decode(hdr+"G 4 550 140 270\nG 5 760 95 90\nD 4\nA -12 0 0 0\nA 17 130 100 90\nA 22 310 100 0\nW 0\nW 2\n",p),"Moved bin and independent toilet settings");
        if(p.extras.size()!=2)return 1;
        Check(!p.frontBin&&p.rearBin&&p.moved[4]&&!p.toilet.canSit&&!p.extras[1].canSit,"Originals and additions are distinct");
        p.extras.erase(p.extras.begin());
        Check(decode(encode(p),q)&&q.extras.size()==1&&!q.extras.front().canSit&&!q.toilet.canSit&&q.fixtures[4].x==550,"Reindex toilets after erasing another item");
        Check(decode(hdr+"D 0\nD 3\nD 4\nD 5\n",p)&&!p.coffee&&!p.sickBags&&!p.frontBin&&!p.rearBin&&p.toilet.canSit,"Startup without bins");
        Check(decode(hdr+"A 22 310 100 0\n",q)&&q.extras.size()==1&&q.extras.front().canSit&&q.toilet.canSit&&q.rearBin&&q.frontBin,"Legacy seating defaults");
        Check(decode(hdr+"S 120 15 18 0 0 1\n",q)&&!q.seats[0].hidden,"Keep legacy visibility unchanged");
        Check(decode(hdr+"S 120 15 18 0\nA 22 120 50 0\nV S 1\nV O 2\nV A 1\nV G 4\nW 1\n",p)&&decode(encode(p),q)
            &&q.seats[0].hidden&&q.cockpit[1].hidden&&q.extras[0].hidden&&!q.extras[0].canSit&&q.fixtures[4].hidden
            &&!q.fixtures[5].hidden&&!q.cockpit[0].hidden,"Visibility is independent of deletion and seating");
        for(auto s:{"V S 0\n","V G 4\nV G 4\n","V G 6\n","V O 3\n","V A 0\n","V G 4\nD 4\n","D 6\n","D 4\nD 4\n","W -1\n","W 1\n","W 0\nW 0\n","A 17 130 100 90\nW 1\n"})
            Check(!decode(hdr+s,q),"Invalid fixture or seat reference");
    }
    fs::path tmp = fs::temp_directory_path() / (L"apbu_launcher_unit_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    if (!fs::create_directory(tmp, ec)) return 2;

    GamePaths p = GamePaths::FromRoot(tmp);
    const std::string dwmPayload = "FAKE_DWMAPI_BINARY_BYTES_0123456789ABCDEF";
    const std::string initialModsTxt =
        "CheatManagerEnablerMod : 1\r\n"
        "; Built-in keybinds, do not move up!\r\n"
        "Keybinds : 1\r\n"
        "\r\n"
        "AirbusChaosMod : 1\r\n";

    WriteFile(p.gameExe,"root");
    WriteFile(p.win64Dir/L"ue4ss/UE4SS.dll","runtime");
    WriteFile(p.liteModDir/L"Scripts/cabin.lua","cabin");
    WriteFile(p.liteModDir/L"Scripts/seating.lua","seating");
    WriteFile(p.dwmapiActive, dwmPayload);
    WriteFile(p.modsTxt, initialModsTxt);
    WriteFile(p.classicModDir / L"Scripts" / L"main.lua", "-- classic");
    WriteFile(p.classicModDir / L"APBU_ClassicCore.dll", "dll");
    WriteFile(p.fullModDir / L"Scripts" / L"main.lua", "-- full");
    WriteFile(p.fullModDir / L"APBU_AirbusCore.dll", "dll");

    WriteFile(p.classicModDir / L"Scripts" / L"crew_recovery.lua", "-- test");
    WriteFile(p.fullModDir / L"Scripts" / L"crew_recovery.lua", "-- test");
    WriteFile(p.liteModDir / L"Scripts" / L"main.lua", "-- roster");
    WriteFile(p.liteModDir / L"APBU_TabLite.dll", "dll");
    std::wstring buildError;
    Check(!ApplyMode(p,LaunchMode::Classic,buildError,true),"missing game build blocks mods");
    Check(ReadFileStr(p.modsTxt)==initialModsTxt,"refusal leaves selection unchanged");
    fs::path shipping=p.win64Dir/L"TrashJet-Win64-Shipping.exe";
    wchar_t fixture[32768]{};
    DWORD fixtureLen = GetEnvironmentVariableW(L"APBU_LAUNCHER_TEST_GAME", fixture, DWORD(std::size(fixture)));
    if(!fixtureLen || fixtureLen>=std::size(fixture))return 2;
    const fs::path sample(fixture);
    fs::copy_file(sample,shipping);
    Check(MatchesCurrentBuild(shipping),"installed executable is supported");

    // 1. Initial detection: FullChaos
    LauncherState st = DetectState(p, true);
    Check(st.currentMode == LaunchMode::FullChaos, "initial FullChaos detected");
    Check(st.classicInstalled && st.fullInstalled, "both mods detected installed");

    // 2. Full -> Classic -> Vanilla -> Full -> Vanilla -> Classic
    std::wstring err;
    Check(!st.liteEnabled && st.liteInstalled,"legacy Full detected before Tab upgrade");
    Check(ApplyMode(p, LaunchMode::FullChaos, err, true), "applying legacy Full adds Tab");
    auto upgraded = DetectState(p, true);
    Check(upgraded.currentMode == LaunchMode::FullChaos && upgraded.liteEnabled && upgraded.fullEnabled &&
          !upgraded.classicEnabled, "Full and Tab detected as Full");
    WriteFile(p.modsTxt, "AirbusClassicMod : 1\r\nAirbusChaosMod : 0\r\nAPBUTabLite : 0\r\n");
    auto legacy = DetectState(p, true);
    Check(legacy.currentMode == LaunchMode::Classic && !legacy.liteEnabled, "legacy Classic detected");
    Check(ApplyMode(p,LaunchMode::Classic,err,true), "reapplying legacy Classic adds Tab");
    auto withTab = DetectState(p,true);
    Check(withTab.currentMode == LaunchMode::Classic && withTab.classicEnabled && withTab.liteEnabled &&
          !withTab.fullEnabled, "Classic and Tab detected as Classic");
    WriteFile(p.modsTxt, "AirbusClassicMod : 1\r\nAirbusChaosMod : 1\r\nAPBUTabLite : 1\r\n");
    Check(DetectState(p,true).currentMode==LaunchMode::Unknown,"both gameplay mods rejected even with Tab");
    WriteFile(p.modsTxt, initialModsTxt);
    const LaunchMode seq[] = {
        LaunchMode::Classic,
        LaunchMode::Vanilla,
        LaunchMode::FullChaos,
        LaunchMode::Vanilla,
        LaunchMode::Classic,
    };
    for (LaunchMode m : seq) {
        bool ok = ApplyMode(p, m, err, true);
        Check(ok, "ApplyMode transition succeeded");
        LauncherState cur = DetectState(p, true);
        Check(cur.currentMode == m, "DetectState matches applied mode");
        Check(cur.liteEnabled == (m != LaunchMode::Vanilla), "Tab enabled exactly in modded modes");
        Check(cur.classicEnabled == (m == LaunchMode::Classic) && cur.fullEnabled == (m == LaunchMode::FullChaos),
              "gameplay mods mutually exclusive");
        if (m == LaunchMode::Vanilla) {
            Check(!FileExists(p.dwmapiActive) && FileExists(p.dwmapiDisabled), "Vanilla renames dwmapi.dll -> .disabled");
            Check(ReadFileStr(p.dwmapiDisabled) == dwmPayload, "dwmapi.dll.disabled bytes preserved");
        } else {
            Check(FileExists(p.dwmapiActive) && !FileExists(p.dwmapiDisabled), "Modded renames .disabled -> dwmapi.dll");
            Check(ReadFileStr(p.dwmapiActive) == dwmPayload, "dwmapi.dll bytes preserved");
        }
        std::string txt = ReadFileStr(p.modsTxt);
        Check(txt.find("CheatManagerEnablerMod : 1") != std::string::npos, "unrelated mod preserved");
        Check(txt.find("; Built-in keybinds, do not move up!") != std::string::npos, "comment preserved");
        Check(txt.find("Keybinds : 1") != std::string::npos, "Keybinds preserved");
        Check(CountSubstr(txt, "AirbusClassicMod") == 1, "no duplicate AirbusClassicMod line");
        Check(CountSubstr(txt, "AirbusChaosMod") == 1, "no duplicate AirbusChaosMod line");
    }

    // 3. Conflict detection (both dwmapi.dll and dwmapi.dll.disabled exist)
    WriteFile(p.dwmapiDisabled, "OTHER_COPY");
    LauncherState cSt = DetectState(p, true);
    Check(cSt.currentMode == LaunchMode::Conflict, "conflict detected when both dwmapi files exist");
    Check(!ApplyMode(p, LaunchMode::Vanilla, err, true), "refuses switching during conflict");
    fs::remove(p.dwmapiDisabled, ec);

    // 4. Missing mod guard
    fs::remove(p.classicModDir / L"APBU_ClassicCore.dll", ec);
    Check(!ApplyMode(p, LaunchMode::Classic, err, true), "refuses Classic when DLL missing");
    Check(ApplyMode(p, LaunchMode::FullChaos, err, true), "still allows FullChaos when Classic missing");

    // 5. UE4SS enabled.txt override detection & removal
    WriteFile(p.classicModDir / L"APBU_ClassicCore.dll", "dll");
    WriteFile(p.classicModDir / L"enabled.txt", "");
    WriteFile(p.fullModDir / L"enabled.txt", "");
    LauncherState dualSt = DetectState(p, true);
    Check(dualSt.classicHasEnabledTxt && dualSt.fullHasEnabledTxt, "detects stray enabled.txt in both mods");
    Check(dualSt.classicEnabled && dualSt.fullEnabled, "enabled.txt marks both mods effectively enabled");
    Check(dualSt.currentMode == LaunchMode::Unknown, "dual enabled.txt triggers Unknown mixed state");

    Check(ApplyMode(p, LaunchMode::Classic, err, true), "ApplyMode(Classic) cleans enabled.txt files");
    LauncherState afterClassic = DetectState(p, true);
    Check(!afterClassic.classicHasEnabledTxt && !afterClassic.fullHasEnabledTxt, "both enabled.txt removed on Classic apply");
    Check(afterClassic.currentMode == LaunchMode::Classic && afterClassic.classicEnabled && !afterClassic.fullEnabled, "Classic state clean after enabled.txt removal");

    WriteFile(p.fullModDir / L"enabled.txt", "");
    Check(ApplyMode(p, LaunchMode::Vanilla, err, true), "ApplyMode(Vanilla) removes stray enabled.txt");
    LauncherState afterVanilla = DetectState(p, true);
    Check(!afterVanilla.fullHasEnabledTxt && afterVanilla.currentMode == LaunchMode::Vanilla && !afterVanilla.fullEnabled, "Vanilla state clean after enabled.txt removal");

    // 6. Vanilla + Tab is independently installed and can be selected on its own.
    LaunchMode parsed = LaunchMode::Unknown;
    Check(ParseCliMode(L"LiTe",parsed) && parsed == LaunchMode::Lite, "Lite CLI");
    Check(ParseCliMode(L"tab",parsed) && parsed == LaunchMode::Lite, "Tab CLI alias");
    fs::remove(p.liteModDir / L"Scripts" / L"main.lua");
    const auto beforeMissing=ReadFileStr(p.modsTxt);
    Check(!ApplyMode(p,LaunchMode::Classic,err,true), "Classic requires shared script");
    Check(!ApplyMode(p,LaunchMode::FullChaos,err,true), "Full requires shared script");
    Check(!ApplyMode(p, LaunchMode::Lite, err, true), "Lite requires both files");
    fs::remove(p.liteModDir / L"APBU_TabLite.dll");
    WriteFile(p.liteModDir / L"Scripts" / L"main.lua", "-- roster");
    Check(!ApplyMode(p, LaunchMode::Lite, err, true), "Lite refuses missing DLL");
    Check(!ApplyMode(p,LaunchMode::Classic,err,true), "Classic requires shared DLL");
    Check(!ApplyMode(p,LaunchMode::FullChaos,err,true), "Full requires shared DLL");
    auto missing = DetectState(p,true);
    Check(!missing.classicInstalled && !missing.fullInstalled && !missing.liteInstalled,
          "missing shared component makes dependent modes unavailable");
    Check(!missing.dwmapiActiveExists && ReadFileStr(p.modsTxt)==beforeMissing, "missing dependency preserves selection");
    Check(ApplyMode(p,LaunchMode::Vanilla,err,true), "Vanilla always available without Tab");
    WriteFile(p.liteModDir / L"APBU_TabLite.dll", "dll");
    Check(DetectState(p,true).liteInstalled, "Lite is now installed");
    const std::string original=ReadFileStr(p.modsTxt);
    Check(ApplyMode(p, LaunchMode::Lite, err, true), "Vanilla to Lite");
    auto lite = DetectState(p, true);
    Check(lite.currentMode == LaunchMode::Lite && lite.liteEnabled && !lite.classicEnabled && !lite.fullEnabled, "only Lite");
    const auto liteText=ReadFileStr(p.modsTxt);
    Check(CountSubstr(liteText, "APBUTabLite : 1")==1 && liteText.find("AirbusClassicMod : 0")!=std::string::npos &&
          liteText.find("AirbusChaosMod : 0")!=std::string::npos, "exclusive Lite flags");
    Check(liteText.find("Keybinds : 0")!=std::string::npos && liteText.find("CheatManagerEnablerMod : 0")!=std::string::npos, "Lite turns off built-in utilities");
    Check(ApplyMode(p, LaunchMode::Lite, err, true) && ReadFileStr(p.modsTxt)==liteText, "Lite repeated application stable");
    Check(ApplyMode(p, LaunchMode::Vanilla, err, true) && ReadFileStr(p.modsTxt)==original,"Vanilla restores all built-ins");
    WriteFile(p.liteModDir / L"enabled.txt", "");
    Check(DetectState(p,true).liteHasEnabledTxt,"Lite enabled.txt detected");
    Check(ApplyMode(p, LaunchMode::FullChaos, err, true) && !DetectState(p,true).liteHasEnabledTxt,"Full clears Lite override");
    WriteFile(p.liteModDir / L"enabled.txt", "");
    Check(DetectState(p,true).currentMode==LaunchMode::FullChaos,"Full allows shared Tab override");
    Check(ApplyMode(p, LaunchMode::Lite, err, true), "Lite clears gameplay selection and overrides");
    Check(ApplyMode(p, LaunchMode::Classic, err, true) && DetectState(p,true).currentMode==LaunchMode::Classic,"Lite to Classic");
    Check(ReadFileStr(p.modsTxt).find("CheatManagerEnablerMod : 1")!=std::string::npos,"Classic restores built-ins");
    Check(DetectState(p,true).liteEnabled && !DetectState(p,true).fullEnabled, "Lite to Classic preserves Tab");
    Check(ApplyMode(p,LaunchMode::Lite,err,true) && ApplyMode(p,LaunchMode::FullChaos,err,true),
          "Lite to Full");
    const auto fullFile=ReadFileStr(p.modsTxt);
    Check(fullFile.find("CheatManagerEnablerMod : 1")!=std::string::npos && fullFile.find("Keybinds : 1")!=std::string::npos,
          "Full restores unrelated mods after Lite");
    Check(CountSubstr(fullFile,"APBUTabLite : 1")==1 && fullFile.find("AirbusChaosMod : 1")!=std::string::npos &&
          fullFile.find("AirbusClassicMod : 0")!=std::string::npos, "Full and Tab alone selected");
    Check(ApplyMode(p,LaunchMode::FullChaos,err,true) && ReadFileStr(p.modsTxt)==fullFile,"Full plus Tab stable");
    const std::string custom="\xef\xbb\xbf" "Other : 1 ; custom\nDisabled : 0\n# comment\naliAs : 1\nAPBUTABLITE : 1\nAPBUTabLite : 0\n";
    const auto tab = BuildModSelection(custom,LaunchMode::Lite);
    Check(CountSubstr(tab, "APBUTabLite : 1")==1 && tab.find("APBUTabLite : 0")==std::string::npos,"Lite duplicate controls normalized");
    Check(tab.find("Other : 0\n")!=std::string::npos && tab.find("aliAs : 0\n")!=std::string::npos, "custom entries disabled");
    Check(tab==BuildModSelection(tab,LaunchMode::Lite),"multiple custom entries stable");
    const auto restored = BuildModSelection(tab+"NewUtility : 1\n", LaunchMode::FullChaos);
    Check(restored.find("\xef\xbb\xbf" "Other : 1 ; custom\nDisabled : 0\n# comment\naliAs : 1\n")==0,"BOM, comments and case restored");
    Check(restored.find("NewUtility : 1\n")!=std::string::npos,"editing unrelated settings in Lite survives exit");
    Check(ApplyMode(p, LaunchMode::Vanilla, err, true),"Vanilla before write failure");
    const auto savedCfg = ReadFileStr(p.modsTxt);
    auto failedPath=p.modsTxt;
    failedPath += L".apbu-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    fs::create_directory(failedPath);
    Check(!ApplyMode(p, LaunchMode::Lite, err, true),"Lite reports atomic write failure");
    Check(ReadFileStr(p.modsTxt)==savedCfg && DetectState(p,true).currentMode==LaunchMode::Vanilla, "loader rollback on failure");
    fs::remove(failedPath);
    fs::remove(shipping);
    Check(!ApplyMode(p, LaunchMode::Lite, err, true), "Lite refuses unsupported executable");
    const auto library=tmp/L"My Games 2027"/L"库 & Flight";
    const auto apps=library/L"steamapps";
    const auto place=apps/L"common"/L"Flight #1";
    WriteFile(place/L"TrashJet.exe","test");
    WriteFile(place/L"TrashJet/Binaries/Win64/TrashJet-Win64-Shipping.exe","test");
    WriteFile(apps/L"appmanifest_5734740.acf","\"AppState\" { \"appid\" \"5734740\" \"installdir\" \"Flight #1\" }");
    auto folders=SuggestedFolders(tmp);
    Check(std::find(folders.begin(),folders.end(),library)!=folders.end(),"game keyword with unrelated child folder");
    Check(std::find(folders.begin(),folders.end(),place)==folders.end(),"does not descend into steamapps/common");
    Check(LibraryGame(library)==place,"custom Steam install name");
    Check(ResolveLocation((apps/L"common").wstring())==place,"common folder input");
    Check(ResolveLocation((place/L"TrashJet.exe").wstring())==place,"executable input");
    Check(ResolveLocation((place/L"TrashJet/Binaries/Win64").wstring())==place,"Win64 input");
    std::string escaped;
    for(char ch:library.u8string()){escaped+=ch;if(ch=='\\')escaped+=ch;}
    WriteFile(tmp/L"libraryfolders.vdf","\"libraryfolders\" { \"1\" { \"path\" \""+escaped+"\" } }");
    auto list=ValveValues(tmp/L"libraryfolders.vdf","path");
    Check(list.size()==1&&list[0]==library,"Steam VDF escaped Unicode path");
    WriteFile(apps/L"appmanifest_5734740.acf","\"appid\" \"123\" \"installdir\" \"Flight #1\"");
    Check(LibraryGame(library).empty(),"reject unrelated app manifest");
    fs::remove_all(tmp, ec);

    std::printf("test_launcher: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
