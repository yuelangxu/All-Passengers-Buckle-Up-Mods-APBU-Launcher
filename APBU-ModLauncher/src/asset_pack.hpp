#pragma once
#include <compressapi.h>
#pragma comment(lib,"cabinet.lib")
#include "asset_glb.hpp"

// Store only validated vertices, triangles and color textures, never source paths,
// artist metadata, external references, node names, or executable content.
namespace cabin_asset {
enum Part { Grill, Fridge, Microwave, Coffee, Passenger, Crew, Yoke, Trolley, Trash,
            Toilet, Rack, Freight, Shelf, Counter, Locker, LavDoor, SickBag, Mask, Monitor, Count };
struct Slot {const wchar_t *en,*cn;float x,y,z;int copies;};
inline constexpr Slot slots[Count]={
    {L"Grill",L"烧烤炉",78,80,140,5},{L"Fridge",L"冰箱",66,69,190,5},
    {L"Microwave",L"微波炉",41,53,32,5},{L"Coffee maker",L"咖啡机",35,35,37,1},
    {L"Passenger seat",L"乘客座椅",75,64,130,48},{L"Crew seat",L"驾驶座椅",75,64,130,50},
    {L"Control yoke",L"操纵杆",65,40,26,50},{L"Trolley",L"餐车",90,52,145,1},
    {L"Waste bin",L"垃圾桶",45,45,86,2},{L"Toilet",L"马桶",77,51,53,5},
    {L"Baggage rack",L"行李货架",168,80,152,8},{L"Freight track",L"货运地轨",263,160,18,8},
    {L"Overhead bin",L"上方行李架",90,74,32,18},{L"Galley cabinetry",L"厨房台面与柜体",64,190,209,1},
    {L"Tool cabinet",L"工具柜",202,65,189,1},{L"Lavatory door",L"洗手间门",108.4f,8.18f,198.8f,1},
    {L"Sick bag",L"呕吐袋",10,32,45,1},{L"Oxygen mask",L"氧气面罩",28,14,14,10},
    {L"Overhead screen",L"机顶屏幕",12,57,39,1}
};
using Library=std::array<Model,Count>;
inline Library library{};
inline unsigned revision=0;
inline bool has(int i){return !library[i].faces.empty();}
inline int used(){int n=0;for(int i=0;i<Count;++i)n+=has(i);return n;}
constexpr size_t limitBytes=64u<<20;
static_assert(sizeof(Vertex)==24&&sizeof(Face)==16);
inline size_t cost(const Model& m){
    size_t result=m.vertices.size()*24+m.faces.size()*16+16;
    for(const auto& t:m.textures)result+=8+4*t.pixels.size();
    return result;
}
inline bool valid(const Model& m,int part){
    if(m.faces.empty()||m.vertices.size()<3||m.vertices.size()>100000||m.faces.size()>100000||
       m.faces.size()*slots[part].copies>600000||m.textures.size()>64)return false;
    for(const auto& t:m.textures)if(t.w<1||t.h<1||t.w>4096||t.h>4096||size_t(t.w)*t.h!=t.pixels.size())return false;
    for(const auto& f:m.faces)if(f.a>=m.vertices.size()||f.b>=m.vertices.size()||f.c>=m.vertices.size()||
       f.texture< -1||f.texture>=int(m.textures.size()))return false;
    for(const auto& v:m.vertices)
        if(!(std::abs(v.x)<=300&&std::abs(v.y)<=300&&std::abs(v.z)<=300&&std::abs(v.u)<65536&&std::abs(v.v)<65536))return false;
    return true;
}
inline bool importPart(int part,const fs::path& path)try{
    Model m;
    if(part<0||part>=Count||!load(path,m)||m.vertices.empty()||m.faces.empty())return false;
    auto lo=m.vertices[0],hi=lo;
    for(const auto &v:m.vertices){
        lo.x=std::min(lo.x,v.x);lo.y=std::min(lo.y,v.y);lo.z=std::min(lo.z,v.z);
        hi.x=std::max(hi.x,v.x);hi.y=std::max(hi.y,v.y);hi.z=std::max(hi.z,v.z);
    }
    auto s=slots[part];
    float div=std::max({(hi.x-lo.x)/s.x,(hi.y-lo.y)/s.y,(hi.z-lo.z)/s.z});
    if(!(div>1e-9f))return false;
    for(auto &v:m.vertices){
        v.x=(v.x-(hi.x+lo.x)*.5f)/div;
        // The preview looks along -X, so screen right is -Y.
        v.y=((hi.y+lo.y)*.5f-v.y)/div;
        v.z=(v.z-lo.z)/div;
    }
    for(auto& face:m.faces)std::swap(face.b,face.c);
    size_t bytes=cost(m)+64;
    for(int i=0;i<Count;++i)if(i!=part)bytes+=cost(library[i]);
    if(!valid(m,part)||bytes>limitBytes)return false;
    library[part]=std::move(m);++revision;return true;
}catch(...){return false;}

inline uint32_t checksum(const std::string& b){
    uint32_t n=2166136261u;
    for(unsigned char c:b)n=(n^c)*16777619u;
    return n;
}
inline bool savePack(const fs::path& path)try{
    if(!used())return false;
    std::string plain;
    auto put=[&](uint32_t v){plain.append(reinterpret_cast<const char*>(&v),4);};
    for(const auto& m:library){
        put(uint32_t(m.vertices.size()));put(uint32_t(m.faces.size()));put(uint32_t(m.textures.size()));
        if(m.faces.empty())continue;
        plain.append(reinterpret_cast<const char*>(m.vertices.data()),24*m.vertices.size());
        plain.append(reinterpret_cast<const char*>(m.faces.data()),16*m.faces.size());
        for(const auto& t:m.textures){
            put(t.w);put(t.h);
            plain.append(reinterpret_cast<const char*>(t.pixels.data()),4*t.pixels.size());
        }
    }
    if(plain.size()>limitBytes)return false;
    std::string out("APBU3DP1");
    uint32_t head[]={uint32_t(plain.size()),checksum(plain)};
    out.append(reinterpret_cast<const char*>(head),8);
    COMPRESSOR_HANDLE h{};SIZE_T size=0;
    if(!CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&h))return false;
    Compress(h,plain.data(),plain.size(),nullptr,0,&size);
    if(!size||size>limitBytes+(1u<<20)){CloseCompressor(h);return false;}
    try{out.resize(16+size);}catch(...){CloseCompressor(h);return false;}
    BOOL ok=Compress(h,plain.data(),plain.size(),out.data()+16,size,&size);
    CloseCompressor(h);if(!ok)return false;
    out.resize(16+size);
    std::wstring err;
    return UpdateModsTxtAtomic(path,out,err);
}catch(...){return false;}
inline bool openPack(const fs::path& path)try{
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    auto end=file.tellg();
    if(end<=16||end>limitBytes+(2u<<20))return false;
    file.seekg(0);char magic[8];uint32_t head[2];
    if(!file.read(magic,8)||std::memcmp(magic,"APBU3DP1",8)||!file.read(reinterpret_cast<char*>(head),8)||
       head[0]<Count*12||head[0]>limitBytes)return false;
    std::string bytes(size_t(end)-16,0),plain(head[0],0);
    if(!file.read(bytes.data(),bytes.size()))return false;
    DECOMPRESSOR_HANDLE d{};SIZE_T length=0;
    if(!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&d))return false;
    BOOL ok=Decompress(d,bytes.data(),bytes.size(),plain.data(),plain.size(),&length);
    CloseDecompressor(d);
    if(!ok||length!=plain.size()||checksum(plain)!=head[1])return false;
    size_t off=0;
    auto take=[&](size_t n){if(n>plain.size()-off)throw 1;off+=n;return plain.data()+off-n;};
    auto get=[&](){uint32_t n;std::memcpy(&n,take(4),4);return n;};
    Library next{};int loaded=0;
    for(int i=0;i<Count;++i){
        uint32_t nv=get(),nf=get(),nt=get();
        if(!nv&&!nf&&!nt)continue;
        if(!nf||nf>100000||nv>100000||nv<3||nt>64)return false;
        auto& m=next[i];
        m.vertices.resize(nv);m.faces.resize(nf);m.textures.resize(nt);
        std::memcpy(m.vertices.data(),take(24*nv),24*nv);
        std::memcpy(m.faces.data(),take(16*nf),16*nf);
        for(auto& t:m.textures){
            t.w=get();t.h=get();
            if(t.w<=0||t.w>4096||t.h<=0||t.h>4096)return false;
            auto src=take(size_t(t.w)*t.h*4);t.pixels.resize(size_t(t.w)*t.h);
            std::memcpy(t.pixels.data(),src,t.pixels.size()*4);
        }
        if(!valid(m,i))return false;
        ++loaded;
    }
    if(!loaded||off!=plain.size())return false;
    library=std::move(next);++revision;return true;
}catch(...){return false;}
inline bool nearby(){
    wchar_t path[32768]{};
    if(!GetModuleFileNameW(nullptr,path,32768))return true;
    auto src=fs::path(path).parent_path()/L"APBU.apbupack";
    std::error_code ec;
    if(!fs::is_regular_file(src,ec))return true;
    return openPack(src);
}
}
