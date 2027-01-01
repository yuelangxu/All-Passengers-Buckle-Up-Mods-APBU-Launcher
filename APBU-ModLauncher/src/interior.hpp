#pragma once
// Floor plan and free-look view share the same local fixture frames.
inline unsigned galleyGlyph(char c){
    static constexpr unsigned glyphs[]={
        0x25755,0x65656,0x74447,0x65556,0x74647,0x74644,0x74557,
        0x55755,0x72227,0x11157,0x55655,0x44447,0x57755,0x67775,
        0x75557,0x75644,0x75571,0x75655,0x74717,0x72222,0x55557,
        0x55552,0x55775,0x55255,0x55222,0x71247
    };
    return (c>='A'&&c<='Z')?glyphs[c-'A']:c=='-'?0x00700:c=='?'?0x71202:0;
}
// Limit close inspection shading to the projected bounds of each component.
template<class Draw>
inline void grillRays(Image& im,const Frame& f,V size,Draw draw){
    const auto& c=im.camera;
    float x0=float(im.w),y0=float(im.h),x1=0,y1=0;
    for(float x:{-size.x,size.x})for(float y:{-size.y,size.y})for(float z:{-size.z,0.f}){
        V q=c.camera(f.at(x,y,z));
        q.z=std::max(4.f,q.z);
        auto p=im.project(q);
        x0=std::min(x0,p.x);x1=std::max(x1,p.x);
        y0=std::min(y0,p.y);y1=std::max(y1,p.y);
    }
    int left=std::max(0,int(x0)),top=std::max(0,int(y0));
    int right=std::min(im.w,int(x1)+1),bottom=std::min(im.h,int(y1)+1);
    if(left>=right||top>=bottom)return;
    auto local=[&](V p){return V{dot(p,f.x)/size.x,dot(p,f.y)/size.y,dot(p,f.z)/size.z};};
    V origin=local(c.eye()-f.o),dx=local(c.right)*(1.f/c.focal),dy=local(c.up)*(-1.f/c.focal);
    V start=local(c.back)*(-1.f)+dx*(.5f-im.w*.5f);
    for(int y=top;y<bottom;++y){
        V row=start+dy*(y+.5f-im.h*.5f);
        for(int x=left;x<right;++x)draw(size_t(y)*im.w+x,origin,row+dx*float(x));
    }
}
inline bool grillInk(float x,float y){
    // The two lines have different glyph counts but occupy the same print width.
    bool first=y<.5f;
    x=(x-.117f)*(first?71.f:77.f)/.766f;
    y=(y-(first?.217f:.568f))*34.f;
    if(x<0||x>=(first?71:77)||y<0||y>=7)return false;
    static constexpr unsigned char letters[][7]={
        {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{15,16,16,16,16,16,15},
        {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
        {},{},{31,4,4,4,4,4,31},{},{},{},{},
        {17,25,25,21,19,19,17},{14,17,17,17,17,17,14},{30,17,17,30,16,16,16},
        {},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},
        {17,17,17,17,17,17,14},{17,17,17,17,10,10,4}
    };
    char c=(first?"NOT APPROVED":"FOR CABIN USE")[int(x)/6];
    return c!=' '&&(letters[c-'A'][int(y)]&(16u>>(int(x)%6)))!=0;
}
inline Pixel kettlePaint(V p,bool lid,bool inside,float pixel){
    if(inside){
        // Broad reflections and a smaller bright glint on the dark porcelain lining.
        float x=p.y,y=p.x;
        float r=(x-.38f)*(x-.38f)+(y-.27f)*(y-.27f);
        float q=(x+.52f)*(x+.52f)+(y-.15f)*(y-.15f);
        float a=1.f/(1+16*r),b=1.f/(1+19*q);
        Pixel dark=blend(0x141420,0x4f4352,.76f*a+.36f*b);
        float shine=1.f/(1+98*r);
        return blend(dark,0xffecce,.98f*shine*shine);
    }
    float light=std::clamp(.83f+.77f*p.z+.19f*p.x-.15f*p.y,0.f,1.f);
    Pixel base=blend(0x13233c,0x48aeb0,light);
    float streak=std::max(0.f,1-4.f*(p.y+.38f)*(p.y+.38f));
    base=blend(base,0x83d8cc,.19f*streak*streak*light);
    if(lid||p.x<=0)return base;
    // Parametrize the printed warning in surface coordinates so its border and
    // lettering follow the bowl even when viewed obliquely or from below.
    float u=.5f-p.y/(1.04f-.31f*p.z*p.z),v=(-p.z-.16f)*1.96f;
    if(u<0||u>=1||v<0||v>=1)return base;
    constexpr Pixel black=0x181522;
    if(u<.04f||u>.96f||v<.075f||v>.925f)return black;
    Pixel gold=blend(0xab6227,0xffce43,std::clamp(.45f+.64f*light-.25f*p.y,0.f,1.f));
    if(u>.1f&&u<.9f&&v>.19f&&v<.80f){
        float sum=0;
        for(int i=-1;i<=1;++i)for(int j=-1;j<=1;++j)
            if(grillInk(u+i*pixel*.35f,v+j*pixel*.66f))sum+=1;
        return blend(gold,black,std::min(1.f,sum*.145f));
    }
    return gold;
}
inline void kettleShell(Image& im,const Frame& f,float radius,float height,bool lid,bool close){
    if(!close){
        V previous[17]{};
        for(int j=0;j<=5;++j){
            float r=radius*std::cos(j*pi/10),z=-height*std::sin(j*pi/10);
            V last{},prior{};
            for(int i=0;i<=16;++i){
                V v=f.at(r*std::cos(i*pi/8),r*std::sin(i*pi/8),z);
                if(i&&j)im.face(last,v,previous[i],prior,lid?0x292637:blend(0x439fa4,0x204054,j*.17f));
                prior=previous[i];previous[i]=v;last=v;
            }
        }
        return;
    }
    // Trace both roots of the open half ellipsoid. A far root seen through
    // the opening is an interior surface, never an opaque disc over the lid.
    grillRays(im,f,{radius,radius,height},[&](size_t i,V o,V d){
        float a=dot(d,d),b=dot(d,o),delta=b*b-a*(dot(o,o)-1);
        if(delta<0)return;
        float root=std::sqrt(delta);
        float t=(-b-root)/a;
        bool inside=t<im.camera.clipDepth()||o.z+d.z*t>0;
        if(inside)t=(-b+root)/a;
        if(t<im.camera.clipDepth()||o.z+d.z*t>0||t*im.depth[i]>=1)return;
        im.depth[i]=1/t;
        im.pixels[i]=kettlePaint(o+d*t,lid,inside,t/(im.camera.focal*radius))|(im.tag<<24);
    });
}
inline void grill(Image& im,const Frame& f){
    constexpr Pixel brass=0xf0a35e,metal=0x9790a6,lining=0x292638;
    const auto& c=im.camera;
    float d=c.camera(f.at(0,0,70)).z;
    bool close=!c.planView&&d> -85&&62*c.focal>76*std::max(1.f,d);
    auto rod=[&](V a,V b,float r,Pixel rgb){
        V axis=unit(b-a),u=unit(cross(axis,std::abs(axis.z)<.85f?f.z:f.x)),v=cross(axis,u);
        Frame part{a,u,v,axis};
        if(!close){
            float len=dot(b-a,axis);
            im.box(part,0,0,len*.5f,r*2,r*2,len,rgb);
            return;
        }
        im.oval(part,0,0,0,r,r,dot(b-a,axis),rgb);
        im.oval(part,0,0,0,r,r,0,shade(rgb,.78f));
    };
    if(close){
        // Attenuate existing floor samples, preserving the underlying material,
        // pick IDs and depth. Do not cast onto seats or nearby furnishings.
        grillRays(im,f.sub(0,0,3),{47,44,6},[&](size_t i,V o,V ray){
            if(im.depth[i]<=0)return;
            V v=o+ray*(1/im.depth[i]);
            if(v.z>0||v.z< -1)return;
            float x=47*v.x,y=44*v.y;
            float softness=std::max(0.f,1-(x+4)*(x+4)/1750-y*y/1580);
            float side=std::abs(y)-25,dx=x+16;
            float contact=std::max(0.f,1-dx*dx/64-side*side/25);
            float front=std::max(0.f,1-(x-25)*(x-25)/28-y*y/12);
            Pixel pixel=im.pixels[i];
            im.pixels[i]=(pixel&0xff000000u)|shade(pixel,1-.31f*softness*softness-.53f*(contact+front));
        });
    }
    Frame body=f.sub(0,0,80),lid=f.sub(-30.7f,0,104.5f).tilt(91);
    kettleShell(im,body,31,29,false,close);
    kettleShell(im,lid,28.6f,10.8f,true,close);
    auto rim=[&](const Frame& part,float r,Pixel color){
        int count=close?64:18;
        V last=part.x;
        for(int i=1;i<=count;++i){
            float a=2*pi*i/count;
            V next=part.x*std::cos(a)+part.y*std::sin(a);
            V p=part.o+last*r,q=part.o+next*r;
            im.face(p,q,q+part.z*.7f,p+part.z*.7f,color);
            im.face(p+part.z*.7f,q+part.z*.7f,q+part.z*.7f-next*1.15f,p+part.z*.7f-last*1.15f,color);
            last=next;
        }
    };
    rim(body,31,0x4bb1b2);rim(lid,28.6f,0x254350);
    if(!close)im.box(f.sub(28,0,68).tilt(114),0,0,0,12,22,1,0xeeb043);
    // The grill sits below the rolled lip. Parallel rods run across the opening.
    im.oval(f,0,0,76.6f,30.5f,30.5f,.5f,0x242437);
    int bars=close?19:7;
    for(int j=-bars;j<=bars;++j){
        float x=29.f*j/bars,h=std::sqrt(904-x*x);
        if(close)rod(f.at(x,-h,77.7f),f.at(x,h,77.7f),.56f,0x6c6174);
        else im.box(f,x,0,77.7f,2,2*h,1,0x736c7e);
    }
    if(close){
        rod(f.at(-6,20,79.65f),f.at(2,25,79.65f),1.65f,0xd95939);
        rod(f.at(2,25,79.65f),f.at(2.35f,25.2f,79.65f),1.28f,0xec784e);
        rod(lid.at(0,0,-10.8f),lid.at(0,0,-6),.8f,metal);
        rod(lid.at(0,-10,-6),lid.at(0,10,-6),.93f,metal);
        im.oval(lid,2,0,-10.7f,.65f,.65f,1,0xe3aa60);
        im.oval(lid,-18,0,-10,1.52f,1.5f,3,metal);
        rod(lid.at(-28,-1,-1),lid.at(-28,1,-1),1.5f,0xe36237);
    }
    im.oval(f,0,0,44,10,10,1.7f,0x6c6a85);
    im.oval(f,0,0,45.8f,8.7f,8.7f,.3f,0x444254);
    rod(f.at(0,0,45),f.at(0,0,52),1.25f,lining);
    rod(f.at(-16,-26,5.6f),f.at(-16,26,5.6f),.6f,metal);
    for(float s:{-1.f,1.f}){
        if(close)for(float x:{-3.f,3.f})rod(f.at(x,29*s,74),f.at(x,33.8f*s,74),.67f,metal);
        rod(f.at(-5,33.8f*s,74),f.at(5,33.8f*s,74),1.22f,brass);
        rod(f.at(-8,13*s,55),f.at(-16,23*s,5.6f),.94f,0x79748a);
        if(close)rod(f.at(-16,22*s,6),f.at(22,0,15),.32f,0x68647e);
        Frame wheel=f.sub(-16,25*s,5.6f,90*s).tilt(90);
        im.oval(wheel,0,0,-1.7f,5.6f,5.6f,3.4f,lining);
        im.oval(wheel,0,0,-1.8f,5.5f,5.5f,0,lining);
        for(float side:{-1.f,1.f})im.oval(wheel,0,0,2*side,2,2,0,0xc2b2ae);
    }
    rod(f.at(14,0,55),f.at(25,0,1),1.03f,0xc4b0b1);
    im.oval(f,25,0,0,1.47f,1.47f,2.5f,lining);
}
// Front panels use screen-readable axes across, up and out of the appliance.
inline Frame fascia(const Frame& f,float depth,float z){
    return {f.at(depth,0,z),f.y*(-1),f.z,f.x};
}
inline void decal(Image& im,const Frame& f,float x,float y,float z,float w,float h,Pixel rgb){
    V a=f.at(x-w*.5f,y-h*.5f,z),b=a+f.x*w;
    im.face(a,b,b+f.y*h,a+f.y*h,rgb,false);
}
// Tiny three-column lettering only needs geometry at close inspection distances.
inline void stencil(Image& im,const Frame& f,const char* text,float step,Pixel rgb){
    float d=im.camera.camera(f.o).z;
    if(im.camera.planView||d<=0||step*im.camera.focal<.45f*d)return;
    int length=0;while(text[length])++length;
    for(int i=0;i<length;++i){
        unsigned bits=galleyGlyph(text[i]);
        for(int row=0;row<5;++row){
            unsigned mask=(bits>>(4*(4-row)))&7u;
            for(int col=0;col<3;){
                if(!(mask&(4u>>col))){++col;continue;}
                int first=col++;
                while(col<3&&(mask&(4u>>col)))++col;
                float mid=4.f*i-2.f*length+1.f+.5f*(first+col-1);
                decal(im,f,mid*step,(2-row)*step,0,step*(col-first),step*1.02f,rgb);
            }
        }
    }
}
inline void galley(Image& im){
    constexpr Pixel body=0x837188,door=0x584960,inset=0x382e46,latch=0x242231,edge=0xa497aa;
    const Frame f=Frame{}.sub(905,154,0,270);
    const Frame front=fascia(f,30,0);
    // The whole cabinet is fixed to the airframe, independent of all movable appliances.
    im.box(f,0,0,45,58,190,90,body);
    im.box(f,0,0,3,60,189,6,latch);
    im.pad(f,2,0,92,66,192,6,2,0x75667f);
    im.box(f,35,0,92,1,192,1.2f,edge);
    im.box(f,32,0,99,1.3f,185,1.4f,rail);
    for(float side:{-1.f,1.f}){
        im.box(f,32,92*side,97,1.5f,1.5f,5,rail);
        im.box(f,1,side*95,46,63,2,92,door);
    }
    for(float x:{-62.f,0.f,62.f}){
        im.pad(front,x,78,0,60,21,4,2,door);
        im.pad(front,x,35,0,60,60,4,2,door);
        im.box(front,x,78,2.2f,26,10,1,latch);
        im.pad(front,x,78,3.4f,19,2,2,1,edge);
        if(x==0){
            im.pad(front,x,49,2.3f,44,14,2,2,latch);
            decal(im,front,x,49,3.4f,41,11,0x948194);
            stencil(im,front.sub(x,49,3.6f),"TRASH",1.3f,0x242134);
            im.box(front,x,29,2.4f,42,19,1,0x151422);
        }else{
            im.box(front,x,35,2.2f,50,49,1,inset);
            im.pad(front,x-24,49,3,3,18,3,1,latch);
            for(int i=0;i<3;++i)im.box(front,x,20+i*4.f,3,33,1.3f,1,latch);
        }
    }
    // Cut the overhead shelves and backsplash away when viewed from behind or above.
    if(im.camera.planView||dot(im.camera.eye()-f.o,f.x)<15||im.camera.elevation>32)return;
    im.box(f,-22,0,148,3,190,107,0x706074);
    im.box(f,-20,0,136,1,173,1.5f,edge);
    im.box(f,-2,0,178,45,190,51,body);
    im.box(f,14,0,151,9,181,2,inset);
    im.box(f,18,0,150,6,172,2,0xffefe3);
    im.box(f,3,-96,102,56,4,204,door);
    im.box(f,3,-173,102,56,4,204,door);
    im.box(f,3,-134,198,56,75,6,body);
    im.pad(front,134,201,0,35,10,3,1,door);
    stencil(im,front.sub(134,201,1.7f),"COLD-ISH",.8f,0xe4cfda);
    for(float x:{-46.5f,46.5f}){
        im.pad(front,x,178,-7,91,48,6,2,door);
        im.box(front,x,182,-3.7f,81,32,1,inset);
        im.pad(front,x,182,-2,38,8,2,1,0x3b4b58);
        stencil(im,front.sub(x,182,-.8f),x<0?"SERVICEWARE":"DRY STORES",.69f,0xffebe1);
        im.box(front,x,159,-3,19,8,2,latch);
        im.box(front,x,160,-1,13,3,2,edge);
        for(float side:{-1.f,1.f})im.box(front,x+side*40,199,-3,4,5,2,edge);
    }
}
inline void coffee(Image& im,const Frame& f){
    constexpr Pixel dark=0x282637,mid=0x4a455b;
    im.pad(f,0,0,3,33,35,5,2,dark);
    im.pad(f,-10,0,17,13,31,29,2,mid);
    im.pad(f,0,0,30,32,35,11,3,mid);
    im.pad(f,0,0,35,27,32,2,1,dark);
    Frame front=fascia(f,16,30);
    im.pad(front,0,0,0,32,10,3,2,dark);
    im.oval(front,10,0,1.5f,3.6f,3.6f,1,0x171825);
    im.oval(front,10,0,2.6f,2.7f,2.7f,1,0xffe66a);
    im.oval(front,-10,0,1.5f,2.6f,2.6f,1.3f,0x161525);
    for(float x:{-12.f,-8.f,-4.f})im.oval(front,x,2,2.9f,.42f,.42f,0,0xe9c6b6);
    im.oval(f,6,0,23,3.5f,4,2,dark);
    Frame plate=fascia(f,-3,15);
    im.pad(plate,0,0,1,21,14,2,1,0xaba1b2);
    im.pad(plate,0,-2,2.1f,6,4,1,1,dark);
    im.oval(plate,3,-2,2.2f,1.7f,1.7f,.1f,dark);
    im.oval(plate,3.2f,-2,2.4f,.9f,.9f,.1f,0xaba1b2);
    for(float x:{-1.f,1.f})for(int i=0;i<3;++i)decal(im,plate,x+(i==1?.5f:0),1.5f+i,2.2f,.65f,1.2f,dark);
    for(int j=-4;j<=4;++j)im.box(f,7,j*2.3f,5.6f,13,.8f,.5f,rail);
    for(float x:{-13.f,13.f})im.box(front,x,-27,1,3,2,2,x>0?0xc63848:0x9a5c36);
}
inline void refrigerator(Image& im,const Frame& f){
    constexpr Pixel dark=0x222239,rim=0x494559,silver=0xd2bbcc;
    im.pad(f,-3,0,94,56,68,182,5,rim);
    Frame front=fascia(f,26,95);
    im.pad(front,0,0,0,67,185,5,4,0x141326);
    im.pad(front,0,-3,3,66,154,6,4,0x39364e);
    im.pad(front,0,82,3,66,15,6,4,dark);
    im.pad(front,0,-86,3,66,11,6,3,0x131422);
    // Brushed steel catches a soft diagonal highlight above the single door.
    for(int i=0;i<28;++i){
        float t=i/27.f;
        decal(im,front,0,-72+5.15f*i,6.06f,63,5.17f,blend(0x2c2b46,0x93879b,t*t));
    }
    im.pad(front,0,-61,6.3f,59,22,2,3,rim);
    im.box(front,0,-55,7.5f,59,2,1,0xa997aa);
    im.box(front,0,-63,7.5f,54,12,1,dark);
    for(int i=0;i<3;++i)decal(im,front,0,-67+i*3.f,8.1f,44,1,0x37344b);
    for(float y:{-31.f,50.f})im.pad(front,25,y,8,9,14,4,2,rim);
    im.pad(front,25,8,11,5,82,5,2,dark);
    decal(im,front,25,53,10.1f,4,1.6f,0xdb7840);
    for(int i=0;i<3;++i)decal(im,front.sub(-28,82,6.4f,60*i),0,0,0,7,1.2f,0xf5e8df);
    stencil(im,front.sub(-4,82,6.4f),"COLD-ISH",1.1f,0xffece1);
    im.pad(front,24,82,6.3f,13,8,1,1,0x181729);
    stencil(im,front.sub(24,82,7),"OK?",.78f,0x48de85);
    static constexpr Pixel magnets[]={0xed4657,0xb19aaf,0x44b768,0x3478ce};
    static constexpr const char* letters[]={"H","E","L","P"};
    for(int i=0;i<4;++i)stencil(im,front.sub(-23+9.f*i,51+2.f*(i%2),6.4f,i%2?-12:8),letters[i],1.55f,magnets[i]);
    auto note=front.sub(-11,23,6.4f,6);
    decal(im,note,0,0,0,20,20,0xb091a4);
    stencil(im,note.sub(0,1,.1f),"OUT OF",.62f,dark);
    stencil(im,note.sub(0,-4,.1f),"ICE",.67f,dark);
    im.oval(note,0,8,.3f,2.3f,2.3f,1,0xda3444);
    auto photo=front.sub(8,-4,6.4f,-9);
    decal(im,photo,0,0,0,16,19,silver);
    decal(im,photo,0,2,.1f,14,12,0x3162b3);
    decal(im,photo,0,-3,.2f,14,3,0x35945d);
    im.oval(photo,3,4,.2f,2,2,0,0x908199);
    decal(im,front.sub(-11,-36,6.4f,18),0,0,0,21,5,silver);
    auto heart=front.sub(-19,-7,6.4f,-12);
    for(float x:{-2.f,2.f})im.oval(heart,x,1,0,2.5f,2.5f,0,0x927289);
    V tip=heart.at(0,-5,0);
    im.face(tip,heart.at(-4,0,0),heart.at(4,0,0),tip,0x927289,false);
}
inline void microwave(Image& im,const Frame& f){
    constexpr Pixel dark=0x242134,steelBlue=0x8b839a,interior=0x11101d;
    im.pad(f,-2,0,112,36,53,30,3,steelBlue);
    Frame front=fascia(f,16,112);
    im.pad(front,0,0,0,52,29,3,3,0xe1d8db);
    im.pad(front,-6,0,1.5f,37,26,1.5f,2,dark);
    decal(im,front,-6,0,2.3f,34,23,interior);
    im.oval(front,-6,1,2.5f,1.6f,1.6f,.3f,0xc36028);
    im.oval(front,-5,3,2.5f,.6f,.6f,.3f,0xc36028);
    im.oval(front,-8,0,2.5f,.5f,.5f,.3f,0xf3a257);
    im.oval(front,-6,-10.5f,2.5f,11,.8f,.3f,0xb2acbe);
    im.pad(front,19,0,1.7f,13,29,4,3,dark);
    for(int i=0;i<7;++i){
        float a=(i*35.f-15.f)*rad;
        im.oval(front,19+5.4f*std::cos(a),5+5.4f*std::sin(a),3.9f,.34f,.34f,0,0xf4ebe2);
    }
    im.oval(front,19,5,3.9f,4.4f,4.4f,.8f,alloy);
    im.oval(front,19,5,4.8f,4,4,1.3f,0x686885);
    decal(im,front.sub(19,5,6.2f,57),0,0,0,7,1,0xffe8d9);
    stencil(im,front.sub(19,-4,3.9f),"START",.39f,0xffede0);
    im.oval(front,19,-9,3.9f,2.9f,2.9f,1.5f,0xc9bcc6);
    im.oval(front,19,-9,5.5f,1.4f,1.4f,.1f,0xacffcf);
    for(float x:{-18.f,18.f})im.box(f,10,x,96,5,5,2,dark);
    for(int j=0;j<5;++j)im.box(f,8,-26.5f,106+j*2.3f,7,.5f,1,dark);
    // The open door pivots past a right angle so the dial and cavity remain visible.
    Frame door=front.sub(-24,0,1);
    door.x=front.x*(-.29f)+front.z*.957f;
    door.z=front.x*.957f+front.z*.29f;
    im.pad(door,18,0,0,36,29,5,2,steelBlue);
    for(float side:{-1.f,1.f}){
        im.box(door,18,0,side*2.7f,30,23,1,dark);
        im.box(door,18,0,side*3.3f,25,19,1,interior);
    }
}
inline void wasteBin(Image& im,const Frame& f){
    // The front (+X) gets the flap lip, while the pivot sits at the rear.
    constexpr Pixel shell=0x73738c,base=0x343145,rubber=0x2a2634;
    constexpr Pixel lid=0x989ab6,flap=0xf2dcc6,green=0x52ba8e;
    if(im.camera.planView){
        im.pad(f,-15,0,87,5,34,1,2,base);
        im.pad(f,-1,0,88,19,28,1,2,flap);
        im.box(f,18,0,88,7,31,1,green);
        im.face(f.at(11,-6,89),f.at(19,0,89),f.at(11,6,89),f.at(11,-6,89),0xfef6de,false);
    }
    if(drawPart(im,cabin_asset::Trash,f))return;
    im.pad(f,0,0,6,39,39,12,6,base);
    im.pad(f,0,0,37,41,41,64,5,shell);
    im.pad(f,0,0,68,44,44,7,6,rubber);
    im.pad(f,0,0,75,45,45,11,7,lid);
    im.pad(f,-2,0,80,28,35,2,3,base);
    im.pad(f,-14,0,82,5,35,4,2,rubber);
    im.pad(f.sub(-1,0,83).tilt(10),0,0,0,21,30,3,2,flap);
    if(im.camera.planView)return;
    Frame front{f.at(20.65f,0,38),f.y,f.z,f.x};
    im.oval(front,0,0,0,13,13,.45f,0xfff3dc);
    im.pad(front,0,30,1,25,4,2,1,base);
    im.pad(front,-9,35,2,10,4,1,1,flap);
    const bool close=im.camera.camera(front.o).z<im.camera.focal*1.7f;
    if(close){
        Frame top{f.at(-1,0,84.85f),f.y,f.x*(-1.f)+f.z*.1763f,f.z};
        stencil(im,top,"PUSH",1.21f,base);
        stencil(im,front.sub(0,-18,.4f),"FEED ME",.94f,0xffefdc);
    }
    for(int i=0;i<3;++i){
        Frame r=front.sub(0,0,.62f,120.f*i);
        im.face(r.at(-5,-8,0),r.at(4,-8,0),r.at(4,-4,0),r.at(-5,-4,0),green,false);
        im.face(r.at(3,-10,0),r.at(9,-6,0),r.at(3,-2,0),r.at(3,-10,0),green,false);
    }
}
inline void station(Image& im,int n,const Object& o){
    Frame f=place(o).sub(0,0,n==0||n==2?-95.f:n==3?-125.f:0.f);
        static constexpr int byStation[]={cabin_asset::Coffee,cabin_asset::Fridge,cabin_asset::Microwave,
            cabin_asset::SickBag,cabin_asset::Trash,cabin_asset::Trash,cabin_asset::Trolley};
        if(n>=7&&n<17&&im.camera.planView&&!im.camera.showMasks){return;}
        if(n!=19&&n!=4&&n!=5){
            int part=n<=6?byStation[n]:n==17?cabin_asset::Monitor:n==18?cabin_asset::Grill:cabin_asset::Mask;
            float h=n==0||n==2?95.f:n==3?102.f:n==17?178.f:n>=7&&n<17?183.f:0.f;
            if(drawPart(im,part,f.sub(0,0,h))){return;}
        }
        if(n==18){
            grill(im,f);
        }else if(n==19){
            Plan extra;extra.toilet=o;extra.door=false;washroom(im,extra);
        }else if(n<=2){
            if(n==0)coffee(im,f.sub(0,0,95));
            else if(n==1)refrigerator(im,f);
            else microwave(im,f);
        }else if(n==3){
            im.pad(f,0,0,125,10,32,45,3,0x4490a0);im.box(f,6,0,132,3,28,26,trim);
        }else if(n<=5){
            wasteBin(im,f);
        }else if(n==6){
            im.pad(f,0,0,2,90,52,4,6,ink);im.pad(f,0,0,55,86,48,92,5,0x509593);
            for(float y:{-23.f,23.f})im.box(f,0,y,109,84,4,40,alloy);
            im.pad(f,0,0,129,88,49,5,4,steel);
            for(float y:{-26.f,0.f,26.f})im.pad(f,y,-8,132,22,23,3,3,0xe1ae77);
            for(float y:{-28.f,-10.f,10.f,28.f})im.oval(f,y,15,132,6,6,12,trim);
        }else if(n==17){
            im.pad(f,0,0,198,12,57,39,4,ink);im.box(f,7,0,198,3,49,33,0x4b9ec2);
        }else if(!im.camera.planView||im.camera.showMasks){
            im.box(f,0,0,186,28,14,6,ink);im.oval(f,0,0,190,9,8,4,0xffbc69);
        }
}
inline void rackMeal(Image& im,const Frame& tray,bool hot){
    // Show the settled meal on the upper deck, not its initial drop height.
    const bool close=!im.camera.planView&&im.camera.camera(tray.o).z<im.camera.focal*1.65f;
    constexpr Pixel trayEdge=0x353951;
    const Pixel lid=hot?0xf19945:0x8cd8e8;
    if(!close){
        im.box(tray,0,0,4,32,40,8,trayEdge);
        im.box(tray,0,0,8,29,37,1.5f,lid);
        if(hot)im.box(tray,0,-9,9,25,4,1,0xffdba4);
        else im.box(tray,0,0,9,10,37,1,0xdaf4ff);
        return;
    }
    im.pad(tray,0,0,2,31,39,4,3,trayEdge);
    im.pad(tray,0,0,4.3f,32,40,1.1f,3,0xcbd0dc);
    if(!hot){
        im.pad(tray,0,0,5.2f,31,39,1.4f,3,0x55516c);
        im.pad(tray,0,0,6,24,38,.5f,2,0xeddaca);
        im.box(tray,-8,0,6.4f,3,38,.4f,lid);
        im.box(tray,0,0,6.4f,17,3,.45f,0x344761);
        im.box(tray,0,19.4f,5.4f,6,2,1.8f,0xf0a257);
        return;
    }
    im.pad(tray,0,6,6,28,24,3,2,0x853f34);
    for(int i=0;i<3;++i){
        auto row=tray.sub(0,7.f*i-.8f,8,i%2?7:-7);
        for(float x:{-8.f,0.f,8.f})im.pad(row,x,0,0,6,4,2.8f,1.5f,i==1?0xf2bc6b:lid);
    }
    im.oval(tray,-7,-12,5,5,5,4,0xe6ac68);
    im.pad(tray,7,-12,6,12,10,2,2,0x71a661);
}
inline void furnishings(Image& im,const Plan& plan){
    const int deck=im.camera.deck;
    if(!deck&&!drawPart(im,cabin_asset::Counter,Frame{}.sub(905,154,0,270)))galley(im);
    const size_t stock=plan.fixtures.size();
    for(size_t k=0;k<stock+plan.extras.size();++k){
        int n=int(k);
        if(k<stock&&!fixturePresent(plan,n))continue;
        if(k>=stock){
            int kind=plan.extras[k-stock].kind;
            n=kind==22?19:kind==11?0:kind==17?4:fixtureIndex(kind);
        }
        if(n==17&&!plan.moved[17])continue;
        const auto& o=k<stock?plan.fixtures[k]:plan.extras[k-stock];
        if(itemLayer(o)!=deck)continue;
        im.tag=k<stock?128u+unsigned(k):extraTag+unsigned(k-stock);
        station(im,n,o);
        im.tag=0;
    }
    for(const auto& v:plan.stores){
        const Object* rack=mealRack(plan,v);
        if(!rack||itemLayer(*rack)!=deck)continue;
        const Frame f=place(*rack);
        // A click on the tray should hit the same rack as a click on its frame.
        im.tag=180u+static_cast<unsigned>(rack-plan.cargo.data());
        for(int i=0;i<2;++i){
            bool hot=v.mode==2||(v.mode==3&&i==1);
            rackMeal(im,f.sub(i?38.f:-38.f,0,rackShelfZ),hot);
        }
        im.tag=0;
    }
}
inline void floorOutline(Image& im){
    Frame f{};
    im.box(f,-75,0,-8,2150,400,16,0x92a7b9);
    im.box(f,-76,0,.02f,2148,383,.04f,0xaabac8);
    im.box(f,194,0,1,1602,78,1,0x748fa6);
    for(float side:{-1.f,1.f}){
        im.box(f,-75,side*201,11,2150,13,22,0x405570);
        im.box(f,-75,side*197,25,2150,6,4,trim);
        im.box(f,194,side*40,1,1602,3,1,trim);
        for(float x:{-1000.f,-850.f,-220.f,-10.f,200.f,410.f,620.f})
            im.pad(f,x,side*200,28,57,14,5,5,0x91daf6);
        im.box(f,85,side*199,27,90,14,6,0x2ec99d);
        V a{1000,side*200,9},b{1300,side*105,9};
        im.face(a,b,b+V{0,side*10,0},a+V{0,side*10,0},steel,false);
    }
    im.box(f,860,-201,25,122,15,7,0x2ec99d);
    im.face({-1350,-152,0},{-1150,-200,0},{-1150,200,0},{-1350,152,0},rail,false);
    for(int k=0;k<6;++k)im.box(f,-1325.f+30.f*k,0,3,6,280,5,alloy);
    im.box(f,-1350,0,6,8,305,12,steel);
    im.box(f,-1150,0,1,5,260,2,rail);
    im.face({1000,-200,0},{1000,200,0},{1300,105,0},{1300,-105,0},0x7e94a8,false);
    im.box(f,1300,0,10,10,230,20,steel);
}


inline void bulkheads(Image& im){
    const Frame f{};
    const bool plan=im.camera.planView;
    im.box(f,-760,-193,106,27,10,43,0x49445b);
    im.box(f,-760,-188,106,19,4,34,0x252433);
    im.box(f,-760,-181,118,6,13,4,0xb3adbe);
    im.pad(f,-760,-175,119,19,6,7,2,0xf0963e);
    const auto eye=im.camera.eye();
    for(float side:{-1.f,1.f}){
        bool cut=plan||eye.z>310||(!im.camera.aisle&&side*eye.y>=190);
        float h=cut?34.f:208.f;
        for(auto wall:partitions){
            float x=float(wall.x),edge=float(wall.edge),y=side*(edge+190)*.5f;
            im.box(f,x,y,h/2,10,190-edge,h,0xaea7b9);
            im.box(f,x,y,h+1,10,190-edge,2,0x514a62);
            im.box(f,x,side*edge,h/2,12,4,h+3,0x665f78);
            im.box(f,x,side*edge,h+2,9,3,1,0xffc27e);
            if(!cut){
                im.box(f,x,y,9,11,190-edge,18,0x80758a);
                im.box(f,x,y,194,11,190-edge,4,0xddd4db);
            }
        }
    }
    if(!plan&&im.camera.aisle){
        im.box(f,1000,0,205,10,90,10,0x81768c);
        im.box(f,-700,0,214,10,160,8,0x81768c);
    }
    for(float x:{-690.f,-440.f}){
        float h=plan?45.f:180.f;
        im.box(f,x,-150,h/2,6,80,h,0xaaa2b4);
        im.box(f,x,-150,h+.5f,6,80,1,0x665f78);
    }
}
