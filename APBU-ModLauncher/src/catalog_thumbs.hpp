#pragma once
#pragma comment(lib,"msimg32.lib")

// Each entry reuses the cabin renderer and its current model library. The camera
// starts outside the entire object, including the raised countertop appliances.
namespace catalog {
struct Shot {
    int kind,stationId;
    float height,span,bearing,elevation;
};
inline constexpr Shot shots[]={
    {18,-1,55,122, 34,23}, {1,-1,63,142, 36,22}, {2,-1,63,142,-36,22},
    {101,-1,76,177,65,21}, {102,-1,10,270,64,37},
    {22,19,26,80,37,33}, {11,0,113,41,28,21}, {12,1,95,195,29,16},
    {14,2,112,82,-24,23}, {15,3,125,48,27,18}, {17,4,42,89,35,30},
    {28,18,70,147,28,23}, {35,6,68,155,37,26}
};
inline void drawObject(Image& im,const Shot& spec){
    const int kind=spec.kind;
    if(spec.stationId>=0){
        station(im,spec.stationId,Object{0,0,kind,0,kind==14||kind==11?95:kind==15?125:0});
    }else if(kind==101||kind==102){
        cargoItem(im,Object{0,0,kind-100,0});
    }else{
        Frame f;
        f.z=f.z*(seatContactCm/53.5f);
        seat(im,f,kind);
        if(kind!=18)yoke(im,Frame{},68.149f,84.f,9.003f);
    }
}

inline HBITMAP render(HDC dc,const Shot& spec,int w,int h){
    int size=std::clamp(std::max(w,h)*4,128,512);
    Orbit camera;
    camera.bearing=spec.bearing;camera.elevation=spec.elevation;
    camera.lens=2.65f;camera.orient();
    Image im;
    int left=0,right=0,top=0,bottom=0;
    float distance=spec.span*4.25f;
    for(int pass=0;pass<3;++pass){
        camera.approach({0,0,spec.height},distance);
        im.begin(size,size,camera,true);
        drawObject(im,spec);
        // Depth is the coverage mask. It excludes the viewport's gradient and
        // preserves white model pixels and holes between the bars of a rack.
        left=top=size;right=bottom=0;
        for(int y=0;y<size;++y)for(int x=0;x<size;++x){
            if(im.depth[size_t(y)*size+x]<=0)continue;
            left=std::min(x,left);right=std::max(x+1,right);
            top=std::min(y,top);bottom=std::max(y+1,bottom);
        }
        if(left>=right||top>=bottom)return nullptr;
        if(left&&top&&right<size&&bottom<size)break;
        distance*=1.7f;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    info.bmiHeader.biCompression=BI_RGB;
    void* memory=nullptr;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&memory,nullptr,0);
    if(!bitmap)return nullptr;
    auto* pixels=static_cast<Pixel*>(memory);
    const float step=std::max(float(right-left)/w,float(bottom-top)/h)/.92f;
    const float x0=(left+right-w*step)*.5f,y0=(top+bottom-h*step)*.5f;
    // Average premultiplied subpixels once so edges also look clean on selection.
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        unsigned a=0,r=0,g=0,b=0;
        for(int j=0;j<4;++j){
            const float sy=y0+(y+(j+.5f)*.25f)*step;
            if(sy<top||sy>=bottom)continue;
            const size_t row=size_t(sy)*size;
            for(int i=0;i<4;++i){
                const float sx=x0+(x+(i+.5f)*.25f)*step;
                if(sx<left||sx>=right)continue;
                const size_t k=row+size_t(sx);
                if(im.depth[k]<=0)continue;
                Pixel c=im.pixels[k];
                a+=255;r+=(c>>16)&255;g+=(c>>8)&255;b+=c&255;
            }
        }
        pixels[size_t(y)*w+x]=((a+8)/16<<24)|((r+8)/16<<16)|((g+8)/16<<8)|((b+8)/16);
    }
    return bitmap;
}

struct Cache {
    struct Entry {
        HBITMAP image=nullptr;
        int width=0,height=0;
        unsigned revision=0;
    };
    Entry entries[std::size(shots)]{};
    HDC source=nullptr;
    ~Cache(){
        if(source)DeleteDC(source);
        for(auto& e:entries)if(e.image)DeleteObject(e.image);
    }
};
} // namespace catalog

inline void thumbnail(HDC dc,int x,int y,int width,int height,int kind){
    if(!dc||width<=0||height<=0)return;
    static catalog::Cache cache;
    // Retain just one native bitmap per kind, even during continuous resizing.
    const float ratio=std::min(1.f,256.f/std::max(width,height));
    const int w=std::max(1,int(width*ratio+.5f)),h=std::max(1,int(height*ratio+.5f));
    for(size_t i=0;i<std::size(catalog::shots);++i){
        const auto& spec=catalog::shots[i];
        if(spec.kind!=kind)continue;
        auto& e=cache.entries[i];
        if(!e.image||e.revision!=cabin_asset::revision||e.width!=w||e.height!=h){
            HBITMAP next=catalog::render(dc,spec,w,h);
            if(e.image)DeleteObject(e.image);
            e={next,w,h,cabin_asset::revision};
        }
        if(!e.image)return;
        if(!cache.source)cache.source=CreateCompatibleDC(dc);
        if(!cache.source)return;
        auto old=SelectObject(cache.source,e.image);
        if(!old)return;
        BLENDFUNCTION blendMode{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        AlphaBlend(dc,x,y,width,height,cache.source,0,0,w,h,blendMode);
        SelectObject(cache.source,old);
        return;
    }
}
