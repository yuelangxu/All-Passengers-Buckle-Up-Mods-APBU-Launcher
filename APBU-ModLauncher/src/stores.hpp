#pragma once
inline void storeFood(POINT pt){
    int x=worldX(pt),y=worldY(pt);
    for(int n=0;n<int(model.cargo.size());++n){
        const auto& rack=model.cargo[n];
        if(rack.kind!=1||itemLayer(rack)!=deck||!containsFootprint(rack,168,80,x,y))continue;
        if(rack.pitch||rack.roll){
            message=tr(L"Level the rack before stocking it.",L"请先将货架调平，再配餐。");refresh();return;
        }
        auto& list=model.stores;
        auto i=std::find_if(list.begin(),list.end(),[&](auto& v){return rackNumber(v)==n+1;});
        if(erase){
            if(i==list.end())return;
            list.erase(i);selectedMeal=-1;
        }else if(i!=list.end()){
            i->mode=foodMode;selectedMeal=int(i-list.begin());
        }else{
            selectedMeal=int(list.size());
            if(n<2)list.push_back({2,rack.x,rack.y,0,foodMode});
            else list.push_back({0,0,0,0,foodMode,n+1});
        }
        model.custom=true;message.clear();refresh();return;
    }
    message=tr(L"Choose a cargo rack on this layer.",L"请点击本层的货架。");refresh();
}
