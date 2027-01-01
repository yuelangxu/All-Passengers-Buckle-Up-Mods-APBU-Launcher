#pragma once
inline bool toolOpen=false,lockerSelected=false;
inline int toolOrigin(){return panelWidth>=1150?panelWidth-564:(panelWidth-554)/2;}
// The scroll position is in client pixels, including partial rows on precision wheels.
inline int toolScroll=0;
inline constexpr int toolRowHeight=44,toolContentHeight=int(toolKinds.size())*toolRowHeight;
struct ToolViewport {
    int top,height,limit,thumb,offset;
};
inline ToolViewport toolViewport(int dy){
    const int available=264+std::max(0,dy);
    const int height=std::min(available,toolContentHeight);
    const int limit=toolContentHeight-height;
    const int thumb=height*height/toolContentHeight;
    const int offset=limit?((height-thumb)*std::clamp(toolScroll,0,limit)+limit/2)/limit:0;
    return {157+(available-height)/2,height,limit,thumb,offset};
}
inline void toolScrollTo(int y){
    if(!toolOpen)return;
    int next=std::clamp(y,0,toolViewport(panelHeight-638).limit);
    if(next!=toolScroll){toolScroll=next;refresh();}
}
inline void toolWheel(int delta){
    if(!toolOpen)return;
    toolScrollTo(toolScroll-int(std::round(double(delta)*2*toolRowHeight/WHEEL_DELTA)));
}
inline bool toolKey(WPARAM w){
    if(!toolOpen)return false;
    auto v=toolViewport(panelHeight-638);
    switch(w){
        case VK_HOME:toolScrollTo(0);break;
        case VK_END:toolScrollTo(v.limit);break;
        case VK_PRIOR:toolScrollTo(toolScroll-v.height);break;
        case VK_NEXT:toolScrollTo(toolScroll+v.height);break;
        case VK_LEFT:case VK_UP:toolScrollTo(toolScroll-toolRowHeight);break;
        case VK_RIGHT:case VK_DOWN:toolScrollTo(toolScroll+toolRowHeight);break;
        default:return false;
    }
    return true;
}
inline int toolGrip=-1;
inline void dragTools(POINT pt){
    if(!toolOpen||toolGrip<0)return;
    auto v=toolViewport(panelHeight-638);
    const int travel=v.height-v.thumb;
    if(travel>0)toolScrollTo(((pt.y-v.top-toolGrip)*v.limit+travel/2)/travel);
}
inline bool toolClick(POINT pt){
    if(!toolOpen)return false;
    auto v=toolViewport(panelHeight-638);
    int x=toolOrigin()+511;
    if(!v.limit||!in({x,v.top,x+18,v.top+v.height},pt))return false;
    int y=pt.y-v.top;
    toolGrip=y<v.offset||y>=v.offset+v.thumb?v.thumb/2:y-v.offset;
    SetCapture(panel);dragTools(pt);
    return true;
}
inline void toolList(HDC dc,int dx,int dy){
    if(!toolOpen)return;
    const wchar_t* names[]={
        tr(L"Fire extinguisher",L"灭火器"),tr(L"Ice hammer",L"除冰锤"),tr(L"Duct tape",L"维修胶带"),tr(L"Mop",L"拖把"),
        tr(L"Broom",L"扫帚"),tr(L"Cork blaster",L"软木塞枪"),tr(L"Industrial magnet",L"工业磁铁"),tr(L"Door patch",L"舱门补板"),
        tr(L"Robo-Vac",L"扫地机器人"),tr(L"Leaf blower",L"吹叶机"),tr(L"Lullaby darts",L"催眠飞镖"),tr(L"Megaphone",L"扩音器")
    };
    static_assert(std::size(names)==toolKinds.size());
    auto v=toolViewport(dy);
    toolScroll=std::clamp(toolScroll,0,v.limit);
    int bottom=v.top+v.height;
    rect(dc,dx+22,v.top-6,510,v.height+12,14,paper,line);
    // Clip both the painted controls and their hit rectangles at the scrolling edges.
    const int saved=SaveDC(dc);
    if(saved){
        IntersectClipRect(dc,dx+28,v.top,dx+510,bottom);
        const bool room=total(model)<toolLimit;
        for(int i=toolScroll/toolRowHeight;i<int(toolKinds.size());++i){
            int y=v.top+i*toolRowHeight-toolScroll;
            if(y>=bottom)break;
            if(i&&y>v.top){
                RECT rule{dx+42,y,dx+505,y+1};
                FillRect(dc,&rule,background);
            }
            int n=model.counts[i];
            label(dc,names[i],normal,n?ink:note,dx+43,y,290,toolRowHeight);
            size_t first=targets.size();
            button(dc,ToolDecrease+i,dx+347,y+5,42,34,L"−",false,validFile&&n>0);
            label(dc,to_wstring(n),bold,n?ink:note,dx+389,y,75,toolRowHeight,DT_CENTER);
            button(dc,ToolIncrease+i,dx+464,y+5,42,34,L"+",false,validFile&&room);
            for(size_t k=first;k<targets.size();++k){
                auto& box=targets[k].r;
                box.top=std::max<LONG>(box.top,v.top);
                box.bottom=std::min<LONG>(box.bottom,bottom);
            }
            if(std::min(y+39,bottom)-std::max(y+5,v.top)<12)targets.resize(first);
        }
        RestoreDC(dc,saved);
    }
    if(v.limit){
        const bool over=in({dx+511,v.top,dx+529,bottom},cursor);
        const COLORREF track=RGB(241,243,247),thumb=over?blue:RGB(168,182,201);
        rect(dc,dx+516,v.top,7,v.height,3,track,track);
        rect(dc,dx+516,v.top+v.offset,7,v.thumb,3,thumb,thumb);
    }
    int y=bottom+13;
    RECT toggle{dx+22,y,dx+532,y+36};
    if(validFile)targets.push_back({toggle,Replace});
    rect(dc,dx+22,y,510,36,11,paper,validFile&&in(toggle,cursor)?blue:line);
    label(dc,tr(L"Replace lost tools",L"工具丢失后自动补充"),normal,validFile?ink:note,dx+43,y,320,36);
    label(dc,model.refill?tr(L"On",L"开"):tr(L"Off",L"关"),detail,model.refill?sea:note,dx+379,y,78,36,DT_RIGHT);
    const COLORREF rail=model.refill?sea:RGB(183,193,207);
    rect(dc,dx+469,y+7,41,22,10,rail,rail);
    rect(dc,dx+(model.refill?490:471),y+9,18,18,8,paper,paper);
}
inline RECT toolBounds(){
    auto v=toolViewport(panelHeight-638);
    int x=toolOrigin();
    return {x+12,v.top-96,x+542,v.top+v.height+103};
}
inline bool overTools(POINT pt){return toolOpen&&in(toolBounds(),pt);}
inline void toolPopup(HDC dc){
    if(!toolOpen)return;
    targets.clear();
    auto r=toolBounds();
    int x=toolOrigin(),y=r.top,bottom=r.bottom;
    rect(dc,r.left+2,y+4,530,bottom-y,20,RGB(205,214,226),RGB(205,214,226));
    rect(dc,r.left,y,530,bottom-y,20,RGB(245,248,252),RGB(180,195,212));
    label(dc,tr(L"Tool locker",L"工具柜"),heading,ink,x+32,y+10,218,38);
    button(dc,CloseTools,x+443,y+13,78,32,tr(L"Close",L"关闭"));
    int used=total(model);
    rect(dc,x+286,y+15,141,28,13,mint,mint);
    label(dc,to_wstring(used)+L" / "+to_wstring(toolLimit)+tr(L" slots",L" 个位置"),bold,sea,x+286,y+15,141,28,DT_CENTER);
    label(dc,edition==3?tr(L"First aircraft only. Three slots are reserved for pillows.",L"仅应用于一号机。另为枕头保留 3 个位置。"):
        tr(L"Three additional slots are reserved for pillows.",L"另为枕头保留 3 个位置。"),detail,note,x+32,y+48,490,25);
    for(int i=0;i<toolLimit;++i){
        COLORREF color=i<used?sea:RGB(214,225,234);
        rect(dc,x+32+i*45,y+77,40,5,2,color,color);
    }
    toolList(dc,x,panelHeight-638);
    label(dc,tr(L"Carried and loose tools count toward stock.",L"手持和散落的工具都计入库存。"),detail,note,x+32,bottom-49,490,21);
    label(dc,tr(L"Auto-refill replaces only lost tools.",L"自动补充只会补回丢失的工具。"),detail,note,x+32,bottom-29,490,21);
}
