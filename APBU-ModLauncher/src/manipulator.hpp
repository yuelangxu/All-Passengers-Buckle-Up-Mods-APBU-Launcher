#pragma once
// Draw the translation handles and rotation rings in the viewport's own client space.
// Hit testing uses the same projected segments as the visible handles.
struct Gizmo {
    using P=Gdiplus::PointF;
    P origin{},axes[3]{},path[3][65]{},tangent{};
    int pick=0;
    float cm=1;
    static float length(P a){return std::sqrt(a.X*a.X+a.Y*a.Y);}
    static float dot2(P a,P b){return a.X*b.X+a.Y*b.Y;}
    static P mul(P a,float k){return {a.X*k,a.Y*k};}
    static float distance(P p,P a,P b){
        P d=b-a;float den=dot2(d,d);
        return length(p-a-mul(d,std::clamp(dot2(p-a,d)/std::max(.001f,den),0.f,1.f)));
    }
    bool build(POINT cursor,HDC dc,int active){
        auto* o=activeObject();
        if(stacking()||!showHandles||!o||!three||!elevationAllowed(*o)||o->kind==22||!validFile)return false;
        auto& v=preview::view;
        RECT r{};GetClientRect(v.hwnd,&r);
        auto& c=v.camera;
        auto b=pageIndex==Seats?center(*o):*o;
        const float dz=pageIndex==Seats?51.f:pageIndex==Aft?(o->kind==2?12.f:55.f):
                       o->kind==14||o->kind==11?17.f:o->kind==12?91.f:48.f;
        auto q=c.camera({float(b.x),float(b.y),b.z+dz});
        if(q.z<4||c.focal<1)return false;
        cm=q.z/c.focal;
        origin=P(r.right*.5f+q.x/cm,r.bottom*.5f+q.y/cm);
        if(origin.X < -45||origin.Y < -45||origin.X>r.right+45||origin.Y>r.bottom+45)return false;
        const float radius=std::clamp(.145f*r.bottom,28.f,59.f);
        P p(float(cursor.x),float(cursor.y));
        P basis[]={{c.right.x,-c.up.x},{c.right.y,-c.up.y},{c.right.z,-c.up.z}};
        float closest=5.f;
        for(int i=0;i<3;++i){
            axes[i]=mul(basis[i],radius*1.7f/std::max(.1f,length(basis[i])));
            if(length(axes[i])<10)axes[i]=P(0,-radius*1.7f);
            for(int j=0;j<=64;++j){
                float a=j*preview::pi/32;
                path[i][j]=origin+mul(basis[(i+1)%3],std::cos(a)*radius)+mul(basis[(i+2)%3],std::sin(a)*radius);
                if(!j||dc)continue;
                float d=distance(p,path[i][j-1],path[i][j]);
                if(d<closest){
                    closest=d;pick=4+i;tangent=path[i][j]-path[i][j-1];
                    tangent=mul(tangent,1/std::max(.001f,length(tangent)));
                }
            }
        }
        if(!dc){
            closest=7;
            for(int i=0;i<3;++i){
                float d=distance(p,origin+mul(axes[i],.16f),origin+axes[i]);
                if(d<closest){closest=d;pick=1+i;tangent=mul(axes[i],1/length(axes[i]));}
            }
            return pick!=0;
        }
        Gdiplus::Graphics g(dc);g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::Color colors[]={Gdiplus::Color(240,67,70),Gdiplus::Color(10,170,102),Gdiplus::Color(25,111,245)};
        for(int i=0;i<3;++i){
            Gdiplus::Pen halo(Gdiplus::Color(174,255,255,255),4);
            Gdiplus::Pen ring(colors[i],active==i+4?4.f:1.8f);
            g.DrawLines(&halo,path[i],65);g.DrawLines(&ring,path[i],65);
        }
        for(int i=0;i<3;++i){
            auto end=origin+axes[i];auto back=mul(axes[i],-12/length(axes[i]));
            P side(-back.Y*.45f,back.X*.45f);
            Gdiplus::Pen edge(Gdiplus::Color(205,255,255,255),6);
            Gdiplus::Pen pen(colors[i],active==i+1?5.f:3.f);
            g.DrawLine(&edge,origin,end);g.DrawLine(&pen,origin,end);
            Gdiplus::SolidBrush color(colors[i]);
            P arrow[]={end,end+back+side,end+back-side};g.FillPolygon(&color,arrow,3);
        }
        Gdiplus::SolidBrush hub(Gdiplus::Color(255,255,255));g.FillEllipse(&hub,origin.X-4,origin.Y-4,8.f,8.f);
        return true;
    }
};
// Select the object that supplied the visible pixel, even if a second item
// has the same XY footprint. Ctrl+click still goes to the placement brush.
inline void selectLocker(){
    resetSelection();chosen=chosenExtra=chosenCargo=-1;
    showHandles=false;lockerSelected=true;message.clear();refresh();
}
inline bool selectVisible(unsigned tag){
    if(tag==preview::lockerTag&&three&&!deck&&!stacking()&&validFile&&GetKeyState(VK_CONTROL)>=0){
        selectLocker();return true;
    }
    lockerSelected=false;
    if(stacking()||!three||!validFile||(pageIndex!=Galley&&pageIndex!=Aft)||GetKeyState(VK_CONTROL)<0)return false;
    if(tag==preview::toiletTag&&!deck){selectStockToilet();preview::view.update();return true;}
    if(pageIndex==Galley&&tag>=128&&tag<128+model.fixtures.size()&&fixtureFlag(int(tag)-128)){
        const int index=int(tag)-128;
        if(!fixturePresent(model,index)||itemLayer(model.fixtures[index])!=deck)return false;
        fixture=index;extraKind=0;chosenExtra=chosenCargo=-1;
    }else if(tag>=preview::extraTag&&tag<preview::extraTag+model.extras.size()){
        const int index=int(tag-preview::extraTag);
        const auto& item=model.extras[index];
        if(itemLayer(item)!=deck)return false;
        chosenExtra=index;chosenCargo=-1;extraKind=item.kind;
        if(extraKind!=22)fixture=fixtureIndex(extraKind);
        if(pageIndex==Aft)brush=2;
    }else if(pageIndex==Aft&&tag>=183&&tag<180+model.cargo.size()){
        const int index=int(tag)-180;
        if(itemLayer(model.cargo[index])!=deck)return false;
        chosenCargo=index;chosenExtra=-1;extraKind=0;brush=model.cargo[index].kind-1;
    }else return false;
    angle=activeObject()->yaw;
    grab=-1;showHandles=true;message.clear();
    preview::view.update();refresh();
    return true;
}
inline int handleAxis=0;
inline bool handleDragged=false;
inline Plan handleStart;
inline POINT handlePt{};
inline Gizmo initialGizmo;
// Only a drag started on a visible axis or rotation ring edits the selection.
inline bool editHandles(UINT msg,WPARAM w,POINT pt){
    HWND view=preview::view.hwnd;
    if(!handleAxis){
        if(msg!=WM_LBUTTONDOWN||(w&(MK_SHIFT|MK_CONTROL))||!three||!showHandles||dragKind||preview::view.down)return false;
        initialGizmo=Gizmo{};
        if(!initialGizmo.build(pt,nullptr,0))return false;
        preview::view.cancelClick();SetFocus(view);
        handlePt=pt;handleAxis=initialGizmo.pick;handleStart=model;
        handleDragged=false;preview::view.pressTime=GetTickCount();
        SetCapture(view);return true;
    }
    bool abort=msg==WM_CAPTURECHANGED||msg==WM_CANCELMODE||msg==WM_KILLFOCUS||(msg==WM_KEYDOWN&&w==VK_ESCAPE);
    if(abort||msg==WM_LBUTTONUP){
        if(!abort&&(handleDragged||preview::moved(handlePt,pt)))editHandles(WM_MOUSEMOVE,w,pt);
        handleAxis=0;
        if(GetCapture()==view)ReleaseCapture();
        // A tap on a ring or axis can select the object behind it, never place one.
        if(!abort&&!handleDragged){
            preview::clickAt(handlePt,WM_LBUTTONDOWN,true);
            InvalidateRect(view,nullptr,FALSE);return true;
        }
        if(abort)model=handleStart;
        else savePlan(handleStart);
        if(auto* o=activeObject()){angle=o->yaw;}
        refresh();preview::view.update();return true;
    }
    if(msg!=WM_MOUSEMOVE)return msg==WM_KEYDOWN||msg==WM_MOUSEWHEEL;
    if(!handleDragged&&!preview::moved(handlePt,pt))return true;
    handleDragged=true;
    auto diff=Gizmo::P(float(pt.x-handlePt.x),float(pt.y-handlePt.y));
    float travel=Gizmo::dot2(diff,initialGizmo.tangent);
    Plan last=model;model=handleStart;
    auto* o=activeObject();if(!o){model=last;return true;}
    if(handleAxis<=3){
        int step=std::clamp(int(std::round(travel*initialGizmo.cm)),-5000,5000);
        if(handleAxis==1)o->x+=step;
        if(handleAxis==2)o->y+=step;
        if(handleAxis==3)o->z+=step;
    }else{
        double deg=std::round(travel*1.25f*10.f)*.1;
        auto signedAngle=[](double d){double n=normalizeYaw(d);return n>180?n-360:n;};
        if(handleAxis==4)o->roll=signedAngle(o->roll-deg);
        if(handleAxis==5)o->pitch=signedAngle(o->pitch-deg);
        if(handleAxis==6)o->yaw=normalizeYaw(o->yaw+deg);
    }
    if(!validTransform()){
        model=std::move(last);message=tr(L"Outside the available space.",L"无法继续移动，已保留有效位置。");
    }else{
        markTransform();
        message=handleAxis<=3?L"":wstring(handleAxis==4?tr(L"Roll  ",L"横滚  "):handleAxis==5?tr(L"Pitch  ",L"俯仰  "):tr(L"Yaw  ",L"偏航  "))+degreeText(handleAxis==4?o->roll:handleAxis==5?o->pitch:o->yaw)+L"°";
    }
    refresh();return true;
}
inline void decorateView(HDC dc){
    if(dragKind)tileGhost(dc);
    else if(showHandles){Gizmo g;g.build({},dc,handleAxis);}
}
