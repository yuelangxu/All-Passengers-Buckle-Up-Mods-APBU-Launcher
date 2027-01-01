#pragma once
// Stock fixtures are indexed by station role, independent of spawn order.
inline std::array<Object,19> originals(){
    std::array<Object,19> a{{
        {950,152,11,270},{770,157,12,270},{866,154,14,270},{965,-185,15,90},
        {752,-150,17,90},{-392,-158,17,90},{968,-148,0,90}
    }};
    for(int i=7;i<17;++i)a[i]={618-210*((i-7)/2),i%2?-132:132,0,0};
    a[0].z=a[2].z=95;a[3].z=125;
    a[17]={705,0,0,180};a[18]={-830,148,28,270};return a;
}
inline bool mount(int i,const Object& o){
    if(o.x < -1136||o.x>990||o.y < -895||o.y>895||!facing(o.yaw))return false;
    if(i>=6&&i!=18&&std::abs(o.y)>185)return false;
    if(i==3)return (o.y==-185&&o.yaw==90)||(o.y==185&&o.yaw==270);
    if(i==17)return o.y==0&&o.yaw==180;
    if(i==18)return true;
    if(i>=7)return o.x>=-300&&o.x<=650&&o.y==(i%2?-132:132)&&o.yaw==0;
    return true;
}
inline std::pair<int,int> fixtureSize(int n,double angle,int kind=0){
    if(kind==22)return projectedBox(69,49,angle);
    if(n==18)return {68,68};
    static constexpr int w[]={32,64,40,10,45,45,90}, h[]={35,69,53,27,45,45,52};
    int x=n<7?w[n]:n==17?59:18,y=n<7?h[n]:n==17?59:17;
    return projectedBox(x,y,angle);
}
inline Object center(Object o){
    if(o.kind!=18){
        o.x+=int(std::round(o.scalePercent*.3*o.forwardSign()*std::cos(o.yaw*degreesToRadians)));
        o.y+=int(std::round(o.scalePercent*.3*o.forwardSign()*std::sin(o.yaw*degreesToRadians)));
    }
    return o;
}

inline int fixtureIndex(int kind){return kind==11?0:kind==17?4:kind==12?1:kind==14?2:kind==28?18:kind==15?3:6;}

// Measured clear openings and paired partitions, in aircraft-local centimetres.
struct Partition { int x,edge; };
inline constexpr Partition partitions[]={{-1155,130},{-700,80},{-420,130},{720,130},{1000,45}};
inline bool crossesPartition(const Object& o,int width,int depth){
    for(const auto& wall:partitions)
        if(2*std::abs(o.x-wall.x)<width+10&&2*std::abs(o.y)+depth>2*wall.edge)return true;
    return false;
}
inline bool wallSlot(const Object& o){
    if(o.x< -1050||(o.y<0&&std::abs(o.x+760)<40))return false;
    if(!mount(3,o)||std::abs(o.x-85)<=68||(o.y<0&&std::abs(o.x-860)<=91))return false;
    if(crossesPartition(o,28,10))return false;
    if(o.x>=-718&&o.x<=-423)return false;
    for(int x:{-1000,-850,-220,-10,200,410,620})if(std::abs(o.x-x)<44)return false;
    return true;
}
