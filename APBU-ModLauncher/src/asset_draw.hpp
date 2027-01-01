#pragma once
// The native preview and imported parts share depth, clipping and click IDs.
// Clip in camera space, then interpolate UVs and vertex colors over 1/z.
namespace imported {
struct Sample {V p,rgb;float u,v;};
inline Sample cut(const Sample& a,const Sample& b,float t){
    return {a.p+(b.p-a.p)*t,a.rgb+(b.rgb-a.rgb)*t,a.u+(b.u-a.u)*t,a.v+(b.v-a.v)*t};
}
inline void draw(Image& im,const Sample& a,const Sample& b,const Sample& c,
                 const cabin_asset::Tex* tex,float light){
    auto A=a.p,B=b.p,C=c.p;
    float det=(B.y-C.y)*(A.x-C.x)+(C.x-B.x)*(A.y-C.y);
    if(std::abs(det)<.00001f)return;
    float left=std::max(0.f,std::min({A.x,B.x,C.x})),right=std::min(float(im.w),std::max({A.x,B.x,C.x}));
    float top=std::max(0.f,std::min({A.y,B.y,C.y})),bottom=std::min(float(im.h),std::max({A.y,B.y,C.y}));
    if(left>=right||top>=bottom)return;
    float dx=(B.y-C.y)/det,dy=(C.x-B.x)/det,ex=(C.y-A.y)/det,ey=(A.x-C.x)/det;
    for(int y=int(top);y<bottom;++y){
        const float y0=y+.5f-C.y;
        for(int x=int(left);x<right;++x){
            float x0=x+.5f-C.x;
            float wa=dx*x0+dy*y0,wb=ex*x0+ey*y0,wc=1-wa-wb;
            if(wa<-.00001f||wb<-.00001f||wc<-.00001f)continue;
            size_t index=size_t(y)*im.w+x;
            float z=wa*A.z+wb*B.z+wc*C.z;
            if(z<=im.depth[index])continue;
            if(!im.camera.planView){wa*=A.z/z;wb*=B.z/z;wc*=C.z/z;}
            V color=a.rgb*wa+b.rgb*wb+c.rgb*wc;
            Pixel px=0xffffffffu;
            if(tex){
                auto wrap=[](float v,int n){return std::clamp(int((v-std::floor(v))*n),0,n-1);};
                int u=wrap(a.u*wa+b.u*wb+c.u*wc,tex->w),v=wrap(a.v*wa+b.v*wb+c.v*wc,tex->h);
                px=tex->pixels[size_t(v)*tex->w+u];
                if(px<0x80000000u)continue;
            }
            auto channel=[&](float value,int shift){return Pixel(std::clamp(value*((px>>shift)&255)*(light/255.f)+.5f,0.f,255.f))<<shift;};
            im.depth[index]=z;
            im.pixels[index]=channel(color.x,16)|channel(color.y,8)|channel(color.z,0)|(im.tag<<24);
        }
    }
}
}
inline bool drawPart(Image& im,int part,const Frame& frame){
    using namespace imported;
    if(!cabin_asset::has(part))return false;
    const auto& model=cabin_asset::library[part];
    const auto& cam=im.camera;
    const auto& slot=cabin_asset::slots[part];
    auto center=cam.camera(frame.at(0,0,slot.z*.5f));
    float radius=.5f*(slot.x*std::sqrt(dot(frame.x,frame.x))+slot.y*std::sqrt(dot(frame.y,frame.y))+slot.z*std::sqrt(dot(frame.z,frame.z)));
    float nearD=cam.clipDepth();
    if(center.z+radius<nearD)return true;
    float frustum=cam.planView?1/std::max(.00001f,cam.cm*im.ss):(center.z+radius)/std::max(1.f,cam.focal);
    if(std::abs(center.x)>radius+im.w*.5f*frustum||std::abs(center.y)>radius+im.h*.5f*frustum)return true;
    static thread_local std::vector<Sample> points;
    points.resize(model.vertices.size());
    size_t next=0;
    for(auto& v:model.vertices){
        Pixel c=v.color;
        points[next++]={cam.camera(frame.at(v.x,v.y,v.z)),{float((c>>16)&255),float((c>>8)&255),float(c&255)},v.u,v.v};
    }
    for(const auto& f:model.faces){
        const Sample tri[]={points[f.a],points[f.b],points[f.c]};
        Sample poly[5];int n=0;
        for(int k=0;k<3;++k){
            const auto& a=tri[k];const auto& b=tri[(k+1)%3];
            bool inside=a.p.z>=nearD;
            if(inside)poly[n++]=a;
            if(inside!=(b.p.z>=nearD))poly[n++]=cut(a,b,(nearD-a.p.z)/(b.p.z-a.p.z));
        }
        if(n<3)continue;
        auto normal=unit(cross(tri[1].p-tri[0].p,tri[2].p-tri[0].p));
        float key=std::abs(dot(normal,{.34f,-.57f,-.748f}));
        float light=.79f+key*.26f;
        for(int k=0;k<n;++k)poly[k].p=im.project(poly[k].p);
        for(int k=2;k<n;++k)draw(im,poly[0],poly[k-1],poly[k],f.texture<0?nullptr:&model.textures[f.texture],light);
    }
    return true;
}
