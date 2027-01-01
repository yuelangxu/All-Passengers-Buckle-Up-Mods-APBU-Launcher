inline int foodMode=3,extraKind=0;
inline std::vector<HWND> covered;
inline void reveal(){
    for(auto wnd:covered)if(IsWindow(wnd))ShowWindow(wnd,SW_SHOWNA);
    covered.clear();
}
inline void cover(){
    for(HWND child=GetWindow(mainWindow,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){
        if(child!=panel&&(GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE)){
            covered.push_back(child);ShowWindow(child,SW_HIDE);
        }
    }
}
inline bool studio=false,panning=false;
inline int fixture=1,rise=0;
inline POINT pressPoint{};
inline bool itemDrag=false;
inline float zoom=1.f,camX=-25.f,camY=0;
inline POINT anchor{};
inline float scale(){
    float w=float(area.right-area.left),h=float(area.bottom-area.top);
    return zoom*std::min(w/(deck==2?3900.f:2830.f),h/(deck==2?1040.f:746.f));
}
inline int px(int x){return (area.left+area.right)/2+int(std::round((x-camX)*scale()));}
inline int py(int y){return (area.top+area.bottom)/2+int(std::round((y-camY)*scale()));}
inline bool spatial=false;
inline POINT hit{};
inline int worldX(POINT pt){if(spatial)return hit.x;return int(std::round((pt.x-(area.left+area.right)/2)/scale()+camX));}
inline int worldY(POINT pt){if(spatial)return hit.y;return int(std::round((pt.y-(area.top+area.bottom)/2)/scale()+camY));}
inline bool wideTools(){return panelWidth>=1234&&!compact;}
inline bool hasCatalog(){return three&&(pageIndex==Seats||pageIndex==Galley||pageIndex==Aft);}
inline void layoutArea(){
    area=wideTools()?RECT{22,116,panelWidth-22,panelHeight-198}:RECT{22,151,panelWidth-22,panelHeight-267};
    if(hasCatalog())area.left+=wideTools()?125:99;
}
inline void resetView(){
    zoom=1;camX=-25;camY=0;
    layoutArea();
    if(deck==1){camX=400;zoom=2.1f;}
    if(deck==2){camX=0;zoom=studio?.49f:.69f;}
}
inline void shiftMap(float dx,float dy){
    const float k=std::max(.0001f,scale());
    const float reach=deck==2?1030.f:200.f;
    const float margin=std::max(0.f,(float(area.bottom-area.top)*.5f-85.f)/k);
    camX=std::clamp(camX+dx/k,-1300.f,1250.f);
    camY=std::clamp(camY+dy/k,-reach-margin,reach+margin);
    if(deck!=2&&zoom<=1.f)camY=std::clamp(camY,-200.f,200.f);
}
inline void zoomAt(float factor,POINT pt){
    float k=scale();
    float minimum=deck==2?(studio?.49f:.69f):1.f;
    float next=std::clamp(zoom*factor,minimum,8.f);
    if(next==zoom)return;
    if(next==minimum&&deck!=1){resetView();refresh();return;}
    zoom=next;
    float dx=pt.x-(area.left+area.right)*.5f,dy=pt.y-(area.top+area.bottom)*.5f;
    float move=scale()/k-1.f;
    shiftMap(dx*move,dy*move);refresh();
}
inline void expandMap(bool enable){
    studio=enable;if(enable)cover();else reveal();
    arrange();
    if(three)changeView(true);
    refresh();
}
inline Object servicePosition(int n,POINT pt){
    int x=std::clamp(5*int(std::round(worldX(pt)/5.)),-1136,990);
    int y=std::clamp(5*int(std::round(worldY(pt)/5.)),-185,185);
    Object o=originals()[n];o.x=x;o.y=y;
    const auto& stock=model.fixtures[n];
    o.yaw=stock.yaw;
    if(grab==50+n){o.pitch=stock.pitch;o.roll=stock.roll;}
    if(deck){
        o.y=5*int(std::round(worldY(pt)/5.));
        o.z=surfaceZ(deck,o.y);
        if(grab==50+n)o.z+=stock.z-surfaceZ(deck,stock.y);
        return o;
    }
    if(n==0||n==2){
        const bool counter=x>=816&&x<=986&&y>=121;
        if(counter){o.x=std::clamp(x,825,976);o.y=153;}
        o.z=counter?95:0;
    }
    if(n==3){o.y=y<0?-185:185;o.yaw=y<0?90:270;}
    if(n==17){o.y=0;o.x=std::clamp(x,-340,630);}
    if(n>=7&&n<=16){o.x=std::clamp(x,-300,650);o.y=n%2?-132:132;}
    return o;
}
inline bool forceAdd(){return !erase&&GetKeyState(VK_CONTROL)<0;}
inline bool serviceFits(int n,const Object& o,POINT pt,int skip=-1,bool fixedPoint=false,bool allowOverlap=false,bool addition=false){
    if(itemLayer(o)!=deck||!validItemLocation(o)||(deck&&(n==3||n==6))||!mount(n,o)||(!fixedPoint&&(std::abs(worldX(pt)-o.x)>55||std::abs(worldY(pt)-o.y)>70)))return false;
    if(n==17)return true;
    if(n>=7&&n<18){
        for(int i=7;i<=16;++i)if(n!=i&&model.fixtures[i].y==o.y&&std::abs(model.fixtures[i].x-o.x)<32)return false;
        return true;
    }
    if(n==3){
        if(!wallSlot(o))return false;
        for(int i=0;i<int(model.extras.size());++i){
            const auto& v=model.extras[i];
            if(i!=skip&&v.kind==15&&v.y==o.y&&std::abs(o.x-v.x)<28)return false;
        }
        return true;
    }
    if(allowOverlap)return true;
    auto [w,h]=fixtureSize(n,o.yaw,o.kind);
    const auto body=serviceShape(o,n);
    if(!deck&&(std::abs(o.y)+h/2>197||crossesPartition(o,w,h)))return false;
    int index=-1;
    for(auto& extra:model.extras){
        if(++index==skip||itemLayer(extra)!=deck)continue;
        if(body.hits(serviceShape(extra,fixtureIndex(extra.kind))))return false;
    }
    const bool onCounter=!deck&&o.x>=815&&o.x<=980&&o.y>=120&&o.z>=95;
    const bool inLavatory=!deck&&o.z>=51&&std::abs(o.x-model.toilet.x)<=10&&std::abs(o.y-model.toilet.y)<=10;
    if(!onCounter&&!inLavatory&&!deck&&!body.clearArea())return false;
    for(const auto& a:model.seats)if(layerOf(a)==deck&&body.hits(seatShape(a)))return false;
    for(const auto& q:model.cargo)if(itemLayer(q)==deck&&body.hits(cargoShape(q)))return false;
    for(int i:{0,1,2,4,5,6,18})if((addition||i!=n)&&fixturePresent(model,i)){
        const auto& t=model.fixtures[i];
        if(itemLayer(t)==deck&&body.hits(serviceShape(t,i)))return false;
    }
    return true;
}
inline bool fridgeAtLever(){
    const auto& o=model.fixtures[1];
    return model.fridge&&Footprint{double(o.x),double(o.y),32,34.5,o.yaw*degreesToRadians}.hits({-760,-157,26,30,0});
}

inline bool allowed(Object o,POINT pt,int moving=-1,bool automatic=false){
    if(!automatic&&((std::abs(worldX(pt)-o.x)>55&&std::abs(worldX(pt)-seatX(o))>46)||std::abs(worldY(pt)-o.y)>52))return false;
    if(moving>=0&&moving<int(model.seats.size())){
        auto list=model.seats;list.erase(list.begin()+moving);
        return fits(o,list);
    }
    return fits(o,model.seats);
}
inline const wchar_t* fixtureName(int i){
    if(i==18)return tr(L"Grill",L"烧烤炉");
    const wchar_t* names[]={tr(L"Coffee maker",L"咖啡机"),tr(L"Fridge",L"冰箱"),tr(L"Microwave",L"微波炉"),tr(L"Sick bags",L"呕吐袋"),tr(L"Bin",L"垃圾桶"),tr(L"Bin",L"垃圾桶"),tr(L"Trolley",L"餐车"),tr(L"O₂ mask",L"氧气面罩"),tr(L"Monitor",L"监视屏")};
    return names[i==17?8:std::min(i,7)];
}

// IDs match drag targets. Keep the selected layer on a drag and advance
// only when a second click is released at the same spot.
inline int nextLayer=-1;
inline POINT lastPick{-10000,-10000};
inline int serviceHit(int x,int y,bool includeStock,int after=-1,int margin=0,int* next=nullptr){
    std::vector<std::pair<double,int>> hits;
    auto add=[&](const Object& o,int n,int id){
        if(itemLayer(o)!=deck)return;
        auto [a,b]=fixtureSize(n,0,o.kind);
        if(containsFootprint(o,a,b,x,y,o.kind==15?4:margin))
            hits.emplace_back(serviceShape(o,n).high,id);
    };
    for(int j=0;j<int(model.extras.size());++j){
        const auto& o=model.extras[j];add(o,fixtureIndex(o.kind),100+j);
    }
    if(includeStock)for(int i:{0,1,2,3,4,5,18})
        if(fixturePresent(model,i))add(model.fixtures[i],i,50+i);
    if(hits.empty())return -1;
    std::sort(hits.rbegin(),hits.rend());
    for(size_t j=0;j<hits.size();++j)
        if(hits[j].second==after){
            if(next)*next=hits[(j+1)%hits.size()].second;
            return after;
        }
    return hits.front().second;
}
inline int findExtra(int x,int y){
    int id=serviceHit(x,y,false);
    return id<100?-1:id-100;
}
inline void selectService(int id){
    chosenCargo=-1;
    if(id>=100){
        chosenExtra=id-100;
        const auto& o=model.extras[chosenExtra];
        extraKind=o.kind;angle=o.yaw;
        if(o.kind!=22)fixture=fixtureIndex(o.kind);
    }else{
        chosenExtra=-1;fixture=id-50;extraKind=0;angle=model.fixtures[fixture].yaw;
    }
    message.clear();refresh();
}
inline bool pickService(POINT pt){
    int current=chosenExtra>=0?100+chosenExtra:!extraKind?50+fixture:-1;
    if(preview::moved(lastPick,pt))current=-1;
    int id=serviceHit(worldX(pt),worldY(pt),true,current,0,&nextLayer);
    if(id<0)return false;
    grab=id;selectService(id);return true;
}
inline bool cargoClear(const Object& o){
    auto footprint=cargoShape(o);
    if(itemLayer(o)!=deck||!equipmentFree(model,footprint,deck))return false;
    for(const auto& seat:model.seats)
        if(layerOf(seat)==deck&&footprint.hits(seatShape(seat)))return false;
    return true;
}
