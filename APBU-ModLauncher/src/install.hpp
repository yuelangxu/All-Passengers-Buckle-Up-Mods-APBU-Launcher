#pragma once
#include <compressapi.h>
#include <shobjidl.h>
#include <stdexcept>
#pragma comment(lib,"cabinet.lib")

#ifdef APBU_MANAGED
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")
struct Part { const wchar_t* name; const wchar_t* source; size_t length; const char* sha; };
#include "package_parts.hpp"
inline bool MatchesPart(const Part& part,std::string& bytes){
    if(bytes.size()!=part.length)return false;
    BCRYPT_ALG_HANDLE alg=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)throw std::runtime_error("Missing hash provider");
    BYTE digest[32]{};
    BCRYPT_HASH_HANDLE hash=nullptr;
    bool ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0 &&
        BCryptHashData(hash,reinterpret_cast<PUCHAR>(bytes.data()),static_cast<ULONG>(bytes.size()),0)>=0 &&
        BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
    if(hash)BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);
    const char hex[]="0123456789abcdef";
    for(size_t i=0;i<32;i++)ok=ok&&hex[digest[i]>>4]==part.sha[2*i]&&hex[digest[i]&15]==part.sha[2*i+1];
    return ok;
}
inline std::string Unpack(const Part& part){
    const auto file=ThisFolder()/part.source;
    std::string bytes;
    if(fs::file_size(file)!=part.length||!ReadTextFile(file,bytes)||!MatchesPart(part,bytes))
        throw std::runtime_error("Package integrity check failed");
    return bytes;
}
#else
struct Part { int id; const wchar_t* name; size_t length; };
#include "parts.hpp"

inline std::string Unpack(const Part& part){
    HMODULE app=GetModuleHandleW(nullptr);
    HRSRC res=FindResourceW(app,MAKEINTRESOURCEW(part.id),RT_RCDATA);
    if(!res)throw std::runtime_error("Missing resource");
    auto bytes=LockResource(LoadResource(app,res));
    std::string data(part.length,0);
    DECOMPRESSOR_HANDLE dec=nullptr;
    SIZE_T n=0;
    if(!bytes||!CreateDecompressor(COMPRESS_ALGORITHM_LZMS,nullptr,&dec))
        throw std::runtime_error("Could not start decompression");
    BOOL ok=Decompress(dec,bytes,SizeofResource(app,res),data.data(),data.size(),&n);
    CloseDecompressor(dec);
    if(!ok||n!=data.size())throw std::runtime_error("Invalid resource");
    return data;
}

#endif

inline bool DesktopLink(const fs::path& root){
    PWSTR desktop=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Desktop,0,nullptr,&desktop)))return false;
    fs::path link=fs::path(desktop)/L"APBU Mod Launcher.lnk";
    CoTaskMemFree(desktop);
    IShellLinkW* shell=nullptr;
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&shell))))return false;
    IPersistFile* file=nullptr;
    bool ok=SUCCEEDED(shell->SetPath((root/L"APBUModLauncher.exe").c_str())) &&
        SUCCEEDED(shell->SetWorkingDirectory(root.c_str())) &&
        SUCCEEDED(shell->SetIconLocation((root/L"TrashJet.exe").c_str(),0)) &&
        SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&file))) &&
        SUCCEEDED(file->Save(link.c_str(),TRUE));
    if(file)file->Release();
    shell->Release();
    return ok;
}

struct Update {
    fs::path path;
    std::string before,after;
    bool existed;
};

inline bool PreserveFile(const fs::path& path){
    const auto name=path.filename();
    return name==L"config.ini" || name==L"UE4SS-settings.ini" || name==L"UEHelpers.lua" || name==L"LICENSE";
}

#ifdef APBU_MANAGED
inline bool DeploymentCurrent(const GamePaths& p,const LauncherState& st,bool verifyHashes){
    if(!st.supportedBuild||st.dwmapiActiveExists==st.dwmapiDisabledExists)return false;
    std::string bytes;
    if(!ReadTextFile(p.modsTxt,bytes))return false;
    for(const auto& part:parts){
        auto dest=p.gameRoot/part.name;
        if(dest==p.dwmapiActive&&!st.dwmapiActiveExists)dest=p.dwmapiDisabled;
        if(PreserveFile(dest)){
            if(!ReadTextFile(dest,bytes))return false;
            continue;
        }
        std::error_code ec;
        if(!IsRegularFile(dest)||fs::file_size(dest,ec)!=part.length||ec)return false;
        if(verifyHashes&&(!ReadTextFile(dest,bytes)||!MatchesPart(part,bytes)))return false;
    }
    return true;
}
#endif

inline bool Install(const GamePaths& p, LaunchMode mode, std::wstring& error) {
    error.clear();
    auto st=DetectState(p);
    if(!RealGame(p.gameRoot)||!st.supportedBuild){error=tr(L"Choose the game folder for Steam build 27809580.",L"请选择 Steam 版本 27809580 的游戏目录。");return false;}
    if(st.gameRunning){error=tr(L"Close the game before installation.",L"请关闭游戏后再安装。");return false;}
    if(st.currentMode==LaunchMode::Conflict){error=tr(L"Both active and disabled loaders exist. Resolve the conflict first.",L"启用和停用的加载器同时存在，请先处理冲突。");return false;}
    std::vector<Update> changes;
    size_t committed=0;
    try{
        std::string prior;
        const bool hasMods=fs::exists(p.modsTxt);
        if(hasMods&&!ReadTextFile(p.modsTxt,prior))
            throw std::runtime_error("Cannot read mod selection");
        for(auto& part:parts) {
            auto dest=p.gameRoot/part.name;
            const bool loader=dest==p.dwmapiActive;
            const bool runtime=dest==p.win64Dir/L"ue4ss/UE4SS.dll";
            if(loader && !st.dwmapiActiveExists)dest=p.dwmapiDisabled;
            const bool exists=fs::exists(dest);
            if(exists&&PreserveFile(dest)){
                if(!ReadTextFile(dest,prior))throw std::runtime_error("Cannot read shared file");
                continue;
            }
            Update job{dest,{},Unpack(part),exists};
            if(exists){
                if(!ReadTextFile(dest,job.before))
                    throw std::runtime_error("Cannot read installed file");
                if(job.before==job.after)continue;
                if(loader||runtime){
                    error=tr(L"A different loader is installed. No files were changed.",L"检测到其他版本的加载器，未改动任何文件。");
                    return false;
                }
            }
            changes.push_back(std::move(job));
        }
        if(!hasMods)changes.push_back({p.modsTxt,{},"; APBU\r\n",false});
        if(IsGameProcessRunning(p)){error=tr(L"Close the game and retry.",L"请先关闭游戏再重试。");return false;}
        for(auto& change:changes) {
            fs::create_directories(change.path.parent_path());
            if(!UpdateModsTxtAtomic(change.path,change.after,error))throw std::runtime_error("Write failed");
            ++committed;
            std::string actual;
            if(!ReadTextFile(change.path,actual)||actual!=change.after)throw std::runtime_error("Verification failed");
        }
        const auto now=DetectState(p);
        if(now.currentMode==mode && now.modsTxtExists && st.modsTxtExists &&
           !now.liteHasEnabledTxt&&!now.classicHasEnabledTxt&&!now.fullHasEnabledTxt &&
           (mode==LaunchMode::Vanilla ? !now.dwmapiActiveExists : now.liteEnabled))return true;
        if(ApplyMode(p,mode,error))return true;
    } catch(const std::exception&){
        if(error.empty())error=tr(L"Could not install or verify the files. Check access and free space. Repair the MSI if its files are missing.",L"写入或验证失败，请检查目录权限及可用空间。安装包文件缺失时请使用 MSI 修复。");
    }
    bool ok=true;
    while(committed){
        auto& change=changes[--committed];
        std::wstring why;
        if(change.existed)ok=UpdateModsTxtAtomic(change.path,change.before,why)&&ok;
        else ok=DeleteFileW(change.path.c_str())&&ok;
    }
    if(!ok)error+=tr(L" Rollback incomplete. Check the game directory.",L" 回滚不完整，请检查游戏目录。");
    return false;
}

