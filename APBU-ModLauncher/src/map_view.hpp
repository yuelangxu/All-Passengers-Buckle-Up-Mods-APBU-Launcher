// Orthographic and perspective views use the same aircraft geometry and plan.
// Cache rasterization separately from the moving cursor and the validation overlay.
inline void drawPlan(HDC dc){
    int w=area.right-area.left,h=area.bottom-area.top;
    static preview::Image image;
    static std::string rendered;
    static bool empty=true;
    auto key=std::to_string(cabin_asset::revision)+":"+encode(model)+(preview::doorOpen?"o":"c")+std::to_string(w)+":"+std::to_string(h)+":"+std::to_string(pageIndex)+":"+std::to_string(zoom)+":"+std::to_string(camX)+":"+std::to_string(camY)+":"+std::to_string(deck);
    if(empty||rendered!=key){
        preview::Orbit v;
        v.planView=true;v.deck=deck;v.showMasks=pageIndex==Galley;v.showBins=pageIndex==Bins;v.cm=scale();v.target={camX,camY,0};
        image.begin(w,h,v,false);
        preview::scene(image,model);
        image.resolve();
        rendered=key;empty=false;
    }
    BITMAPINFO bi{};bi.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
    SetDIBitsToDevice(dc,area.left,area.top,w,h,0,0,0,h,image.ss==1?image.pixels.data():image.resolved.data(),&bi,DIB_RGB_COLORS);
    int saved=SaveDC(dc);IntersectClipRect(dc,area.left,area.top,area.right,area.bottom);
    bool hovering=!handTool&&!spacePan&&!panning&&!painting&&!translating&&!boxing&&!pick(cursor);
    auto hovered=hovering?objectAt(cursor):Pick{};
    int over=handTool||spacePan||panning?-1:under(cursor);
    {
        Gdiplus::Graphics g(dc);g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetClip(Gdiplus::Rect(area.left,area.top,w,h));
        if(!deck){
            auto r=rampAccess;
            Gdiplus::Rect q(px(r.left),py(r.top),px(r.right)-px(r.left),py(r.bottom)-py(r.top));
            Gdiplus::Pen edge(Gdiplus::Color(240,193,93,10),1.4f);
            Gdiplus::SolidBrush zone(Gdiplus::Color(70,255,161,17));
            g.FillRectangle(&zone,q);g.DrawRectangle(&edge,q);
            g.DrawLine(&edge,px(-760),py(-172),px(-760),py(-200)-10);
        }
        if(!deck&&(pageIndex==Seats||pageIndex==Aft||pageIndex==Galley)){
            Gdiplus::Pen outline(protectExits?Gdiplus::Color(215,185,99,10):Gdiplus::Color(150,66,104,120),1.4f);
            outline.SetDashStyle(Gdiplus::DashStyleDash);
            Gdiplus::SolidBrush fill(Gdiplus::Color(protectExits?57:12,247,171,49));
            for(auto r:exits){
                Gdiplus::Rect zone(px(r.left),py(r.top),px(r.right)-px(r.left),py(r.bottom)-py(r.top));
                g.FillRectangle(&fill,zone);g.DrawRectangle(&outline,zone);
            }
        }
        auto mark=[&](Object o,int sx,int sy,COLORREF c,bool light=false,bool selected=false){
            float dx=std::max(6.f,scale()*sx*.5f),dy=std::max(6.f,scale()*sy*.5f);
            Gdiplus::Pen pen(color(c),light?1.4f:selected?2.f:2.5f);
            if(light)pen.SetDashStyle(Gdiplus::DashStyleDash);
            Gdiplus::SolidBrush brush(Gdiplus::Color(selected?46:72,GetRValue(c),GetGValue(c),GetBValue(c)));
            float x=(float)px(o.x),y=(float)py(o.y);
            auto save=g.Save();
            g.TranslateTransform(x,y);
            g.RotateTransform(float(o.yaw));
            g.FillRectangle(&brush,-dx,-dy,dx*2,dy*2);
            if(selected){
                Gdiplus::Pen halo(Gdiplus::Color(220,255,255,255),4.f);
                g.DrawRectangle(&halo,-dx,-dy,dx*2,dy*2);
            }
            g.DrawRectangle(&pen,-dx,-dy,dx*2,dy*2);
            if(selected&&std::min(dx,dy)>10.f){
                Gdiplus::SolidBrush white(Gdiplus::Color(255,255,255,255));
                for(float a:{-dx,dx})for(float b:{-dy,dy}){
                    g.FillEllipse(&white,a-2.3f,b-2.3f,4.6f,4.6f);
                    g.DrawEllipse(&pen,a-2.3f,b-2.3f,4.6f,4.6f);
                }
            }
            g.Restore(save);
            glyph(g,x,y,o.yaw,c,1.3f);
        };
        // A red contour is advisory. Physical surface limits are validated
        // separately, so a warning never disables translation or rotation.
        auto warn=[&](const Object& o,float w,float h){
            auto state=g.Save();
            g.TranslateTransform(float(px(o.x)),float(py(o.y)));g.RotateTransform(float(o.yaw));
            float a=std::max(4.f,w*scale()*.5f),b=std::max(4.f,h*scale()*.5f);
            Gdiplus::Pen edge(Gdiplus::Color(239,222,44,50),2.2f);
            Gdiplus::SolidBrush fill(Gdiplus::Color(49,245,51,57));
            g.FillRectangle(&fill,-a,-b,2*a,2*b);
            g.DrawRectangle(&edge,-a,-b,2*a,2*b);
            g.Restore(state);
        };
        for(int i=3;i<int(model.cargo.size());++i){
            const auto& o=model.cargo[i];if(itemLayer(o)!=deck)continue;
            bool conflict=!cargoClear(o);
            for(int j=0;j<int(model.cargo.size());++j)
                if(i!=j&&itemLayer(model.cargo[j])==deck&&!clearOf(o,model.cargo[j]))conflict=true;
            auto [a,b]=localExtents(o);
            if(conflict)warn(o,float(2*a),float(2*b));
        }
        for(int j=0;j<int(model.extras.size());++j){
            const auto& o=model.extras[j];if(itemLayer(o)!=deck||o.kind==15)continue;
            if(!extraFits(o,{},j,true)){auto [a,b]=fixtureSize(fixtureIndex(o.kind),0,o.kind);warn(o,float(a),float(b));}
        }
        for(int j:{0,1,2,4,5,18}){
            const auto& o=model.fixtures[j];
            if(!model.moved[j]||itemLayer(o)!=deck||!fixturePresent(model,j))continue;
            if(!serviceFits(j,o,{},-1,true)){auto [a,b]=fixtureSize(j,0);warn(o,float(a),float(b));}
        }
        for(int j=0;j<(int)model.seats.size();++j){
            auto o=center(model.seats[j]);
            if(layerOf(o)!=deck)continue;
            if(boxMode&&selectedRow(j)){
                o.x+=deltaX;o.y+=deltaY;
                mark(o,int(o.scalePercent*.75),int(o.scalePercent*.62),translating&&!moveOK?red:blue,false,true);
                auto check=model.seats[j];check.x+=deltaX;check.y+=deltaY;
                bool conflict=!seatClearOfEquipment(model,check);
                for(int k=0;k<int(model.seats.size());++k)
                    if(!selectedRow(k)&&layerOf(model.seats[k])==deck&&seatShape(check).hits(seatShape(model.seats[k])))conflict=true;
                if(conflict||(!translating&&!seatClearOfSeats(check,model.seats,j)))warn(o,o.scalePercent*.75f,o.scalePercent*.62f);
                continue;
            }
            if(!seatClearOfSeats(model.seats[j],model.seats,j)||!seatClearOfEquipment(model,model.seats[j]))
                warn(o,o.scalePercent*.75f,o.scalePercent*.62f);
            if(o.hidden)mark(o,int(o.scalePercent*.75),int(o.scalePercent*.62),violet,true);
            if(pageIndex==Seats&&(j==chosen||j==over))
                mark(o,int(o.scalePercent*.75),int(o.scalePercent*.62),j==over&&brush==3?red:blue,false,j==chosen);
        }
        if(!deck)for(auto o:model.cockpit)if(o.hidden){
            o.x+=int(.31632*o.scalePercent*o.forwardSign());mark(o,78,78,violet,true);
        }
        for(int i:{0,1,2,3,4,5,18}){
            auto o=model.fixtures[i];
            if(o.hidden&&fixturePresent(model,i)&&itemLayer(o)==deck){
                auto [w,h]=fixtureSize(i,0);mark(o,w,h,violet,true);
            }
        }
        for(auto o:model.extras)if(o.hidden&&itemLayer(o)==deck){
            auto [w,h]=fixtureSize(fixtureIndex(o.kind),0,o.kind);mark(o,w,h,violet,true);
        }
        if(pageIndex==Seats&&(chosen<=-2||over<=-2)){
            auto native=model.cockpit[-2-(over<=-2?over:chosen)];
            native.x+=int(std::round(.31632*native.scalePercent*native.forwardSign()));
            mark(native,int(native.scalePercent*.787),int(native.scalePercent*.777),blue,false,true);
        }
        if(boxing){
            auto r=selectionRect();Gdiplus::Rect q(r.left,r.top,r.right-r.left,r.bottom-r.top);
            Gdiplus::SolidBrush fill(Gdiplus::Color(39,0,122,255));Gdiplus::Pen pen(color(blue),1.5f);
            g.FillRectangle(&fill,q);g.DrawRectangle(&pen,q);
        }
        if(pageIndex==Seats&&!rubber&&!boxMode&&!handTool&&!spacePan&&!panning&&in(area,cursor)&&over==-1&&hovered.part==Part::None&&brush!=3){
            auto o=candidate(cursor);mark(center(o),int(o.scalePercent*.75),int(o.scalePercent*.62),allowed(o,cursor,grab)&&seatClearOfSeats(o,model.seats,grab)&&seatClearOfEquipment(model,o)?sea:red);
        }
        if(pageIndex==Aft&&!rubber&&brush!=2&&!handTool&&!spacePan&&!panning&&in(area,cursor)){
            auto o=over==99?model.toilet:over>=0?model.cargo[over]:candidate(cursor);
            if(brush!=3||over>=0){
                auto [a,b]=localExtents(o);
                Plan trial=model;
                if(o.kind==3)trial.toilet=o;else if(over<0)trial.cargo.push_back(o);
                bool ok=over>=0||(worldX(cursor)<=990&&worldX(cursor)>=-1140&&(deck||std::abs(worldY(cursor))<195)&&aftFits(trial)&&cargoClear(o));
                mark(o,a*2,b*2,ok?blue:red);
            }
        }
        if(pageIndex==Galley||(pageIndex==Aft&&brush==2)){
            int n=extraKind?fixtureIndex(extraKind):fixture;
            auto o=model.fixtures[n];auto [a,b]=fixtureSize(n,0,extraKind);
            if(itemLayer(o)==deck&&!extraKind&&fixturePresent(model,n))mark(o,a,b,warm);
            if(stacking()&&!handTool&&!spacePan&&!panning&&in(area,cursor)){
                Object target;
                auto result=stackCandidate(cursor,target);
                if(target.kind)mark(target,a,b,(result==StackResult::Added||result==StackResult::Floor)&&roomFor(model,extraKind)?sea:red,true);
            }else if(!rubber&&!handTool&&!spacePan&&!panning&&in(area,cursor)&&over<0&&hovered.part==Part::None&&findExtra(worldX(cursor),worldY(cursor))<0){
                auto pos=extraKind?extraPosition(n,cursor):servicePosition(n,cursor);
                if(!extraKind&&!deck&&grab==50+n&&model.moved[n]&&o.z!=originals()[n].z)pos.z=o.z;
                bool ok=extraKind?(grab>=100||roomFor(model,extraKind))&&extraFits(pos,cursor,grab-100):serviceFits(n,pos,cursor);
                mark(pos,a,b,ok?sea:red,true);
            }
        }
        if(pageIndex==Aft&&chosenCargo>=0&&chosenCargo<int(model.cargo.size())){
            const auto& o=model.cargo[chosenCargo];
            auto [a,b]=localExtents(o);
            mark(o,2*a,2*b,brush==3&&over==chosenCargo?red:blue,false,true);
        }
        if((pageIndex==Aft||pageIndex==Galley)&&chosenExtra>=0&&chosenExtra<int(model.extras.size())){
            const auto& o=model.extras[chosenExtra];
            auto [a,b]=fixtureSize(fixtureIndex(o.kind),0,o.kind);
            mark(o,a,b,blue,false,true);
        }
        if(selectedToilet()==&model.toilet)mark(model.toilet,75,62,blue,false,true);
        if(!stacking()&&hovered.part!=Part::None)
            mark(hovered.pose,hovered.w,hovered.h,hovered.removable()?(rubber?red:blue):slate,false,true);
        if(pageIndex==Bins)for(int n=0;n<18;++n){
            Object o{overhead[n%9],n>=9?-79:79,0,0};
            if(n==over||model.bins[n]<0)mark(o,94,83,n==over?blue:note,true);
        }
    }
    if(!deck&&lockerSelected){
        int left=px(-693),right=px(-437),top=py(-190),bottom=py(-110);
        Gdiplus::Graphics glow(dc);Gdiplus::Pen pen(Gdiplus::Color(255,0,113,232),2.3f);
        glow.DrawRectangle(&pen,left,top,right-left,bottom-top);
    }
    if(!deck){
        auto xx=px(-760),yy=py(-200);
        if(xx>=area.left&&xx<area.right&&py(-127)>area.top&&yy<area.bottom){
            int y0=std::max(int(area.top)+2,yy-31);
            rect(dc,xx-46,y0,92,21,6,RGB(255,241,215),RGB(233,176,108));
            label(dc,tr(L"Ramp lever",L"尾门开关"),detail,warm,xx-46,y0,92,21,DT_CENTER);
        }
    }
    int x=area.left+12,y=area.bottom-29;
    int unit=int(std::round(100*scale()));

    if(stacking()&&in(area,cursor)&&!painting){
        Object target;auto result=stackCandidate(cursor,target);
        bool fits=result==StackResult::Added||result==StackResult::Floor;
        wstring tip=!roomFor(model,extraKind)?tr(L"16 fixtures max",L"设施已满"):fits?
            tr(L"Place at Z ",L"放置高度 Z ")+to_wstring(target.z)+L" cm":
            result==StackResult::TooHigh?tr(L"Too high",L"超出舱顶"):tr(L"No room",L"空间不足");
        int left=area.left+74;
        rect(dc,left,y-9,170,28,8,paper,line);
        label(dc,tip,detail,fits?sea:red,left,y-9,170,28,DT_CENTER);
    }else if(area.right-area.left>850&&hovered.part!=Part::None){
        int cx=(area.left+area.right)/2;
        rect(dc,cx-103,y-9,206,28,8,paper,line);
        bool rackHover=pageIndex==Pantry&&(hovered.part==Part::Meal||(hovered.part==Part::Fixed&&hovered.pose.kind==1&&hovered.w==168));
        label(dc,rackHover?tr(L"Click to stock the rack",L"左键配餐，右键取消配餐"):hovered.index==-2?tr(L"Click to configure tools",L"左键配置工具柜"):hovered.removable()?tr(L"Hold right button to erase",L"按住右键扫过删除"):tr(L"Fixed part",L"固定部件，无法删除"),detail,
              hovered.removable()?blue:slate,cx-103,y-9,206,28,DT_CENTER);
    }
    {
    rect(dc,x,y+15,unit,3,1,ink,ink);
    label(dc,L"1 m",detail,ink,x,y-9,52,22);
    }
    if(deck==0&&px(-1350)>area.left+6&&py(208)<area.bottom-35){
        int xx=px(-1350),yy=py(208);
        rect(dc,xx,yy,21,2,0,slate,slate);rect(dc,xx,yy-21,2,21,0,slate,slate);
        label(dc,L"0",detail,slate,xx-15,yy-9,13,20,DT_RIGHT);
    }
    if(zoom<1.06f&&deck==0){
        auto tag=[&](int pos,const wchar_t* name,int width=102){
            label(dc,name,detail,slate,px(pos)-width/2,py(-200)-(wideTools()?43:39),width,23,DT_CENTER);
        };
        tag(-1000,tr(L"CARGO",L"货舱"));tag(85,tr(L"EXIT",L"出口"));tag(1080,tr(L"COCKPIT",L"驾驶舱"));
        if(wideTools()){tag(-565,tr(L"STORAGE",L"工具柜"));tag(860,tr(L"ENTRY",L"舱门"));
            if(model.grill&&!model.moved[18])label(dc,tr(L"GRILL",L"烧烤炉"),detail,slate,px(-830)-41,py(200)+12,82,24,DT_CENTER);
            label(dc,tr(L"LAVATORY",L"厕所"),detail,slate,px(model.toilet.x)-58,py(200)+12,116,24,DT_CENTER);
            label(dc,tr(L"GALLEY",L"厨房"),detail,slate,px(888)-54,py(200)+12,108,24,DT_CENTER);}
    }
    if(pageIndex==Pantry)for(auto v:model.stores){
        const wchar_t* names[]={L"",tr(L"Raw",L"生食"),tr(L"Hot",L"熟食"),tr(L"Both",L"两种")};
        auto o=mealRack(model,v);if(!o||itemLayer(*o)!=deck)continue;
        int xx=px(o->x),yy=py(o->y);
        const double a=o->yaw*degreesToRadians;
        double gap=scale()*43+std::abs(std::cos(a))*15+std::abs(std::sin(a))*26;
        xx+=int(std::round(std::sin(a)*gap));
        yy-=int(std::round(std::cos(a)*gap));
        rect(dc,xx-23,yy-12,46,24,6,sea,sea);label(dc,names[v.mode],detail,paper,xx-23,yy-12,46,24,DT_CENTER);
    }
    RestoreDC(dc,saved);
    int r=area.right-8;
    button(dc,PanMap,r-239,y-9,85,31,tr(L"Pan  H",L"平移  H"),handTool||spacePan||panning);
    button(dc,ZoomOut,r-148,y-9,40,31,L"−");button(dc,Fit,r-102,y-9,56,31,tr(L"Fit",L"全图"));button(dc,ZoomIn,r-40,y-9,40,31,L"+");
}

