#pragma once
inline HWND lettering=nullptr;
inline int fontHeight=10;
inline bool movingModel=false;
inline int extraKind=0;
inline void showLettering(bool visible){
    if(!visible){if(lettering)ShowWindow(lettering,SW_HIDE);return;}
    if(!lettering){
        lettering=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,22,450,191,33,
            panel,(HMENU)(INT_PTR)801,GetModuleHandleW(nullptr),nullptr);
        SendMessageW(lettering,WM_SETFONT,(WPARAM)normal,TRUE);
        SendMessageW(lettering,EM_SETLIMITTEXT,32,0);
    }
    SendMessageW(lettering,EM_SETCUEBANNER,TRUE,(LPARAM)tr(L"Text or Chinese",L"中文或英文文字"));
    ShowWindow(lettering,SW_SHOWNA);
}
inline bool textToPaint(){
    wchar_t input[40]{};GetWindowTextW(lettering,input,40);
    if(!*input){SetFocus(lettering);message=tr(L"Type a short label first.",L"请先输入简短文字。");return false;}
    auto dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),80,-12,1,32,BI_RGB};
    DWORD* pixels=nullptr;
    auto bm=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void**)&pixels,nullptr,0);
    if(!bm){DeleteDC(dc);return false;}
    auto before=SelectObject(dc,bm);
    auto font=CreateFontW(-fontHeight,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"Microsoft YaHei UI");
    auto old=SelectObject(dc,font);PatBlt(dc,0,0,80,12,BLACKNESS);
    SetTextColor(dc,RGB(255,255,255));SetBkMode(dc,TRANSPARENT);
    SIZE size{};GetTextExtentPoint32W(dc,input,lstrlenW(input),&size);
    RECT r{0,0,80,12};DrawTextW(dc,input,-1,&r,DT_SINGLELINE|DT_NOPREFIX|DT_CENTER|DT_VCENTER);GdiFlush();
    Grid text{};
    for(int i=0;i<960;++i)if((pixels[i]&255)>=83)text[i]=(unsigned char)std::max(1,pigment);
    SelectObject(dc,before);SelectObject(dc,old);DeleteObject(font);DeleteObject(bm);DeleteDC(dc);
    auto count=blocks(text).size();
    if(size.cx>80||!count||count>size_t(budget())){
        message=tr(L"Shorten text or reduce size.",L"请缩短文字或调小字号。");return false;
    }
    layer()=text;return true;
}
inline Placement& paintPose(){return floorMode?model.floorPose:model.sidePose;}
inline void artworkAction(int id){
    if(id==FontDown||id==FontUp){
        fontHeight=std::clamp(fontHeight+(id==FontUp?1:-1),6,12);refresh();return;
    }
    Plan prior=model;
    if(id==CreateText&&!textToPaint()){refresh();return;}
    if(id==ImportShape){
        std::vector<Cuboid> parts;
        if(!importMesh(panel,parts,message)){refresh();return;}
        model.sculpt=std::move(parts);movingModel=true;
    }
    if(id==RemoveShape){model.sculpt.clear();movingModel=false;}
    if(id==MoveShape)movingModel=!movingModel;
    if(id==CycleWall){
        int current=paintPose().target;int target=(current+1)%4;
        floorMode=target==1;
        if(!floorMode)model.sidePose.target=target;
        if(blocks(layer()).empty()){refresh();return;}
    }
    if(id==MoveShape||id==RemoveShape&&prior.sculpt.empty()){refresh();return;}
    if(id==PaintAbove||id==PaintBelow||id==PaintLeft||id==PaintRight){
        auto& v=paintPose();
        if(id==PaintAbove||id==PaintBelow)v.y=std::clamp(v.y+(id==PaintAbove?10:-10),floorMode?-155:-20,floorMode?155:250);
        else v.x=std::clamp(v.x+(id==PaintRight?25:-25),-900,900);
        if(blocks(layer()).empty()){refresh();return;}
    }
    model.custom=true;savePlan(prior);
}
inline void moveDecoration(int x,int y,int z){
    if(movingModel&&!model.sculpt.empty()){
        int lx=2000,hx=-2000,ly=2000,hy=-2000,lz=2000,hz=-2000;
        for(auto& b:model.sculpt){
            lx=std::min(lx,b.x-b.w/2);hx=std::max(hx,b.x+b.w/2);
            ly=std::min(ly,b.y-b.d/2);hy=std::max(hy,b.y+b.d/2);
            lz=std::min(lz,b.z-b.h/2);hz=std::max(hz,b.z+b.h/2);
        }
        if(hx-lx>2100||hy-ly>390||hz-lz>230)return;
        int dx=std::clamp(x-(lx+hx)/2,-1100-lx,1000-hx);
        int dy=std::clamp(y-(ly+hy)/2,-195-ly,195-hy);
        int dz=std::clamp(z-lz,-lz,230-hz);
        for(auto& b:model.sculpt){b.x+=dx;b.y+=dy;b.z+=dz;}
    }else{
        auto& v=paintPose();
        if(blocks(layer()).empty())return;
        v.x=std::clamp(x,-900,900);
        v.y=floorMode?std::clamp(y,-155,155):std::clamp(z,-20,250);
    }
    model.custom=true;
}
inline void paintControls(HDC dc){
    auto p=paintPose();
    auto name=p.target==0?tr(L"Exterior",L"外机身"):p.target==1?tr(L"Floor",L"过道地面"):
        p.target==2?tr(L"Left wall",L"左内壁"):tr(L"Right wall",L"右内壁");
    button(dc,CycleWall,23,154,181,39,wstring(name)+L"   ›");
    label(dc,L"X "+to_wstring(p.x)+(floorMode?L"    Y ":L"    Z ")+to_wstring(p.y)+L" cm",detail,slate,219,157,207,32);
    button(dc,Import,392,154,140,39,tr(L"Image…",L"导入图片…"),true);
    rect(dc,22,203,510,123,12,paper,line);
    for(int i=0;i<960;++i){
        RECT r{37+(i%80)*6,214+i/80*6,43+(i%80)*6,220+i/80*6};
        SetDCBrushColor(dc,layer()[i]?swatch(layer()[i]):((i+i/80)%2?RGB(220,226,237):RGB(233,238,247)));
        FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
    }
    label(dc,to_wstring(blocks(layer()).size())+L" / "+to_wstring(budget())+tr(L" merged tiles",L" 个合并色块"),detail,slate,39,289,459,33);
    for(int i=1;i<=4;++i){
        button(dc,Ink+i,22+(i-1)*58,338,50,40,L"",pigment==i);
        rect(dc,30+(i-1)*58,345,34,26,6,swatch(i),line);
    }
    button(dc,Ink,259,338,97,40,tr(L"Erase",L"橡皮"),!pigment);
    button(dc,Clear,364,338,168,40,tr(L"Clear paint",L"清空涂装"));
    const wchar_t* shift[]={L"←",L"→",L"↑",L"↓"};
    for(int i=0;i<4;i++)button(dc,PaintLeft+i,22+i*50,392,45,36,shift[i]);
    button(dc,ImportShape,229,392,141,36,tr(L"Import OBJ…",L"导入 OBJ…"));
    button(dc,RemoveShape,379,392,153,36,tr(L"Remove model",L"移除模型"),false,!model.sculpt.empty());
    button(dc,FontDown,224,450,41,33,L"−");button(dc,FontUp,323,450,41,33,L"+");
    label(dc,to_wstring(fontHeight)+L" px",detail,ink,266,450,56,33,DT_CENTER);
    button(dc,CreateText,375,450,157,33,tr(L"Draw text",L"绘制文字"),true);
}

