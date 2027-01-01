inline void contents(HDC dc){
    targets.clear();int W=panelWidth,H=panelHeight,dy=H-638;
    bool wide=wideTools();int dx=(W-(wide?1234:554))/2;
    RECT bounds{0,0,W,H};FillRect(dc,&bounds,background);
    if(compact)button(dc,BackToMain,12,25,55,36,tr(L"Back",L"返回"));
    int left=compact?78:23;
    button(dc,FileMenu,left+199,20,66,30,tr(L"File  ▾",L"文件 ▾"));
    label(dc,tr(L"Cabin designer",L"客舱设计"),heading,ink,left,14,198,38);
    label(dc,!wide&&cabin_asset::used()?to_wstring(cabin_asset::used())+tr(L" models · Others schematic",L" 个模型 · 其余为示意"):offlineDesigner?tr(L"Offline   /   Saved on this PC",L"离线设计   /   保存至本机"):edition==3?tr(L"One layout for both aircraft",L"布局将应用于两架飞机"):tr(L"Classic   /   One aircraft",L"经典版   /   单机布局"),detail,note,left,50,270,22);
    if(!compact)
        button(dc,Expand,W-252,25,100,38,studio?tr(L"Done",L"完成"):tr(L"Expand",L"大图编辑"));
    button(dc,Render,W-142,25,120,38,three?tr(L"2D plan",L"二维平面图"):tr(L"Edit in 3D",L"三维编辑"),true);
    const wchar_t* titles[]={tr(L"Seats",L"座椅"),tr(L"Bins",L"行李架"),tr(L"Cargo",L"货架"),tr(L"Tools",L"工具"),tr(L"Service",L"设施"),tr(L"Meal racks",L"货架配餐")};
    int tabSlot=0;
    for(int n:{Seats,Bins,Aft,Galley,Pantry}){
        button(dc,Tab+n,(wide?320+dx:22+dx)+(wide?120:103)*tabSlot++,wide?25:84,wide?114:97,35,titles[n],pageIndex==n);
    }
    wstring summary;
    if(pageIndex==Seats){
        int pax=0,pilot=0,co=0;
        for(auto& s:model.seats){if(s.kind==18)++pax;else if(s.kind==1)++pilot;else ++co;}
        summary=to_wstring(model.seats.size())+L"/48"+(chosen<=-2?
            (chosen==-2?tr(L"  Pilot",L"  正驾驶"):tr(L"  Co-pilot",L"  副驾驶")):
            (wide?L"    ·    ":L"  ")+to_wstring(pax)+(wide?tr(L" pax   ",L" 客座   "):tr(L"P ",L"客 "))+to_wstring(pilot+co)+(wide?tr(L" crew",L" 驾驶位"):tr(L"C",L"驾")));
    }else if(pageIndex==Bins)summary=to_wstring(18-std::count(model.bins.begin(),model.bins.end(),-1))+tr(L" / 18 usable luggage slots",L" / 18 个可用行李格");
    else if(pageIndex==Aft){
        int racks=0;for(auto& c:model.cargo)racks+=c.kind==1;
        summary=to_wstring(racks)+tr(L" racks    ·    ",L" 个货架    ·    ")+to_wstring(model.cargo.size()-racks)+tr(L" tracks    ·    ",L" 块地轨    ·    ")+to_wstring(1+std::count_if(model.extras.begin(),model.extras.end(),[](auto& o){return o.kind==22;}))+tr(L" toilets",L" 个马桶");
    }else if(pageIndex==Galley){
        auto o=model.fixtures[fixture];
        summary=wstring(fixtureName(fixture))+(fixture>=7&&fixture<17?L" "+to_wstring(fixture-6):L"")+L"    ·    X "+to_wstring(o.x)+L"    Y "+to_wstring(o.y)+L" cm    ·    "+degreeText(o.yaw)+L"°";
        if(extraKind){
            int n=0;
            for(const auto& item:model.extras)if(item.kind==extraKind)++n;
            summary=wstring(extraKind==22?tr(L"Toilet",L"马桶"):fixtureName(fixtureIndex(extraKind)))+
                (chosenExtra!=-1?tr(L"   ·   Selected",L"   ·   已选中"):tr(L"   ·   Click to place",L"   ·   点击空位放置"))+
                tr(L"   ·   Added ",L"   ·   已加 ")+to_wstring(n);
        }
    }else if(pageIndex==Pantry){
        int racks=0,loaded=0;
        for(const auto& o:model.cargo)if(o.kind==1&&itemLayer(o)==deck)++racks;
        for(const auto& v:model.stores)if(auto rack=mealRack(model,v);rack&&itemLayer(*rack)==deck)++loaded;
        summary=to_wstring(loaded)+L" / "+to_wstring(racks)+tr(L" racks stocked on this layer",L" 组货架已配餐 · 当前层");
    }
    else if(edition==3)summary=to_wstring(total(model))+tr(L" / 11 tools   ·   First plane only",L" / 11 件工具   ·   仅一号机");
    else summary=to_wstring(total(model))+tr(L" / 11 tools per aircraft   ·   3 slots reserved for pillows",L" / 11 件工具，另为枕头保留 3 个位置");
    int sy=wide?79:121;
    if(wide)label(dc,summary,detail,note,24,sy,pageIndex==Galley?250:282,29);
    if(three&&pageIndex!=Tools)button(dc,DeleteSeat,wide?W-247:dx+416,wide?sy:dy+530,115,28,tr(L"Delete selected",L"删除选中项"),false,selectedPart().removable());
    const bool canStack=!deck&&(pageIndex==Galley||pageIndex==Aft);
    if(canStack){
        int x=wide?(pageIndex==Galley?W-124:dx+650):dx+416;
        button(dc,AutoStack,x,wide?sy:dy+500,wide?102:115,28,
            tr(L"Auto stack",L"自动堆叠"),autoStack,validFile);
    }
    if(pageIndex==Seats){
        button(dc,MirrorLayer,wide?dx+678:dx+342,sy,wide?118:94,28,tr(L"Mirror ▾",L"对称 ▾"),false,validFile);
        int x=wide?dx+804:dx+443;
        if(!three)button(dc,BoxMode,x,sy,86,28,tr(L"Box select",L"框选"),boxMode,validFile);
        else button(dc,PaintMode,x,sy,86,28,tr(L"Paint",L"画笔"),preview::paintMode);
        if(!three&&wide)label(dc,tr(L"Left-click to place    ·    Right-drag to erase",L"左键放置    ·    按住右键扫过删除"),detail,note,W-317,sy,295,28,DT_RIGHT);
    }
    if(pageIndex==Aft&&!three&&!deck)button(dc,SeeLocker,wide?W-310:dx+340,sy,wide?124:92,28,tr(L"Locker",L"近看工具柜"));
    if(pageIndex==Aft&&!three&&!deck)button(dc,SlideDoor,wide?W-179:dx+438,sy,wide?157:94,28,
        preview::doorOpen?tr(L"Close door",L"预览关门"):tr(L"Open door",L"预览开门"),preview::doorOpen,model.door);
    if(!three){
        drawPlan(dc);
        button(dc,Eraser,int(area.right)-82,area.top+8,72,29,tr(L"Eraser",L"橡皮"),rubber);
    }
    if(three)drawCatalog(dc);else tiles.clear();
    int y=(wide?455:383)+dy;
    int sub=dx+(wide?320:22),step=105;
    const bool movable=pageIndex==Galley||pageIndex==Seats||pageIndex==Aft;
    if(movable)coordinateBar(dc,dx+22,y,510);
    if(pageIndex==Tools){
        button(dc,OpenTools,dx+22,y,200,36,tr(L"Configure locker",L"配置工具柜"),true);
        label(dc,tr(L"Or click the locker in the plan.",L"也可直接点图上的工具柜。"),detail,note,dx+236,y,291,36);
    }
    if(pageIndex==Pantry){
        const wchar_t* kinds[]={tr(L"Raw",L"生食"),tr(L"Cooked",L"熟食"),tr(L"Both",L"两种")};
        for(int j=0;j<3;++j)button(dc,Food+j,sub+j*step,sy,98,28,kinds[j],foodMode==j+1);
    }
    if(pageIndex==Galley){
        // Both original bins share one brush. Picking an object retains its own layout ID.
        constexpr int kinds[]={0,1,2,3,4,-1,18,6};
        const wchar_t* shortNames[]={tr(L"Coffee",L"咖啡机"),tr(L"Fridge",L"冰箱"),tr(L"Oven",L"微波炉"),tr(L"Bags",L"呕吐袋"),tr(L"Bin",L"垃圾桶"),tr(L"WC",L"马桶"),tr(L"Grill",L"烧烤炉"),tr(L"Trolley",L"餐车")};
        for(int n=0;n<8;++n){
            int i=kinds[n];bool wc=i<0;
            bool active=wc?extraKind==22:extraKind!=22&&(fixture==i||(i==4&&fixture==5));
            button(dc,wc?ExtraWC:Service+(i==18?6:i==6?7:i),dx+(wide?282:22)+(wide?87:64)*n,sy,wide?83:61,28,
                   wide&&n!=0?(wc?tr(L"Toilet",L"马桶"):fixtureName(i)):shortNames[n],active,!deck||(i!=3&&i!=6&&!wc));
        }
        if(wide&&!three&&!extraKind&&model.moved[fixture])button(dc,Clear,W-241,sy,96,28,tr(L"Reset item",L"原件复位"));
    }else if(pageIndex==Seats||pageIndex==Aft){
        const wchar_t* opts[]={tr(L"Passenger",L"乘客"),tr(L"Pilot",L"正驾驶"),tr(L"Co-pilot",L"副驾驶"),
                               tr(L"Cargo rack",L"货架"),tr(L"Floor track",L"地板轨道"),tr(L"Toilet",L"马桶")};
        for(int n=0;n<3;++n)button(dc,Brush+n,sub+step*n,sy,98,28,opts[(pageIndex==Aft?3:0)+n],brush==n,!deck||pageIndex!=Aft||n!=2);
    }else if(pageIndex==Bins){
        label(dc,three?tr(L"Click a slot, then use Delete selected.",L"点击放置或选中行李格，使用「删除选中项」移除。"):
            tr(L"Left-click a rack position to add a slot. Right-drag to remove.",L"左键在行李架上放置行李格，按住右键扫过即可移除。"),detail,ink,dx+22,y,510,35);
    }
    int b=dx+(wide?549:22),r=dy+(wide?455:425);
    if(movable||pageIndex==Pantry)
        button(dc,Layer,b+(wide?453:432),r,wide?100:78,34,deck==0?tr(L"Cabin ›",L"客舱 ›"):deck==1?tr(L"Roof ›",L"机顶 ›"):tr(L"Wing ›",L"机翼 ›"));
    int actionX=wide?b+560:dx+22,actionY=wide?r:r+42;
    if(pageIndex==Galley){
        serviceControls(dc,actionX,actionY);
        if(!deck&&!selectedToilet())button(dc,SeeKitchen,dx+(wide?22:137),r+42,126,31,tr(L"View cabinets",L"近看厨柜"));
    }
    if(auto* wc=selectedToilet()){
        int x=dx+(wide?22:137),width=wide?145:129;
        button(dc,AllowSit,x,r+42,width,31,tr(L"Allow sitting",L"允许就坐"),wc->canSit,validFile);
        button(dc,BlockSit,x+width+6,r+42,width,31,tr(L"No sitting",L"不允许就坐"),!wc->canSit,validFile);
    }
    if(pageIndex!=Tools&&pageIndex!=Bins&&pageIndex!=Pantry){
        button(dc,CCW,b,r,wide?46:39,34,L"−90°",false,adjustable());
        drawHeading(dc,b+(wide?52:43),r);
        button(dc,CW,b+(wide?170:159),r,wide?46:39,34,L"+90°",false,adjustable());
        drawTilt(dc,b+(wide?223:202),r,1);
        drawTilt(dc,b+(wide?338:314),r,2);
        if(pageIndex==Aft){
            if(!deck)button(dc,Door,actionX,actionY,105,33,model.door?tr(L"Door on",L"有门"):tr(L"Door off",L"无门"),model.door);

        }else if(pageIndex==Seats){
            button(dc,Clear,actionX,actionY,105,33,tr(L"Clear seats",L"清空座椅"));
            int y2=y+42+(wide?0:42);
            bool native=chosen<=-2;

            label(dc,tr(L"Scale",L"座椅大小"),detail,note,dx+237,y2,103,33,DT_RIGHT);
            auto current=positionTarget();int size=current?current->scalePercent:seatPercent;
            button(dc,Smaller,dx+358,y2,39,33,L"−",false,(!boxMode||current)&&size>(native?80:65));
            label(dc,to_wstring(size)+L"%",detail,ink,dx+397,y2,96,33,DT_CENTER);
            button(dc,Larger,dx+493,y2,39,33,L"+",false,(!boxMode||current)&&size<(native?105:125));
        }
    }else if(pageIndex==Pantry)button(dc,Clear,b,r,239,34,tr(L"Clear all starting meals",L"清空所有层配餐"));

    if(pageIndex==Seats||pageIndex==Galley||(pageIndex==Aft&&visibilityTarget())){
        int value=visibilityState();
        bool seat=pageIndex==Seats,enabled=validFile&&value>=0;
        int x=dx+(seat?(wide?22:134):(wide?350:414)),y=r+42,w=wide?178:(seat?94:116);
        if(enabled)targets.push_back({{x,y,x+w,y+31},Invisible});
        rect(dc,x,y+7,17,17,4,value>0?blue:paper,value>0?blue:enabled?slate:line);
        if(value>0){
            HPEN pen=CreatePen(PS_SOLID,2,paper);auto old=SelectObject(dc,pen);
            MoveToEx(dc,x+4,y+15,nullptr);
            if(value==1){LineTo(dc,x+7,y+19);LineTo(dc,x+13,y+12);}
            else LineTo(dc,x+13,y+15);
            SelectObject(dc,old);DeleteObject(pen);
        }
        label(dc,wide?tr(L"Invisible in game",L"游戏内隐形"):tr(L"Invisible",L"隐形"),detail,
              enabled?ink:RGB(153,160,172),x+24,y,w-24,31);
    }
    if(!lockerSelected&&!three&&deck==0&&(pageIndex==Seats||pageIndex==Aft||pageIndex==Galley))
        button(dc,Protect,W-427,H-65,121,39,tr(L"Exit guides",L"出口警示"),protectExits);
    const wchar_t* help[]={tr(L"Drag a seat to move it. Drag on empty space to paint.",L"拖动座椅可移动，拖过空位可连续放置，右键擦除。"),
        tr(L"An empty rack holds no luggage.",L"没有行李格的架子无法收纳行李。原装架体固定。"),
        tr(L"Click to add a rack or track. Stock racks stay fixed.",L"点击空位新增货架或地轨，原装架体固定。"),
        tr(L"Carried and loose tools count toward each aircraft’s stock.",L"手持和散落的工具都计入本机库存。"),
        tr(L"Click to add. Drag to move. Right-drag to remove.",L"点击空位新增，拖动已有物件移动，按住右键扫过删除。"),
        tr(L"Click a rack to stock it. Right-click to clear.",L"点击货架设置开局餐品，右键取消。")};
    if(!wide&&!movable)label(dc,summary,detail,note,dx+22,dy+465,three?380:510,29);
    int textX=pageIndex==Tools?(W-554)/2+24:dx+(wide?550:24),textY=dy+(pageIndex==Tools?475:wide?496:506);
    if(movable&&canFlip()&&!handTool&&!panning&&!spacePan){
        auto* obj=positionTarget();
        int mask=obj?obj->flip:nextFlip;
        int y0=textY-(wide?0:4);
        label(dc,obj?tr(L"Flip model",L"模型镜像"):tr(L"Next model",L"下一件镜像"),detail,ink,textX,y0,111,28);
        button(dc,FlipLR,textX+113,y0,119,28,tr(L"Left / right",L"左右镜像"),mask&1);
        button(dc,FlipFB,textX+239,y0,128,28,tr(L"Front / back",L"前后镜像"),mask&2);
        auto hint=stacking()?tr(L"Click to stack. Esc exits.",L"点已有物件叠放，Esc 退出。"):
            obj?tr(L"Click again to restore.",L"原地翻转模型，再点一次恢复。"):
            tr(L"Applies to the next item only.",L"仅对下一件新放置的物品生效。");
        label(dc,hint,detail,note,wide?textX+381:textX,wide?y0:y0+29,wide?288:380,wide?28:22);
    }else if(canStack&&autoStack){
        label(dc,stacking()?tr(L"Click to align and stack. Esc exits.",L"点已有物件自动对齐并向上叠放，Esc 退出。"):
            tr(L"Choose a small item to stack.",L"请选微波炉、咖啡机、马桶或垃圾桶。"),detail,blue,textX,textY,wide?650:380,23);
        label(dc,tr(L"One click per layer. Ctrl + Z to undo.",L"每点一次加一层，Ctrl + Z 撤销。"),detail,note,textX,textY+24,wide?650:380,23);
    }else if(boxMode&&pageIndex==Seats&&!three){
        label(dc,to_wstring(selection.size())+tr(L" selected   ·   Drag to move   ·   Arrow keys 1 cm   ·   Shift 10 cm",L" 座已选   ·   拖动平移   ·   方向键微调 1 厘米   ·   Shift 加速到 10 厘米"),detail,ink,textX,textY,wide?650:canStack?380:511,23);
        label(dc,tr(L"Drag a rectangle to select. Space + drag pans. Esc exits.",L"拖出矩形框选。空格拖动平移视图，Esc 退出框选。"),detail,note,textX,textY+24,wide?650:(three?380:511),23);
    }else if(three){
        if(positionTarget()){
            label(dc,!wide&&canStack?tr(L"Click X, Y or Z to edit.",L"点击 X、Y 或 Z 修改坐标。"):tr(L"Edit X / Y / height below the view. Drag handles to move or rotate.",L"左下角输入 X、Y、Z，或拖动箭头和圆环平移、旋转。"),detail,blue,textX,textY,!wide&&canStack?380:520,23);
        }
        else label(dc,pageIndex==Seats?(preview::paintMode?tr(L"Drag to paint or move   ·   Delete removes the selection",L"拖动绘制或移动座椅，选中后按 Delete 删除"):
            tr(L"Drag a seat from the sidebar. Click an item to edit or delete.",L"从侧栏拖入座椅，点选后拖动箭头或圆环，按 Delete 删除。")):
            !wide&&canStack?tr(L"Click to select or place. Right-click to remove.",L"左键选中或放置，右键删除。"):tr(L"Click to place or select. Drag to look around. Right-click to delete.",L"左键放置或选中，拖动转视角，右键点按删除。"),detail,ink,textX,textY,wide?650:canStack?380:511,23);
        label(dc,tr(L"WASD move  ·  Q/E down/up  ·  V aisle  ·  R reset  ·  Double-click focus",L"WASD 移动   ·   Q/E 下降或上升   ·   V 过道   ·   R 复位   ·   双击聚焦"),detail,note,textX,textY+24,wide?650:(three?380:511),23);
    }else{
    if(positionTarget()&&!handTool&&!spacePan&&!panning)
        label(dc,tr(L"Click a value below the plan   ·   X / Y position   ·   Z height (cm)",L"点左下角数字微调    X 向右   ·   Y 向上   ·   Z 相对客舱地板"),detail,blue,textX,textY,wide?650:canStack?380:511,23);
    else if(movable&&!handTool&&!spacePan&&!panning&&!rubber)
        label(dc,tr(L"Click to place. Ctrl + click to overlap. Ctrl + Z to undo.",L"左键放置，Ctrl + 单击叠放，Ctrl + Z 撤销。"),detail,ink,textX,textY,wide?650:canStack?380:511,23);
    else label(dc,handTool||spacePan||panning?tr(L"Drag with either mouse button. Esc returns to editing.",L"按住左键或右键拖动画布，按 Esc 返回编辑。"):pageIndex==Galley&&fixture==3&&extraKind!=22?tr(L"Click along a clear wall. Bags face the aisle automatically.",L"沿墙点击新增呕吐袋，自动朝向过道。拖动移动，右键移除。"):
        pageIndex==Galley&&!extraKind&&!paintKind(fixture)?tr(L"One per aircraft. Click or drag to reposition.",L"该设施只有一件。点击空位或拖动调整位置。"):help[pageIndex],detail,ink,textX,textY,wide?650:canStack?380:511,23);
    label(dc,pageIndex==Tools?tr(L"Only lost tools are replaced.",L"仅补充已丢失的工具。"):
        (pageIndex==Pantry||pageIndex==Aft)?tr(L"Teal edge = high back    ·    Orange edge = loading side",L"深青色为高背，橙色为取放侧。"):
        pageIndex==Bins?tr(L"Arrows or Space + drag to pan   ·   Wheel zoom   ·   0 fit",L"方向键或空格拖动平移   ·   滚轮缩放   ·   0 全图"):
        tr(L"Arrows or Space + drag to pan   ·   0 fit   ·   WASD / Q,E turn",L"方向键或空格拖动平移   ·   0 全图   ·   WASD 或 Q/E 转向"),detail,note,textX,textY+24,wide?650:(three?380:511),23);
    }
    if(editingDegrees){
        label(dc,axisField?tr(L"cm · ↑↓ ±1",L"厘米 · ↑↓ 微调"):tr(L"Enter saves",L"最多三位小数 · 回车或点击别处保存"),detail,blue,23,H-65,W-(!three&&deck==0?455:321),39);
    }else{
    if(!validFile)message=tr(L"Invalid file. Editing disabled.",L"布局文件无效，无法编辑。");
    if(lockerSelected&&!deck&&validFile){
        button(dc,OpenTools,23,H-65,134,39,tr(L"Config Locker",L"配置工具柜"),true);
        if(wide)label(dc,to_wstring(total(model))+tr(L" / 11 tools",L" / 11 件工具"),detail,note,172,H-65,280,39);
    }else if(!deck&&validFile&&message.empty()&&fridgeAtLever()&&pageIndex!=Tools){
        button(dc,ClearLever,23,H-65,std::min(225,W-455),39,
               W<660?tr(L"Move fridge",L"移开冰箱"):tr(L"Clear lever  ·  Move fridge",L"尾门开关被挡  ·  移开冰箱"),true);
    }else label(dc,message.empty()?(model.custom?(offlineDesigner?tr(L"Saved locally",L"已保存在本机"):tr(L"Saved  ·  Next game",L"已保存，下局生效")):tr(L"Default layout",L"默认布局")):message,
        detail,message.empty()?sea:warm,23,H-65,W-(!three&&deck==0?455:321),39);
    }
    button(dc,Undo,W-295,H-66,91,40,tr(L"Undo",L"撤销"),false,!history.empty());
    button(dc,Reset,W-195,H-66,173,40,tr(L"Reset layout",L"恢复默认布局"),false,model.custom);
    toolPopup(dc);
}

