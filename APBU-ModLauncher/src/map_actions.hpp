inline Object* visibilityTarget(){
    auto* o=positionTarget();
    if(!o)return nullptr;
    if(pageIndex==Seats)return o;
    if(pageIndex!=Galley&&pageIndex!=Aft)return nullptr;
    if(chosenExtra>=0&&chosenExtra<int(model.extras.size())&&o==&model.extras[chosenExtra])return o;
    if(pageIndex==Galley&&!extraKind&&fixtureFlag(fixture)&&o==&model.fixtures[fixture])return o;
    return nullptr;
}
inline int visibilityState(){
    auto* target=visibilityTarget();
    if(!target)return -1;
    if(boxMode&&pageIndex==Seats)for(int idx:selection)
        if(idx>=0&&idx<int(model.seats.size())&&model.seats[idx].hidden!=target->hidden)return 2;
    return target->hidden?1:0;
}
inline bool canFlip(){
    if(!validFile||boxMode||rubber||lockerSelected)return false;
    if(pageIndex==Seats)return brush!=3;
    if(pageIndex==Aft||pageIndex==Galley){
        if(selectedToilet()==&model.toilet)return false;
        if(pageIndex==Galley&&!extraKind)return fixtureFlag(fixture)&&positionTarget();
        return true;
    }
    return false;
}
inline void act(int id){
    if(!toolOpen&&id!=OpenTools&&id!=CloseTools&&id!=Render&&id!=Expand&&id!=Fit&&id!=ZoomIn&&id!=ZoomOut)
        lockerSelected=false;
    if(id==FlipLR||id==FlipFB){
        if(three)preview::commitClick();
        finishStroke();
        if(!canFlip())return;
        int bit=id==FlipLR?1:2;
        if(auto* o=positionTarget()){
            Plan prior=model;
            showHandles=false;
            o->flip^=bit;model.custom=true;nextFlip=0;
            savePlan(prior);
        }else{
            nextFlip^=bit;message.clear();
        }
        refresh();return;
    }
    if(id==Reset||id==Undo||id==Layer||id==Eraser||id==FileMenu||(id>=Tab&&id<Tab+6)||
        (id>=Brush&&id<Brush+4)||(id>=Service&&id<Service+8)||id==ExtraWC)nextFlip=0;
    if(id==AutoStack){
        finishStroke();
        autoStack=!autoStack;
        if(autoStack){
            handTool=rubber=showHandles=false;
            if(pageIndex==Galley&&!extraKind)extraKind=paintKind(fixture);
            if(pageIndex==Aft&&extraKind!=22){brush=2;extraKind=22;chosenCargo=chosenExtra=-1;angle=0;}
        }
        lastPick={-10000,-10000};message.clear();
        if(three)preview::view.update();
        refresh();return;
    }
    if(id==Layer||id==Reset||id==FileMenu||id==Eraser||id==PanMap||id==OpenTools||
        (id>=Tab&&id<Tab+6)||(id>=Brush&&id<Brush+2))autoStack=false;
    if(id==Invisible){
        if(!validFile)return;
        if(three)preview::commitClick();
        finishStroke();
        auto* target=visibilityTarget();if(!target)return;
        Plan prior=model;bool hide=visibilityState()!=1;
        if(pageIndex==Seats&&boxMode){
            for(int i:selection)if(i>=0&&i<int(model.seats.size()))model.seats[i].hidden=hide;
        }else target->hidden=hide;
        model.custom=true;savePlan(prior);refresh();return;
    }
    if(id==Undo){
        if(three&&preview::view.hwnd)preview::commitClick();
        finishStroke();
    }
    if(id==OpenTools||id==CloseTools){
        finishStroke();toolOpen=id==OpenTools;toolScroll=0;toolGrip=-1;
        if(three&&preview::view.hwnd){
            ShowWindow(preview::view.hwnd,toolOpen?SW_HIDE:SW_SHOWNA);
            if(!toolOpen)preview::view.update();
        }
        SetFocus(panel);refresh();return;
    }
    if(id==Eraser){
        finishStroke();resetSelection();rubber=!rubber;handTool=false;message.clear();refresh();return;
    }
    if(id==Layer||id==PanMap||id==Render||id==BoxMode||id==Reset||(id>=Tab&&id<Tab+6)||
       (id>=Brush&&id<Brush+4)||(id>=Service&&id<Service+8)||id==ExtraWC||(id>=Food&&id<=Food+2))rubber=false;
    if((id>=Tab&&id<Tab+6)||id==Render||id==Layer||id==Reset||id==Undo||id==FileMenu||
       id==SeeLocker||id==SeeKitchen||(id>=Service&&id<Service+8)||(id>=Brush&&id<Brush+4)){
        showHandles=false;catalogScroll=0;
        if(three&&preview::view.hwnd)InvalidateRect(preview::view.hwnd,nullptr,FALSE);
    }
    if(id==ClearLever&&fridgeAtLever()){
        finishStroke();
        Plan prior=model;
        auto origin=model.fixtures[1],best=origin;
        int score=INT_MAX;
        // Prefer a nearby wall and an open aisle, even with exit guides off.
        for(int x=-1090;x<=950;x+=5)for(int y:{-150,150,-135,135,-115,115,-95,95,-75,75}){
            int cost=std::abs(x-origin.x)+std::abs(y-origin.y)+2*(150-std::abs(y));
            if(cost>=score)continue;
            auto o=origin;o.x=x;o.y=y;
            bool doorway=false;
            for(auto r:exits)if(x+50>r.left&&x-50<r.right&&y+50>r.top&&y-50<r.bottom)doorway=true;
            if((std::abs(x+760)<73&&y< -80)||doorway||!serviceFits(1,o,{},-1,true))continue;
            best=o;score=cost;
        }
        if(score==INT_MAX){message=tr(L"No free space. Move a fixture first.",L"找不到空位，请先腾出空间。");refresh();return;}
        best.hidden=model.fixtures[1].hidden;model.fixtures[1]=best;model.custom=model.moved[1]=true;
        if(savePlan(prior)){
            message=tr(L"Fridge moved to ",L"冰箱已移至 ")+to_wstring(best.x)+L", "+to_wstring(best.y)+L" cm";
            refresh();
        }
        return;
    }
    if(id==Protect){protectExits=!protectExits;message.clear();refresh();return;}
    if(id==BoxMode){
        finishStroke();bool enable=!boxMode;resetSelection();boxMode=enable;handTool=false;
        if(boxMode&&chosen>=0&&chosen<int(model.seats.size()))selection={chosen};
        chosen=-1;message.clear();refresh();return;
    }
    if(boxMode&&(id==Raise||id==Lower)){translateSelection(0,0,id==Raise?5:-5);return;}
    if(id==PositionX||id==PositionY||id==PositionZ){editCoordinate(id-PositionX+1);return;}
    if(boxMode&&id==DeleteSeat){deleteSelection();return;}
    if(id==DeleteSeat){finishStroke();deleteCurrent();showHandles=false;refresh();return;}
    if((id>=Tab&&id<Tab+6)||id==Undo||id==Clear||id==Reset||id==Layer||id==FileMenu){
        selectedMeal=selectedBin=-1;
        if(pageIndex==Galley&&!stacking())extraKind=paintKind(fixture);
    }
    if(id==Undo||id==Clear||id==Reset)resetSelection(false);
    if((id>=Tab&&id<Tab+6)||(id>=Brush&&id<Brush+4)||id==Layer||id==Render||id==FileMenu||
       id==MirrorLayer||id==PanMap)resetSelection();
    if(pageIndex==Galley&&extraKind==22&&(id==Disable||id==Clear))return;
    if(id==PanMap){handTool=!handTool;refresh();return;}
    if((id>=Brush&&id<Brush+4)||(id>=Tab&&id<Tab+6)||(id>=Service&&id<Service+8)||
       (id>=Food&&id<=Food+2)||id==Layer||id==Fit||id==ExtraWC)handTool=false;
    if(id==MirrorLayer&&pageIndex==Seats){
        finishStroke();
        HMENU menu=CreatePopupMenu();if(!menu)return;
        const wchar_t* layer=deck==1?tr(L"Roof",L"机顶"):deck==2?tr(L"Wings",L"机翼"):tr(L"Cabin",L"客舱");
        AppendMenuW(menu,MF_GRAYED,0,(wstring(layer)+tr(L"   ·   Replace destination seats",L"  ·  替换目标侧座椅")).c_str());
        AppendMenuW(menu,MF_STRING,1,tr(L"Left → Right",L"左侧 → 右侧"));
        AppendMenuW(menu,MF_STRING,2,tr(L"Right → Left",L"右侧 → 左侧"));
        POINT pos=cursor;ClientToScreen(panel,&pos);
        int cmd=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,pos.x,pos.y,0,panel,nullptr);
        DestroyMenu(menu);
        if(cmd==1||cmd==2)mirrorSeats(cmd==1);
        refresh();return;
    }
    if(id==SlideDoor){
        preview::doorOpen=!preview::doorOpen;
        if(three)preview::view.update();
        refresh();return;
    }
    if(id==AllowSit||id==BlockSit){
        finishStroke();
        auto* wc=selectedToilet();
        if(validFile&&wc&&wc->canSit!=(id==AllowSit)){
            Plan prior=model;
            wc->canSit=id==AllowSit;model.custom=true;savePlan(prior);
        }
        refresh();return;
    }
    if(id==FileMenu){
        HMENU menu=CreatePopupMenu();if(!menu)return;
        AppendMenuW(menu,MF_STRING,OpenPlan,tr(L"Import layout…",L"导入布局…"));
        AppendMenuW(menu,MF_STRING,ExportPlan,tr(L"Export layout…",L"导出布局…"));
        appendModels(menu);
        POINT pos=cursor;ClientToScreen(panel,&pos);
        int cmd=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,pos.x,pos.y,0,panel,nullptr);
        DestroyMenu(menu);
        if(cmd==OpenPlan||cmd==ExportPlan)transferPlan(cmd==OpenPlan);
        else if(cmd>=packOpen)modelFile(cmd);
        return;
    }
    if(id==OpenPlan||id==ExportPlan){if(validFile)transferPlan(id==OpenPlan);return;}
    if(pageIndex==Seats&&id>=DeleteSeat&&id<=Larger){seatAction(id);return;}
    if(pageIndex==Seats&&chosen<=-2&&(id==Raise||id==Lower)){
        if(validFile){
            auto prior=model;auto& o=model.cockpit[-2-chosen];
            o.x=std::clamp(o.x+(id==Raise?4:-4),1133,1165);model.custom=true;savePlan(prior);
        }
        return;
    }
    if(id==Render){
        if(pageIndex==Tools){
            toolScroll=0;pageIndex=Seats;deck=0;brush=0;chosen=-1;}
        changeView(!three);return;
    }
    if(id==BackToMain){compactOpen=false;reveal();arrange();SetFocus(ctrl(OpenMods));return;}
    if(id==Disable||id==ExtraWC){serviceAction(id);return;}
    if(id==SeeItem){int original=serviceOriginal();if(!three)changeView(true);preview::focusFixture(original);refresh();return;}
    if(id==SeeKitchen||id==SeeLocker){
        finishStroke();if(!three)changeView(true);
        preview::focusCabinet(id==SeeKitchen);
        if(id==SeeLocker)selectLocker();
        message=id==SeeKitchen?tr(L"Fixed galley cabinets.",L"厨房台面与柜体固定。"):tr(L"Fixed tool locker.",L"工具柜固定。");
        refresh();return;
    }
    if(id==Expand){expandMap(!studio);return;}
    if(id==ZoomIn||id==ZoomOut){zoomAt(id==ZoomIn?1.5f:.667f,{(area.right+area.left)/2,(area.top+area.bottom)/2});return;}
    if(id==Fit){resetView();refresh();return;}
    if(id==EditPitch||id==EditRoll){editTilt(id==EditPitch?1:2);return;}
    if(id==EditHeading){editDegrees();return;}
    if(id==CCW||id==CW){turn(id==CCW?-90:90,-1,false);return;}
    if(id==Undo||id==Clear||id==Reset||(id>=Tab&&id<Minus)||(id>=Service&&id<Service+8))
        chosenExtra=chosenCargo=-1;
    if(id>=Food&&id<Food+3){foodMode=id-Food+1;refresh();return;}
    if(id>=Tab&&id<Tab+6){
        pageIndex=id-Tab;preview::paintMode=false;seatPercent=100;brush=0;chosen=-1;rise=0;
        if(pageIndex==Bins||pageIndex==Tools)deck=0;
        if(deck&&(fixture==3||fixture==6))fixture=1;
        if(three&&preview::view.camera.deck!=deck){preview::view.camera=preview::Orbit{};preview::view.camera.deck=deck;}
        angle=pageIndex==Bins?90:pageIndex==Tools?model.toolYaw:0;message.clear();
        if(pageIndex==Tools){
            toolScroll=0;
            if(three)changeView(false);

        }
        extraKind=pageIndex==Galley?paintKind(fixture):0;
        if(pageIndex==Galley)angle=model.fixtures[fixture].yaw;
        resetView();if(three)changeView(true);
    }else if(id>=Brush&&id<Brush+4){
        if(pageIndex==Seats){seatPercent=100;rise=0;if(chosen<=-2)angle=0;}
        if(pageIndex==Seats&&brush!=id-Brush)angle=0;
        brush=id-Brush;message.clear();chosen=-1;extraKind=pageIndex==Aft&&brush==2?22:0;
    }else if(id>=Service&&id<Service+8){
        extraKind=0;int n=id-Service;
        fixture=n==6?18:n==7?6:n;extraKind=paintKind(fixture);
        angle=model.fixtures[fixture].yaw;
        if(three&&!extraKind)preview::focusFixture(fixture);
        message.clear();
    }else if(id==Layer){
        deck=(deck+1)%3;chosen=chosenExtra=chosenCargo=grab=-1;
        message.clear();seatPercent=100;rise=0;preview::paintMode=false;
        if(deck&&pageIndex==Aft&&brush==2){brush=0;extraKind=0;}
        if(deck&&pageIndex==Galley&&(fixture==3||fixture==6))fixture=1;
        if(pageIndex==Galley){extraKind=paintKind(fixture);angle=model.fixtures[fixture].yaw;}
        if(three){preview::view.camera=preview::Orbit{};preview::view.camera.deck=deck;preview::view.update();}
        resetView();
    }else if(id&&validFile){
        Plan prior=model;
        if(id==Undo&&!history.empty()){
            model=history.back();if(savePlan(prior,true))history.pop_back();chosen=-1;if(!stacking())angle=0;seatPercent=100;rise=0;
        }else if(id!=Undo){
            if(id==Raise||id==Lower){
                if(id==Raise||id==Lower)rise=std::clamp(rise+(id==Raise?5:-5),0,140);
                if(chosen<0||chosen>=(int)model.seats.size()){refresh();return;}
                auto& o=model.seats[chosen];o.z=level(o)+rise;
            }
            model.custom=true;
            if(id==Reset){preview::doorOpen=false;model=defaults();chosen=-1;rise=deck=0;if(three)preview::view.camera=preview::Orbit{};extraKind=pageIndex==Galley?paintKind(fixture):0;angle=0;seatPercent=100;preview::paintMode=false;resetView();}
            if(id==Clear){
                seatPercent=100;
                if(pageIndex==Seats){model.seats.clear();chosen=-1;}
                if(pageIndex==Bins)model.bins.fill(-1);
                if(pageIndex==Aft){while(model.cargo.size()>3)removeCargo(model,int(model.cargo.size())-1);}
                if(pageIndex==Galley){model.fixtures[fixture]=originals()[fixture];model.moved[fixture]=false;}
                if(pageIndex==Pantry)model.stores.clear();
            }
            if(id==Door){preview::doorOpen=false;model.toiletEdited=true;model.door=!model.door;}
            if(id==Replace){model.toolsEdited=true;model.refill=!model.refill;}
            if(toolOpen&&id>=ToolDecrease&&id<ToolIncrease+int(toolKinds.size())){
                int i=id-(id>=ToolIncrease?ToolIncrease:ToolDecrease);
                if(i<0||i>=int(toolKinds.size()))return;
                if(id>=ToolIncrease&&total(model)>=toolLimit){model=prior;message=tr(L"11 slots. Remove one first.",L"最多 11 件，请先移除一件。");refresh();return;}
                model.toolsEdited=true;model.counts[i]=std::max(0,model.counts[i]+(id>=ToolIncrease?1:-1));
            }
            savePlan(prior);
        }
        if(pageIndex==Tools)angle=model.toolYaw;
    }
    refresh();
}

