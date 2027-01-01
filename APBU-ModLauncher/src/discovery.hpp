#pragma once
#include "launcher_logic.hpp"
#include <shlobj.h>
#include <set>
#include <utility>

namespace apbu_launcher {
inline fs::path ThisFolder() {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr,path,32768);
    return fs::path(path).parent_path();
}

inline bool RealGame(const fs::path& root) {
    std::error_code ec;
    return !root.empty() && fs::is_regular_file(root/L"TrashJet.exe",ec)
        && fs::is_regular_file(root/L"TrashJet/Binaries/Win64/TrashJet-Win64-Shipping.exe",ec);
}

inline fs::path GameFolder(fs::path dir) {
    if(dir.empty()) return {};
    if(dir.filename().empty())dir=dir.parent_path();
    for(int i=0; i<5 && !dir.empty(); ++i) {
        if(RealGame(dir))return dir;
        if(dir==dir.parent_path())break;
        dir=dir.parent_path();
    }
    return {};
}

// Read Valve's quoted key/value tokens without treating UTF-8 path bytes as ANSI.
inline std::vector<fs::path> ValveValues(const fs::path& file,const std::string& key) {
    std::string raw;
    std::error_code ec;
    std::vector<fs::path> paths;
    if(fs::file_size(file,ec)>8*1024*1024||ec||!ReadTextFile(file,raw))return paths;
    std::string field;
    for(size_t i=0;i<raw.size();) {
        auto ch=raw[i++];
        if(ch=='/'&&i<raw.size()&&raw[i]=='/') {
            while(i<raw.size()&&raw[i]!='\n')++i;
            continue;
        }
        if(ch=='{'||ch=='}'){field.clear();continue;}
        if(ch!='"')continue;
        std::string token;
        while(i<raw.size()&&raw[i]!='"') {
            char c=raw[i++];
            if(c=='\\'&&i<raw.size()&&(raw[i]=='\\'||raw[i]=='"'))c=raw[i++];
            token+=c;
        }
        if(i==raw.size())break;
        ++i;
        if(field.empty()){field=ToLowerAscii(token);continue;}
        if(field==key || (key=="path"&&field.find_first_not_of("0123456789")==std::string::npos)) {
            try {
                auto p=fs::u8path(token);
                if(!p.empty() && (key!="path" || p.is_absolute())) paths.push_back(p);
            }catch(const std::exception&){}
        }
        field.clear();
    }
    return paths;
}

inline fs::path LibraryGame(const fs::path& lib) {
    const auto apps=_wcsicmp(lib.filename().c_str(),L"steamapps")==0?lib:lib/L"steamapps";
    const auto manifest=apps/L"appmanifest_5734740.acf";
    auto ids=ValveValues(manifest,"appid");
    if(!ids.empty() && ids.front()!=L"5734740")return {};
    for(auto d:ValveValues(manifest,"installdir")) {
        if(d.has_parent_path()||d==L"."||d==L"..")continue;
        auto root=apps/L"common"/d;
        if(RealGame(root))return root;
    }
    auto expected=apps/L"common/ALL PASSENGERS BUCKLE UP Demo";
    return RealGame(expected)?expected:fs::path{};
}

inline fs::path ResolveLocation(std::wstring path){
    if(path.size()>1 && path.front()=='"' && path.back()=='"')path=path.substr(1,path.size()-2);
    if(path.empty() || !fs::path(path).is_absolute())return {};
    auto root=GameFolder(path);
    if(!root.empty())return root;
    if(auto lib=LibraryGame(path);!lib.empty())return lib;
    auto parent=fs::path(path);
    if(!_wcsicmp(parent.filename().c_str(),L"common"))return LibraryGame(parent.parent_path());
    return {};
}

inline bool LocalDrive(const fs::path& dir){
    if(!dir.is_absolute()||dir.root_name().wstring().size()!=2)return false;
    UINT t=GetDriveTypeW(dir.root_path().c_str());
    return t==DRIVE_FIXED || t==DRIVE_REMOVABLE;
}
inline bool GameKeyword(std::wstring s){
    for(auto& c:s)if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';
    for(auto term:{L"steam",L"game",L"gaming",L"游戏",L"遊戲",L"ゲーム",L"игры",L"juegos",L"spiele",L"jeux",L"apbu",L"all passengers",L"trashjet"})
        if(s.find(term)!=std::wstring::npos)return true;
    return false;
}

// Look at the root and one level inside named game folders. Never enumerate an
// entire drive tree, follow junctions, or inspect individual user profiles.
inline std::vector<fs::path> SuggestedFolders(const fs::path& drive){
    std::vector<fs::path> candidates;
    auto children=[&](const fs::path& parent,bool keywordsOnly){
        std::error_code ec;
        size_t seen=0;
        for(fs::directory_iterator i(parent,fs::directory_options::skip_permission_denied,ec),end;
            !ec&&i!=end&&seen++<128&&candidates.size()<80;i.increment(ec)){
            auto path=i->path();
            if(keywordsOnly&&!GameKeyword(path.filename().wstring()))continue;
            auto attr=GetFileAttributesW(path.c_str());
            if(attr==INVALID_FILE_ATTRIBUTES||!(attr&FILE_ATTRIBUTE_DIRECTORY)||
               attr&(FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_REPARSE_POINT))continue;
            candidates.push_back(path);
        }
    };
    children(drive,true);
    const auto GameRoots=candidates;
    for(const auto& dir:GameRoots){
        if(FileExists(dir/L"steamapps")||RealGame(dir))continue;
        children(dir,false);
    }
    return candidates;
}
inline std::vector<fs::path> Discover(bool expand=false,bool registered=false) {
    std::vector<fs::path> roots,libraries,drives;
    std::vector<int> scores;
    auto add=[&](fs::path p,int score){
        if(p.empty()||!RealGame(p))return;
        if(MatchesCurrentBuild(GamePaths::FromRoot(p).win64Dir/L"TrashJet-Win64-Shipping.exe"))score+=1000;
        p=p.lexically_normal().make_preferred();
        for(size_t i=0;i<roots.size();++i){
            std::error_code ec;
            if(fs::equivalent(roots[i],p,ec)){
                if(scores[i]>=score)return;
                roots.erase(roots.begin()+i);scores.erase(scores.begin()+i);break;
            }
        }
        auto it=std::find_if(scores.begin(),scores.end(),[&](int other){return other<score;});
        roots.insert(roots.begin()+(it-scores.begin()),p);
        scores.insert(it,score);
    };
    if(!registered)add(GameFolder(ThisFolder()),100);
    auto reg=[](HKEY key,const wchar_t* sub,const wchar_t* name,DWORD flags=0){
        wchar_t path[32768]{}; DWORD bytes=sizeof(path);
        if(RegGetValueW(key,sub,name,RRF_RT_REG_SZ|flags,nullptr,path,&bytes)==ERROR_SUCCESS)return fs::path(path);
        return fs::path{};
    };
    auto client=reg(HKEY_CURRENT_USER,L"Software\\Valve\\Steam",L"SteamPath");
    if(!client.empty())libraries.push_back(client);
    for(auto view:{RRF_SUBKEY_WOW6432KEY,RRF_SUBKEY_WOW6464KEY}){
        if(!registered)add(reg(HKEY_LOCAL_MACHINE,L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Steam App 5734740",L"InstallLocation",view),90);
        auto steam=reg(HKEY_LOCAL_MACHINE,L"Software\\Valve\\Steam",L"InstallPath",view);
        if(!steam.empty())libraries.push_back(steam);
    }
    std::set<fs::path> scanned;
    size_t cursor=0;
    auto scanLibraries=[&](){
        while(cursor<libraries.size()&&cursor<512){
            auto dir=libraries[cursor++].lexically_normal();
            dir.make_preferred();
            if(!LocalDrive(dir)||!scanned.insert(dir).second)continue;
            auto root=LibraryGame(dir);
            if(!root.empty()){
                const bool installed=FileExists(root.parent_path().parent_path()/L"appmanifest_5734740.acf");
                if(installed||!registered)add(root,installed?95:65);
            }
            for(auto v:{L"steamapps/libraryfolders.vdf",L"config/libraryfolders.vdf"})
                for(auto& p:ValveValues(dir/v,"path"))if(libraries.size()<512)libraries.push_back(p);
        }
    };
    scanLibraries();
    if(registered)return roots;
    if(!expand && !scores.empty() && scores.front()>=1000)return roots;
    DWORD mask=GetLogicalDrives();
    for(int i=0;i<26;++i)if(mask&(1u<<i)){
        std::wstring base=L"A:\\";
        base[0]+=static_cast<wchar_t>(i);
        if(!LocalDrive(base))continue;
        drives.emplace_back(base);
        for(auto rel:{L"SteamLibrary",L"Steam",L"Program Files (x86)\\Steam",L"Program Files\\Steam",L"Games\\SteamLibrary",L"Games\\Steam",L""})
            libraries.push_back(fs::path(base)/rel);
    }
    scanLibraries();
    if(registered)return roots;
    if(!expand && !scores.empty() && scores.front()>=1000)return roots;
    for(auto& drive:drives)for(auto& dir:SuggestedFolders(drive)){
        if(FileExists(dir/L"steamapps")||FileExists(dir/L"Steam.exe")||FileExists(dir/L"config/libraryfolders.vdf"))
            libraries.push_back(dir);
        if(RealGame(dir))add(dir,40);
        add(dir/L"ALL PASSENGERS BUCKLE UP Demo",35);
    }
    scanLibraries();
    return roots;
}
}
