#pragma once
// Native cabin viewport. Frame units are centimetres, +X points to the nose and +Y to starboard.
// The depth buffer and perspective rasterizer also work on remote desktops without a GPU.
namespace preview {
using Pixel=std::uint32_t;
inline bool paintMode=false,seatMode=true;
inline int pickedSeat=-1,selectedSeat=-1;
// The unused top byte of a BI_RGB pixel travels with the winning depth sample.
// No separate full-screen selection buffer is needed even at 4K.
// Station tags 128..146, additions 148..175, cargo 180..199.
constexpr unsigned extraTag=148;
constexpr unsigned stockLeft=250,stockRight=251,toiletTag=252,lockerTag=253,background=255;
constexpr float pi=3.14159265f, rad=pi/180.f;
struct V {
    float x=0,y=0,z=0;
    V operator+(V v)const{return {x+v.x,y+v.y,z+v.z};}
    V operator-(V v)const{return {x-v.x,y-v.y,z-v.z};}
    V operator*(float s)const{return {x*s,y*s,z*s};}
};
inline float dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline V unit(V a){return a*(1.f/std::sqrt(std::max(1e-8f,dot(a,a))));}
inline Pixel shade(Pixel c,float light){
    auto mul=[&](Pixel channel){return Pixel(std::min(255.f,float(channel&255u)*light));};
    return (mul(c>>16)<<16)|(mul(c>>8)<<8)|mul(c);
}
inline Pixel blend(Pixel a,Pixel b,float t){
    auto lerp=[&](int shift){
        return Pixel(float((a>>shift)&255)*(1-t)+float((b>>shift)&255)*t)<<shift;
    };
    return lerp(16)|lerp(8)|lerp(0);
}
struct Frame {
    V o{},x{1,0,0},y{0,1,0},z{0,0,1};
    V at(float a,float b,float c)const{return o+x*a+y*b+z*c;}
    Frame sub(float a,float b,float c,double yaw=0)const{
        float s=float(std::sin(yaw*degreesToRadians)),k=float(std::cos(yaw*degreesToRadians));
        return {at(a,b,c),x*k+y*s,y*k-x*s,z};
    }
    Frame tilt(float angle)const{
        float s=std::sin(angle*rad),k=std::cos(angle*rad);
        return {o,x*k-z*s,y,x*s+z*k};
    }
};
// Orthographic floor plans share the projection code with a free-look camera.
// The head pivot stays one centimetre behind the eye while the user looks around.
struct Orbit {
    int deck=0;
    bool planView=false,showMasks=false,showBins=false;
    bool aisle=false,home=true,editSeats=false;
    float cm=0,inspectionRadius=0;
    // Clip cross-sections in front of the selected fixture. Free navigation
    // immediately restores the regular near plane.
    float clipDepth()const{return inspectionRadius>0?std::max(4.f,distance-inspectionRadius):4.f;}
    float bearing=106,elevation=55,zoom=1;
    V target{75,0,96};
    V right{},up{},back{},pivot{};
    float distance=0,focal=0,fit=0,lens=2.1f;
    static constexpr float headOffset=1.f;
    void orient(){
        float a=bearing*rad,b=elevation*rad;
        right={std::sin(a),-std::cos(a),0};
        back={std::cos(a)*std::cos(b),std::sin(a)*std::cos(b),std::sin(b)};
        up=cross(right,back);
    }
    V eye()const{return planView?target+back*distance:pivot-back*headOffset;}
    void basis(int w,int h){
        if(planView){
            right={1,0,0};up={0,-1,0};back={0,0,1};distance=deck==1?1024.f:620.f;return;
        }
        // A shallow diagonal keeps the nose and tail readable in a wide, short panel.
        // Once the user has moved, a resize changes projection only.
        if(home){
            float aspect=float(w)/std::max(1,h);
            if(deck==1){target={350,0,365};bearing=95;elevation=64;}
            else if(deck==2){target={20,0,55};bearing=98;elevation=61;}
            else bearing=106.f-std::clamp((aspect-2.45f)*9.f,0.f,15.f);
        }
        orient();
        focal=lens*std::max(1,h);
        if(!home)return;
        // Fit the entire edited model once, then keep the eye still on resize.
        fit=1;
        auto include=[&](float x,float y,float z){
            V p=V{x,y,z}-target;
            float half=std::max(std::abs(dot(p,right))/std::max(1,w),std::abs(dot(p,up))/std::max(1,h));
            fit=std::max(fit,dot(p,back)+focal*half/.456f);
        };
        if(deck==2){
            for(float x:{-296.f,355.f})for(float y:{-1032.f,1032.f})
                for(float z:{-17.f,340.f})include(x,y,z);
        }else if(deck==1){
            for(float x:{-280.f,980.f})for(float y:{-104.f,104.f})
                for(float z:{274.f,655.f})include(x,y,z);
        }else for(float x:{-1135.f,1300.f})for(float y:{-204.f,204.f})
            for(float z:{-32.f,240.f})include(x,y,z);
        distance=zoom*fit;
        pivot=target+back*(distance+headOffset);
    }
    V camera(V p)const{
        V d=p-eye();
        return {dot(d,right),-dot(d,up),-dot(d,back)};
    }
    void turn(float dx,float dy){
        if(dx==0&&dy==0)return;
        home=false;inspectionRadius=0;
        float degrees=1.f/(std::max(1.f,focal)*rad);
        bearing=std::fmod(bearing+dx*degrees,360.f);
        elevation=std::clamp(elevation+dy*degrees,-89.5f,89.5f);
        orient();
        target=eye()-back*distance;
    }
    void translate(V delta){
        home=false;inspectionRadius=0;
        V next=pivot+delta;
        // Limit travel at a scale far outside the model, without clamping the
        // look target to the cabin after the user has turned away from it.
        if(std::abs(next.x)>50000||std::abs(next.y)>50000||std::abs(next.z)>50000)return;
        pivot=next;
        target=eye()-back*distance;
    }
    void move(float forward,float sideways,float rise){
        V horizontal={right.y,-right.x,0};
        float step=std::clamp(distance*.012f,3.f,85.f);
        translate((horizontal*forward+right*sideways+V{0,0,rise})*step);
    }
    void approach(V point,float depth){
        home=false;
        distance=std::clamp(depth,24.f,std::max(fit*2.2f,10000.f));
        zoom=distance/std::max(1.f,fit);
        target=point;
        pivot=target+back*(distance+headOffset);
    }
};
struct Image {
    int w=0,h=0,ss=1;
    unsigned tag=0;
    std::vector<float> depth;
    std::vector<Pixel> pixels,resolved;
    Orbit camera;
    void begin(int width,int height,Orbit view,bool fast){
        ss=(!fast&&size_t(width)*height<=600000)?2:1;
        w=width*ss;h=height*ss;
        camera=view;camera.basis(w,h);
        const size_t area=size_t(w)*h;
        // Avoid retaining a maximized frame after returning to a smaller window.
        // Keep it during brief low-resolution motion to avoid reallocating on every drag.
        if(!fast&&(depth.capacity()>area*2||depth.capacity()<area)){
            std::vector<float>().swap(depth);
            std::vector<Pixel>().swap(pixels);
        }
        if(!fast&&ss==1&&!resolved.empty())std::vector<Pixel>().swap(resolved);
        depth.assign(area,0);
        pixels.resize(depth.size());
        for(int y=0;y<h;++y){
            Pixel c=blend(0xf5f8fc,0xdce5f1,float(y)/h);
            std::fill_n(pixels.data()+size_t(y)*w,w,c);
        }
    }
    V project(V v)const{
        float inverse=1.f/v.z;
        if(camera.planView)return {w*.5f+camera.cm*v.x*ss,h*.5f+camera.cm*v.y*ss,inverse};
        return {w*.5f+camera.focal*v.x*inverse,h*.5f+camera.focal*v.y*inverse,inverse};
    }
    void triangle(V a,V b,V c,Pixel color){
        // Clip scanline spans before touching pixels. Double precision here prevents
        // depth drift on near-clipped faces spanning many thousands of pixels.
        if(a.y>b.y)std::swap(a,b);
        if(b.y>c.y)std::swap(b,c);
        if(a.y>b.y)std::swap(a,b);
        if(c.y<.5f||a.y>=h-.5f||std::max({a.x,b.x,c.x})<.5f||std::min({a.x,b.x,c.x})>=w-.5f)return;
        double ux=double(b.x)-a.x,uy=double(b.y)-a.y,vx=double(c.x)-a.x,vy=double(c.y)-a.y;
        double area=ux*vy-uy*vx;
        if(std::abs(area)<.0001)return;
        double dzdx=((double(b.z)-a.z)*vy-(double(c.z)-a.z)*uy)/area;
        double dzdy=((double(c.z)-a.z)*ux-(double(b.z)-a.z)*vx)/area;
        double slope=vx/vy;
        auto edge=[&](V p,V q){
            int y0=std::max(0,int(std::ceil(p.y-.5f))),y1=std::min(h,int(std::ceil(q.y-.5f)));
            if(y0>=y1)return;
            double k=(double(q.x)-p.x)/(double(q.y)-p.y);
            for(int y=y0;y<y1;++y){
                double left=a.x+(y+.5-a.y)*slope,right=p.x+(y+.5-p.y)*k;
                if(left>right)std::swap(left,right);
                int x0=std::max(0,int(std::ceil(left-.50001))),x1=std::min(w,int(std::ceil(right-.49999)));
                if(x0>=x1)continue;
                double z=a.z+(x0+.5-a.x)*dzdx+(y+.5-a.y)*dzdy;
                size_t index=size_t(y)*w+x0;
                for(int x=x0;x<x1;++x,++index,z+=dzdx){
                    if(z>depth[index]){depth[index]=float(z);pixels[index]=color;}
                }
            }
        };
        edge(a,b);edge(b,c);
    }
    void face(V a,V b,V c,V d,Pixel color,bool lit=true){
        V normal=unit(cross(b-a,d-a));
        if(lit){
            V toward=camera.eye()-a;
            if(dot(normal,toward)<0)normal=normal*(-1);
            float key=dot(normal,V{.35f,-.38f,.85f});
            color=shade(color,.77f+.12f*normal.z+.23f*std::max(0.f,key));
        }
        color|=Pixel(tag)<<24;
        V polygon[]={camera.camera(a),camera.camera(b),camera.camera(c),camera.camera(d)};
        V clipped[6];int n=0;
        // Clip before projection so a close inspection can pass through a wall.
        const float nearPlane=camera.clipDepth();
        for(int i=0;i<4;++i){
            V p=polygon[i],q=polygon[(i+1)%4];
            if(p.z>=nearPlane)clipped[n++]=project(p);
            if((p.z>=nearPlane)!=(q.z>=nearPlane))
                clipped[n++]=project(p+(q-p)*((nearPlane-p.z)/(q.z-p.z)));
        }
        for(int i=2;i<n;++i)triangle(clipped[0],clipped[i-1],clipped[i],color);
    }
    void box(const Frame& f,float x,float y,float z,float dx,float dy,float dz,Pixel color){
        V p=f.at(x-dx*.5f,y-dy*.5f,z-dz*.5f),a=f.x*dx,b=f.y*dy,c=f.z*dz;
        V q=p+a+b+c;
        face(p,p+a,p+a+b,p+b,color);face(q,q-a,q-a-b,q-b,color);
        face(p,p+a,p+a+c,p+c,color);face(q,q-a,q-a-c,q-c,color);
        face(p,p+b,p+b+c,p+c,color);face(q,q-b,q-b-c,q-c,color);
    }
    void oval(const Frame& f,float x,float y,float z,float rx,float ry,float height,Pixel color){
        constexpr int count=16;
        V mid=f.at(x,y,z),v=f.z*height,last=mid+f.x*rx;
        for(int i=1;i<=count;++i){
            float theta=i*(2*pi/count);
            V next=mid+f.x*(std::cos(theta)*rx)+f.y*(std::sin(theta)*ry);
            if(height>0)face(last,next,next+v,last+v,color);
            face(mid+v,last+v,next+v,mid+v,color,false);
            last=next;
        }
    }
    // Extrude a rounded rectangle with a bevel on both faces.
    void pad(const Frame& f,float x,float y,float z,float dx,float dy,float dz,float r,Pixel color){
        float hx=dx*.5f,hy=dy*.5f,hz=dz*.5f;
        r=std::min({r,hx,hy});
        float bevel=std::min(hz*.43f,r*.6f);
        V origin=f.at(x,y,z),top=f.z*hz,rim=f.z*(hz-bevel),a{},b{};
        for(int i=0;i<=12;++i){
            int corner=(i%12)/3;
            float theta=(corner+.5f*(i%3))*(pi*.5f);
            float sx=(corner==0||corner==3)?1.f:-1.f,sy=corner<2?1.f:-1.f;
            V center=origin+f.x*((hx-r)*sx)+f.y*((hy-r)*sy);
            V out=f.x*std::cos(theta)+f.y*std::sin(theta);
            V c=center+out*r,d=center+out*(r-bevel);
            if(i){
                face(a-rim,c-rim,c+rim,a+rim,color);
                face(a+rim,c+rim,d+top,b+top,color);
                face(a-rim,c-rim,d-top,b-top,color);
                face(origin+top,b+top,d+top,origin+top,color,false);
                face(origin-top,b-top,d-top,origin-top,color,false);
            }
            a=c;b=d;
        }
    }
    const Pixel* resolve(){
        if(ss==1)return pixels.data();
        resolved.resize(size_t(w/2)*(h/2));
        for(int y=0;y<h;y+=2)for(int x=0;x<w;x+=2){
            const Pixel* p=pixels.data()+size_t(y)*w+x;
            Pixel a=p[0],b=p[1],c=p[w],d=p[w+1];
            Pixel rb=((a&0xff00ff)+(b&0xff00ff)+(c&0xff00ff)+(d&0xff00ff))>>2;
            Pixel g=((a&0x00ff00)+(b&0x00ff00)+(c&0x00ff00)+(d&0x00ff00))>>2;
            resolved[size_t(y/2)*(w/2)+x/2]=(rb&0xff00ff)|(g&0x00ff00);
        }
        return resolved.data();
    }
};

inline Frame place(const Object& o) {
    auto f=Frame{}.sub(float(o.x),float(o.y),float(o.z),o.yaw).tilt(float(-o.pitch));
    float a=float(o.roll)*rad,c=std::cos(a),s=std::sin(a);
    return {f.o,f.x*((o.flip&2)?-1.f:1.f),(f.y*c-f.z*s)*((o.flip&1)?-1.f:1.f),f.z*c+f.y*s};
}
constexpr Pixel alloy=0xb4c1ce, trim=0xe5edf4, rail=0x788da2, ink=0x263950, steel=0x44596a;
#include "asset_draw.hpp"
#include "upholstery.hpp"
constexpr float seatContactCm=41.2493f;
inline void cockpit(Image& im,const Plan& p){
    const Frame f{};
    im.box(f,1248,0,38,63,206,76,ink);
    Frame panel=f.sub(1225,0,82).tilt(-36);
    im.pad(panel,0,0,0,55,226,12,5,steel);
    for(float side:{-1.f,1.f}){
        im.tag=im.camera.editSeats?(side>0?stockRight:stockLeft):0;
        const auto& chair=p.cockpit[side>0?1:0];
        Frame pilot=place(chair).sub(31.632f*chair.scalePercent*.01f,0,0);
        float scale=chair.scalePercent*.01f;
        pilot.x=pilot.x*(scale*1.05f);pilot.y=pilot.y*(scale*1.24f);pilot.z=pilot.z*(scale*1.078f);
        seat(im,pilot,side>0?2:1);
        auto control=place(chair);
        control.x=control.x*scale;control.y=control.y*scale;control.z=control.z*scale;
        yoke(im,control,103.398f,115.f,41.f);
        im.tag=0;
        for(int i=0;i<3;++i){
            float y=(26+31*i)*side;
            im.box(panel,0,y,7,30,28,4,ink);
            im.box(panel,0,y,9.3f,24,23,1,0x13365a);
            im.box(panel,5,y,10,9,19,1,0x4fb3de);
            im.box(panel,-4,y,10,6,19,1,0xba7646);
            im.box(panel,0,y,11,1,13,1,trim);
            im.box(panel,18,y,7,3,9,2,0x5ce5bf);
        }
        V a{1265,0,108},b{1253,side*108,108},c{1205,side*118,185},d{1220,0,193};
        im.face(a,b,c,d,0x8fcbe0,false);
        im.face(a,b,b+V{0,0,5},a+V{0,0,5},ink);
        im.face(d,c,c+V{0,0,7},d+V{0,0,7},trim);
        im.face(b,c,c+V{0,side*8,0},b+V{0,side*8,0},alloy);
        im.face(a,d,d+V{0,side*4,0},a+V{0,side*4,0},ink);
    }
    im.box(f,1150,0,32,121,44,64,steel);
    im.box(f,1150,0,65,113,37,4,ink);
    for(float y:{-8.f,8.f}){
        im.box(f,1175,y,73,6,4,19,alloy);
        im.box(f,1175,y,83,9,12,6,ink);
        for(int i=0;i<5;++i)im.box(f,1110+8.f*i,y,68,4,11,3,i%2?0x77dbd9:alloy);
    }
}
inline void shell(Image& im){
    const Frame f{};
    // Open the side nearest the viewing position while the camera looks around.
    float farSide=im.camera.eye().y>0?-1.f:1.f;
    im.tag=background;
    if(im.camera.zoom>.4f)for(int i=7;i>=0;--i)
        im.oval(f,76,0,-60.f-i,1190+12.f*i,220+16.f*i,0,blend(0xb2c4d6,0xe2eaf5,i*.125f));
    im.tag=im.camera.deck?background:0;
    im.box(f,-65,0,-18,2140,400,30,alloy);
    im.box(f,-65,0,-2,2140,392,4,0x7187a0);
    im.box(f,194,0,.1f,1602,80,.2f,0x224552);
    for(int i=-5;i<=8;++i)for(float y:{-119.f,119.f})
        im.box(f,110.f*i,y,.3f,1,149,.2f,0x647994);
    im.face({1005,-199,0},{1005,199,0},{1300,105,0},{1300,-105,0},0x475c75,false);
    im.box(f,-1132,0,14,8,396,29,alloy);
    for(float side:{-1.f,1.f}){
        im.box(f,194,41*side,.4f,1602,2,.4f,0x94ced4);
        im.box(f,194,37*side,.5f,1602,1,.5f,0x80b9c4);
        bool cut=side!=farSide&&!(im.camera.aisle&&std::abs(im.camera.eye().y)<190);
        im.box(f,-65,195*side,12,2140,12,26,trim);
        im.box(f,-65,202*side,-5,2140,4,8,0x3973aa);
        im.box(f,-65,196*side,26,2140,13,3,rail);
        V a{1004,side*200,-32},b{1300,side*105,-20};
        im.face(a,b,b+V{0,0,35},a+V{0,0,58},alloy);
        V d{1004,side*200,26},c{1300,side*105,15};
        im.face(d,c,c+V{0,-side*7,0},d+V{0,-side*7,0},trim);
        if(cut)continue;
        im.box(f,-65,197*side,99,2140,10,148,0xe5edf6);
        im.box(f,-65,191*side,79,2140,5,6,alloy);
        im.box(f,-65,192*side,163,2140,6,5,0xfff8de);
        im.face({-1135,side*192,168},{1004,side*192,168},
                {1004,side*171,208},{-1135,side*171,208},0xe6ecf2);
        im.box(f,-65,171*side,207,2140,14,4,trim);
        im.face(d,c,{1210,side*116,182},{1004,side*173,204},trim);
        im.face({1030,side*179,107},{1247,side*102,107},
                {1206,side*108,180},{1030,side*158,180},0x91cbe2,false);
        for(float x:{-220.f,-10.f,200.f,410.f,620.f}){
            Frame window=f.sub(x,side*191,118,side>0?-90.f:90.f).tilt(90);
            im.pad(window,0,0,0,67,49,5,17,alloy);
            im.pad(window,0,0,3,60,43,4,15,0xf4f8fa);
            im.pad(window,0,0,6,51,35,4,14,0x7fbfdf);
            im.pad(window,-7,0,8,31,33,1,12,0xb2def0);
        }
        for(float x:{-1000.f,-850.f}){
            Frame port=f.sub(x,side*191,129,side>0?-90.f:90.f).tilt(90);
            im.oval(port,0,0,1,30,30,2,0x47425b);
            im.oval(port,0,0,4,24,24,2,0x8dcde6);
            im.oval(port,-4,3,6,18,19,1,0xb9dff3);
        }
        for(float x:{85.f,860.f}){
            if(x==860.f&&side>0)continue;
            Frame door=f.sub(x,side*188,91,side>0?-90.f:90.f).tilt(90);
            im.pad(door,0,0,1,172,97,5,13,rail);
            im.pad(door,0,0,5,166,91,5,12,trim);
            im.pad(door,-29,0,9,46,37,5,13,0x89c0d9);
            im.box(door,15,0,10,6,30,4,0xdd774f);
            im.box(door,-72,0,10,7,34,2,0x4eac98);
        }
    }
    if(im.camera.aisle&&im.camera.eye().z<230){
        im.box(f,-65,0,221,2140,346,24,0x958496);
        im.box(f,-1134,0,105,4,380,210,0x756d80);
        for(int i=-6;i<7;++i)for(float side:{-1.f,1.f})
            im.pad(f,i*158.f,side*34,206,105,25,6,8,0xffefdc);
    }
    im.face({1300,-105,0},{1300,105,0},{1300,105,-20},{1300,-105,-20},alloy);
}
inline void stencil(Image&,const Frame&,const char*,float,Pixel);
inline constexpr float rackShelfZ=90.f;
inline void cargoItem(Image& im,const Object& o){
    Frame f=place(o);
    if(o.kind==2){
        // The long raised edge faces local +Y. The aisle label and corner
        // stripes belong to the opposite edge, even after a deck change.
        constexpr Pixel rim=0xa1a0b6,border=0x333444,grip=0x515163;
        constexpr Pixel raised=0x204351,reflector=0x79c6c7,amber=0xffb649;
        const bool plan=im.camera.planView;
        const bool close=plan?im.camera.cm>.68f:im.camera.camera(f.o).z<im.camera.focal*2.6f;
        if(plan){
            im.box(f,0,75,20,262,10,1,raised);
            for(float x:{-88.f,0.f,88.f})im.box(f,x,74,21,66,4,1,reflector);
            for(float side:{-1.f,1.f})for(float dx:{0.f,10.f})
                im.box(f,side*(117-dx),-66,20,5,18,1,amber);
            im.box(f,0,-69,20,55,10,1,border);
            im.box(f,0,-69,21,38,2,1,0xffebd1);
        }
        if(drawPart(im,cabin_asset::Freight,f))return;
        im.box(f,0,0,2,263,160,4,rim);
        im.box(f,0,0,4,260,157,2,border);
        for(float y:{-38.f,38.f})for(float x:{-86.f,0.f,86.f}){
            im.box(f,x,y,5,84,74,2,grip);
            if(close)for(int i=-3;i<=3;++i){
                im.box(f,x+i*10,y,6.1f,1.7f,60,.25f,0x35374a);
                im.box(f,x+i*10+.95f,y,6.12f,.5f,60,.26f,0x76768b);
            }
        }
        for(float y:{-76.f,0.f,76.f}){
            im.box(f,0,y,6.45f,262,5,1,rim);
            im.box(f,0,y,7.05f,262,1.4f,.3f,border);
            if(close&&!plan)for(int i=-15;i<=15;++i)im.box(f,8.f*i,y,7.25f,2.4f,2.6f,.3f,border);
        }
        for(float x:{-87.5f,0.f,87.5f}){
            im.box(f,x,76,13,86,7,13,raised);
            im.box(f,x,72.35f,15,70,.5f,4,reflector);
        }
        if(!plan){
            for(float side:{-1.f,1.f})for(float dx:{0.f,9.f})
                im.box(f,side*(119-dx),-65,6.6f,4,14,.5f,amber);
            im.box(f,0,-66,6.7f,54,11,1,border);
            Frame label{f.at(0,-66,7.3f),f.x*(-1.f),f.y,f.z};
            stencil(im,label,"FREIGHT",1.51f,0xffebd1);
        }
        return;
    }
    // In the plan the broad dark rear rail and the two amber loading strips
    // also identify the open edge when a custom mesh is in use.
    constexpr Pixel back=0x255768,amber=0xf3a040;
    if(im.camera.planView){
        auto stripe=[&](float x,float y,float z,float width,float depth,Pixel color){
            im.face(f.at(x-width,y-depth,z),f.at(x+width,y-depth,z),
                    f.at(x+width,y+depth,z),f.at(x-width,y+depth,z),color,false);
        };
        float top=cabin_asset::has(cabin_asset::Rack)?153.f:rackShelfZ+1;
        stripe(0,-35,std::max(top,141.f),83,5,back);
        for(float x:{-55.f,55.f})stripe(x,36,top,19,4,amber);
    }
    if(drawPart(im,cabin_asset::Rack,f))return;
    // The native rack has two open levels. The high back is at local -Y,
    // opposite the low +Y edge facing the aisle on both original racks.
    const bool close=!im.camera.planView&&im.camera.camera(f.at(0,0,70)).z<im.camera.focal*2.4f;
    constexpr Pixel frame=0x394158,deckPlate=0x545974,edge=0x99a8bd;
    for(float x:{-81.f,0.f,81.f}){
        im.box(f,x,-37,69,5,5,138,back);
        im.box(f,x,37,45,5,5,90,frame);
        // Side rails descend from the back to a short lip at the open end.
        auto railSection=[&](float a,float b,float c,float d){
            V along=f.y*(c-a)+f.z*(d-b);
            float length=std::sqrt(dot(along,along));
            Frame bar{f.at(x,(a+c)*.5f,(b+d)*.5f),f.x,along*(1.f/length),{}};
            bar.z=cross(bar.x,bar.y);
            im.box(bar,0,0,0,2.7f,length+1,2.6f,edge);
        };
        railSection(-37,124,-31,124);
        railSection(-31,124,17,99);
        railSection(17,99,36,99);
        railSection(36,99,36,rackShelfZ);
        if(!im.camera.planView)railSection(-37,59,37,17);
    }
    im.box(f,0,-37,138,167,6,4,back);
    for(float z:{8.f,rackShelfZ}){
        if(im.camera.planView&&z<rackShelfZ)continue;
        im.box(f,0,0,z-4.3f,168,80,7.4f,frame);
        im.box(f,0,0,z-.9f,163,72,1.8f,deckPlate);
        im.box(f,0,-36,z+7,164,5,14,back);
        im.box(f,0,36,z-.5f,166,7,1,edge);
        im.box(f,0,0,z+.1f,5,76,.6f,edge);
        for(float x:{-55.f,55.f}){
            im.box(f,x,40,z-4,26,.4f,1.7f,amber);
            im.box(f,x,37,z+.2f,26,4,.5f,amber);
        }
        if(close){
            for(int i=-5;i<=5;++i)if(i)im.box(f,14.f*i,0,z+.15f,.75f,64,.35f,frame);
            Frame sign{f.at(0,40.15f,z-4),f.x,f.z,f.y};
            stencil(im,sign,"BAGGAGE",.85f,0xece0de);
        }
    }
}
inline void bin(Image& im,int i,int yaw){

    float side=i<9?1.f:-1.f;
    Frame f=Frame{}.sub(float(overhead[i%9]),side*79,198);
    if(!drawPart(im,cabin_asset::Shelf,f.sub(0,side*10,-16))){
    // Keep the shelf open so yaw and enabled positions remain readable from above.
    im.pad(f,0,side*10,-14,90,74,5,6,alloy);
    im.box(f,0,side*45,0,90,5,32,trim);
    im.box(f,0,-side*26,-10,88,4,7,rail);
    for(float x:{-43.f,43.f})im.box(f,x,side*10,-4,3,71,18,trim);
    }
    Frame bag=f.sub(0,0,0,float(yaw));
    im.pad(bag,0,0,0,50,43,23,7,0x238e99);
    im.box(bag,6,0,12,5,40,2,0x94e5dc);
    im.pad(bag,22,0,11,6,24,6,2,ink);
}
inline bool doorOpen=false;
inline void washroom(Image& im,const Plan& p){
    if(p.toilet.kind==3)im.tag=toiletTag;
    Frame f=place(p.toilet);
    if(!drawPart(im,cabin_asset::Toilet,f)){
    im.pad(f,-2,0,3,60,45,6,8,rail);
    im.pad(f,-24,0,25,20,48,46,5,trim);
    im.pad(f,-24,0,49,20,48,4,5,alloy);
    im.oval(f,-24,0,51,4,4,.2f,steel);
    im.oval(f,7,0,5,17,16,25,alloy);
    im.oval(f,9,0,29,25,22,11,0xf5f9fc);
    im.oval(f,10,0,40,18,15,1,0x5294b1);
    im.oval(f,11,0,41,12,10,1,0x9bd3e4);
    }
    if(p.toilet.kind==3)im.tag=0;
    if(p.toilet.kind!=3||im.camera.deck)return;
    // The factory enclosure stays in the airframe. Its door slides along X.
    const Frame world{};
    bool cut=im.camera.planView||im.camera.eye().z>300;
    auto wall=[&](float x,float y,float w,float d){
        float h=cut?15.f:202.f;
        im.box(world,x,y,h/2,w,d,h,0xb7aebd);
        im.box(world,x,y,h+.5f,w,d,1,0x675e74);
    };
    wall(-696,133,18,126);wall(-440,133,6,126);
    wall(-642,72.5f,126,5);wall(-454.5f,72.5f,35,5);
    im.pad(world,-461,142,41,34,88,82,4,0x797180);
    im.pad(world,-461,142,83,35,90,4,4,trim);
    im.oval(world,-461,136,85.3f,13,23,1,0x586f79);
    if(p.door){
        Frame door=world.sub(-525.5f-(doorOpen?109.f:0.f),62.8f,0);
        if(!cut&&drawPart(im,cabin_asset::LavDoor,door))return;
        float h=cut?22.f:198.8f;
        im.box(door,0,0,h/2+.6f,108.4f,8.18f,h,0x4f495f);
        im.box(door,0,-3.8f,h/2+.6f,103,1,h-3,0x80788b);
        im.box(door,0,0,h+1,101,6,1,0x756782);
        if(!cut){
            im.pad(door,0,-4.5f,138,71,2,86,1,0xc9bfca);
            im.oval(door.sub(0,-5.7f,149,-90).tilt(90),0,0,0,14,14,1,0x38676e);
            im.box(door,43,-5,97,8,2,37,0x3e364a);
            im.box(door,43,-6,97,3,3,30,0x9f94a7);
            im.box(world,-565,61,203,256,10,6,0x4c4755);
        }
    }
}
inline void locker(Image& im,const Plan& p){
    Frame shelf=Frame{}.sub(-565,-150,0);
    auto text=[&](float y,float z,const char* label,float size,Pixel c){
        stencil(im,{shelf.at(0,y,z),shelf.x,shelf.z,shelf.y},label,size,c);
    };
    const bool detail=!im.camera.planView&&im.camera.camera(shelf.at(0,0,85)).z<780;
    if(!drawPart(im,cabin_asset::Locker,shelf)){
        im.box(shelf,0,-32,92,244,5,183,0xa59aac);
        for(float x:{-120.f,120.f})im.box(shelf,x,0,92,6,70,185,0x7d718b);
        im.box(shelf,0,0,181,244,70,7,0x756981);
        im.box(shelf,0,31,177,224,5,3,0xfff1cc);
        if(detail){
            im.pad(shelf,0,30,189,66,7,16,3,0xdbd0d2);
            text(34,189,"TOOLS",1.65f,0x49435e);
            for(float z:{40.f,104.f,163.f})im.box(shelf,0,-29,z,238,2,4,0x817589);
        }
        for(float z:{9.f,76.f,132.f}){
            im.pad(shelf,0,1,z,240,68,6,3,0x978ea9);
            im.box(shelf,0,34,z,239,4,6,0x706479);
            im.box(shelf,0,36,z+2,235,1,1,0xddd5db);
            if(detail){
                for(float x:{-116.f,-60.f,60.f,116.f})im.box(shelf,x,4,z+6,2,58,6,0x695e78);
                im.box(shelf,0,31,z+8,233,2,2,0xc6bdc9);
                im.box(shelf,0,36,z+2,67,3,9,0xc7bcc7);
                text(38,z+2,z<20?"SERVICE TOOLS":z<90?"CLEANING":"CABIN STORES",1.f,0x443b54);
            }
        }
    }
    // Illustrate stock by shelf. In the simulation the server picks each free slot.
    if(im.camera.planView)return;
    int lower=0,upper=0;
    for(int kind=0;kind<int(toolKinds.size());++kind)for(int i=0;i<p.counts[kind];++i){
        if((kind<3||kind==11)&&lower<7){
            Frame f=shelf.sub(-92+30.f*lower++,12,12,float(p.toolYaw));
            if(kind==0){
                im.oval(f,0,0,0,10,10,47,0xce3d31);
                im.oval(f,0,0,15,10.2f,10.2f,15,0xffdd98);
                im.oval(f,0,0,47,6,6,6,0x454153);
                im.box(f,4,0,54,19,6,4,ink);
                im.box(f,-10,0,39,3,4,29,ink);
                if(detail)stencil(im,{f.at(0,10.5f,23),f.x,f.z,f.y},"FIRE",.85f,0x413445);
            }else if(kind==1){
                im.oval(f,0,0,0,4,4,41,0xdb9d51);
                im.pad(f,0,0,43,24,13,12,3,0x3b3444);
                im.box(f,11,0,43,4,14,14,alloy);
            }else if(kind==2){
                Frame ring={f.at(0,0,13),f.x,f.z,f.y};
                im.oval(ring,0,0,0,12,12,15,0xbab9c3);
                im.oval(ring,0,0,15,8,8,1,0xf1bf75);
                im.oval(ring,0,0,16,6,6,1,0x544659);
            }else{
                im.oval(f,0,0,0,3,3,23,ink);
                Frame horn={f.at(0,3,29),f.x,f.z,f.y};
                im.oval(horn,0,0,0,9,9,10,0x76bdbb);
                im.oval(horn,0,0,10,13,13,4,0xe6ded2);
                im.oval(horn,0,0,14,10,10,1,0x4d8396);
                im.oval(horn,0,0,15,4,4,2,0xffede3);
            }
        }else if((kind==3||kind==4)&&i<2){
            Frame f=shelf.sub(0,kind==3?16.f:-11.f,88+15.f*i,kind==3?0:180);
            im.pad(f,-12,0,0,167,5,5,2,0xe9c080);
            im.box(f,-28,0,0,41,6,6,0x8a6687);
            im.pad(f,80,0,0,38,20,11,5,kind==3?0x4faaaa:0xdca365);
            for(int j=0;j<6;++j)im.box(f,67+j*5.f,9,-3,3,3,7,0xeee1cd);
        }else{
            Frame f=shelf.sub(-89+43.f*(upper%5),upper<5?14.f:-14.f,136);
            ++upper;
            if(kind==5){
                im.pad(f,-9,0,10,32,13,13,5,0x3988a0);
                im.box(f,-9,0,10,7,15,15,0xe4b15f);
                im.oval(f.sub(6,0,10).tilt(90),0,0,0,9,9,11,0xedddbc);
            }else{
                im.pad(f,0,0,7,34,22,14,4,kind==9?0x407c8d:0x6ab9b6);
                im.pad(f,0,0,15,14,15,2,2,0xefe9dd);
            }
        }
    }
}
#include "interior.hpp"
inline void scene(Image& im,const Plan& p){
    const int deck=im.camera.deck;
    // The fuselage remains an orientation reference, never a pickable exterior floor.
    if(deck)im.tag=background;
    if(im.camera.planView)floorOutline(im);else shell(im);
    im.tag=0;
    Frame world{};
    if(deck==2){
        for(float sign:{-1.f,1.f}){
            auto edge=[&](int span,bool leading){
                float t=(span-200.f)/830.f;
                return V{leading?351.f-164.f*t:-292.f+136.f*t,span*sign,
                         float(seatLevel(0,std::max(211,span)))};
            };
            int inner=200;
            for(int outer:{625,650,1030}){
                im.face(edge(inner,false),edge(inner,true),edge(outer,true),edge(outer,false),alloy,false);
                inner=outer;
            }
            im.tag=background;
            im.box(world,72,520*sign,43,347,163,133,steel);
            im.box(world,210,520*sign,64,60,154,135,ink);
            im.tag=0;
            im.box(world,26,340*sign,-16.4f,317,140,3,0x69c3ba);
        }
    }else if(deck==1){
        im.pad(world,350,0,293,1260,193,42,15,alloy);
        im.box(world,350,0,315,1030,162,2,0x45968d);
    }else bulkheads(im);
    furnishings(im,p);
    if(!deck)cockpit(im,p);
    for(size_t i=0;i<p.seats.size();++i){
        const auto& o=p.seats[i];
        if(deck!=layerOf(o))continue;
        const bool crew=o.kind!=18;
        const float scale=o.scalePercent*.01f;
        const float meshZ=std::round((crew?.90f:.92f)*o.scalePercent)*.01f;
        auto f=place(o);
        // Crew mesh origins sit below the deck. Preserve the same cushion
        // contact plane as in the game, including manual lifts and rotations.
        if(crew){
            f.o.z+=20.f+seatContactCm-77.8951f*meshZ;
            f=f.sub(30.f*scale,0,77.8951f*meshZ-seatContactCm*scale);
        }
        f.x=f.x*scale;f.y=f.y*scale;f.z=f.z*scale;
        im.tag=unsigned(i+1);
        Frame cushion=f;
        cushion.z=f.z*(seatContactCm/53.5f*(crew?1.f:meshZ/(.92f*scale)));
        seat(im,cushion,o.kind);
        if(crew)yoke(im,f,68.149f,84.f,9.003f);
        im.tag=0;
    }
    for(size_t i=0;i<p.cargo.size();++i){
        if(deck!=itemLayer(p.cargo[i]))continue;
        im.tag=180+unsigned(i);cargoItem(im,p.cargo[i]);im.tag=0;
    }
    if(deck==itemLayer(p.toilet))washroom(im,p);
    if(deck)return;
    im.tag=deck?background:lockerTag;locker(im,p);im.tag=0;
    if((!im.camera.planView&&(!im.camera.editSeats||im.camera.aisle))||im.camera.showBins)for(int i=0;i<18;++i)if(p.bins[i]>=0){im.tag=200+i;bin(im,i,p.bins[i]);im.tag=0;}
}
// Recolor only samples that already belong to the seat. Its silhouette, the
// depth buffer and every pick ID stay identical to the unselected frame.
inline void outlineSelection(Image& im,int index){
    if(!im.camera.editSeats||index==-1||index< -3||index>=48)return;
    const unsigned id=index==-2?stockLeft:index==-3?stockRight:unsigned(index+1);
    const int w=im.w,h=im.h,r=2*im.ss;
    auto& p=im.pixels;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        size_t i=size_t(y)*w+x;
        if((p[i]>>24)!=id)continue;
        auto edge=[&](int d){
            return x<d||y<d||x>=w-d||y>=h-d||(p[i-d]>>24)!=id||(p[i+d]>>24)!=id||
                   (p[i-size_t(w)*d]>>24)!=id||(p[i+size_t(w)*d]>>24)!=id;
        };
        Pixel rgb=edge(r)?0x0573ff:edge(r+im.ss)?0xc8ffff:blend(p[i],0x06baff,.36f);
        p[i]=(id<<24)|rgb;
    }
}
struct Contact {
    V point{};
    int seat=-1;
    unsigned surface=0;
};
struct Viewport {
    HWND hwnd=nullptr;
    Plan model{};
    Image image;
    Orbit camera;
    POINT last{},press{};
    UINT buttons=0,keys=0,down=0;
    bool dragged=false,painting=false,stroke=false,pending=false,warned=false;
    DWORD pressTime=0;
    Contact queued{};
    bool dirty=true,settling=false;
    int clientWidth=0,clientHeight=0,renderedSelection=-1,preparedDeck=0;
    static constexpr UINT_PTR motionTimer=1,settleTimer=2,clickTimer=3;
    static UINT keyCode(WPARAM key){
        switch(key){
            case 'W':return 1; case 'S':return 2; case 'A':return 4;
            case 'D':return 8; case 'E':return 16; case 'Q':return 32;
            default:return 0;
        }
    }
    void update(){
        dirty=true;
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void prepare(){
        RECT r{};
        GetClientRect(hwnd,&r);
        if(preparedDeck!=camera.deck){
            // Drop a pending cabin click before the new surface receives focus.
            cancelClick();
            preparedDeck=camera.deck;
            camera=Orbit{};
            camera.deck=preparedDeck;
        }
        camera.editSeats=seatMode;
        camera.basis(std::max(1,int(r.right)),std::max(1,int(r.bottom)));
    }
    // During continuous input, limit the number of pixels rasterized per frame.
    // The native-size frame is restored once movement stops, without an idle timer.
    void settleSoon(){
        settling=SetTimer(hwnd,settleTimer,110,nullptr)!=0;
        update();
    }
    void render(int width,int height,bool fast){
        int rw=width,rh=height;
        constexpr size_t movingBudget=1280u*900u;
        const size_t area=size_t(width)*height;
        if(fast&&area>movingBudget){
            double reduction=std::sqrt(double(movingBudget)/area);
            rw=std::max(1,int(std::round(width*reduction)));
            rh=std::max(1,int(std::round(height*reduction)));
        }
        if(!dirty&&renderedSelection==selectedSeat&&image.camera.editSeats==seatMode&&image.camera.deck==camera.deck&&
           clientWidth==width&&clientHeight==height&&
           image.w/image.ss==rw&&image.h/image.ss==rh)return;
        prepare();
        // Camera movement and the home framing always use physical client pixels.
        // Only the sampling density changes, never the eye or the look direction.
        auto view=camera;
        view.home=false;
        image.begin(rw,rh,view,fast);
        scene(image,model);
        renderedSelection=selectedSeat;
        outlineSelection(image,renderedSelection);
        image.resolve();
        clientWidth=width;
        clientHeight=height;
        dirty=false;
    }
    void paint(HDC dc,bool fast){
        RECT r{};
        GetClientRect(hwnd,&r);
        int width=r.right,height=r.bottom;
        if(width<=0||height<=0)return;
        render(width,height,fast);
        int rw=image.w/image.ss,rh=image.h/image.ss;
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=rw;
        info.bmiHeader.biHeight=-rh;
        info.bmiHeader.biPlanes=1;
        info.bmiHeader.biBitCount=32;
        info.bmiHeader.biCompression=BI_RGB;
        const auto* bits=image.ss==1?image.pixels.data():image.resolved.data();
        if(rw==width&&rh==height){
            SetDIBitsToDevice(dc,0,0,width,height,0,0,0,height,bits,&info,DIB_RGB_COLORS);
        }else{
            int old=SetStretchBltMode(dc,COLORONCOLOR);
            StretchDIBits(dc,0,0,width,height,0,0,rw,rh,bits,&info,DIB_RGB_COLORS,SRCCOPY);
            if(old)SetStretchBltMode(dc,old);
        }
    }
    void cancelClick(){
        KillTimer(hwnd,clickTimer);
        pending=false;
    }
    void stop(){
        cancelClick();
        KillTimer(hwnd,motionTimer);
        KillTimer(hwnd,settleTimer);
        settling=false;
        buttons=keys=0;
        if(GetCapture()==hwnd)ReleaseCapture();
    }
    void advance(){
        auto axis=[&](UINT a,UINT b){return (float((keys&a)!=0)-float((keys&b)!=0))*.41f;};
        camera.move(axis(1,2),axis(8,4),axis(16,32));
        update();
    }
    void dragTo(POINT now){
        float dx=float(now.x-last.x),dy=float(now.y-last.y);
        last=now;
        if(buttons==MK_RBUTTON||buttons==MK_MBUTTON){
            float scale=camera.distance/std::max(1.f,camera.focal);
            camera.translate((camera.up*dy-camera.right*dx)*scale);
        }else{
            camera.turn(dx,dy);
        }
        update();
    }
    bool pick(POINT point,V& hit,float& dist,int* seatIndex=nullptr,unsigned* surface=nullptr){
        RECT r{};
        GetClientRect(hwnd,&r);
        if(!PtInRect(&r,point))return false;
        // A resize or a wheel message can arrive immediately before a click,
        // without an intervening paint. Never index the previous frame's depth buffer.
        render(r.right,r.bottom,false);
        int x=point.x*image.ss,y=point.y*image.ss;
        float z=0;
        unsigned tag=0;
        for(int row=0;row<image.ss;++row)for(int col=0;col<image.ss;++col){
            size_t index=size_t(y+row)*image.w+x+col;
            if(image.depth[index]>z){z=image.depth[index];tag=image.pixels[index]>>24;}
        }
        if(z<=0||tag==background)return false;
        if(surface)*surface=tag;
        const auto& v=image.camera;
        dist=1/z;
        float dx=(point.x+.5f)*image.ss-image.w*.5f;
        float dy=(point.y+.5f)*image.ss-image.h*.5f;
        hit=v.eye()-v.back*dist+(v.right*dx-v.up*dy)*(dist/v.focal);
        if(seatIndex){
            *seatIndex=-1;
            if(tag==stockLeft||tag==stockRight){
                *seatIndex=tag==stockLeft?-2:-3;
                const auto& o=model.cockpit[tag==stockLeft?0:1];
                hit.x=float(o.x);hit.y=float(o.y);
            }else if(tag==toiletTag){
                hit={float(model.toilet.x),float(model.toilet.y),0};
            }else if(tag>=128&&tag<128+model.fixtures.size()){
                const auto& o=model.fixtures[tag-128];hit={float(o.x),float(o.y),float(o.z)};
            }else if(tag>=extraTag&&tag<extraTag+model.extras.size()){
                const auto& o=model.extras[tag-extraTag];hit={float(o.x),float(o.y),float(o.z)};
            }else if(tag>=180&&tag<180+model.cargo.size()){
                const auto& o=model.cargo[tag-180];hit={float(o.x),float(o.y),float(o.z)};
            }else if(seatMode&&tag&&tag<=model.seats.size()){
                *seatIndex=int(tag)-1;
                auto o=center(model.seats[*seatIndex]);
                hit.x=float(o.x);hit.y=float(o.y);
            }
        }
        return true;
    }
    void focusAt(POINT point){
        V pos{};float dist=0;
        if(!pick(point,pos,dist))return;
        camera.inspectionRadius=0;
        camera.approach(pos,dist*.52f);
        update();
    }
};
inline Viewport view;
inline void focusCabinet(bool kitchen){
    if(!view.hwnd||view.camera.deck)return;
    view.stop();view.prepare();
    auto& c=view.camera;
    c.home=false;c.aisle=false;c.inspectionRadius=91;
    c.bearing=kitchen?271.f:90.f;c.elevation=7.f;c.lens=1.28f;
    RECT r{};GetClientRect(view.hwnd,&r);
    const float aspect=std::max(1.f,1.42f*r.bottom/std::max(1L,r.right));
    c.orient();c.approach(kitchen?V{866,155,104}:V{-565,-150,96},335.f*aspect);
    view.prepare();view.update();
    if(IsWindowVisible(view.hwnd))SetFocus(view.hwnd);
}
inline void focusFixture(int n){
    const auto& p=view.model;
    if(!view.hwnd||n<0||size_t(n)>=p.fixtures.size()||itemLayer(p.fixtures[n])!=view.camera.deck||!fixturePresent(p,n)||
       (n==17&&!p.moved[17]))return;
    view.stop();view.prepare();
    const auto& o=p.fixtures[n];
    // Frame the front of the appliance, including its handles, as the station turns.
    struct Shot {float height,distance,lens,elevation;};
    static constexpr Shot shots[]={
        {120,118,1.48f,14},{95,280,1.00f,13},{110,127,1.39f,12},
        {125,95,1.42f,14},{42,170,1.25f,20},{42,170,1.25f,20},{66,240,1.15f,21}
    };
    Shot shot=n<7?shots[n]:n==18?Shot{67,200,1.22f,15}:
        n==17?Shot{198,105,1.3f,6}:Shot{186,90,1.35f,38};
    auto& c=view.camera;
    c.home=false;
    c.aisle=false;
    c.inspectionRadius=n==18?107.f:n==1?95.f:n==6?88.f:n==2?57.f:52.f;
    c.bearing=float(o.yaw)+(n==0?-16.f:n==18?-13.f:14.f);
    c.elevation=shot.elevation;
    c.lens=shot.lens;
    c.orient();
    RECT r{};GetClientRect(view.hwnd,&r);
    float aspect=std::max(1.f,float(r.bottom)/std::max(1L,r.right));
    c.approach({float(o.x),float(o.y),shot.height+o.z-originals()[n].z},shot.distance*aspect);
    view.prepare();view.update();
    if(IsWindowVisible(view.hwnd))SetFocus(view.hwnd);
}
inline void sendEdit(UINT msg,Contact hit){
    int prior=pickedSeat;
    pickedSeat=hit.seat;
    SendMessageW(GetParent(view.hwnd),WM_APP+42,msg,reinterpret_cast<LPARAM>(&hit.point));
    pickedSeat=prior;
}
inline void finishEdit(){
    SendMessageW(GetParent(view.hwnd),WM_APP+42,WM_LBUTTONUP,0);
}
inline bool readContact(POINT pt,Contact& contact,bool warn=true){
    float depth=0;
    if(view.pick(pt,contact.point,depth,&contact.seat,&contact.surface))return true;
    if(warn&&!view.warned){
        view.warned=true;
        SendMessageW(GetParent(view.hwnd),WM_APP+43,0,0);
    }
    return false;
}
inline void commitClick(){
    if(!view.pending)return;
    view.cancelClick();
    sendEdit(WM_LBUTTONDOWN,view.queued);
    finishEdit();
}
inline bool (*stackActive)()=nullptr;
inline bool (*selectSurface)(unsigned)=nullptr;
inline void clickAt(POINT pt,UINT down,bool selectOnly=false){
    if(GetTickCount()-view.pressTime>380)return;
    if(down==WM_RBUTTONDOWN){
        V hit{};float depth=0;unsigned tag=0;
        if(view.pick(pt,hit,depth,nullptr,&tag)&&tag)
            SendMessageW(GetParent(view.hwnd),WM_APP+44,tag,0);
        return;
    }
    if(down!=WM_LBUTTONDOWN)return;
    Contact hit;
    if(!readContact(pt,hit,!selectOnly))return;
    // Preserve the depth-tested object ID. Multiple fixtures can share a floor position.
    if(hit.surface&&selectSurface&&selectSurface(hit.surface))return;
    if(selectOnly&&hit.seat==-1)return;
    // Selection and erasing respond on release. Defer an empty left click only
    // long enough to let Windows distinguish it from a double-click to focus.
    DWORD elapsed=GetTickCount()-view.pressTime;
    UINT interval=GetDoubleClickTime();
    if(seatMode&&down==WM_LBUTTONDOWN&&hit.seat==-1&&elapsed<interval){
        view.queued=hit;
        view.pending=SetTimer(view.hwnd,Viewport::clickTimer,interval-elapsed,nullptr)!=0;
        if(view.pending)return;
    }
    sendEdit(down,hit);
    finishEdit();
}
inline void paintAt(POINT pt){
    view.last=pt;
    Contact hit;
    if(!readContact(pt,hit))return;
    UINT action=view.stroke?WM_MOUSEMOVE:view.down;
    view.stroke=true;
    sendEdit(action,hit);
}
inline void endGesture(){
    bool edited=view.stroke,turned=view.dragged;
    view.down=view.buttons=0;
    view.stroke=view.painting=view.dragged=false;
    if(edited)finishEdit();
    if(turned)view.update();
}
inline bool moved(POINT a,POINT b){
    double dx=double(a.x)-b.x,dy=double(a.y)-b.y;
    return dx*dx+dy*dy>9.;
}
inline bool (*handleInput)(UINT,WPARAM,POINT)=nullptr;
inline void (*drawOverlay)(HDC)=nullptr;
inline LRESULT CALLBACK dispatch(HWND window,UINT msg,WPARAM w,LPARAM l){
    POINT cursor={GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    auto& v=view;
    if(handleInput&&handleInput(msg,w,cursor))return 0;
    switch(msg){
    case WM_NCCREATE:v.hwnd=window;return TRUE;
    case WM_NCDESTROY:
        v.stop();v.hwnd=nullptr;v.image=Image{};break;
    case WM_ERASEBKGND:return TRUE;
    case WM_SIZE:
        if(w==SIZE_MINIMIZED||!LOWORD(l)||!HIWORD(l)){v.stop();v.image=Image{};v.dirty=true;}
        else if(v.clientWidth>0)v.settleSoon();
        else v.update();
        return 0;
    case WM_PAINT:{
        PAINTSTRUCT ps{};
        HDC dc=BeginPaint(window,&ps);
        v.paint(dc,v.buttons||v.keys||v.settling);
        if(drawOverlay)drawOverlay(dc);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_PRINT:
    case WM_PRINTCLIENT:v.paint(reinterpret_cast<HDC>(w),false);if(drawOverlay)drawOverlay(reinterpret_cast<HDC>(w));return 0;
    case WM_GETDLGCODE:
        if(Viewport::keyCode(w)||w=='R'||w=='V')return DLGC_WANTMESSAGE;
        return DLGC_WANTARROWS|DLGC_WANTCHARS;
    case WM_LBUTTONDBLCLK:
        if(!paintMode&&!(w&MK_SHIFT)&&!(stackActive&&stackActive())){
            v.cancelClick();
            SetFocus(window);
            v.focusAt(cursor);
            return 0;
        }
        msg=WM_LBUTTONDOWN;
        [[fallthrough]];
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        if(v.down)return 0;
        if(msg==WM_RBUTTONDBLCLK)msg=WM_RBUTTONDOWN;
        if(msg==WM_MBUTTONDBLCLK)msg=WM_MBUTTONDOWN;
        commitClick();
        SetFocus(window);SetCapture(window);v.prepare();
        v.down=msg;
        v.pressTime=GetTickCount();
        v.last=v.press=cursor;
        v.warned=false;
        v.painting=msg==WM_LBUTTONDOWN&&(paintMode||(w&MK_SHIFT));
        if(v.painting)paintAt(cursor);
        return 0;
    case WM_MOUSEMOVE:
        if(!v.down||(v.last.x==cursor.x&&v.last.y==cursor.y))return 0;
        if(v.painting)paintAt(cursor);
        else if(v.dragged||moved(v.press,cursor)){
            v.buttons=v.down==WM_LBUTTONDOWN?MK_LBUTTON:MK_RBUTTON;
            v.dragged=true;
            v.dragTo(cursor);
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        if(v.down!=UINT(msg==WM_LBUTTONUP?WM_LBUTTONDOWN:msg==WM_RBUTTONUP?WM_RBUTTONDOWN:WM_MBUTTONDOWN))
            return 0;
        if(v.painting){
            if(v.last.x!=cursor.x||v.last.y!=cursor.y)paintAt(cursor);
        }else if(!v.dragged&&!moved(v.press,cursor)&&v.down!=WM_MBUTTONDOWN){
            clickAt(v.press,v.down);
        }else if(v.last.x!=cursor.x||v.last.y!=cursor.y){
            v.buttons=v.down==WM_LBUTTONDOWN?MK_LBUTTON:MK_RBUTTON;
            v.dragged=true;
            v.dragTo(cursor);
        }
        endGesture();
        if(GetCapture()==window)ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        endGesture();
        return 0;
    case WM_KILLFOCUS:
    case WM_CANCELMODE:
        v.stop();v.update();return 0;
    case WM_MOUSEWHEEL:
        commitClick();v.prepare();
        v.camera.approach(v.camera.target,v.camera.distance*std::pow(.82f,float(GET_WHEEL_DELTA_WPARAM(w))/WHEEL_DELTA));
        v.settleSoon();return 0;
    case WM_CHAR:
        if(w==26)return SendMessageW(GetParent(window),WM_CHAR,w,l);
        break;
    case WM_KEYDOWN:{
        if(w==VK_ESCAPE)v.cancelClick();else commitClick();
        if(w==VK_DELETE)return SendMessageW(GetParent(window),WM_KEYDOWN,w,l);
        if(w==VK_ESCAPE)return SendMessageW(GetParent(window),WM_KEYDOWN,w,l);
        if(w=='V'&&!v.camera.deck){
            v.stop();v.camera=Orbit{};v.prepare();auto& c=v.camera;
            c.aisle=true;c.home=false;c.bearing=0;c.elevation=6.f;c.lens=.94f;
            c.orient();c.approach(V{732,0,136}-c.back*420.f,420.f);
            v.prepare();v.update();return 0;
        }
        if(w=='R'||w=='V'){v.stop();int deck=v.camera.deck;v.camera=Orbit{};v.camera.deck=deck;v.prepare();v.update();return 0;}
        UINT bit=Viewport::keyCode(w);
        if(!bit)break;
        if(!(v.keys&bit)){
            v.prepare();v.keys|=bit;
            v.advance();
            SetTimer(window,Viewport::motionTimer,16,nullptr);
        }
        return 0;
    }
    case WM_KEYUP:{
        UINT bit=Viewport::keyCode(w);
        if(!bit)break;
        v.keys&=~bit;
        if(!v.keys){KillTimer(window,Viewport::motionTimer);v.update();}
        return 0;
    }
    case WM_TIMER:
        if(w==Viewport::clickTimer)commitClick();
        if(w==Viewport::motionTimer&&v.keys)v.advance();
        if(w==Viewport::settleTimer&&v.settling){
            KillTimer(window,Viewport::settleTimer);
            v.settling=false;
            v.update();
        }
        return 0;
    }
    return DefWindowProcW(window,msg,w,l);
}
inline void shutdown(){
    if(view.hwnd)DestroyWindow(view.hwnd);
    view=Viewport{};
}
inline void hide(){
    if(!view.hwnd)return;
    view.stop();
    ShowWindow(view.hwnd,SW_HIDE);
    view.image=Image{};
    view.clientWidth=view.clientHeight=0;
}
inline void show(HWND parent,RECT bounds,const Plan& plan){
    constexpr auto name=L"APBU.Cabin.Preview3D";
    HINSTANCE instance=GetModuleHandleW(nullptr);
    if(view.hwnd&&GetParent(view.hwnd)!=parent)shutdown();
    if(!view.hwnd){
        WNDCLASSW wc{};
        wc.hInstance=instance;wc.lpfnWndProc=dispatch;wc.lpszClassName=name;
        wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32649));
        wc.style=CS_DBLCLKS;
        if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
        if(!CreateWindowExW(0,name,L"",WS_CHILD|WS_TABSTOP|WS_CLIPSIBLINGS,0,0,0,0,
                            parent,nullptr,instance,nullptr))return;
    }
    bool appearing=!(GetWindowLongPtrW(view.hwnd,GWL_STYLE)&WS_VISIBLE);
    view.model=plan;
    SetWindowPos(view.hwnd,HWND_TOP,bounds.left,bounds.top,
                 std::max(0L,bounds.right-bounds.left),std::max(0L,bounds.bottom-bounds.top),
                 SWP_SHOWWINDOW|SWP_NOACTIVATE);
    view.prepare();view.update();
    if(appearing&&IsWindowVisible(view.hwnd))SetFocus(view.hwnd);
}

#include "catalog_thumbs.hpp"
} // namespace preview
