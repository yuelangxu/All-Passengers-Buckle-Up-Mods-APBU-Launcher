#pragma once
// The designer never creates a substitute game root. Only the layout directories are set.
inline bool prepareDesigns(GamePaths& paths){
    PWSTR local=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return false;
    const fs::path base(local);
    CoTaskMemFree(local);
    if(!base.is_absolute())return false;
    GamePaths workspace;
    workspace.modsDir=base/L"APBU"/L"Designs";
    workspace.classicModDir=workspace.modsDir/L"Classic";
    workspace.fullModDir=workspace.modsDir/L"Full";
    for(const auto& dir:{workspace.classicModDir,workspace.fullModDir}){
        std::error_code ec;
        fs::create_directories(dir,ec);
        if(ec||!fs::is_directory(dir,ec))return false;
    }
    paths=std::move(workspace);
    return true;
}
