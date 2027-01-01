#pragma once
inline int serviceOriginal(){
    if(extraKind!=17)return fixture;
    // Restore stock bins on the current deck one at a time, even after a restart.
    for(int i:{4,5})if(!fixturePresent(model,i)&&itemLayer(model.fixtures[i])==deck)return i;
    if(itemLayer(model.fixtures[fixture])==deck)return fixture;
    return fixture==5?4:5;
}
inline void serviceControls(HDC dc,int b,int y){
    int original=serviceOriginal();
    if(extraKind!=22&&extraKind!=35&&(original!=3||!model.sickBags)&&itemLayer(model.fixtures[original])==deck){
        bool active=fixturePresent(model,original);
        if(active)button(dc,SeeItem,b,y,105,33,tr(L"Inspect",L"近看原件"));
        else button(dc,Disable,b,y,105,33,tr(L"Restore",L"恢复原件"));

    }

}
inline void serviceAction(int id){
    chosenExtra=chosenCargo=-1;
    if(id==Disable&&extraKind==17)fixture=serviceOriginal();
    if(id==Disable&&extraKind!=22&&!fixturePresent(model,fixture)){
        Plan prior=model;model.custom=true;
        if(fixture==3){
            const auto& pos=model.fixtures[3];
            for(const auto& item:model.extras)if(item.kind==15&&item.y==pos.y&&std::abs(item.x-pos.x)<28){
                model=prior;message=tr(L"Move the other dispenser first.",L"请先移开此处的呕吐袋。");refresh();return;
            }
        }
        model.*fixtureFlag(fixture)=true;
        savePlan(prior);
    }else if(id==ExtraWC){
        extraKind=22;angle=0;message.clear();
    }
    refresh();
}
inline bool extraFits(const Object& o,POINT pt,int skip,bool fixedPoint=false,bool allowOverlap=false){
    int n=fixtureIndex(o.kind);
    if(o.kind==22&&(o.pitch||o.roll||o.z<0||o.z>157))return false;
    if(!serviceFits(n,o,pt,skip,fixedPoint,allowOverlap,true))return false;
    if(n==3){
        const auto& stock=model.fixtures[3];
        return !model.sickBags||o.y!=stock.y||std::abs(stock.x-o.x)>=28;
    }
    return true;
}
inline Object extraPosition(int n,POINT pt){
    const auto& list=model.extras;
    auto o=servicePosition(n,pt);o.kind=extraKind;if(n!=3)o.yaw=angle;
    o.flip=grab>=100&&grab-100<int(list.size())?list[grab-100].flip:nextFlip;
    if(grab>=100&&grab-100<int(list.size()))o.hidden=list[grab-100].hidden;
    if(grab>=100&&grab-100<int(list.size())&&n!=3){
        const auto& prior=list[grab-100];o.pitch=prior.pitch;o.roll=prior.roll;o.canSit=prior.canSit;
        if(deck)o.z+=prior.z-surfaceZ(deck,prior.y);
        else if(prior.z!=((n==0||n==2)?95:0))o.z=prior.z;
    }
    return o;
}
inline StackResult stackCandidate(POINT pt,Object& o){
    int x=worldX(pt),y=worldY(pt);
    if(x< -1136||x>990||std::abs(y)>187)return StackResult::Blocked;
    int n=fixtureIndex(extraKind);
    o=servicePosition(n,pt);o.kind=extraKind;o.yaw=angle;
    auto result=stackPosition(model,o);
    if(result==StackResult::Added||result==StackResult::Floor){
        if(!extraFits(o,{},-1,true))return StackResult::Blocked;
    }
    return result;
}
inline void placeStack(POINT pt){
    Object o;
    auto result=stackCandidate(pt,o);
    grab=nextLayer=-1;
    if(!roomFor(model,extraKind))message=tr(L"16 fixtures max",L"设施已满");
    else if(result==StackResult::TooHigh)message=tr(L"Too high",L"超出舱顶");
    else if(result==StackResult::Blocked)message=tr(L"No room",L"空间不足");
    else{
        o.flip=nextFlip;nextFlip=0;
        model.extras.push_back(o);model.custom=true;
        chosenCargo=-1;chosenExtra=int(model.extras.size())-1;
        message.clear();
    }
    refresh();
}
inline bool extraStamp(POINT pt,bool first){
    auto& list=model.extras;
    int j=findExtra(worldX(pt),worldY(pt));
    if(j>=0&&grab<100&&!forceAdd()){
        if(!first)return true;message.clear();
        if(erase||brush==3){list.erase(list.begin()+j);chosenExtra=-1;model.custom=true;}
        else if(first){
            nextFlip=0;extraKind=list[j].kind;if(extraKind!=22)fixture=fixtureIndex(extraKind);angle=list[j].yaw;grab=j+100;
            if(pageIndex==Aft)brush=2;
            chosenCargo=-1;chosenExtra=j;
        }
        refresh();return true;
    }
    if(!extraKind||erase)return false;
    if(!first&&grab<100)return true;
    if(grab<100&&!roomFor(model,extraKind)){message=extraKind==15?tr(L"12 extra dispensers per plane.",L"每架飞机最多新增 12 个呕吐袋。"):tr(L"16 extra fixtures per plane.",L"最多额外添加 16 件设施。");refresh();return true;}
    int n=fixtureIndex(extraKind);
    auto o=extraPosition(n,pt);
    bool ok=extraFits(o,pt,grab-100,false,true);
    if(!ok){message=n==3?tr(L"Use a clear wall, away from doors and windows.",L"请贴墙放置，避开舱门、舷窗和其他分配器。"):tr(L"Keep clear of items and doors.",L"请避开已有物件、隔板和开关。");refresh();return true;}
    if(grab>=100)list[grab-100]=o;else{list.push_back(o);nextFlip=0;}
    angle=o.yaw;chosenCargo=-1;chosenExtra=grab>=100?grab-100:int(list.size())-1;
    if(first&&painting)grab=chosenExtra+100;
    model.custom=true;message.clear();refresh();return true;
}
