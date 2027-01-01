#pragma once
// The hover outline and the eraser share one hit test, regardless of the active brush.
enum class Part {None,Seat,Extra,Stock,Cargo,Meal,Bin,Fixed};
struct Pick {
    Part part=Part::None;
    int index=-1;
    Object pose{};
    int w=0,h=0;
    bool removable()const{return part!=Part::Fixed&&part!=Part::None;}
};
inline bool lockerHit(POINT pt){
    int x=worldX(pt),y=worldY(pt);
    if(x< -693||x> -437||y< -190||y> -110)return false;
    if(findExtra(x,y)>=0)return false;
    for(int i:{0,1,2,3,4,5,18}){
        if(!fixturePresent(model,i)||itemLayer(model.fixtures[i])!=deck)continue;
        auto [w,h]=fixtureSize(i,0);
        if(containsFootprint(model.fixtures[i],w,h,x,y))return false;
    }
    return true;
}
inline Pick objectAt(POINT pt){
    if(three||!in(area,pt)||toolOpen)return {};
    const int x=worldX(pt),y=worldY(pt);
    auto match=[&](Object o,int w,int h){return containsFootprint(o,w,h,x,y,1);};
    if(deck==0){
        if(lockerHit(pt))return {Part::Fixed,-2,{-565,-150},256,80};
        if(pageIndex==Bins)for(int n=0;n<18;++n){
            Object o{overhead[n%9],n>=9?-79:79,0,0};
            if(match(o,96,96)&&(model.bins[n]>=0||(painting&&erase&&stroke.bins[n]>=0)))
                return {model.bins[n]>=0?Part::Bin:Part::Fixed,n,o,96,96};
        }
    }
    if(pageIndex==Pantry)for(int i=0;i<int(model.stores.size());++i){
        auto o=mealRack(model,model.stores[i]);
        if(o&&itemLayer(*o)==deck&&match(*o,168,80))return {Part::Meal,i,*o,168,80};
    }
    if(pageIndex==Pantry){
        for(const auto& o:model.cargo)if(o.kind==1&&itemLayer(o)==deck&&match(o,168,80))
            return {Part::Fixed,-1,o,168,80};
        return {};
    }
    {
        int id=serviceHit(x,y,true,-1,1);
        if(id>=0){
            bool added=id>=100;
            int i=id-(added?100:50);
            auto o=added?model.extras[i]:model.fixtures[i];
            auto [a,b]=fixtureSize(added?fixtureIndex(o.kind):i,0,o.kind);
            return {added?Part::Extra:Part::Stock,i,o,a,b};
        }
    }
    for(int i=0;i<int(model.seats.size());++i){
        auto o=center(model.seats[i]);if(layerOf(o)!=deck)continue;
        int w=int(.75*o.scalePercent),h=int(.62*o.scalePercent);
        if(match(o,w,h))return {Part::Seat,i,o,w,h};
    }
    {
        for(int i=0;i<int(model.cargo.size());++i){
            auto o=model.cargo[i];auto local=o;local.yaw=0;auto [a,b]=extents(local);
            if(itemLayer(o)==deck&&match(o,2*a,2*b))return {i<3||pageIndex==Pantry?Part::Fixed:Part::Cargo,i,o,2*a,2*b};
        }
        if(deck)return {};
        for(auto o:model.cockpit){
            o.x+=int(.31632*o.scalePercent*o.forwardSign());
            if(match(o,78,78))return {Part::Fixed,0,o,78,78};
        }
        if(match(model.toilet,75,62))return {Part::Fixed,0,model.toilet,75,62};
    }
    return {};
}
inline bool removePart(Pick p){
    int i=p.index;
    if(!p.removable()||i<0)return false;
    switch(p.part){
        case Part::Seat:model.seats.erase(model.seats.begin()+i);break;
        case Part::Stock:
            if(!fixtureFlag(i)||!fixturePresent(model,i))return false;
            model.fixtures[i].flip=0;model.fixtures[i].hidden=false;model.*fixtureFlag(i)=false;break;
        case Part::Extra:model.extras.erase(model.extras.begin()+i);break;
        case Part::Cargo:removeCargo(model,i);break;
        case Part::Meal:model.stores.erase(model.stores.begin()+i);break;
        case Part::Bin:model.bins[i]=-1;break;
        default:return false;
    }
    selectedBin=selectedMeal=chosen=chosenCargo=chosenExtra=-1;
    resetSelection(false);model.custom=true;message.clear();
    return true;
}
inline POINT sweepFrom{};
inline void sweepTo(POINT pt){
    int dx=pt.x-sweepFrom.x,dy=pt.y-sweepFrom.y;
    int steps=std::clamp(int(std::ceil(std::max(std::abs(dx),std::abs(dy))/std::max(1.f,scale()*6))),1,2048);
    for(int n=1;n<=steps;++n){
        POINT v{sweepFrom.x+dx*n/steps,sweepFrom.y+dy*n/steps};
        if(pick(v))continue;
        auto obj=objectAt(v);
        if(obj.part==Part::Fixed&&dx==0&&dy==0)message=tr(L"Fixed part",L"固定部件，无法删除");
        removePart(obj);
    }
    sweepFrom=pt;refresh();
}
inline Pick selectedPart(){
    if(pageIndex==Seats&&chosen>=0&&chosen<int(model.seats.size()))return {Part::Seat,chosen};
    if(pageIndex==Bins&&selectedBin>=0&&model.bins[selectedBin]>=0)return {Part::Bin,selectedBin};
    if(pageIndex==Pantry&&selectedMeal>=0&&selectedMeal<int(model.stores.size()))return {Part::Meal,selectedMeal};
    if((pageIndex==Aft||pageIndex==Galley)&&chosenExtra>=0&&chosenExtra<int(model.extras.size()))return {Part::Extra,chosenExtra};
    if(pageIndex==Aft&&chosenCargo>=3&&chosenCargo<int(model.cargo.size()))return {Part::Cargo,chosenCargo};
    if(pageIndex==Galley&&!extraKind&&fixtureFlag(fixture)&&activeObject())return {Part::Stock,fixture};
    return {};
}
// A short right click uses the frontmost rendered object. Never fall back
// to the previous selection or a hidden footprint behind that object.
inline void eraseVisible(unsigned tag){
    if(!three||!validFile)return;
    Pick pick{};
    if(pageIndex==Pantry){
        if(tag>=180&&tag<180+model.cargo.size())
            for(int j=0;j<int(model.stores.size());++j)
                if(rackNumber(model.stores[j])==int(tag)-179)pick={Part::Meal,j};
    }else if(tag>=1&&tag<=model.seats.size())pick={Part::Seat,int(tag)-1};
    else if(tag>=preview::extraTag&&tag<preview::extraTag+model.extras.size())pick={Part::Extra,int(tag-preview::extraTag)};
    else if(tag>=183&&tag<180+model.cargo.size())pick={Part::Cargo,int(tag)-180};
    else if(tag>=128&&tag<128+model.fixtures.size()&&fixtureFlag(int(tag)-128))pick={Part::Stock,int(tag)-128};
    else if(tag>=200&&tag<218&&model.bins[tag-200]>=0)pick={Part::Bin,int(tag)-200};
    if(!pick.removable())return;
    Plan prior=model;
    if(removePart(pick)){
        if(pageIndex==Galley)extraKind=paintKind(fixture);
        if(pageIndex==Seats){seatPercent=100;rise=0;}
        savePlan(prior);
    }
}
inline void deleteCurrent(){
    if(!validFile)return;
    auto p=selectedPart();Plan prior=model;
    if(removePart(p)){
        if(p.part==Part::Stock)extraKind=paintKind(fixture);
        if(p.part==Part::Seat){seatPercent=100;rise=0;}
        savePlan(prior);
    }
}
