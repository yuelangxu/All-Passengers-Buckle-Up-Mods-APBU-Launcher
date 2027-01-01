#pragma once
constexpr int packOpen=710,packExport=711,packClear=712,partLoad=730;
inline void appendModels(HMENU menu){
    using namespace cabin_asset;
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    HMENU parts=CreatePopupMenu();
    if(!parts)return;
    for(int i=0;i<Count;++i){
        if(i==4||i==7||i==13)AppendMenuW(parts,MF_SEPARATOR,0,nullptr);
        AppendMenuW(parts,MF_STRING|(has(i)?MF_CHECKED:0),partLoad+i,tr(slots[i].en,slots[i].cn));
    }
    AppendMenuW(menu,MF_POPUP,UINT_PTR(parts),tr(L"Load GLB for…",L"载入 GLB 模型…"));
    AppendMenuW(menu,MF_STRING,packOpen,tr(L"Open model pack…",L"打开模型包…"));
    UINT flags=MF_STRING|(used()?0:MF_GRAYED);
    AppendMenuW(menu,flags,packExport,tr(L"Export model pack…",L"导出模型包…"));
    AppendMenuW(menu,flags,packClear,tr(L"Clear models from view",L"卸载预览模型"));
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    auto desc=std::to_wstring(used())+L" / "+std::to_wstring(Count)+tr(L" models   ·   Other parts schematic",L" 个模型   ·   其余部件为示意");
    AppendMenuW(menu,MF_GRAYED,0,desc.c_str());
}
inline void modelFile(int cmd){
    using namespace cabin_asset;
    bool glb=cmd>=partLoad&&cmd<partLoad+Count;
    bool exporting=cmd==packExport;
    if(cmd==packClear){
        library=Library{};++revision;
        message=tr(L"Schematic view",L"已切回示意图");
    }else{
        wchar_t path[32768]{};
        OPENFILENAMEW dlg{sizeof(dlg)};
        if(exporting)wcscpy_s(path,L"APBU.apbupack");
        dlg.hwndOwner=panel;dlg.lpstrFile=path;dlg.nMaxFile=32768;
        dlg.lpstrTitle=glb?tr(L"Static GLB with embedded textures",L"选择内嵌贴图的静态 GLB"):
            exporting?tr(L"Export model pack",L"导出模型包"):tr(L"Open model pack",L"打开模型包");
        dlg.lpstrFilter=glb?L"GLB 2.0 (*.glb)\0*.glb\0\0":L"APBU (*.apbupack)\0*.apbupack\0\0";
        dlg.lpstrDefExt=glb?L"glb":L"apbupack";
        dlg.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_HIDEREADONLY|OFN_DONTADDTORECENT|
            (exporting?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
        if(!(exporting?GetSaveFileNameW(&dlg):GetOpenFileNameW(&dlg)))return;
        fs::path src=path;
        if(exporting){
            bool ok=_wcsicmp(src.extension().c_str(),L".apbupack")==0&&savePack(src);
            message=ok?tr(L"Model pack saved",L"模型包已保存"):tr(L"Could not export pack",L"模型包导出失败");
            refresh();return;
        }
        if(!(glb?importPart(cmd-partLoad,src):openPack(src))){
            message=glb?tr(L"Invalid or oversized GLB",L"模型无效、过大或格式不支持"):tr(L"Invalid model pack",L"模型包无效");
            refresh();return;
        }
        message=std::to_wstring(used())+tr(L" models   ·   Preview only",L" 个模型   ·   仅供预览");
        if(pageIndex==Tools){pageIndex=Seats;brush=deck=0;chosen=-1;resetView();}
        if(!three)changeView(true);
        if(glb){
            static const int shot[]={18,1,2,0,-1,-1,-1,6,4,-1,-1,-1,-1,1,-1,-1,3,7,17};
            int n=shot[cmd-partLoad];
            if(n>=0)preview::focusFixture(n);
        }
    }
    if(three&&preview::view.hwnd)preview::view.update();
    refresh();
}
