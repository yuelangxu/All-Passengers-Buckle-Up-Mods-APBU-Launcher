#pragma once
// Static GLB 2.0 preview. Assets and images are decoded only from the selected file.
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>
#include <vector>
#include <wincodec.h>
#include <wrl/client.h>
#pragma comment(lib,"windowscodecs.lib")
#pragma comment(lib,"ole32.lib")

namespace cabin_asset {
struct Tex { int w=0,h=0; std::vector<uint32_t> pixels; };
struct Vertex { float x,y,z,u,v; uint32_t color; };
struct Face { uint32_t a,b,c; int texture; };
struct Model {
    std::vector<Tex> textures;
    std::vector<Vertex> vertices;
    std::vector<Face> faces;
};

namespace detail {
inline void require(bool ok){if(!ok)throw 1;}

struct Json {
    char kind=0;
    std::string key,text;
    double value=0;
    std::vector<Json> children;
    const Json* find(const char* name) const {
        for(auto& x:children)if(x.key==name)return &x;
        return nullptr;
    }
    const Json& get(const char* name) const {
        auto x=find(name);require(x!=nullptr);return *x;
    }
    const Json& at(size_t i) const {
        require(kind=='['&&i<children.size());return children[i];
    }
    double num() const {require(kind=='n');return value;}
    size_t id() const {
        require(num()>=0&&value<=0xffffffffu&&std::floor(value)==value);
        return size_t(value);
    }
    size_t field(const char* name,size_t fallback=0) const {
        auto x=find(name);return x?x->id():fallback;
    }
    double component(const char* name,int i,double fallback) const {
        auto a=find(name);return a?a->at(i).num():fallback;
    }
};

struct Reader {
    std::string data;
    size_t i=0,budget=65536;
    char take(){require(i<data.size());return data[i++];}
    void ws(){while(i<data.size()&&std::strchr(" \t\r\n",data[i])!=nullptr)++i;}
    std::string quoted(){
        require(take()=='"');
        std::string s;
        for(char c=take();c!='"';c=take()){
            require((unsigned char)c>=32);
            if(c=='\\'){
                c=take();
                if(c=='u'){
                    int n=0;
                    for(int j=0;j<4;++j){
                        int v=take();require(std::isxdigit(static_cast<unsigned char>(v))!=0);
                        n=n*16+(v<='9'?v-'0':std::tolower(v)-'a'+10);
                    }
                    c=n>0&&n<128?char(n):'?';
                }else require(std::strchr("\"\\/bfnrt",c)!=nullptr);
            }
            s+=c;
        }
        return s;
    }
    Json parse(int depth=0){
        require(depth<48&&budget--);
        ws();Json a;char c=take();a.kind=c;
        if(c=='['||c=='{'){
            char end=c=='['?']':'}';
            ws();if(i<data.size()&&data[i]==end){++i;return a;}
            for(;;){
                std::string key;
                if(c=='{'){
                    ws();key=quoted();ws();
                    require(a.children.size()<256&&!a.find(key.c_str())&&take()==':');
                }
                auto b=parse(depth+1);b.key=std::move(key);a.children.push_back(std::move(b));
                ws();char tail=take();if(tail==end)break;
                require(tail==',');
            }
        }else if(c=='"'){--i;a.text=quoted();}
        else{
            size_t start=i-1;
            while(i<data.size()&&!std::strchr(",]} \t\r\n",data[i]))++i;
            auto s=data.substr(start,i-start);
            if(s=="true"||s=="false"||s=="null"){a.kind='b';a.text=std::move(s);}
            else {
                size_t first=c=='-'?1:0;
                require(first<s.size()&&s[first]>='0'&&s[first]<='9'&&s.size()<=64);
                if(s[first]=='0'&&first+1<s.size())require(s[first+1]<'0'||s[first+1]>'9');
                auto dot=s.find('.');
                if(dot!=std::string::npos)require(dot+1<s.size()&&s[dot+1]>='0'&&s[dot+1]<='9');
                auto end=s.data()+s.size();
                auto result=std::from_chars(s.data(),end,a.value);
                require(result.ec==std::errc{}&&result.ptr==end&&std::isfinite(a.value));
                a.kind='n';
            }
        }
        return a;
    }
};

template<class T> inline T read(const char* bytes){
    T result;std::memcpy(&result,bytes,sizeof(result));return result;
}
struct Access {
    const char* data=nullptr;
    size_t count=0,type=0,stride=0,width=0,dim=0;
    bool normalized=false;
    double operator()(size_t i,size_t k=0) const {
        require(i<count&&k<dim);
        const char* p=data+stride*i+k*width;
        if(type==5126)return read<float>(p);
        if(type==5125)return read<unsigned>(p);
        if(type==5123)return read<uint16_t>(p)/(normalized?65535.0:1.0);
        return read<uint8_t>(p)/(normalized?255.0:1.0);
    }
};

using Matrix=std::array<double,16>;
inline Matrix transform(const Json& node){
    require(node.kind=='{');
    for(auto name:{"rotation","translation","scale"})if(auto a=node.find(name))
        require(a->kind=='['&&a->children.size()==(name[0]=='r'?4u:3u));
    Matrix m{};
    if(auto a=node.find("matrix")){
        require(a->children.size()==16&&!node.find("translation")&&!node.find("rotation")&&!node.find("scale"));
        for(int i=0;i<16;++i)m[i]=a->at(i).num();
        require(m[3]==0&&m[7]==0&&m[11]==0&&m[15]==1);
        return m;
    }
    double x=node.component("rotation",0,0),y=node.component("rotation",1,0);
    double z=node.component("rotation",2,0),w=node.component("rotation",3,1);
    require(std::abs(x*x+y*y+z*z+w*w-1)<0.001);
    m={1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y),0,
       2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x),0,
       2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y),0,0,0,0,1};
    for(int i=0;i<3;++i){
        m[12+i]=node.component("translation",i,0);
        for(int k=0;k<3;++k)m[i*4+k]*=node.component("scale",i,1);
    }
    return m;
}


inline uint32_t srgb(double value){
    require(std::isfinite(value)&&value>=0&&value<=1);
    return uint32_t(255*(value<=0.0031308?12.92*value:1.055*std::pow(value,1/2.4)-0.055)+0.5);
}

struct Apartment {
    HRESULT status=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ~Apartment(){if(SUCCEEDED(status))CoUninitialize();}
};
inline Tex image(const char* ptr,size_t size,bool png,size_t& pixels){
    require(size>=12&&size<=16*1024*1024);
    require(png?std::memcmp(ptr,"\x89PNG\r\n\x1a\n",8)==0:std::memcmp(ptr,"\xff\xd8\xff",3)==0);
    Apartment com;
    require(SUCCEEDED(com.status)||com.status==RPC_E_CHANGED_MODE);
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    require(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(factory.GetAddressOf()))));
    ComPtr<IWICStream> stream;
    require(SUCCEEDED(factory->CreateStream(stream.GetAddressOf())));
    require(SUCCEEDED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(ptr)),DWORD(size))));
    ComPtr<IWICBitmapDecoder> decoder;
    const CLSID& cls=png?CLSID_WICPngDecoder:CLSID_WICJpegDecoder;
    require(SUCCEEDED(CoCreateInstance(cls,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(decoder.GetAddressOf()))));
    require(SUCCEEDED(decoder->Initialize(stream.Get(),WICDecodeMetadataCacheOnDemand)));
    ComPtr<IWICBitmapFrameDecode> frame;
    require(SUCCEEDED(decoder->GetFrame(0,frame.GetAddressOf())));
    UINT w=0,h=0;
    require(SUCCEEDED(frame->GetSize(&w,&h))&&w&&h&&w<=4096&&h<=4096&&w*h<=pixels);
    pixels-=w*h;
    ComPtr<IWICFormatConverter> converter;
    require(SUCCEEDED(factory->CreateFormatConverter(converter.GetAddressOf())));
    require(SUCCEEDED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,
                      WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)));
    Tex result;
    result.w=int(w);result.h=int(h);result.pixels.resize(w*h);
    require(SUCCEEDED(converter->CopyPixels(nullptr,w*4,w*h*4,reinterpret_cast<BYTE*>(result.pixels.data()))));
    return result;
}

// Embedded data URIs are allowed only for the two core glTF image formats.
inline std::string base64(const std::string& uri,size_t start){
    require(uri.size()>start&&(uri.size()-start)%4==0);
    std::string bytes;
    bytes.reserve((uri.size()-start)/4*3);
    unsigned carry=0,bits=0,pad=0;
    for(size_t i=start;i<uri.size();++i){
        char c=uri[i];
        if(c=='='){require(++pad<=2);continue;}
        int v=c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:
              c>='0'&&c<='9'?c-'0'+52:c=='+'?62:c=='/'?63:-1;
        require(!pad&&v>=0);
        carry=(carry<<6)|unsigned(v);
        bits+=6;
        if(bits>=8){bits-=8;bytes+=char((carry>>bits)&255);}
    }
    require(bits==pad*2&&(carry&((1u<<bits)-1))==0);
    return bytes;
}
struct Scene {
    const Json& root;
    const char* bytes;
    size_t length;
    Model& out;
    std::vector<bool> seen;
    std::vector<int> imageIds;
    size_t pixelBudget=16*1024*1024;
    const Json& view(size_t id) const {
        auto& v=root.get("bufferViews").at(id);
        size_t base=v.field("byteOffset"),len=v.get("byteLength").id();
        require(v.get("buffer").id()==0&&base<=length&&len&&len<=length-base);
        return v;
    }
    int texture(size_t id){
        size_t source=root.get("textures").at(id).get("source").id();
        require(source<imageIds.size());
        int& index=imageIds[source];
        if(index>=0)return index;
        auto& img=root.get("images").at(source);
        require(out.textures.size()<64);
        auto mime=img.find("mimeType");
        Tex tex;
        if(auto uri=img.find("uri")){
            bool png=uri->text.rfind("data:image/png;base64,",0)==0;
            require(!img.find("bufferView")&&(png||uri->text.rfind("data:image/jpeg;base64,",0)==0));
            require(!mime||mime->text==(png?"image/png":"image/jpeg"));
            auto data=base64(uri->text,uri->text.find(',')+1);
            tex=image(data.data(),data.size(),png,pixelBudget);
        }else{
            auto& v=view(img.get("bufferView").id());
            require(!v.find("byteStride")&&mime&&(mime->text=="image/png"||mime->text=="image/jpeg"));
            tex=image(bytes+v.field("byteOffset"),v.get("byteLength").id(),mime->text=="image/png",pixelBudget);
        }
        index=int(out.textures.size());
        out.textures.push_back(std::move(tex));
        return index;
    }
    Access accessor(size_t id){
        auto& a=root.get("accessors").at(id);
        auto& view=this->view(a.get("bufferView").id());
        require(!a.find("sparse")&&view.get("buffer").id()==0);
        size_t base=view.field("byteOffset"),len=view.get("byteLength").id(),off=a.field("byteOffset");
        require(base+len<=length&&off<len);
        size_t t=a.get("componentType").id(),n=a.get("count").id();
        auto& shape=a.get("type").text;
        size_t d=shape=="SCALAR"?1:shape=="VEC2"?2:shape=="VEC3"?3:shape=="VEC4"?4:0;
        size_t width=t==5121?1:t==5123?2:t==5125||t==5126?4:0;
        size_t step=view.field("byteStride",d*width);
        require(d&&width&&n&&step>=d*width&&step<=252&&step%width==0&&n<=750000);
        require((n-1)*step+d*width<=len-off);
        auto norm=a.find("normalized");
        require(!norm||(norm->kind=='b'&&(norm->text=="true"||norm->text=="false")));
        bool normalized=norm&&norm->text=="true";
        require(!normalized||t==5121||t==5123);
        return {bytes+base+off,n,t,step,width,d,normalized};
    }

    void primitive(const Json& p,const Matrix& m){
        auto mode=p.field("mode",4);
        require((mode==4||mode==5||mode==6)&&!p.find("targets"));
        auto& attrs=p.get("attributes");
        auto pos=accessor(attrs.get("POSITION").id());
        require(pos.type==5126&&pos.dim==3&&pos.count>=3&&pos.count+out.vertices.size()<=250000);
        Access colors,uv,index;
        if(auto a=attrs.find("COLOR_0")){
            colors=accessor(a->id());
            require(colors.count==pos.count&&colors.dim>=3&&(colors.type==5126||colors.normalized));
        }
        int tex=-1;
        double tint[4]={1,1,1,1};
        size_t uvSet=0;
        if(auto id=p.find("material")){
            auto& material=root.get("materials").at(id->id());
            if(auto base=material.find("pbrMetallicRoughness")){
                if(auto f=base->find("baseColorFactor")){
                    require(f->children.size()==4);
                    for(int k=0;k<4;++k){
                        tint[k]=f->at(k).num();
                        require(tint[k]>=0&&tint[k]<=1);
                    }
                }
                if(auto t=base->find("baseColorTexture")){
                    tex=texture(t->get("index").id());
                    uvSet=t->field("texCoord");
                }
            }
        }
        auto coord=attrs.find(("TEXCOORD_"+std::to_string(uvSet)).c_str());
        require(coord||tex<0);
        if(coord){
            uv=accessor(coord->id());
            require(uv.dim==2&&uv.count==pos.count&&(uv.type==5126||uv.normalized));
        }
        if(auto id=p.find("indices")){
            index=accessor(id->id());
            require(index.dim==1&&index.type!=5126&&!index.normalized);
        }
        size_t count=index.count?index.count:pos.count;
        require(count>=3&&(mode!=4||count%3==0));
        size_t triangles=mode==4?count/3:count-2;
        require(triangles<=triangleBudget);
        triangleBudget-=triangles;
        uint32_t start=uint32_t(out.vertices.size());
        for(size_t i=0;i<pos.count;++i){
            double v[3];
            uint32_t color=0;
            for(size_t j=0;j<3;++j){
                v[j]=m[12+j]+pos(i)*m[j]+pos(i,1)*m[4+j]+pos(i,2)*m[8+j];
                require(std::isfinite(v[j])&&std::abs(v[j])<=1e8);
                double channel=colors.count?colors(i,j):1;
                require(channel>=0&&channel<=1);
                color=(color<<8)|srgb(channel*tint[j]);
            }
            if(colors.dim==4)require(colors(i,3)>=0&&colors(i,3)<=1);
            double u=uv.count?uv(i):0,t=uv.count?uv(i,1):0;
            require(std::abs(u)<=1e6&&std::abs(t)<=1e6);
            out.vertices.push_back({float(v[2]),float(v[0]),float(v[1]),float(u),float(t),color});
        }
        auto vertex=[&](size_t i){
            size_t n=index.count?size_t(index(i)):i;
            require(n<pos.count);return start+uint32_t(n);
        };
        double det=m[0]*(m[5]*m[10]-m[9]*m[6])-m[4]*(m[1]*m[10]-m[9]*m[2])+m[8]*(m[1]*m[6]-m[5]*m[2]);
        for(size_t i=0;i<triangles;++i){
            size_t j=mode==4?3*i:i;
            uint32_t a=vertex(mode==6?0:j),b=vertex(j+1),c=vertex(j+2);
            if((det<0)!=(mode==5&&(i&1)))std::swap(a,b);
            auto& A=out.vertices[a];auto& B=out.vertices[b];auto& C=out.vertices[c];
            double x=B.x-A.x,y=B.y-A.y,z=B.z-A.z,u=C.x-A.x,v=C.y-A.y,w=C.z-A.z;
            if(x*v!=y*u||x*w!=z*u||y*w!=z*v)out.faces.push_back({a,b,c,tex});
        }
    }
    size_t triangleBudget=250000;
    void visit(size_t i,const Matrix& parent,int depth){
        require(depth<64&&i<seen.size()&&!seen[i]);seen[i]=true;
        auto& node=root.get("nodes").at(i);
        require(!node.find("skin"));
        auto local=transform(node);
        Matrix m{};
        for(int r=0;r<4;++r)for(int c=0;c<4;++c)for(int j=0;j<4;++j)
            m[c*4+r]+=parent[j*4+r]*local[c*4+j];
        for(double value:m)require(std::isfinite(value)&&std::abs(value)<=1e12);
        if(auto mesh=node.find("mesh")){
            auto& desc=root.get("meshes").at(mesh->id());
            auto& list=desc.get("primitives");
            require(list.kind=='['&&!list.children.empty());
            for(auto& p:list.children)primitive(p,m);
        }
        if(auto children=node.find("children"))for(auto& child:children->children)visit(child.id(),m,depth+1);
    }
};


inline bool parse(std::istream& input,Model& result){
    uint32_t header[5]{};
    require(bool(input.read(reinterpret_cast<char*>(header),sizeof(header))));
    auto total=header[2],n=header[3];
    require(header[0]==0x46546c67&&header[1]==2&&header[4]==0x4e4f534a&&
            n<=8*1024*1024&&n%4==0&&total<=64*1024*1024&&total>=28+n);
    Reader reader{std::string(n,'\0')};
    require(bool(input.read(reader.data.data(),n))&&reader.data.find('\0')==std::string::npos);
    auto root=reader.parse();reader.ws();
    require(reader.i==n&&root.get("asset").get("version").text=="2.0");
    if(auto required=root.find("extensionsRequired")){
        require(required->kind=='[');
        for(auto& ext:required->children)require(ext.text=="KHR_materials_unlit");
    }
    uint32_t bin[2]{};
    require(bool(input.read(reinterpret_cast<char*>(bin),sizeof(bin))));
    require(bin[1]==0x004e4942&&bin[0]==total-28-n&&bin[0]%4==0&&bin[0]);
    auto& buffers=root.get("buffers");
    require(buffers.children.size()==1&&!buffers.at(0).find("uri"));
    size_t length=buffers.at(0).get("byteLength").id();
    require(length<=bin[0]&&bin[0]-length<=3);
    std::string data(bin[0],'\0');
    require(input.read(data.data(),data.size())&&input.peek()==std::char_traits<char>::eof());
    auto& nodes=root.get("nodes");
    require(nodes.kind=='['&&nodes.children.size()<=16384);
    auto imgs=root.find("images");
    if(imgs){
        require(imgs->kind=='['&&imgs->children.size()<=1024);
        for(auto& img:imgs->children)if(auto uri=img.find("uri"))
            require(uri->text.rfind("data:image/png;base64,",0)==0||uri->text.rfind("data:image/jpeg;base64,",0)==0);
    }
    Scene model{root,data.data(),length,result,std::vector<bool>(nodes.children.size()),
                std::vector<int>(imgs?imgs->children.size():0,-1)};
    auto& scene=root.get("scenes").at(root.field("scene"));
    Matrix id={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    auto& roots=scene.get("nodes");
    require(roots.kind=='[');
    for(auto& node:roots.children)model.visit(node.id(),id,0);
    return !result.faces.empty();
}
} // namespace detail

inline bool load(const fs::path& file,Model& out){
    try{
        if(!fs::is_regular_file(file)||fs::file_size(file)>64*1024*1024)return false;
        std::ifstream stream(file,std::ios::binary);
        Model temp;
        if(!stream||!detail::parse(stream,temp))return false;
        out=std::move(temp);
        return true;
    }catch(...){return false;}
}
} // namespace cabin_asset
