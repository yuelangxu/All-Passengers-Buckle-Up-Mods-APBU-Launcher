#pragma once
// Included in cabin after layout_model.hpp. GDI+ is initialized by the launcher.
namespace tile_image {
inline unsigned char nearest(int r,int g,int b){
    int best=INT_MAX;
    unsigned char match=1;
    for(unsigned char i=1;i<=4;++i){
        auto rgb=paints[i];
        int pr=(rgb>>16)&255,pg=(rgb>>8)&255,pb=rgb&255;
        int dr=r-pr,dg=g-pg,db=b-pb,mid=(r+pr)/2;
        int distance=(512+mid)*dr*dr+1024*dg*dg+(767-mid)*db*db;
        if(distance<best){best=distance;match=i;}
    }
    return match;
}

inline bool orient(Gdiplus::Bitmap& image){
    constexpr PROPID orientation=0x0112;
    UINT n=image.GetPropertyItemSize(orientation);
    if(n<sizeof(Gdiplus::PropertyItem)||n>4096)return true;
    std::vector<unsigned char> storage(n);
    auto* item=reinterpret_cast<Gdiplus::PropertyItem*>(storage.data());
    if(image.GetPropertyItem(orientation,n,item)!=Gdiplus::Ok||item->type!=3||item->length<2||!item->value)return true;
    unsigned short tag=0;
    std::memcpy(&tag,item->value,sizeof(tag));
    using namespace Gdiplus;
    const RotateFlipType transforms[]={RotateNoneFlipNone,RotateNoneFlipNone,RotateNoneFlipX,
        Rotate180FlipNone,Rotate180FlipX,Rotate90FlipX,Rotate90FlipNone,Rotate270FlipX,Rotate270FlipNone};
    return tag<2||tag>8||image.RotateFlip(transforms[tag])==Ok;
}

// Try increasingly coarse samples, retaining the original footprint and transparent margins.
inline bool fit(Gdiplus::Bitmap& bitmap,int width,int height,Grid& output,int maxBlocks){
    std::array<Gdiplus::Color,960> source{};
    for(int y=0;y<height;++y)for(int x=0;x<width;++x)
        if(bitmap.GetPixel(x,y,&source[y*width+x])!=Gdiplus::Ok)return false;
    int extent=std::max(width,height),left=(80-width)/2,top=(12-height)/2;
    for(int scale=extent;scale>=1;--scale){
        int cols=std::max(1,(scale*width+extent/2)/extent);
        int rows=std::max(1,(scale*height+extent/2)/extent);
        Grid pixels{};
        for(int j=0;j<rows;++j)for(int i=0;i<cols;++i){
            int x0=(i*width+cols/2)/cols,x1=((i+1)*width+cols/2)/cols;
            int y0=(j*height+rows/2)/rows,y1=((j+1)*height+rows/2)/rows;
            int a=0,r=0,g=0,b=0;
            for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){
                const auto& c=source[y*width+x];
                int alpha=c.GetA();
                a+=alpha;r+=alpha*c.GetR();g+=alpha*c.GetG();b+=alpha*c.GetB();
            }
            if(a<96*(x1-x0)*(y1-y0))continue;
            auto color=nearest(r/a,g/a,b/a);
            for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x)
                pixels[(top+y)*80+left+x]=color;
        }
        auto count=blocks(pixels).size();
        if(count>0&&count<=static_cast<size_t>(maxBlocks)){output=pixels;return true;}
    }
    return false;
}
} // namespace tile_image

inline bool convertTiles(const std::wstring& path,Grid& output,std::wstring& message,int maxBlocks=63){
    using namespace Gdiplus;
    if(maxBlocks<1||maxBlocks>64){
        message=tr(L"The paint budget must be between 1 and 64 rectangles.",L"涂装矩形上限应在 1 至 64 之间。");
        return false;
    }
    message=tr(L"Could not read the image. Choose a PNG, JPEG, BMP or GIF file.",L"无法读取图片。请选择 PNG、JPEG、BMP 或 GIF 文件。");
    Bitmap image(path.c_str(),FALSE);
    GUID type{};
    if(image.GetLastStatus()!=Ok||image.GetRawFormat(&type)!=Ok||
       !(type==ImageFormatPNG||type==ImageFormatJPEG||type==ImageFormatBMP||type==ImageFormatGIF))return false;
    UINT w=image.GetWidth(),h=image.GetHeight();
    if(!w||!h)return false;
    if(w>32767||h>32767||static_cast<unsigned long long>(w)*h>64000000){
        message=tr(L"Resize the image to 64 megapixels or less and under 32,768 pixels per side.",
                   L"请将图片缩小至 6400 万像素以内，且每边小于 32768 像素。");
        return false;
    }
    if(!tile_image::orient(image))return false;
    w=image.GetWidth();h=image.GetHeight();
    double factor=std::min(80.0/w,12.0/h);
    int width=std::max(1,int(w*factor+0.5)),height=std::max(1,int(h*factor+0.5));
    Bitmap scaled(width,height,PixelFormat32bppARGB);
    if(scaled.GetLastStatus()!=Ok)return false;
    {
        Graphics g(&scaled);
        ImageAttributes edge;
        if(g.SetCompositingMode(CompositingModeSourceCopy)!=Ok||
           g.SetInterpolationMode(InterpolationModeHighQualityBicubic)!=Ok||
           g.SetPixelOffsetMode(PixelOffsetModeHalf)!=Ok||
           edge.SetWrapMode(WrapModeTileFlipXY)!=Ok||
           g.DrawImage(&image,Rect(0,0,width,height),0,0,int(w),int(h),UnitPixel,&edge)!=Ok)return false;
    }
    if(!tile_image::fit(scaled,width,height,output,maxBlocks)){
        message=tr(L"No visible pattern fits the paint grid. Try a less transparent image with larger details.",
                   L"图片在涂装网格上没有可见图案。请降低透明度或放大细节。");
        return false;
    }
    message.clear();
    return true;
}

inline bool importTiles(HWND parent,Grid& output,std::wstring& message,int maxBlocks=63){
    message.clear();
    IFileOpenDialog* dialog=nullptr;
    HRESULT hr=CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog));
    std::wstring path;
    if(SUCCEEDED(hr)){
        COMDLG_FILTERSPEC types[]={{tr(L"Images",L"图片"),L"*.png;*.jpg;*.jpeg;*.bmp;*.gif"}};
        hr=dialog->SetFileTypes(1,types);
        if(SUCCEEDED(hr))hr=dialog->SetOptions(FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR);
        if(SUCCEEDED(hr))hr=dialog->SetTitle(tr(L"Import livery image",L"导入机身涂装图片"));
        if(SUCCEEDED(hr))hr=dialog->Show(parent);
        if(SUCCEEDED(hr)){
            IShellItem* selected=nullptr;
            hr=dialog->GetResult(&selected);
            if(SUCCEEDED(hr)){
                PWSTR item=nullptr;
                hr=selected->GetDisplayName(SIGDN_FILESYSPATH,&item);
                if(SUCCEEDED(hr)){path=item;CoTaskMemFree(item);}
                selected->Release();
            }
        }
        dialog->Release();
    }
    if(hr==HRESULT_FROM_WIN32(ERROR_CANCELLED))return false;
    if(FAILED(hr)||path.empty()){
        message=tr(L"Could not open the selected image.",L"无法打开所选图片。");
        return false;
    }
    return convertTiles(path,output,message,maxBlocks);
}
