#pragma once
inline bool boxMode=false,boxing=false,translating=false,moveOK=false;
inline POINT selectionStart{},selectionEnd{};
inline std::vector<int> selection;
inline int deltaX=0,deltaY=0;
inline bool selectedRow(int i){
    return std::find(selection.begin(),selection.end(),i)!=selection.end();
}
inline void resetSelection(bool off=true){
    lockerSelected=false;
    bool capture=boxing||translating;
    boxing=translating=moveOK=false;
    deltaX=deltaY=0;selection.clear();
    if(off)boxMode=false;
    if(capture&&GetCapture()==panel)ReleaseCapture();
}
inline RECT selectionRect(){
    return {std::min(selectionStart.x,selectionEnd.x),std::min(selectionStart.y,selectionEnd.y),
            std::max(selectionStart.x,selectionEnd.x)+1,std::max(selectionStart.y,selectionEnd.y)+1};
}
inline bool checkTranslation(int dx,int dy,Plan* result=nullptr,int dz=0){
    if(selection.empty()||!validFile)return false;
    std::vector<Object> others;
    others.reserve(model.seats.size());
    for(int j=0;j<int(model.seats.size());++j)if(!selectedRow(j))others.push_back(model.seats[j]);
    for(auto i:selection){
        if(i<0||i>=int(model.seats.size()))return false;
        auto v=model.seats[i];
        if(layerOf(v)!=deck)return false;
        int height=v.z-level(v);
        v.x+=dx;v.y+=dy;
        if(layerOf(v)!=deck)return false;
        v.z=level(v)+height+dz;
        if(!fits(v,others))return false;
        if(result)result->seats[i]=v;
        others.push_back(v);
    }
    return true;
}
inline void translateSelection(int dx,int dy,int dz=0){
    if(!dx&&!dy&&!dz)return;
    Plan prior=model,trial=model;
    if(!checkTranslation(dx,dy,&trial,dz)){
        message=tr(L"Outside the current layer.",L"超出当前图层范围，座椅保留原位。");refresh();return;
    }
    model=std::move(trial);model.custom=true;savePlan(prior);
}
inline void startSelection(POINT pt){
    message.clear();
    int idx=under(pt);
    if(idx>=0){
        auto seat=center(model.seats[idx]);
        if(!containsFootprint(seat,.75*seat.scalePercent,.62*seat.scalePercent,worldX(pt),worldY(pt)))idx=-1;
    }else idx=-1;
    if(idx<0){selection.clear();boxing=true;}
    else{
        if(!selectedRow(idx))selection={idx};
        translating=true;
    }
    selectionStart=selectionEnd=pt;
    chosen=-1;deltaX=deltaY=0;moveOK=true;
    SetCapture(panel);refresh();
}
inline void trackSelection(POINT pt){
    selectionEnd=pt;
    if(translating){
        deltaX=int(std::round((pt.x-selectionStart.x)/scale()));
        deltaY=int(std::round((pt.y-selectionStart.y)/scale()));
        moveOK=checkTranslation(deltaX,deltaY);
    }else if(boxing){
        auto r=selectionRect();selection.clear();
        for(int i=0;i<int(model.seats.size());++i){
            auto o=model.seats[i];if(layerOf(o)!=deck)continue;
            o=center(o);
            if(in(r,{px(o.x),py(o.y)}))selection.push_back(i);
        }
    }
    refresh();
}
inline void endSelection(POINT pt,bool commit){
    if(commit)trackSelection(pt);
    const bool move=commit&&translating;
    boxing=translating=false;
    if(GetCapture()==panel)ReleaseCapture();
    if(move)translateSelection(deltaX,deltaY);
    if(!commit)selection.clear();
    deltaX=deltaY=0;refresh();
}
inline void deleteSelection(){
    if(!validFile||selection.empty())return;
    Plan prior=model;
    for(int i=int(model.seats.size())-1;i>=0;--i)
        if(selectedRow(i))model.seats.erase(model.seats.begin()+i);
    model.custom=true;resetSelection(false);chosen=-1;savePlan(prior);
}
inline int axisField=0;
inline RECT positionBoxes[3]{};
inline Object* activeObject(){
    if(pageIndex==Seats){
        const int i=boxMode?(selection.empty()?-1:selection.front()):chosen;
        if(i>=0&&i<int(model.seats.size()))return &model.seats[i];
        return nullptr;
    }
    if(pageIndex!=Galley&&pageIndex!=Aft)return nullptr;
    if(chosenExtra>=0&&chosenExtra<int(model.extras.size()))return itemLayer(model.extras[chosenExtra])==deck?&model.extras[chosenExtra]:nullptr;
    if(pageIndex==Aft){
        if(chosenCargo>=3&&chosenCargo<int(model.cargo.size()))return itemLayer(model.cargo[chosenCargo])==deck?&model.cargo[chosenCargo]:nullptr;
        return nullptr;
    }
    if(extraKind||!fixturePresent(model,fixture))return nullptr;
    return itemLayer(model.fixtures[fixture])==deck?&model.fixtures[fixture]:nullptr;
}
inline bool elevationAllowed(const Object& o){
    return pageIndex==Seats||(o.kind!=15&&o.kind!=35);
}
// UI centimetres start at the aft edge and the lower outline of the drawing.
// Native station anchors stay in aircraft space for compatibility with saved layouts.
inline int yOrigin(){return deck==2?1030:208;}
inline bool primarySelected(){return pageIndex==Seats&&!boxMode&&chosen<=-2&&chosen>=-3;}
inline Object* positionTarget(){
    if(primarySelected())return &model.cockpit[-2-chosen];
    if(pageIndex==Seats&&!boxMode&&chosen>=0&&chosen<int(model.seats.size()))return &model.seats[chosen];
    return activeObject();
}
inline int selectedCoordinate(int axis){
    auto* p=positionTarget();
    if(!p){
        if(!three&&in(area,cursor)){
            if(axis==1)return worldX(cursor)+1350;
            if(axis==2)return yOrigin()-worldY(cursor);
            return pageIndex==Seats?(deck==1?316:seatLevel(worldX(cursor),worldY(cursor)))+rise:surfaceZ(deck,worldY(cursor));
        }
        return axis==3&&deck==1?316:0;
    }
    auto v=pageIndex==Seats&&!primarySelected()?center(*p):*p;
    if(primarySelected())v.x+=int(std::round(.31632*p->scalePercent*p->forwardSign()));
    if(axis==1)return v.x+deltaX+1350;
    if(axis==2)return yOrigin()-v.y-deltaY;
    return v.z+(pageIndex==Seats&&!primarySelected()&&p->kind!=18?20:0);
}
inline bool validTransform(){
    auto* obj=activeObject();
    if(!obj)return false;
    auto& o=*obj;
    if(pageIndex==Seats){
        if(chosen<0||chosen>=int(model.seats.size())||layerOf(o)!=deck)return false;
        return allowed(o,{},chosen,true);
    }
    if(!validItemLocation(o)||itemLayer(o)!=deck)return false;
    if(chosenExtra>=0)return extraFits(o,{},chosenExtra,true,true);
    if(pageIndex==Aft){
        if(o.pitch||o.roll)for(const auto& v:model.stores)if(v.rack==chosenCargo+1)return false;
        return true;
    }
    return serviceFits(fixture,o,{},-1,true,true);
}
inline void markTransform(){
    if(pageIndex==Aft&&chosenExtra<0)model.cargoEdited=true;
    if(pageIndex==Galley&&chosenExtra<0)model.moved[fixture]=true;
    model.custom=true;
}
inline void setCoordinate(int axis,int value){
    auto* o=positionTarget();if(!o)return;
    int delta=value-selectedCoordinate(axis);
    if(axis==2)delta=-delta;
    if(primarySelected()){
        if(axis!=1)return;
        Plan prior=model;o->x=std::clamp(o->x+delta,1133,1165);model.custom=true;
        savePlan(prior);return;
    }
    if(!delta)return;
    if(boxMode){translateSelection(axis==1?delta:0,axis==2?delta:0,axis==3?delta:0);return;}
    auto prior=model;
    if(axis==1)o->x+=delta;
    if(axis==2)o->y+=delta;
    if(axis==3&&elevationAllowed(*o))o->z+=delta;
    if(o->kind==15&&axis==2){
        o->y=o->y<0?-185:185;o->yaw=o->y<0?90:270;
    }
    if(!validTransform()){
        model=prior;message=tr(L"Position unavailable.",L"该位置无法放置。");refresh();return;
    }
    markTransform();savePlan(prior);
    
}
inline void coordinateBar(HDC dc,int x,int y,int width){
    auto o=positionTarget();
    const int gap=9,w=(width-2*gap)/3;
    const COLORREF accents[]={RGB(194,63,51),RGB(0,122,89),RGB(0,102,211)};
    bool live=!three&&in(area,cursor)&&!handTool&&!spacePan&&!panning;
    for(int i=0;i<3;++i){
        int left=x+i*(w+gap);
        bool edit=o&&validFile&&(primarySelected()?i==0:
            (i!=2||elevationAllowed(*o)));
        RECT cell{left,y,left+w,y+34};
        bool hot=edit&&in(cell,cursor);
        if(edit)targets.push_back({cell,PositionX+i});
        positionBoxes[i]={left+29,y+3,left+w-29,y+31};
        rect(dc,left,y,w,34,9,edit?paper:RGB(235,240,247),hot||axisField==i+1?blue:line);
        label(dc,wstring(1,L"XYZ"[i]),bold,accents[i],left+5,y,27,34,DT_CENTER);
        if(axisField!=i+1)label(dc,to_wstring(selectedCoordinate(i+1)),bold,edit?ink:live?slate:note,left+29,y,w-58,34,DT_CENTER);
        label(dc,L"cm",detail,note,left+w-31,y,28,34,DT_CENTER);
    }
}
