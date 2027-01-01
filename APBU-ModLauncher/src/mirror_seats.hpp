#pragma once
// Aircraft left is negative Y. Only editable seats belong to Plan::seats.
inline bool mirrorSeats(bool leftToRight){
    auto stop=[](const wchar_t* reason){
        message=reason;refresh();return false;
    };
    if(!validFile)return stop(tr(L"Invalid layout. Cannot edit.",L"布局无效，无法编辑。"));
    finishStroke();
    const int source=leftToRight?-1:1;
    std::vector<Object> copies,kept;
    int selection=chosen<0?chosen:-1;
    for(int i=0;i<int(model.seats.size());++i){
        auto o=model.seats[i];
        const int side=layerOf(o)==deck?source*o.y:0;
        if(side<0)continue;
        if(i==chosen)selection=int(kept.size());
        kept.push_back(o);
        if(side==0)continue;
        o.y=-o.y;o.roll=-o.roll;
        o.yaw=normalizeYaw(-o.yaw);
        if(o.kind==1||o.kind==2)o.kind=3-o.kind;
        copies.push_back(o);
    }
    if(copies.empty())return stop(leftToRight?
        tr(L"No seats on the left.",L"本层左侧没有可镜像的座椅。"):
        tr(L"No seats on the right.",L"本层右侧没有可镜像的座椅。"));
    if(kept.size()+copies.size()>48)
        return stop(tr(L"Mirroring would exceed 48 seats.",L"镜像后将超过 48 座。"));

    // Validate against the final layout, never against seats about to be replaced.
    bool unchanged=kept.size()+copies.size()==model.seats.size();
    for(const auto& copy:copies){
        if(!fits(copy,kept))
            return stop(tr(L"No space for a mirrored seat.",L"镜像位置空间不足。"));
        if(unchanged)unchanged=std::any_of(model.seats.begin(),model.seats.end(),[&](const Object& old){
            return old.x==copy.x&&old.y==copy.y&&old.kind==copy.kind&&old.yaw==copy.yaw&&
                old.z==copy.z&&old.pitch==copy.pitch&&old.roll==copy.roll&&old.flip==copy.flip&&old.hidden==copy.hidden&&old.scalePercent==copy.scalePercent;
        });
        kept.push_back(copy);
    }
    if(unchanged)return stop(tr(L"Already mirrored.",L"两侧座椅已对称。"));

    // One atomic file update and one undo entry for the entire operation.
    const auto prior=model;
    model.seats=std::move(kept);
    model.custom=true;
    if(!savePlan(prior))return false;
    chosen=selection;
    message=leftToRight?tr(L"Copied left to right.",L"已从左侧镜像到右侧。"):
                        tr(L"Copied right to left.",L"已从右侧镜像到左侧。");
    refresh();return true;
}
