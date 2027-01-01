#pragma once
// Static glTF 2.0, one embedded BIN chunk. No URI, script or material file is opened.
namespace glb {
using obj_import::Vertex;
using obj_import::Face;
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
    void ws(){while(i<data.size()&&std::isspace((unsigned char)data[i]))++i;}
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
                        int v=take();require(std::isxdigit(v)!=0);
                        n=n*16+(v<='9'?v-'0':std::tolower(v)-'a'+10);
                    }
                    c=n<128?char(n):'?';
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
            if(s=="true"||s=="false"||s=="null")a.kind='b';
            else{require((c=='-'||(c>='0'&&c<='9'))&&obj_import::number(s,a.value));a.kind='n';}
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
    double operator()(size_t i,size_t k=0) const {
        require(i<count&&k<dim);
        const char* p=data+stride*i+k*width;
        if(type==5126)return read<float>(p);
        if(type==5125)return read<unsigned>(p);
        if(type==5123)return read<unsigned short>(p);
        return read<unsigned char>(p);
    }
};

using Matrix=std::array<double,16>;
inline Matrix transform(const Json& node){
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

struct Model {
    const Json& root;
    const char* bytes;
    size_t length;
    std::vector<Vertex>& points;
    std::vector<Face>& faces;
    std::vector<bool> seen;
    Access accessor(size_t id){
        auto& a=root.get("accessors").at(id);
        auto& view=root.get("bufferViews").at(a.get("bufferView").id());
        require(!a.find("sparse")&&view.get("buffer").id()==0);
        size_t base=view.field("byteOffset"),len=view.get("byteLength").id(),off=a.field("byteOffset");
        require(base+len<=length&&off<len);
        size_t t=a.get("componentType").id(),n=a.get("count").id();
        auto& shape=a.get("type").text;
        size_t d=shape=="SCALAR"?1:shape=="VEC3"?3:shape=="VEC4"?4:0;
        size_t width=t==5121?1:t==5123?2:t==5125||t==5126?4:0;
        size_t step=view.field("byteStride",d*width);
        require(d&&width&&n&&step>=d*width&&step<=252&&step%width==0&&n<=300000);
        require((n-1)*step+d*width<=len-off);
        return {bytes+base+off,n,t,step,width,d};
    }
    void primitive(const Json& p,const Matrix& m){
        require(p.field("mode",4)==4&&!p.find("targets"));
        auto& attrs=p.get("attributes");
        auto pos=accessor(attrs.get("POSITION").id());
        require(pos.type==5126&&pos.dim==3&&points.size()+pos.count<=100000);
        Access colors,index;
        if(auto a=attrs.find("COLOR_0")){
            colors=accessor(a->id());
            require(colors.count==pos.count&&colors.dim>=3&&colors.type!=5125);
        }
        const Json* factor=nullptr;
        if(auto id=p.find("material")){
            auto& material=root.get("materials").at(id->id());
            if(auto base=material.find("pbrMetallicRoughness"))factor=base->find("baseColorFactor");
        }
        int start=int(points.size());
        for(size_t i=0;i<pos.count;++i){
            double v[3];int rgb[3];
            for(int j=0;j<3;++j){
                v[j]=m[12+j]+pos(i)*m[j]+pos(i,1)*m[4+j]+pos(i,2)*m[8+j];
                require(std::isfinite(v[j])&&std::abs(v[j])<1e12);
                double c=factor?factor->at(j).num():1;
                if(colors.count)c*=colors(i,j)/(colors.type==5121?255.0:colors.type==5123?65535.0:1.0);
                require(std::isfinite(c)&&c>=0&&c<=1);
                rgb[j]=int(255*(c<=0.0031308?12.92*c:1.055*std::pow(c,1/2.4)-0.055)+0.5);
            }
            points.push_back({{v[0],-v[2],v[1]},tile_image::nearest(rgb[0],rgb[1],rgb[2])});
        }
        if(auto id=p.find("indices")){
            index=accessor(id->id());require(index.dim==1&&index.type!=5126);
        }
        size_t count=index.count?index.count:pos.count;
        require(count%3==0&&faces.size()+count/3<=100000);
        auto vertex=[&](size_t i){
            size_t n=index.count?size_t(index(i)):i;
            require(n<pos.count);return start+int(n);
        };
        for(size_t i=0;i<count;i+=3){
            int a=vertex(i),b=vertex(i+1),c=vertex(i+2);
            auto A=points[a].p,B=points[b].p,C=points[c].p;
            bool valid=false;
            for(int j=0;j<3;++j){
                int k=(j+1)%3;
                if((B[j]-A[j])*(C[k]-A[k])!=(B[k]-A[k])*(C[j]-A[j]))valid=true;
            }
            if(valid)faces.push_back({a,b,c,points[b].color==points[c].color?points[b].color:points[a].color});
        }
    }
    void visit(size_t i,const Matrix& parent,int depth){
        require(depth<64&&i<seen.size()&&!seen[i]);seen[i]=true;
        auto& node=root.get("nodes").at(i);
        require(!node.find("skin"));
        auto local=transform(node);
        Matrix m{};
        for(int r=0;r<4;++r)for(int c=0;c<4;++c)for(int j=0;j<4;++j)
            m[c*4+r]+=parent[j*4+r]*local[c*4+j];
        if(auto mesh=node.find("mesh")){
            auto& desc=root.get("meshes").at(mesh->id());
            for(auto& p:desc.get("primitives").children)primitive(p,m);
        }
        if(auto children=node.find("children"))for(auto& child:children->children)visit(child.id(),m,depth+1);
    }
};

inline bool parse(std::istream& input,std::vector<Vertex>& points,std::vector<Face>& faces){
    try{
        unsigned header[5];
        require(bool(input.read(reinterpret_cast<char*>(header),sizeof(header))));
        auto total=header[2],n=header[3];
        require(header[0]==0x46546c67&&header[1]==2&&header[4]==0x4e4f534a&&
                n<=2*1024*1024&&n%4==0&&total<=8*1024*1024&&total>=28+n);
        Reader reader{std::string(n,'\0')};
        require(bool(input.read(reader.data.data(),n)));
        auto root=reader.parse();reader.ws();
        require(reader.i==n&&root.get("asset").get("version").text=="2.0");
        require(!root.find("extensionsRequired")&&!root.find("animations"));
        unsigned bin[2];
        require(bool(input.read(reinterpret_cast<char*>(bin),sizeof(bin))));
        require(bin[1]==0x004e4942&&bin[0]==total-28-n&&bin[0]%4==0);
        auto& buffers=root.get("buffers");
        require(buffers.children.size()==1&&!buffers.at(0).find("uri"));
        size_t length=buffers.at(0).get("byteLength").id();
        require(length<=bin[0]&&bin[0]-length<=3);
        std::string data(bin[0],'\0');
        require(input.read(data.data(),data.size())&&input.peek()==std::char_traits<char>::eof());
        Model model{root,data.data(),length,points,faces,std::vector<bool>(root.get("nodes").children.size())};
        auto& scene=root.get("scenes").at(root.field("scene"));
        Matrix id={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        for(auto& node:scene.get("nodes").children)model.visit(node.id(),id,0);
        return !faces.empty();
    }catch(int){return false;}
}
} // namespace glb
