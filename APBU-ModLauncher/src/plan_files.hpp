#pragma once
// Transfer plain layout data only. A design never includes local paths or account data.
inline void transferPlan(bool importing){
    wchar_t path[32768]{};
    if(!importing)wcscpy_s(path,edition==2?L"Classic.apbu":L"Full.apbu");
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=panel;dialog.lpstrFile=path;dialog.nMaxFile=32768;
    dialog.lpstrTitle=importing?tr(L"Open a cabin layout",L"打开客舱布局"):tr(L"Save a copy",L"另存布局");
    dialog.lpstrFilter=importing?L"APBU (*.apbu, *.txt)\0*.apbu;*.txt\0\0":L"APBU (*.apbu)\0*.apbu\0\0";
    dialog.lpstrDefExt=L"apbu";
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_HIDEREADONLY|
        (importing?OFN_FILEMUSTEXIST:OFN_OVERWRITEPROMPT);
    if(!(importing?GetOpenFileNameW(&dialog):GetSaveFileNameW(&dialog)))return;
    fs::path selection=path;std::error_code ec;std::wstring why;
    if(fs::equivalent(file,selection,ec))return;
    if(importing){
        Plan next;std::string data;
        if(fs::file_size(selection,ec)>8192||ec||!ReadTextFile(selection,data)||!decode(data,next)){
            message=tr(L"Invalid cabin layout.",L"布局格式或位置无效。");refresh();return;
        }
        Plan prior=model;
        if(encode(prior)==encode(next)){message=tr(L"Already in use.",L"已在使用此布局。");refresh();return;}
        model=std::move(next);
        if(savePlan(prior)){
            chosen=chosenExtra=chosenCargo=-1;extraKind=brush=deck=rise=0;seatPercent=100;angle=0;
            preview::view.camera=preview::Orbit{};resetView();if(three)changeView(true);
        }
    }else{
        if(_wcsicmp(selection.extension().c_str(),L".apbu")!=0){message=tr(L"Use an .apbu file.",L"请使用 .apbu 文件。");}
        else if(UpdateModsTxtAtomic(selection,encode(model),why))message=tr(L"Layout exported.",L"已导出布局。");
        else message=tr(L"Could not export.",L"无法导出布局。");
    }
    refresh();
}
