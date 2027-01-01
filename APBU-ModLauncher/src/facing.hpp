#pragma once
// Angles are stored clockwise, in degrees relative to the aircraft nose.
inline wstring degreeText(double value){
    auto s=yawText(value);
    return wstring(s.begin(),s.end());
}
// XY is clockwise yaw. XZ and YZ are signed pitch and roll, respectively.
inline double& planeAngle(Object& o,int plane){
    return plane==1?o.pitch:plane==2?o.roll:o.yaw;
}
inline double currentHeading(){
    if(auto* o=activeObject())return o->yaw;
    return angle;
}
inline bool adjustable(){
    if(!validFile)return false;
    auto* o=activeObject();
    if(pageIndex==Seats){
        if(brush==3||primarySelected())return false;
        if(!boxMode)return chosen<0||o;
        if(selection.empty())return false;
        for(int i:selection)if(i<0||i>=int(model.seats.size()))return false;
        return true;
    }
    if(selectedToilet()==&model.toilet)return false;
    if(pageIndex==Aft)return brush!=3&&(chosenCargo<0||o);
    if(pageIndex!=Galley)return false;
    if(o)return o->kind!=15&&(chosenExtra>=0||fixture<=5||fixture==18);
    return extraKind!=0&&extraKind!=15;
}
inline bool stockedRack(){
    if(pageIndex!=Aft||chosenExtra>=0||chosenCargo<3)return false;
    auto* o=activeObject();
    if(!o||o->kind!=1)return false;
    for(const auto& store:model.stores)if(mealRack(model,store)==o)return true;
    return false;
}
inline bool tiltEnabled(){
    auto* o=activeObject();
    return o&&o->kind!=22&&adjustable()&&elevationAllowed(*o)&&!stockedRack();
}
inline void explainRackTilt(){
    message=tr(L"Clear the meals on this rack before tilting it.",L"请先取消此货架的配餐，再调整倾角。");
    refresh();
}
inline bool validateAngles(){
    if(!boxMode||pageIndex!=Seats)return validTransform();
    // The shared validator reads the current selection. Check every member
    // against the final group pose, then restore the original box selection.
    struct RestoreSelection {
        int row=chosen;
        ~RestoreSelection(){chosen=row;boxMode=true;}
    } restore;
    boxMode=false;
    for(int i:selection){
        chosen=i;
        if(!validTransform())return false;
    }
    return true;
}
inline void setAngles(int plane,double degrees,bool relative=false){
    if(!adjustable())return;
    if(plane&&!tiltEnabled()){
        if(stockedRack())explainRackTilt();
        return;
    }
    auto* o=activeObject();
    if(!o){
        if(!plane)angle=normalizeYaw(relative?angle+degrees:degrees);
        refresh();return;
    }
    Plan prior=model;
    bool changed=false;
    auto apply=[&](Object& object){
        auto& v=planeAngle(object,plane);
        double value=relative?normalizeYaw(v+degrees):degrees;
        if(v!=value){v=value;changed=true;}
    };
    if(boxMode&&pageIndex==Seats){
        for(int i:selection)apply(model.seats[i]);
    }else apply(*o);
    if(!changed)return;
    if(!validateAngles()){
        model=std::move(prior);
        message=tr(L"That angle is unavailable here.",L"此位置不支持该角度。");refresh();return;
    }
    markTransform();
    if(savePlan(prior)){
        angle=currentHeading();
    }
    refresh();
}
inline void turn(double delta,double absolute=-1,bool hover=true){
    finishStroke();
    if(!adjustable())return;
    // A selected object takes precedence. A keyboard shortcut can also turn
    // the object under the pointer when nothing is selected.
    if(hover&&!boxMode&&!three&&!activeObject()&&in(area,cursor)){
        int i=under(cursor);
        if(pageIndex==Seats){
            if(i<=-2)return;
            if(i>=0)chosen=i;
        }else if(pageIndex==Galley||pageIndex==Aft){
            int extra=findExtra(worldX(cursor),worldY(cursor));
            if(extra>=0){
                auto& obj=model.extras[extra];
                if(obj.kind==15||(pageIndex==Aft&&obj.kind!=22))return;
                chosenExtra=extra;chosenCargo=-1;extraKind=obj.kind;
                if(extraKind!=22)fixture=fixtureIndex(extraKind);
            }else if(i>=0){
                if(pageIndex==Aft){
                    if(i<3||i>=int(model.cargo.size()))return;
                    chosenCargo=i;
                }else{
                    if(i==3||(i>5&&i!=18))return;
                    fixture=i;
                }
                chosenExtra=-1;extraKind=0;
            }
        }
    }
    setAngles(0,absolute<0?delta:normalizeYaw(absolute),absolute<0);
}
inline HWND degreeInput=nullptr;
inline bool editingDegrees=false;
inline int editingPlane=0;
inline RECT angleBoxes[3]{};
inline wstring angleText(int plane){
    auto* o=activeObject();
    if(!o)return plane?L"—":degreeText(currentHeading());
    double value=planeAngle(*o,plane);
    if(boxMode&&pageIndex==Seats){
        for(int i:selection)if(i>=0&&i<int(model.seats.size())&&planeAngle(model.seats[i],plane)!=value)return L"—";
    }
    return (value<0?L"-":L"")+degreeText(std::abs(value));
}
inline bool parseDegrees(const wchar_t* text,double& value,int plane=0){
    bool negative=false,point=false,digit=false;
    int whole=0,fraction=0,scale=1;
    for(int i=0;text[i];++i){
        wchar_t c=text[i];
        if(c>=0xff01&&c<=0xff5e)c=wchar_t(c-0xfee0);
        if(!i&&(c=='-'||c==0x2212||c=='+')){negative=c!='+';continue;}
        if(!point&&(c=='.'||c==',')){point=true;continue;}
        if(c==0xb0&&!text[i+1])break;
        if(c<'0'||c>'9')return false;
        digit=true;
        if(!point){
            whole=whole*10+c-'0';
            if(whole>999999)return false;
        }else if(scale<=yawUnits){
            fraction=fraction*10+c-'0';scale*=10;
        }
    }
    if(!digit)return false;
    // Round once in integer units, including input pasted with extra precision.
    while(scale<yawUnits){fraction*=10;scale*=10;}
    if(scale>yawUnits)fraction=(fraction+5)/10;
    int units=((whole%360)*yawUnits+fraction)%(360*yawUnits);
    if(negative)units=-units;
    if(plane&&units>180*yawUnits)units-=360*yawUnits;
    if(units<(plane?-180*yawUnits:0))units+=360*yawUnits;
    value=units/double(yawUnits);
    return true;
}
inline void closeDegrees(bool apply){
    if(!editingDegrees)return;
    editingDegrees=false;
    wchar_t buffer[32]{};GetWindowTextW(degreeInput,buffer,32);
    ShowWindow(degreeInput,SW_HIDE);
    if(axisField){
        wchar_t* end=nullptr;long value=wcstol(buffer,&end,10);int axis=axisField;axisField=0;
        if(apply&&*buffer&&end&&!*end&&value>=-2000&&value<=3000){
            setCoordinate(axis,int(value));
        }
        refresh();return;
    }
    double next=0;
    const int plane=editingPlane;
    editingPlane=0;
    if(apply&&*buffer&&parseDegrees(buffer,next,plane))setAngles(plane,next);
    refresh();
}
inline LRESULT CALLBACK degreeProcedure(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(m==WM_GETDLGCODE)return DLGC_WANTALLKEYS|DLGC_WANTCHARS;
    if(m==WM_KEYDOWN&&axisField&&(w==VK_UP||w==VK_DOWN)){
        wchar_t data[32]{};GetWindowTextW(h,data,32);wchar_t* end=nullptr;
        long value=*data?wcstol(data,&end,10):selectedCoordinate(axisField);
        if(value>=-2000&&value<=3000&&(!end||!*end)){
            value=std::clamp<long>(value+(w==VK_UP?1:-1)*(GetKeyState(VK_SHIFT)<0?10:1),-2000,3000);
            SetWindowTextW(h,to_wstring(value).c_str());SendMessageW(h,EM_SETSEL,0,-1);
        }
        return 0;
    }
    if(m==WM_KEYDOWN&&(w==VK_RETURN||w==VK_ESCAPE||w==VK_TAB)){
        closeDegrees(w!=VK_ESCAPE);SetFocus(panel);return 0;
    }
    if(m==WM_CHAR&&(w==VK_RETURN||w==VK_ESCAPE||w==VK_TAB))return 0;
    if(m==WM_KILLFOCUS)closeDegrees(true);
    if(m==WM_CHAR&&w==1){SendMessageW(h,EM_SETSEL,0,-1);return 0;}
    if(m==WM_NCDESTROY){degreeInput=nullptr;editingDegrees=false;}
    return DefSubclassProc(h,m,w,l);
}
inline void editDegrees(int axis=0,int plane=0){
    if(editingDegrees)closeDegrees(true);
    if(!axis){
        finishStroke();
        if(!adjustable())return;
        if(plane&&!tiltEnabled()){
            if(stockedRack())explainRackTilt();
            return;
        }
    }
    if(!degreeInput){
        degreeInput=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|ES_AUTOHSCROLL|ES_LEFT,0,0,0,0,
            panel,(HMENU)301,GetModuleHandleW(nullptr),nullptr);
        if(!degreeInput)return;
        SetWindowSubclass(degreeInput,degreeProcedure,1,0);
        SendMessageW(degreeInput,WM_SETFONT,(WPARAM)detail,0);
        SendMessageW(degreeInput,EM_SETLIMITTEXT,16,0);
    }
    axisField=axis;editingPlane=plane;
    auto s=axis?to_wstring(selectedCoordinate(axis)):angleText(plane);
    auto r=axis?positionBoxes[axis-1]:angleBoxes[plane];
    SetWindowTextW(degreeInput,L"");
    SendMessageW(degreeInput,EM_SETCUEBANNER,TRUE,(LPARAM)s.c_str());
    editingDegrees=true;
    SetWindowPos(degreeInput,HWND_TOP,r.left+(axis?6:28),r.top+(axis?3:7),
        r.right-r.left-(axis?12:43),22,SWP_SHOWWINDOW);
    SetFocus(degreeInput);refresh();
}
inline void editCoordinate(int axis){editDegrees(axis);}
inline void editTilt(int plane){
    if(plane==1||plane==2)editDegrees(0,plane);
}
inline void drawAngle(HDC dc,int x,int y,int plane){
    const int width=plane?108:112;
    RECT box{x,y,x+width,y+34};
    angleBoxes[plane]=box;
    const bool enabled=plane?tiltEnabled():adjustable();
    const bool editing=editingDegrees&&!axisField&&editingPlane==plane;
    const bool hot=enabled&&in(box,cursor);
    if(enabled||(plane&&validFile&&stockedRack()))
        targets.push_back({box,plane==1?EditPitch:plane==2?EditRoll:EditHeading});
    rect(dc,x,y,width,34,9,enabled?paper:RGB(235,240,247),editing||hot?blue:line,editing?1.6f:1.f);
    label(dc,plane==1?L"XZ":plane==2?L"YZ":L"XY",detail,enabled?slate:note,x+3,y,25,34,DT_CENTER);
    if(!editing)label(dc,enabled?angleText(plane):L"—",detail,enabled?blue:note,x+28,y,width-43,34,DT_CENTER);
    label(dc,L"°",bold,enabled?blue:note,x+width-16,y,13,34,DT_CENTER);
}
inline void drawHeading(HDC dc,int x,int y){drawAngle(dc,x,y,0);}
inline void drawTilt(HDC dc,int x,int y,int plane){
    if(plane==1||plane==2)drawAngle(dc,x,y,plane);
}
