#pragma once
// Positions are in aircraft-local centimetres, with the nose along +X.
// Yaw is clockwise viewed from above. Heights use the original actor pivot.
inline constexpr int yawDecimals=3;
inline constexpr int yawUnits=[](){
    int scale=1;
    for(int i=0;i<yawDecimals;++i)scale*=10;
    return scale;
}();
inline double normalizeYaw(double yaw){
    if(!std::isfinite(yaw))return 0;
    int units=int(std::round(std::fmod(yaw,360.)*yawUnits));
    return ((units+360*yawUnits)%(360*yawUnits))/double(yawUnits);
}
inline bool facing(double yaw){
    return std::isfinite(yaw)&&yaw>=0&&yaw<360&&std::abs(yaw-normalizeYaw(yaw))<1.e-10;
}
// Integer units avoid scientific notation, locale-specific punctuation and 360-degree output.
inline std::string yawText(double yaw){
    const int units=int(std::round(normalizeYaw(yaw)*yawUnits));
    std::string text=std::to_string(units/yawUnits);
    if(int fraction=units%yawUnits){
        text+='.';
        text+=std::to_string(yawUnits+fraction).substr(1);
        while(text.back()=='0')text.pop_back();
    }
    return text;
}
inline bool readYaw(std::istream& stream,double& out){
    std::string token;
    if(!(stream>>token))return false;
    int degrees=0,fraction=0,power=1;
    bool point=false;
    for(char digit:token){
        if(digit=='.'&&!point&&token.front()!='.'){point=true;continue;}
        if(digit<'0'||digit>'9')return false;
        if(point){
            if(power>=yawUnits)return false;
            fraction=fraction*10+(digit-'0');power*=10;
        }else{
            degrees=degrees*10+(digit-'0');
            if(degrees>=360)return false;
        }
    }
    if(point&&power==1)return false;
    out=(degrees*power+fraction)/double(power);
    return facing(out);
}
struct Object {
    int x,y,kind;
    double yaw;
    int z;
    bool hidden;
    bool canSit=true;
    int flip=0; // local Y (left/right) = 1, local X (front/back) = 2
    int scalePercent=100;
    int forwardSign() const {return (flip&2)?-1:1;}
    double pitch=0,roll=0;
    constexpr Object(int x0=0,int y0=0,int type=0,double heading=0,int height=0,bool invisible=false)
        :x(x0),y(y0),kind(type),yaw(heading),z(height),hidden(invisible){}
    constexpr Object(int x0,int y0,int type,int heading,int height=0,bool invisible=false)
        :Object(x0,y0,type,double(heading),height,invisible){}
};
inline constexpr double degreesToRadians=3.14159265358979323846/180.;
inline std::pair<int,int> projectedBox(int width,int height,double angle){
    const double c=std::abs(std::cos(angle*degreesToRadians)),s=std::abs(std::sin(angle*degreesToRadians));
    // Round outward in whole centimetres, with exact cardinal boundaries.
    return {int(std::ceil(width*c+height*s-1.e-9)),int(std::ceil(width*s+height*c-1.e-9))};
}
inline std::pair<int,int> seatSize(double angle){return projectedBox(75,62,angle);}
inline bool containsFootprint(const Object& center,double width,double height,double x,double y,double margin=0){
    const double c=std::cos(center.yaw*degreesToRadians),s=std::sin(center.yaw*degreesToRadians);
    const double dx=x-center.x,dy=y-center.y;
    return std::abs(dx*c+dy*s)<=width*.5+margin+1.e-9 && std::abs(dy*c-dx*s)<=height*.5+margin+1.e-9;
}
#include "fixtures.hpp"
struct FoodStore {int target,x,y,yaw,mode;int rack=0;};
inline constexpr std::array<int,12> toolKinds{1,2,3,4,45,46,47,49,50,51,52,53};
inline constexpr int toolLimit=11;
struct Plan {
    std::array<Object,2> cockpit{{{1153,-60,1,0},{1153,60,2,0}}};
    std::vector<Object> extras;
    bool fridge=true,microwave=true,grill=true,frontBin=true,rearBin=true;
    bool coffee=true,sickBags=true;
    std::vector<FoodStore> stores;
    std::array<Object,19> fixtures=originals();
    std::array<bool,19> moved{};
    std::vector<Object> seats,cargo;
    std::array<int,18> bins;
    Object toilet{-650,137,3,0};
    bool door=true;
    int toolYaw=0;
    std::array<int,12> counts{2,1,1,1,1,1,0,0,0,0,0,1};
    bool refill=false;
    bool custom=false,toolsEdited=false,toiletEdited=false,cargoEdited=false;
};
// Original bins share a station kind. Their layout IDs stay stable after a move.
inline bool Plan::* fixtureFlag(int index){
    switch(index){
        case 0:return &Plan::coffee;
        case 3:return &Plan::sickBags;
        case 1:return &Plan::fridge;
        case 2:return &Plan::microwave;
        case 4:return &Plan::frontBin;
        case 5:return &Plan::rearBin;
        case 18:return &Plan::grill;
        default:return nullptr;
    }
}
inline bool fixturePresent(const Plan& p,int index){
    auto flag=fixtureFlag(index);
    return !flag||p.*flag;
}
// Legacy U rows use stock coordinates. M rows refer to a one-based C row
// so moving a rack, even over another deck, never detaches its loadout.
inline int rackNumber(const FoodStore& v){return v.rack?v.rack:(v.x==-1044?1:2);}
inline const Object* mealRack(const Plan& p,const FoodStore& v){
    int n=rackNumber(v)-1;
    if(n<0||n>=int(p.cargo.size())||p.cargo[n].kind!=1)return nullptr;
    return &p.cargo[n];
}
inline void removeCargo(Plan& p,int i){
    if(i<3||i>=int(p.cargo.size()))return;
    p.stores.erase(std::remove_if(p.stores.begin(),p.stores.end(),[&](auto& v){return v.rack==i+1;}),p.stores.end());
    for(auto& v:p.stores)if(v.rack>i+1)--v.rack;
    p.cargo.erase(p.cargo.begin()+i);p.cargoEdited=true;
}
inline int dispensers(const Plan& p){
    return int(std::count_if(p.extras.begin(),p.extras.end(),[](const Object& o){return o.kind==15;}));
}
inline bool roomFor(const Plan& p,int kind){
    int bags=dispensers(p);
    return kind==15?bags<12:int(p.extras.size())-bags<16;
}
inline constexpr int inner[]={590,500,410,320,230,10,-80,-170,-260,-350};
inline constexpr int outer[]={545,455,365,275,185,-35,-125,-215,-305};
inline constexpr int overhead[]={-301,-198,-94,10,218,331,444,557,670};
inline Plan defaults(){
    Plan p;
    for(int x:inner)for(int y:{-78,78})p.seats.push_back({x,y,18,0});
    for(int x:outer)for(int y:{-148,148})p.seats.push_back({x,y,y>0?2:1,0,-20,false});
    p.cargo={{-1044,-136,1,0},{-876,-136,1,0},{-1002,94,2,0}};
    p.bins.fill(90);return p;
}
inline bool roofLane(int y){return std::abs(y)<=40;}
inline int seatLevel(int,int y){
    if(std::abs(y)>=650)return int(std::round(-14+(std::abs(y)-625)*.05225));
    if(std::abs(y)>210)return -15;

    return 0;
}
// Appliances can be raised above a seat without leaving the cabin.
inline int itemLayer(const Object& o){return std::abs(o.y)>210?2:o.z>=316?1:0;}
inline int layerOf(const Object& o){return std::abs(o.y)>210?2:o.z>=165?1:0;}
inline int surfaceZ(int layer,int y){return layer==1?316:layer==2?seatLevel(0,y):0;}
inline bool validItemLocation(const Object& o){
    int layer=itemLayer(o),y=std::abs(o.y);
    if(!layer)return o.x>=-1136&&o.x<=990&&y<=185&&o.z>=0&&o.z<=190;
    int floor=surfaceZ(layer,y);
    if(o.z<floor||o.z>floor+140)return false;
    if(layer==1)return o.x>=-100&&o.x<=900&&y<=40;
    return (o.x>=-90&&o.x<=140&&y>=285&&y<=405)||
           (o.x>=-50&&o.x<=115&&y>=650&&y<=895);
}
inline int level(const Object& o){return (o.z>=165?316:seatLevel(o.x,o.y))-(o.kind==18?0:20);}
// Forward-facing crew stations use a point behind the visible cushion.
inline int seatX(const Object& o){
    if(o.kind==18||o.yaw!=0||o.x==1040||std::abs(o.y)>185)return o.x;
    return o.x+int(std::round(.3*o.scalePercent*o.forwardSign()));
}
inline bool fits(const Object& o,const std::vector<Object>& list){
    if(o.scalePercent<65||o.scalePercent>125||o.x< -1136||o.x>1115||o.y< -1100||o.y>1100||o.z< -100||o.z>500||
        list.size()>=48||(o.kind!=18&&o.kind!=1&&o.kind!=2)||!facing(o.yaw))return false;
    bool cabin=o.z<165&&o.x>=-1136&&o.x<=990&&std::abs(o.y)<=185;
    bool roof=o.z>=165&&roofLane(o.y)&&o.x>=-100&&o.x<=900;
    bool wing=(std::abs(o.y)>=285&&std::abs(o.y)<=405&&o.x>=-90&&o.x<=140)||(std::abs(o.y)>=650&&std::abs(o.y)<=895&&o.x>=-50&&o.x<=115);
    bool forward=o.x>990&&o.x<=(o.kind==18?1115:1100)&&std::abs(o.y)<=117;
    if((o.z>=165?!roof:!(cabin||wing||forward))||o.z<level(o)||o.z>level(o)+140)return false;
    return true;
}
inline int total(const Plan& p){int count=0;for(int n:p.counts)count+=n;return count;}
inline std::string encode(const Plan& p){
    if(!p.custom)return "APBU_CABIN DEFAULT\n";
    std::ostringstream s;s<<"APBU_CABIN 1\n";
    auto emit=[&](char c,const Object& o){s<<c<<' '<<o.x<<' '<<o.y<<' '<<o.kind<<' '<<yawText(o.yaw)<<'\n';};
    for(auto& cockpit:p.cockpit)if(cockpit.x!=1153||cockpit.scalePercent!=100)
        s<<"O "<<cockpit.kind<<' '<<cockpit.x<<' '<<cockpit.scalePercent<<'\n';
    for(auto& o:p.seats){
        if(level(o)<=0&&std::abs(o.y)<=148&&o.z==level(o)&&o.scalePercent==100)emit('S',o);
        else{
            s<<"S "<<o.x<<' '<<o.y<<' '<<o.kind<<' '<<yawText(o.yaw)<<' '<<o.z<<' '<<0;
            if(o.scalePercent!=100)s<<' '<<o.scalePercent;
            s<<'\n';
        }
    }
    for(int i=0;i<18;++i)if(p.bins[i]>=0)s<<"B "<<100+i<<' '<<p.bins[i]<<'\n';
    if(p.toolsEdited){
        s<<"T "<<p.toolYaw<<' '<<p.refill;
        for(int i=0;i<4;++i)s<<' '<<p.counts[i];
        for(int i=4;i<int(toolKinds.size());++i)s<<' '<<toolKinds[i]<<' '<<p.counts[i];
        s<<'\n';
    }
    if(p.toiletEdited)s<<"L "<<p.toilet.x<<' '<<p.toilet.y<<' '<<yawText(p.toilet.yaw)<<' '<<p.door<<'\n';
    if(p.cargoEdited){
        s<<"H 1\n";for(auto& o:p.cargo)emit('C',o);
    }
    for(int i=0;i<19;++i)if(p.moved[i]){
        auto o=p.fixtures[i];s<<"G "<<i<<' '<<o.x<<' '<<o.y<<' '<<yawText(o.yaw)<<'\n';
    }
    for(auto v:p.stores)if(v.rack)s<<"M "<<v.rack<<' '<<v.mode<<'\n';
        else s<<"U "<<v.target<<' '<<v.x<<' '<<v.y<<' '<<yawText(v.yaw)<<' '<<v.mode<<'\n';
    for(int i:{0,3,4,5})if(!fixturePresent(p,i))s<<"D "<<i<<'\n';
    if(!p.grill)s<<"A -28 0 0 0\n";
    if(!p.fridge)s<<"A -12 0 0 0\n";
    if(!p.microwave)s<<"A -14 0 0 0\n";
    for(auto v:p.extras)s<<"A "<<v.kind<<' '<<v.x<<' '<<v.y<<' '<<yawText(v.yaw)<<'\n';
    auto flip=[&](char g,int id,const Object& o){
        if(o.flip)s<<"F "<<g<<' '<<id<<' '<<o.flip<<'\n';
    };
    for(int i=0;i<int(p.seats.size());++i)flip('S',i+1,p.seats[i]);
    for(auto& o:p.cockpit)flip('O',o.kind,o);
    for(int i=3;i<int(p.cargo.size());++i)flip('C',i+1,p.cargo[i]);
    for(int i:{0,1,2,3,4,5,18})if(fixturePresent(p,i))flip('G',i,p.fixtures[i]);
    for(int i=0;i<int(p.extras.size());++i)flip('A',i+1,p.extras[i]);
    // Older versions ignored the seat visibility bit. Only explicit V records opt in.
    for(int i=0;i<int(p.seats.size());++i)if(p.seats[i].hidden)s<<"V S "<<i+1<<'\n';
    for(auto& o:p.cockpit)if(o.hidden)s<<"V O "<<o.kind<<'\n';
    for(int i:{0,1,2,3,4,5,18})
        if(fixturePresent(p,i)&&p.fixtures[i].hidden)s<<"V G "<<i<<'\n';
    for(int i=0;i<int(p.extras.size());++i)if(p.extras[i].hidden)s<<"V A "<<i+1<<'\n';
    // W 0 refers to the original bowl. Positive IDs count only added fixtures.
    if(!p.toilet.canSit)s<<"W 0\n";
    for(size_t i=0;i<p.extras.size();++i)
        if(p.extras[i].kind==22&&!p.extras[i].canSit)s<<"W "<<i+1<<'\n';
    auto record=[&](char group,int id,const Object& o,int base){
        if(!o.pitch&&!o.roll&&o.z==base&&(group=='S'||std::abs(o.y)<=210))return;
        auto angle=[](double a){return (a<0?"-":"")+yawText(std::abs(a));};
        s<<"R "<<group<<' '<<id<<' '<<angle(o.pitch)<<' '<<angle(o.roll)<<' '<<o.z<<'\n';
    };
    for(int i=0;i<int(p.seats.size());++i)record('S',i+1,p.seats[i],p.seats[i].z);
    for(int i=3;i<int(p.cargo.size());++i)record('C',i+1,p.cargo[i],0);
    for(int i:{0,1,2,4,5,18})if(p.moved[i])record('G',i,p.fixtures[i],originals()[i].z);
    for(int i=0;i<int(p.extras.size());++i){
        auto& o=p.extras[i];if(o.kind!=15&&o.kind!=35)record('A',i+1,o,(o.kind==11||o.kind==14)?95:0);
    }
    return s.str();
}
inline bool decode(const std::string& raw,Plan& result){
    Plan p=defaults();std::istringstream in(raw);std::string line;
    if(raw.size()>8192||!std::getline(in,line))return false;
    if(!line.empty()&&line.back()=='\r')line.pop_back();
    if(line=="APBU_CABIN DEFAULT"){result=p;return true;}
    if(line!="APBU_CABIN 1")return false;
    p.custom=true;p.seats.clear();p.bins.fill(-1);bool cockpitRead[2]={};bool records[4][49]={};
    while(std::getline(in,line)){
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        if(line.empty())continue;
        std::istringstream s(line);char k;int i,yaw;Object o{};
        if(!(s>>k))return false;
        if(k=='O'){
            int x,size;
            if(!(s>>i>>x>>size)||i<1||i>2||cockpitRead[i-1]||x<1133||x>1165||size<80||size>105)return false;
            cockpitRead[i-1]=true;p.cockpit[i-1].x=x;p.cockpit[i-1].scalePercent=size;
        }else if(k=='S'||k=='C'){
            if(!(s>>o.x>>o.y>>o.kind)||!readYaw(s,o.yaw))return false;
            if(k=='S'){
                o.z=o.kind==18?0:-20;
                s>>std::ws;if(!s.eof()){
                    if(!(s>>o.z>>o.hidden))return false;
                    o.hidden=false; // Legacy files can have the old visibility bit.
                    if(s>>std::ws&&!s.eof()&&!(s>>o.scalePercent))return false;
                }
                if(!fits(o,p.seats))return false;p.seats.push_back(o);
            }
            else{
                if(!p.cargoEdited||o.x < -1136||o.x > 990||o.y < -895||o.y>895||
                   (o.kind!=1&&o.kind!=2)||p.cargo.size()>=20)return false;
                p.cargo.push_back(o);
            }
        }else if(k=='D'){
            char id;
            if(!(s>>id)||(id!='0'&&id!='3'&&id!='4'&&id!='5')||!fixturePresent(p,id-'0'))return false;
            p.*fixtureFlag(id-'0')=false;
        }else if(k=='G'){
            if(!(s>>i>>o.x>>o.y)||!readYaw(s,o.yaw)||i<0||(i>5&&i!=18)||p.moved[i]||!mount(i,o))return false;
            o.kind=p.fixtures[i].kind;o.z=p.fixtures[i].z;p.fixtures[i]=o;p.moved[i]=true;
        }else if(k=='A'){
            if(!(s>>o.kind>>o.x>>o.y)||!readYaw(s,o.yaw)||o.x< -1136||o.x>990||o.y< -895||o.y>895)return false;
            if(o.kind<0&&(o.x||o.y||o.yaw!=0))return false;
            if(o.kind==11||o.kind==14)o.z=95;
            if(o.kind==15)o.z=125;
            if(o.kind==-28&&p.grill)p.grill=false;
            else if(o.kind==-12&&p.fridge)p.fridge=false;
            else if(o.kind==-14&&p.microwave)p.microwave=false;
            else if(o.kind==15&&roomFor(p,15)&&wallSlot(o))p.extras.push_back(o);
            else if((o.kind==11||o.kind==17||o.kind==12||o.kind==14||o.kind==28||((o.kind==22||o.kind==35)&&std::abs(o.y)<=185))&&roomFor(p,o.kind))p.extras.push_back(o);
            else return false;
        }else if(k=='F'){
            char group;int mask;Object* target=nullptr;
            if(!(s>>group>>i>>mask)||mask<1||mask>3)return false;
            if(group=='S'&&i>0&&i<=int(p.seats.size()))target=&p.seats[i-1];
            if(group=='O'&&i>=1&&i<=2)target=&p.cockpit[i-1];
            if(group=='C'&&i>3&&i<=int(p.cargo.size()))target=&p.cargo[i-1];
            if(group=='A'&&i>0&&i<=int(p.extras.size()))target=&p.extras[i-1];
            if(group=='G'&&fixtureFlag(i)&&fixturePresent(p,i))target=&p.fixtures[i];
            if(!target||target->flip)return false;
            target->flip=mask;
        }else if(k=='V'){
            char group;Object* target=nullptr;
            if(!(s>>group>>i))return false;
            if(group=='S'&&i>0&&i<=int(p.seats.size()))target=&p.seats[i-1];
            if(group=='O'&&i>=1&&i<=2)target=&p.cockpit[i-1];
            if(group=='A'&&i>0&&i<=int(p.extras.size()))target=&p.extras[i-1];
            if(group=='G'&&fixtureFlag(i)&&fixturePresent(p,i))target=&p.fixtures[i];
            if(!target||target->hidden)return false;
            target->hidden=true;
        }else if(k=='W'){
            if(!(s>>i)||i<0||i>int(p.extras.size()))return false;
            auto& wc=i?p.extras[i-1]:p.toilet;
            if((i&&wc.kind!=22)||!wc.canSit)return false;
            wc.canSit=false;
        }else if(k=='R'){
            char g;int id,z;double pitch,roll;
            if(!(s>>g>>id>>pitch>>roll>>z)||id<0||id>=49||!std::isfinite(pitch)||!std::isfinite(roll)||
                std::abs(pitch)>180||std::abs(roll)>180||!facing(std::abs(pitch))||!facing(std::abs(roll)))return false;
            Object* dest=nullptr;int group=0;
            if(g=='S'&&id>0&&id<=int(p.seats.size()))dest=&p.seats[id-1];
            if(g=='C'&&id>3&&id<=int(p.cargo.size())){dest=&p.cargo[id-1];group=1;}
            if(g=='G'&&(id==0||id==1||id==2||id==4||id==5||id==18)&&p.moved[id]){dest=&p.fixtures[id];group=2;}
            if(g=='A'&&id>0&&id<=int(p.extras.size())&&p.extras[id-1].kind!=15&&p.extras[id-1].kind!=35){dest=&p.extras[id-1];group=3;}
            if(dest&&group==3&&dest->kind==22&&(pitch||roll||z<0||z>157))return false;
            if(!dest||records[group][id]||(group==0&&dest->z!=z))return false;
            records[group][id]=true;dest->pitch=pitch;dest->roll=roll;dest->z=z;
        }else if(k=='M'){
            FoodStore v{};
            if(!(s>>v.rack>>v.mode)||v.rack<4||v.rack>20||v.mode<1||v.mode>3||p.stores.size()>=19)return false;
            p.stores.push_back(v);
        }else if(k=='U'){
            FoodStore v{};
            if(!(s>>v.target>>v.x>>v.y>>v.yaw>>v.mode)||v.target!=2||v.mode<1||v.mode>3||
               (v.x!=-1044&&v.x!=-876)||v.y!=-136||v.yaw!=0||p.stores.size()>=19)return false;
            p.stores.push_back(v);
        }else if(k=='H'){
            if(p.cargoEdited||!(s>>i)||i!=1)return false;
            p.cargoEdited=true;p.cargo.clear();
        }else if(k=='B'){
            if(!(s>>i>>yaw)||yaw!=90||i<100||i>117||p.bins[i-100]!=-1||!facing(yaw))return false;
            p.bins[i-100]=yaw;
        }else if(k=='T'){
            if(p.toolsEdited||!(s>>p.toolYaw>>p.refill)||p.toolYaw!=0)return false;
            for(int n=0;n<4;++n)if(!(s>>p.counts[n])||p.counts[n]<0||p.counts[n]>toolLimit)return false;
            std::array<bool,toolKinds.size()> seen{};
            while(s>>std::ws&&!s.eof()){
                int kind,count;
                if(!(s>>kind>>count)||count<0||count>toolLimit)return false;
                auto iter=std::find(toolKinds.begin()+4,toolKinds.end(),kind);
                if(iter==toolKinds.end())return false;
                auto slot=iter-toolKinds.begin();
                if(seen[slot])return false;
                seen[slot]=true;p.counts[slot]=count;
            }
            if(total(p)>toolLimit)return false;
            p.toolsEdited=true;
        }else if(k=='L'){
            Object& q=p.toilet;
            if(p.toiletEdited||!(s>>q.x>>q.y>>q.yaw>>p.door)||!facing(q.yaw)||
               q.x != -650||q.y!=137||q.yaw!=0)return false;
            p.toiletEdited=true;
        }else return false;
        if(s>>k)return false;
    }
    for(int i:{0,1,2,3,4,5,18})if(!fixturePresent(p,i)&&(p.fixtures[i].hidden||p.fixtures[i].flip))return false;
    if(p.cargoEdited){
        if(p.cargo.size()<3)return false;
        auto base=defaults();
        for(int i=0;i<3;++i){
            auto a=p.cargo[i],b=base.cargo[i];
            if(a.kind!=b.kind||a.x!=b.x||a.y!=b.y||a.yaw!=b.yaw)return false;
        }
    }
    // Rotation records carry the elevation. Wing height zero must also be explicit.
    auto attached=[&](const Object& o,int group,int id){
        return validItemLocation(o)&&(itemLayer(o)!=2||records[group][id]);
    };
    for(int j=3;j<int(p.cargo.size());++j)if(!attached(p.cargo[j],1,j+1))return false;
    for(int j:{0,1,2,4,5,18})if(p.moved[j]&&!attached(p.fixtures[j],2,j))return false;
    for(int j=0;j<int(p.extras.size());++j)if(!attached(p.extras[j],3,j+1))return false;
    bool stocked[21]={};
    for(const auto& v:p.stores){
        auto rack=mealRack(p,v);
        if(!rack||rack->pitch||rack->roll||stocked[rackNumber(v)])return false;
        stocked[rackNumber(v)]=true;
    }
    for(const auto& bag:p.extras)if(bag.kind==15){
        auto sameSlot=[&](const Object& other){return other.y==bag.y&&std::abs(other.x-bag.x)<28;};
        if(p.sickBags&&sameSlot(p.fixtures[3]))return false;
        for(const auto& other:p.extras)if(other.kind==15 && &other!=&bag&&sameSlot(other))return false;
    }
    result=std::move(p);return true;
}
inline std::pair<int,int> localExtents(const Object& o){
    int x=o.kind==1?84:o.kind==2?131:44,y=o.kind==1?40:o.kind==2?80:38;
    return {x,y};
}
inline std::pair<int,int> extents(const Object& o){
    auto [x,y]=localExtents(o);
    return projectedBox(x,y,o.yaw);
}
// The same physical footprint is used for painting, group moves and rotation.
struct Region {int left,top,right,bottom;};
inline bool protectExits=true;
inline constexpr Region rampAccess{-786,-187,-734,-127};
inline constexpr Region exits[]={{45,-187,125,-112},{45,112,125,187},{800,-187,920,-91}};
struct Footprint {
    double x,y,w,h,a,low=-1.e6,high=1.e6;
    bool hits(const Footprint& b)const{
        return high>b.low+1.e-6&&b.high>low+1.e-6&&overlapsXY(b);
    }
    bool overlapsXY(const Footprint& b)const{
        for(double angle:{a,b.a}){
            double c=std::cos(angle),s=std::sin(angle),dx=b.x-x,dy=b.y-y;
            auto radius=[&](const Footprint& r,bool vertical){
                double u=std::abs(std::cos(r.a-angle)),v=std::abs(std::sin(r.a-angle));
                return vertical?v*r.w+u*r.h:u*r.w+v*r.h;
            };
            if(std::abs(dx*c+dy*s)+1.e-6>=radius(*this,false)+radius(b,false)||
               std::abs(dy*c-dx*s)+1.e-6>=radius(*this,true)+radius(b,true))return false;
        }
        return true;
    }
    bool clearArea()const{
        double s=std::abs(std::sin(a)),c=std::abs(std::cos(a));
        if(x-c*w-s*h< -1136||x+c*w+s*h>990||std::abs(y)+s*w+c*h>187.001)return false;
        if(hits({-760,-157,26,30,0}))return false;
        if(protectExits)for(auto r:exits)
            if(hits({(r.left+r.right)*.5,(r.top+r.bottom)*.5,(r.right-r.left)*.5,(r.bottom-r.top)*.5,0}))return false;
        for(auto wall:partitions)for(double side:{-1.,1.})
            if(hits({double(wall.x),side*(wall.edge+190)*.5,5,(190-wall.edge)*.5,0}))return false;
        return !hits({-571,126,134,67,0})&&!hits({-565,-150,128,40,0})&&!hits({905,155,95,33,0});
    }
};
// The projections of the local box onto the vertical axis form an open interval.
// Architectural obstacles without a height remain full-height clearance zones.
inline Footprint volume(const Object& o,double w,double h,double bottom,double top){
    const double pitch=o.pitch*degreesToRadians,roll=o.roll*degreesToRadians;
    const double up=std::cos(pitch)*std::cos(roll);
    const double mid=o.z+up*(bottom+top)*.5;
    const double radius=std::abs(std::sin(pitch))*w+std::abs(std::cos(pitch)*std::sin(roll))*h+std::abs(up)*(top-bottom)*.5;
    return {double(o.x),double(o.y),w,h,o.yaw*degreesToRadians,mid-radius,mid+radius};
}
inline Footprint seatShape(const Object& o){
    return volume(center(o),o.scalePercent*.375,o.scalePercent*.31,0,1.6*o.scalePercent);
}
inline Footprint cargoShape(const Object& o){
    auto [w,h]=localExtents(o);
    return volume(o,w,h,0,o.kind==1?155:o.kind==2?18:60);
}
inline Footprint serviceShape(const Object& o,int n){
    auto [w,h]=fixtureSize(n,0,o.kind);
    const double low=n==2?2:n==3?-22.5:0;
    const double high=n==0?45:n==1?187:n==2?32:n==3?22.5:n==6?(o.kind==22?51:140):n==18?139:80;
    return volume(o,w*.5,h*.5,low,high);
}
// Native mesh bounds, rounded out to whole centimetres. The microwave
// includes its feet and closed door, even though the cabinet alone is 30 cm.
inline int stackHeight(int kind){
    switch(kind){
        case 11:return 45;
        case 14:return 33;
        case 17:return 80;
        case 22:return 51;
        default:return 0;
    }
}
enum class StackResult {Floor,Added,TooHigh,Blocked};
inline StackResult stackPosition(const Plan& p,Object& o){
    const int height=stackHeight(o.kind);
    if(!height||itemLayer(o)||o.pitch||o.roll)return StackResult::Blocked;
    auto [w,h]=fixtureSize(fixtureIndex(o.kind),o.yaw,o.kind);
    int halfX=(w+1)/2,halfY=(h+1)/2;
    // The lining slopes inward from Y=192 at Z=168 to Y=171 at Z=208.
    auto fitInside=[&](){
        int side=std::min(187,int(std::floor(192.-std::max(0,o.z+height-168)*.525)));
        o.x=std::clamp(o.x,-1132+halfX,990-halfX);
        o.y=std::clamp(o.y,-side+halfY,side-halfY);
    };
    auto each=[&](auto visit){
        for(int i:{0,2,4,5})if(fixturePresent(p,i)&&!itemLayer(p.fixtures[i]))visit(p.fixtures[i]);
        auto wc=p.toilet;wc.kind=22;visit(wc);
        for(auto& a:p.extras)if(stackHeight(a.kind)&&!itemLayer(a))visit(a);
    };
    // Resolve edge placement first, since the inward shift can create an overlap.
    fitInside();
    int support=0;
    for(size_t pass=0;pass<=p.extras.size()+5;++pass){
        const auto box=serviceShape(o,fixtureIndex(o.kind));
        Object base;
        int top=0;bool tilted=false;
        double distance=1.e12;
        each([&](const Object& a){
            if(!box.overlapsXY(serviceShape(a,fixtureIndex(a.kind))))return;
            if(a.pitch||a.roll)tilted=true;
            const double dx=o.x-a.x,dy=o.y-a.y,d=dx*dx+dy*dy;
            int z=a.z+stackHeight(a.kind);
            // Start at the nearest column. Only move again to clear a taller item.
            if(!top||(pass==0?(d<distance||(d==distance&&z>top)):(z>top||(z==top&&d<distance)))){
                distance=d;top=z;base=a;
            }
        });
        if(top<support||tilted)return StackResult::Blocked;
        if(top==support){
            if(crossesPartition(o,w,h))return StackResult::Blocked;
            return top?StackResult::Added:StackResult::Floor;
        }
        if(top+height>208)return StackResult::TooHigh;
        o.x=base.x;o.y=base.y;o.z=support=top;
        fitInside();
    }
    return StackResult::Blocked;
}
inline bool equipmentFree(const Plan& p,const Footprint& v,int layer=0){
    if(!layer&&!v.clearArea())return false;
    auto blocked=[&](const Object& item,int index){
        if(itemLayer(item)!=layer)return false;
        return v.hits(serviceShape(item,index));
    };
    for(const auto& extra:p.extras)
        if(extra.kind!=15&&blocked(extra,fixtureIndex(extra.kind)))return false;
    for(int n:{0,1,2,4,5,6,18}){
        if(!fixturePresent(p,n))continue;
        if(blocked(p.fixtures[n],n))return false;
    }
    return true;
}
inline bool seatClearOfEquipment(const Plan& p,const Object& seat){
    if(seat.x>990)return true;
    auto v=seatShape(seat);
    int layer=layerOf(seat);
    if(!equipmentFree(p,v,layer))return false;
    for(const auto& rack:p.cargo)if(itemLayer(rack)==layer&&v.hits(cargoShape(rack)))return false;
    return true;
}
inline bool seatClearOfSeats(const Object& seat,const std::vector<Object>& others,int skip=-1){
    const auto body=seatShape(seat);
    int index=-1;
    for(const auto& other:others)
        if(++index!=skip&&layerOf(seat)==layerOf(other)&&body.hits(seatShape(other)))return false;
    return true;
}
inline bool clearOf(const Object& o,const Object& other){
    return !cargoShape(o).hits(cargoShape(other));
}
inline bool aftFits(const Plan& p){
    for(size_t i=0;i<p.cargo.size();++i){
        const auto& o=p.cargo[i];auto [w,h]=extents(o);
        if(!validItemLocation(o))return false;
        if(!itemLayer(o)&&(o.x-w < -1136||o.x+w > 990||std::abs(o.y)+h>185||!clearOf(o,p.toilet)))return false;
        for(size_t j=0;j<i;++j)if(itemLayer(o)==itemLayer(p.cargo[j])&&!clearOf(o,p.cargo[j]))return false;
    }
    return true;
}
