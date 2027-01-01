#pragma once
// Included inside cabin, after the layout and image conversion helpers.
namespace obj_import {
struct Vertex {
    double p[3];
    int color;
};
struct Face {int a,b,c,color;};

inline bool number(const std::string& text,double& value){
    char* end=nullptr;
    value=std::strtod(text.c_str(),&end);
    return end!=text.c_str()&&!*end&&std::isfinite(value)&&std::abs(value)<=1e12;
}

inline bool index(const std::string& token,int count,int& result){
    // OBJ allows v, v/vt, v//vn and v/vt/vn. Only position indices enter the model.
    const char* s=token.c_str();
    for(int field=0;field<=2;++field){
        if(field==1&&*s=='/'){++s;continue;}
        char* end=nullptr;
        long n=std::strtol(s,&end,10);
        if(end==s||!n||n>100000000||n<-100000000)return false;
        if(!field){
            result=n<0?count+n:n-1;
            if(result<0||result>=count)return false;
        }
        if(!*end)return true;
        if(*end!='/')return false;
        s=end+1;
    }
    return false;
}

// Project each face onto its dominant plane and remove ears, including concave faces.
inline bool triangulate(const std::vector<Vertex>& vertices,std::vector<int>& face,std::vector<Face>& triangles){
    if(face.size()>3&&face.front()==face.back())face.pop_back();
    if(face.size()<3)return false;
    double normal[3]={};
    for(size_t i=0;i<face.size();++i){
        auto a=vertices[face[i]].p,b=vertices[face[(i+1)%face.size()]].p;
        for(int k=0;k<3;++k){
            int u=(k+1)%3,v=(k+2)%3;
            normal[k]+=(a[u]-b[u])*(a[v]+b[v]);
        }
    }
    int axis=0;
    for(int j=1;j<3;++j)if(std::abs(normal[j])>std::abs(normal[axis]))axis=j;
    if(!normal[axis])return true;
    int x=(axis+1)%3,y=(axis+2)%3;
    auto turn=[&](int i,int j,int k){
        auto a=vertices[i].p,b=vertices[j].p,c=vertices[k].p;
        return ((b[x]-a[x])*(c[y]-a[y])-(b[y]-a[y])*(c[x]-a[x]))*(normal[axis]>0?1:-1);
    };
    while(face.size()>=3){
        bool clipped=false;
        for(size_t i=0,n=face.size();i<n;++i){
            int a=face[(i+n-1)%n],b=face[i],c=face[(i+1)%n];
            auto cross=turn(a,b,c);
            if(cross<0)continue;
            if(cross>0){
                bool inside=false;
                for(int d:face)if(d!=a&&d!=b&&d!=c&&turn(a,b,d)>=0&&turn(b,c,d)>=0&&turn(c,a,d)>=0){
                    inside=true;break;
                }
                if(inside)continue;
                int ca=vertices[a].color,cb=vertices[b].color,cc=vertices[c].color;
                triangles.push_back({a,b,c,cb==cc?cb:ca});
                if(triangles.size()>100000)return false;
            }
            face.erase(face.begin()+i);
            clipped=true;break;
        }
        if(!clipped)return false;
    }
    return true;
}

inline bool parse(std::istream& input,std::vector<Vertex>& vertices,std::vector<Face>& triangles){
    std::string line;
    size_t total=0;
    while(std::getline(input,line)){
        total+=line.size()+1;
        if(total>8*1024*1024+1||line.size()>65536||line.find('\0')!=std::string::npos)return false;
        if(line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
        auto comment=line.find('#');
        if(comment!=std::string::npos)line.resize(comment);
        std::istringstream row(line);
        std::string key,token;
        if(!(row>>key))continue;
        if(key=="v"){
            double v[7]={};int n=0;
            while(row>>token){
                if(n>=7||!number(token,v[n]))return false;
                ++n;
            }
            if(n!=3&&n!=4&&n!=6&&n!=7)return false;
            if(vertices.size()>=100000)return false;
            int color=1;
            if(n>=6){
                double range=std::max({v[3],v[4],v[5]})<=1?255:1;
                auto component=[&](int i){return int(std::clamp(v[i]*range,0.0,255.0)+0.5);};
                color=tile_image::nearest(component(3),component(4),component(5));
            }
            // OBJ Y-up to aircraft Z-up, keeping right-handed coordinates.
            vertices.push_back({{v[0],-v[2],v[1]},color});
        }else if(key=="f"){
            std::vector<int> face;
            while(row>>token){
                int i;
                if(face.size()>=64||!index(token,int(vertices.size()),i))return false;
                if(face.empty()||face.back()!=i)face.push_back(i);
            }
            if(!triangulate(vertices,face,triangles))return false;
        }
        // Never open mtllib, texture, script or other referenced files.
    }
    return input.eof()&&!input.bad()&&!triangles.empty();
}

inline bool raster(const std::vector<Vertex>& points,const std::vector<Face>& triangles,
                   std::vector<Cuboid>& out){
    double lo[]={1e13,1e13,1e13},hi[]={-1e13,-1e13,-1e13};
    for(const auto& t:triangles)for(int i:{t.a,t.b,t.c})for(int j=0;j<3;++j){
        lo[j]=std::min(lo[j],points[i].p[j]);hi[j]=std::max(hi[j],points[i].p[j]);
    }
    double size=std::max({hi[0]-lo[0],hi[1]-lo[1],hi[2]-lo[2]});
    if(!(size>0))return false;
    for(int resolution:{15,12,10,8,7,6,5,4,3,2}){
        int n[3],edge[3][16];
        for(int axis=0;axis<3;++axis){
            double fraction=(hi[axis]-lo[axis])/size;
            int half=std::max(1,int(fraction*30+0.5));
            n[axis]=std::max(1,int(fraction*resolution+0.5));
            for(int i=0;i<=n[axis];++i)
                edge[axis][i]=2*((half*i+n[axis]/2)/n[axis])-(axis==2?0:half);
        }
        unsigned char voxels[15][15][15]={};
        auto project=[&](int index,int k){
            return n[k]==1?0:(points[index].p[k]-lo[k])/(hi[k]-lo[k])*(n[k]-1);
        };
        // Barycentric samples are separated by at most half a cell on every axis.
        size_t remaining=6500000;
        bool overloaded=false;
        for(const auto& t:triangles){
            double start[3],u[3],v[3],longest=0;
            for(int k=0;k<3;++k){
                start[k]=project(t.a,k);
                u[k]=project(t.b,k)-start[k];v[k]=project(t.c,k)-start[k];
                longest=std::max({longest,std::abs(u[k]),std::abs(v[k]),std::abs(u[k]-v[k])});
            }
            int count=std::max(1,int(std::ceil(2*longest)));
            size_t cost=(count+1)*(count+2)/2;
            if(cost>remaining){overloaded=true;break;}
            remaining-=cost;
            for(int i=0;i<=count;++i)for(int j=0;j<=count-i;++j){
                auto cell=[&](int k){return int(start[k]+(u[k]*i+v[k]*j)/count+0.5);};
                voxels[cell(2)][cell(1)][cell(0)]=static_cast<unsigned char>(t.color);
            }
        }
        if(overloaded)continue;
        std::vector<Cuboid> parts;
        for(int z=0;z<n[2]&&parts.size()<=24;++z)for(int y=0;y<n[1];++y)for(int x=0;x<n[0];++x){
            int color=voxels[z][y][x];
            if(!color)continue;
            int xx=x+1,yy=y+1,zz=z+1;
            while(xx<n[0]&&voxels[z][y][xx]==color)++xx;
            auto row=[&](int j,int k){
                for(int i=x;i<xx;++i)if(voxels[k][j][i]!=color)return false;
                return true;
            };
            while(yy<n[1]&&row(yy,z))++yy;
            while(zz<n[2]){
                int j=y;
                while(j<yy&&row(j,zz))++j;
                if(j<yy)break;
                ++zz;
            }
            for(int k=z;k<zz;++k)for(int j=y;j<yy;++j)for(int i=x;i<xx;++i)voxels[k][j][i]=0;
            auto center=[&](int k,int a,int b){return (edge[k][a]+edge[k][b])/2;};
            parts.push_back({center(0,x,xx),center(1,y,yy),center(2,z,zz),
                edge[0][xx]-edge[0][x],edge[1][yy]-edge[1][y],edge[2][zz]-edge[2][z],color});
        }
        if(!parts.empty()&&parts.size()<=24){out.swap(parts);return true;}
    }
    return false;
}
} // namespace obj_import

inline bool convertMesh(const std::wstring& path,std::vector<Cuboid>& out,std::wstring& message){
    message=tr(L"Choose a valid OBJ with polygon faces, up to 8 MB, 100,000 vertices and 100,000 triangles.",
               L"请选择含有多边形面的有效 OBJ，最大 8 MB、10 万个顶点及 10 万个三角形。");
    std::error_code ec;
    std::filesystem::path file(path);
    if(!std::filesystem::is_regular_file(file,ec)||std::filesystem::file_size(file,ec)>8*1024*1024||ec)return false;
    std::ifstream input(file,std::ios::binary);
    std::vector<obj_import::Vertex> vertices;
    std::vector<obj_import::Face> triangles;
    if(!input||!obj_import::parse(input,vertices,triangles)||!obj_import::raster(vertices,triangles,out))return false;
    message.clear();return true;
}

inline bool importMesh(HWND owner,std::vector<Cuboid>& out,std::wstring& message){
    message.clear();
    IFileOpenDialog* dlg=nullptr;
    HRESULT hr=CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg));
    std::wstring path;
    if(SUCCEEDED(hr)){
        COMDLG_FILTERSPEC types[]={{L"Wavefront OBJ",L"*.obj"}};
        hr=dlg->SetFileTypes(1,types);
        if(SUCCEEDED(hr))hr=dlg->SetOptions(FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR);
        if(SUCCEEDED(hr))hr=dlg->SetTitle(tr(L"Import OBJ as a block model",L"将 OBJ 导入为方块模型"));
        if(SUCCEEDED(hr))hr=dlg->Show(owner);
        if(SUCCEEDED(hr)){
            IShellItem* item=nullptr;
            hr=dlg->GetResult(&item);
            if(SUCCEEDED(hr)){
                PWSTR name=nullptr;
                hr=item->GetDisplayName(SIGDN_FILESYSPATH,&name);
                if(SUCCEEDED(hr)){path=name;CoTaskMemFree(name);}
                item->Release();
            }
        }
        dlg->Release();
    }
    if(hr==HRESULT_FROM_WIN32(ERROR_CANCELLED))return false;
    if(FAILED(hr)||path.empty()){
        message=tr(L"Could not open this OBJ.",L"无法打开该 OBJ 文件。");
        return false;
    }
    return convertMesh(path,out,message);
}
