#pragma once
// The palette renders the same meshes as the viewport. No bitmap files or network access.
struct CatalogTile {RECT box;int kind;};
inline std::vector<CatalogTile> tiles;
inline int catalogScroll=0,catalogMax=0,dragKind=0;
inline POINT dropPoint{};
inline bool showHandles=false;
inline int tileAt(POINT p){
    if(three)for(auto t:tiles)if(in(t.box,p))return t.kind;
    return 0;
}
inline const wchar_t* tileName(int k){
    if(k==18)return tr(L"Passenger",L"乘客");
    if(k==1)return tr(L"Pilot",L"正驾驶");
    if(k==2)return tr(L"Co-pilot",L"副驾驶");
    if(k==101)return tr(L"Rack",L"货架");
    if(k==102)return tr(L"Track",L"地轨");
    if(k==22)return tr(L"Toilet",L"马桶");
    if(k==11)return tr(L"Coffee",L"咖啡机");
    if(k==17)return tr(L"Bin",L"垃圾桶");
    return fixtureName(fixtureIndex(k));
}
inline void drawCatalog(HDC dc){
    tiles.clear();
    if(!hasCatalog())return;
    static constexpr int seats[]={18,1,2},cargo[]={101,102,22},service[]={28,14,12,15,22,11,17,35};
    static constexpr int external[]={28,14,12,11,17};
    const int* kinds=pageIndex==Seats?seats:pageIndex==Aft?cargo:deck?external:service;
    const int count=pageIndex==Galley?(deck?5:8):(deck&&pageIndex==Aft?2:3);
    const int x=22,y=area.top,width=area.left-x-11,height=area.bottom-area.top;
    const int step=std::clamp(height/3,68,106);
    catalogMax=std::max(0,count*step-height);
    catalogScroll=std::clamp(catalogScroll,0,catalogMax);
    int saved=SaveDC(dc);IntersectClipRect(dc,x,y,area.left,y+height);
    for(int i=0;i<count;++i){
        int top=y+i*step-catalogScroll,k=kinds[i];
        if(top+step<=y||top>=y+height)continue;
        RECT r{x,std::max(y,top),x+width,std::min(top+step-5,y+height)};
        tiles.push_back({r,k});
        const bool hover=in(r,cursor)||dragKind==k;
        rect(dc,x,top,width,step-5,10,hover?tint:paper,hover?blue:line);
        preview::thumbnail(dc,x+5,top+4,width-10,step-32,k);
        label(dc,tileName(k),detail,hover?blue:ink,x,top+step-27,width,21,DT_CENTER);
    }
    if(catalogMax){
        int thumb=height*height/(height+catalogMax);
        rect(dc,x+width+3,y+(height-thumb)*catalogScroll/catalogMax,4,thumb,2,note,note);
    }
    RestoreDC(dc,saved);
}
inline bool catalogWheel(POINT p,int ticks){
    if(!hasCatalog()||p.x<22||p.x>=area.left||p.y<area.top||p.y>=area.bottom)return false;
    catalogScroll=std::clamp(catalogScroll-ticks*68/WHEEL_DELTA,0,catalogMax);
    refresh();return true;
}
inline bool projectDrop(POINT panelPoint,POINT& ground){
    if(!in(area,panelPoint))return false;
    auto& v=preview::view;v.prepare();
    if(stackBrush(dragKind)){
        preview::V pos{};float depth=0;unsigned tag=0;int seat=-1;
        POINT pt{panelPoint.x-area.left,panelPoint.y-area.top};
        if(v.pick(pt,pos,depth,&seat,&tag)&&(tag==preview::toiletTag||
           (tag>=128&&tag<128+model.fixtures.size())||
           (tag>=preview::extraTag&&tag<preview::extraTag+model.extras.size()))){
            ground={LONG(std::round(pos.x)),LONG(std::round(pos.y))};return true;
        }
    }
    auto& camera=v.camera;
    const auto eye=camera.eye();
    float dx=float(panelPoint.x-(area.left+area.right)*.5f),dy=float(panelPoint.y-(area.top+area.bottom)*.5f);
    auto direction=camera.back*(-1)+(camera.right*dx-camera.up*dy)*(1/std::max(1.f,camera.focal));
    auto intersect=[&](float plane,preview::V& point){
        if(std::abs(direction.z)<.001f)return false;
        float depth=(plane-eye.z)/direction.z;
        if(depth<4||depth>25000)return false;
        point=eye+direction*depth;return true;
    };
    preview::V p{};
    if(dragKind==15){
        if(std::abs(direction.y)<.01f)return false;
        float d=((direction.y>0?185.f:-185.f)-eye.y)/direction.y;
        if(d<4)return false;
        p=eye+direction*d;
    }else{
        preview::V counter{};
        const bool onCounter=!deck&&(dragKind==14||dragKind==11)&&intersect(95,counter)&&
            counter.x>=805&&counter.x<=995&&counter.y>=115&&counter.y<=195;
        if(onCounter)p=counter;
        else if(!intersect(deck==1?316.f:deck==2?-15.f:0.f,p))return false;
        if(deck==2)for(int i=0;i<2;++i)
            if(!intersect(float(surfaceZ(2,int(std::round(p.y)))),p))return false;
    }
    ground={LONG(std::round(p.x)),LONG(std::round(p.y))};return true;
}
inline void chooseTile(int k){
    chosen=chosenExtra=chosenCargo=-1;extraKind=0;rise=0;seatPercent=100;
    if(pageIndex==Seats)brush=k==18?0:k;
    if(pageIndex==Aft){brush=k==22?2:k-101;if(k==22)extraKind=k;}
    if(pageIndex==Galley){
        fixture=k==11?0:k==17?4:k==22?1:fixtureIndex(k);
        extraKind=k;
    }
    angle=pageIndex==Galley&&k!=22?model.fixtures[fixture].yaw:0;
}
inline void dropTile(POINT pt,bool commit){
    int kind=dragKind;POINT target{};
    bool onBoard=commit&&projectDrop(pt,target);
    dragKind=0;
    if(GetCapture()==panel)ReleaseCapture();
    if(onBoard&&validFile){
        chooseTile(kind);Plan prior=model;message.clear();
        spatial=true;hit=target;erase=false;grab=-1;
        if(!stacking()&&!forceAdd()&&((pageIndex==Seats&&under(pt)!=-1)||(pageIndex==Aft&&under(pt)>=0)||
            (pageIndex!=Seats&&findExtra(hit.x,hit.y)>=0)||(pageIndex==Galley&&under(pt)>=0))){
            message=tr(L"Choose an empty spot.",L"请拖到空位。");
        }else stamp(pt,true);
        spatial=false;grab=-1;
        if(savePlan(prior))showHandles=true;
    }else if(commit&&tileAt(pt)==kind){chooseTile(kind);showHandles=false;}
    else if(commit)message=tr(L"Drop onto the floor or counter.",L"请拖至地板或台面。");
    preview::view.update();refresh();
}
inline bool beginTile(POINT pt){
    if(!validFile)return false;
    int k=tileAt(pt);if(!k)return false;
    preview::view.stop();showHandles=false;dragKind=k;dropPoint=pt;
    SetCapture(panel);SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));refresh();return true;
}
inline void tileGhost(HDC dc){
    if(!dragKind||!in(area,dropPoint))return;
    POINT dest{};bool ok=projectDrop(dropPoint,dest);
    int x=dropPoint.x-area.left,y=dropPoint.y-area.top;
    rect(dc,x-38,y-62,76,59,10,paper,ok?blue:red);
    preview::thumbnail(dc,x-34,y-60,68,53,dragKind);
    rect(dc,x-5,y-5,10,10,5,ok?blue:red,paper);
}
