#pragma once
// Called synchronously by the host during a rack update on the game thread.
// The game's item tick reapplies the stored closet transform every frame.
namespace rackpose {
struct Quat { double x,y,z,w; };

inline bool update(uintptr_t actor,uintptr_t prototype,int slot,int yaw,double heading) noexcept {
    if(!gameui::supported() || !bridge.prop || !actor || !prototype || actor==prototype ||
       (actor|prototype)&7 || !std::isfinite(heading) || std::abs(heading)>360.0 ||
       (yaw!=0 && yaw!=90 && yaw!=180 && yaw!=270) ||
       !((slot>=0 && slot<=13) || (slot>=100 && slot<=117)))return false;
    __try {
        auto* item=reinterpret_cast<unsigned char*>(actor);
        auto* cdo=reinterpret_cast<const unsigned char*>(prototype);
        // Match the exact native TJItem class, never a derived or unrelated object.
        const auto vtable=*reinterpret_cast<const uintptr_t*>(cdo);
        if(vtable<reinterpret_cast<uintptr_t>(gameui::base) ||
           vtable-reinterpret_cast<uintptr_t>(gameui::base)>=0xa6e2000 ||
           *reinterpret_cast<const uintptr_t*>(item)!=vtable ||
           !bridge.prop(item,L"ClosetSlot") || !bridge.prop(item,L"Holder") ||
           *reinterpret_cast<const uintptr_t*>(item+0x2e8)!=0 ||
           *reinterpret_cast<const int*>(item+0x2f8)!=slot)return false;
        Quat q{};
        std::memcpy(&q,item+0x460,sizeof(q));
        const double norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
        if(!std::isfinite(norm) || std::abs(norm-1.0)>0.001)return false;
        // Compose a world-up turn with the original quaternion, keeping the game's
        // item-specific tilt, position and scale. Reapplying the same pose is idempotent.
        constexpr double radians=3.14159265358979323846/180.0;
        const double current=std::atan2(2.0*(q.w*q.z+q.x*q.y),norm-2.0*(q.y*q.y+q.z*q.z));
        const double angle=((heading+yaw)*radians-current)*0.5;
        const double s=std::sin(angle)/std::sqrt(norm),c=std::cos(angle)/std::sqrt(norm);
        const Quat result{c*q.x-s*q.y,c*q.y+s*q.x,c*q.z+s*q.w,c*q.w-s*q.z};
        std::memcpy(item+0x460,&result,sizeof(result));
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
}

inline int setRackPose(const std::string& spec){
    if(spec.empty()||spec.size()>96)return 0;
    std::istringstream input(spec);
    uintptr_t actor=0,prototype=0;
    int slot=0,yaw=0;
    double heading=0;
    if(!(input>>std::hex>>actor>>prototype>>std::dec>>slot>>yaw>>heading) || !(input>>std::ws).eof())return 0;
    return rackpose::update(actor,prototype,slot,yaw,heading)?1:0;
}
