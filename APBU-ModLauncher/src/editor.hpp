#pragma once
#include <commdlg.h>
#pragma comment(lib,"comdlg32.lib")
namespace cabin {
#include "layout_model.hpp"
#include "preview3d.hpp"
using std::wstring;
using std::to_wstring;
using namespace style;
enum Page {Seats,Bins,Aft,Tools,Galley,Pantry};
enum Action {BackToMain=1,Render,Undo,Reset,Clear,CCW,CW,Door,Replace,Tab=20,Brush=30,Minus=40,Plus=50,ZoomIn=60,ZoomOut,Fit,Expand,Raise,Lower,Layer,EditHeading,Service=80,DeleteSeat=99,PaintMode,Smaller,Larger,OpenPlan,ExportPlan,FileMenu,SlideDoor,MirrorLayer,PanMap,BoxMode,PositionX,PositionY,PositionZ,Protect,SeeKitchen,SeeLocker,ClearLever,SeeItem,Food=120,Disable=150,ExtraWC,CloseTools,OpenTools,Eraser,ToolCabinet,AllowSit,BlockSit,Invisible,AutoStack,FlipLR,FlipFB,EditPitch=170,EditRoll,ToolDecrease=200,ToolIncrease=220};
struct Target { RECT r;int action; };
inline HWND panel=nullptr;
inline std::vector<Target> targets;
inline std::vector<Plan> history;
inline Plan model=defaults(),stroke;
inline fs::path file;
inline std::string previous;
inline bool compact=false,expanded=false,three=false,validFile=true,painting=false,erase=false;
inline int deck=0,pageIndex=0,brush=0,edition=-1,grab=-1,lastCell=-1;
inline double angle=0;
inline int seatPercent=100,chosen=-1;
// Scale and elevation on the brush never inherit the last selected seat.
inline bool rubber=false,autoStack=false;
inline int nextFlip=0;
inline int selectedBin=-1,selectedMeal=-1;
inline int chosenCargo=-1,chosenExtra=-1;
inline constexpr int stockToilet=-2;
inline POINT cursor{-1,-1};
inline wstring message;
constexpr COLORREF sea=RGB(0,126,126),violet=RGB(100,84,192),slate=RGB(58,90,127),warm=RGB(183,87,18),mint=RGB(226,247,245);
constexpr COLORREF red=RGB(211,48,52);
inline RECT area{22,151,532,371};
inline int panelWidth=554,panelHeight=638;
inline bool compactOpen=false,handTool=false,spacePan=false;
inline void arrange();
inline bool in(RECT r,POINT pt){return PtInRect(&r,pt)!=FALSE;}
inline void refresh(){
    preview::seatMode=pageIndex==Seats;
    int selection=preview::seatMode?chosen:-1;
    if(selection!=preview::selectedSeat){
        preview::selectedSeat=selection;
        if(three&&preview::view.hwnd)preview::view.update();
    }
    if(three&&preview::view.hwnd&&encode(preview::view.model)!=encode(model)){
        preview::view.model=model;preview::view.update();
    }
    InvalidateRect(panel,nullptr,FALSE);
}
inline int pick(POINT pt){
    for(auto& a:targets)if(in(a.r,pt))return a.action;
    return 0;
}
inline bool loadPlan(){
    nextFlip=0;history.clear();message.clear();model=defaults();previous.clear();
    std::error_code ec;bool exists=fs::exists(file,ec);
    if(ec||(exists&&(fs::file_size(file,ec)>8192||ec||!ReadTextFile(file,previous)||!decode(previous,model)))){
        message=tr(L"Invalid layout. File left untouched.",L"布局文件无效，原文件未改动。");return false;
    }
    return true;
}
inline bool savePlan(const Plan& prior,bool undo=false){
    std::string next=encode(model);
    if(next==encode(prior)){refresh();return false;}
    Plan checked;
    if(!decode(next,checked)){model=prior;message=tr(L"Unsupported layout. Edit undone.",L"布局不兼容，已撤销。");refresh();return false;}
    std::wstring why;std::string now;
    std::error_code ec;bool exists=fs::exists(file,ec);
    if(!validFile)why=tr(L"Invalid layout. Cannot edit.",L"布局文件无效，无法编辑。");
    else if(!offlineDesigner&&IsGameProcessRunning(game))why=tr(L"Close the game to edit.",L"请先关闭游戏。");
    else if(ec||(exists&&(fs::file_size(file,ec)>8192||ec||!ReadTextFile(file,now)))||now!=previous)
        why=tr(L"Layout changed. Reopen to reload.",L"布局已改变，请重新打开。");
    else if(!UpdateModsTxtAtomic(file,next,why))why=tr(L"Save failed. Check write access.",L"保存失败，请检查写入权限。");
    if(!why.empty()){model=prior;message=why;refresh();return false;}
    previous=next;message.clear();
    if(!undo){
        if(history.size()>=60)history.erase(history.begin());
        history.push_back(prior);
    }
    refresh();return true;
}
inline void layoutArea();
inline void changeView(bool value){
    handTool=spacePan=false;
    three=value;layoutArea();preview::seatMode=(pageIndex==Seats);
    if(three){preview::view.camera.deck=deck;preview::show(panel,area,model);}
    else {preview::hide();SetFocus(panel);}
    refresh();
}
#include "map_events.hpp"
inline int under(POINT pt){
    if(!in(area,pt))return -1;
    int x=worldX(pt),y=worldY(pt);
    if(pageIndex==Seats){
        if(spatial&&preview::pickedSeat>=-3&&preview::pickedSeat!=-1&&preview::pickedSeat<int(model.seats.size()))return preview::pickedSeat;
        if(!deck)for(int k=0;k<2;++k){
            auto seat=model.cockpit[k];const auto px0=seat.x;seat.x+=int(std::round(.31632*seat.scalePercent*seat.forwardSign()));
            if(containsFootprint(seat,.787*seat.scalePercent,.777*seat.scalePercent,x,y,3)||
                ((x-px0)*seat.forwardSign()>=40&&(x-px0)*seat.forwardSign()<=105&&std::abs(y-seat.y)<=18))return -2-k;
        }
        for(int i=0;i<(int)model.seats.size();++i){
            auto s=center(model.seats[i]);if(layerOf(s)!=deck)continue;
            if(containsFootprint(s,s.scalePercent*.75,s.scalePercent*.62,x,y,3))return i;
        }
        // A control column may extend onto the cushion in front of it.
        for(int i=0;i<(int)model.seats.size();++i){
            auto s=center(model.seats[i]);if(layerOf(s)!=deck)continue;
            if(s.kind!=18){
                double a=s.yaw*degreesToRadians,offset=.39*s.scalePercent*s.forwardSign();
                s.x+=int(std::round(offset*std::cos(a)));s.y+=int(std::round(offset*std::sin(a)));
                if(containsFootprint(s,.6*s.scalePercent,.08*s.scalePercent,x,y,1))return i;
            }
        }
    }else if(pageIndex==Bins){
        for(int i=0;i<9;++i)if(std::abs(x-overhead[i])<51&&std::abs(std::abs(y)-79)<58)return (y>0?0:9)+i;
    }else if(pageIndex==Galley){
        for(int i:{0,1,2,3,4,5,18}){
            if(!fixturePresent(model,i))continue;
            auto o=model.fixtures[i];if(itemLayer(o)!=deck)continue;
            auto [a,b]=fixtureSize(i,0);
            if(containsFootprint(o,std::max(a,46),std::max(b,46),x,y,2))return i;
        }
    }else if(pageIndex==Aft){
        for(int i=-1;i<(int)model.cargo.size();++i){
            const auto& s=i<0?model.toilet:model.cargo[i];
            if(itemLayer(s)!=deck)continue;
            auto local=s;local.yaw=0;auto [w,h]=extents(local);
            if(containsFootprint(s,2*w,2*h,x,y))return i<0?99:i;
        }
    }
    return -1;
}
inline Object candidate(POINT pt){
    int x=worldX(pt),y=worldY(pt);
    if(pageIndex==Seats){
        if(grab>=0&&grab<int(model.seats.size())){
            Object moved=model.seats[grab];auto body=center(moved);
            int offset=moved.z-level(moved);
            moved.x+=x-body.x;moved.y+=y-body.y;
            if(deck==1)moved.y=std::clamp(moved.y,-40,40);
            moved.z=level(moved)+offset;
            return moved;
        }
        int side=y<0?-1:1;
        if(deck){
            x=int(std::round(x/10.))*10;
            y=deck==1?(std::abs(y)<20?0:40*side):int(std::round(y/10.))*10;
            Object o{x,y,brush==0?18:brush,angle};if(deck==1)o.z=316;o.z=level(o)+rise;
            o.scalePercent=seatPercent;return o;
        }
        if(brush&&x>=1006&&x<=1095&&std::abs(y)>=13&&std::abs(y)<=117&&GetKeyState(VK_SHIFT)>=0){
            Object o{1040,65*side,brush,angle,-20+rise,false};
            o.scalePercent=seatPercent;return o;
        }
        int lane=std::abs(y)>112?148:78;
        if(GetKeyState(VK_SHIFT)<0||spatial||x< -395||x>630||std::abs(y)<43||seatPercent!=100){
            Object o{x,y,brush==0?18:brush,angle};o.scalePercent=seatPercent;
            auto v=center(o);o.x+=x-v.x;o.y+=y-v.y;o.z=level(o)+rise;
            return o;
        }
        // Use the same visible cushion centre in both lanes. A crew seat's
        // actor origin sits behind its cushion and rotates together with it.
        if(x<85||x>150){
            auto it=std::min_element(std::begin(inner),std::end(inner),[&](int a,int b){
                return std::abs(a-x)<std::abs(b-x);
            });
            if(std::abs(*it-x)<=45)x=*it;
        }
        Object o{x,side*lane,brush==0?18:brush,angle};
        auto v=center(o);o.x+=x-v.x;o.y+=side*lane-v.y;
        o.z=level(o)+rise;return o;
    }
    auto round5=[](int v){return int(std::round(v/5.0))*5;};
    int kind=grab==99?3:grab>=0&&grab<(int)model.cargo.size()?model.cargo[grab].kind:brush+1;
    double yaw=grab==99?model.toilet.yaw:grab>=0&&grab<(int)model.cargo.size()?model.cargo[grab].yaw:angle;
    
    Object o{x,y,kind,yaw};
    if(grab>=3&&grab<int(model.cargo.size()))o=model.cargo[grab];
    if(deck){
        int lift=grab>=3&&grab<int(model.cargo.size())?o.z-surfaceZ(deck,o.y):0;
        o.x=round5(x);o.y=round5(y);o.z=surfaceZ(deck,o.y)+lift;
        return o;
    }
    o.x=std::clamp(round5(x),-1136,990);
    o.y=std::clamp(round5(y),-185,185);
    return o;
}
#include "stores.hpp"
inline bool extraStamp(POINT pt,bool first);
inline int paintKind(int index){
    return index==0?11:(index==4||index==5)?17:index==1?12:index==2?14:index==3?15:index==18?28:index==6?35:0;
}
inline Object* selectedToilet(){
    if(deck||(pageIndex!=Galley&&pageIndex!=Aft)||extraKind!=22)return nullptr;
    if(chosenExtra==stockToilet)return &model.toilet;
    if(chosenExtra<0||chosenExtra>=int(model.extras.size())||model.extras[chosenExtra].kind!=22)return nullptr;
    return &model.extras[chosenExtra];
}
inline void selectStockToilet(){
    nextFlip=0;chosenExtra=stockToilet;chosenCargo=grab=-1;extraKind=22;angle=0;
    if(pageIndex==Aft)brush=2;
    message.clear();refresh();
}
inline bool stackBrush(int kind){
    return autoStack&&!deck&&!rubber&&stackHeight(kind)&&
        (pageIndex==Galley||(pageIndex==Aft&&kind==22));
}
inline bool stacking(){return stackBrush(extraKind);}
inline void placeStack(POINT pt);
inline void stamp(POINT pt,bool first){
    if(!in(area,pt)||pageIndex==Tools)return;
    int i=under(pt);bool remove=erase||brush==3;
    
    if(!remove&&stacking()){
        if(first)placeStack(pt);
        return;
    }
    if(first&&!remove&&!deck&&!forceAdd()&&(pageIndex==Galley||pageIndex==Aft)&&
       containsFootprint(model.toilet,75,62,worldX(pt),worldY(pt))&&findExtra(worldX(pt),worldY(pt))<0){
        selectStockToilet();return;
    }
    if(pageIndex==Pantry){if(first)storeFood(pt);return;}
    if(pageIndex==Aft&&first&&i>=3&&i!=99&&!remove&&findExtra(worldX(pt),worldY(pt))<0){
        extraKind=0;brush=model.cargo[i].kind-1;
    }
    if(pageIndex==Aft&&(brush==2||remove||findExtra(worldX(pt),worldY(pt))>=0)&&extraStamp(pt,first))return;
    if(pageIndex==Seats){
        if(i<=-2&&first){
            nextFlip=0;
            chosen=i;angle=0;
            if(remove)message=tr(L"Keep both primary pilots.",L"两张主驾驶位必须保留。");
            else message.clear();
            refresh();return;
        }
        if(!first&&chosen<=-2&&grab<0)return;
        if(i>=0&&!(grab>=0&&!first)&&!forceAdd()){
            if(remove){model.seats.erase(model.seats.begin()+i);chosen=-1;}
            else if(first){
                nextFlip=0;chosen=i;auto o=model.seats[i];grab=i;message.clear();
                int nextBrush=o.kind==18?0:o.kind;
                if(brush!=nextBrush){seatPercent=100;rise=0;}
                brush=nextBrush;angle=o.yaw;
                refresh();return;
            }else return;
        }else{
            if(remove)return;
            Object o=candidate(pt);
            if(!first&&grab<0&&!seatClearOfSeats(o,model.seats))return;
            if(layerOf(o)!=deck||!allowed(o,pt,grab)){message=tr(L"Outside this layer or seat limit reached.",L"超出本层可放范围或已达座位上限。");refresh();return;}
            if(grab>=0&&grab<(int)model.seats.size()){o.hidden=model.seats[grab].hidden;model.seats[grab]=o;chosen=grab;}
            else{o.flip=nextFlip;nextFlip=0;model.seats.push_back(o);chosen=(int)model.seats.size()-1;}
            angle=o.yaw;
        }
    }else if(pageIndex==Galley){
        if(first&&!remove&&!spatial&&!forceAdd()&&pickService(pt))return;
        const int hitExtra=findExtra(worldX(pt),worldY(pt));
        if(first&&i>=0&&hitExtra<0&&!forceAdd()){
            nextFlip=0;extraKind=0;chosenExtra=-1;fixture=i;angle=model.fixtures[i].yaw;
            if(erase&&fixtureFlag(i)){
                model.fixtures[i].flip=0;model.fixtures[i].hidden=false;model.*fixtureFlag(i)=false;
                model.custom=true;extraKind=paintKind(i);
            }else if(!erase)grab=50+i;
            message.clear();refresh();return;
        }
        const bool original=grab>=50&&grab<100;
        if(!original){
            if(first&&hitExtra<0&&!extraKind&&!remove)extraKind=paintKind(fixture);
            if(extraStamp(pt,first))return;
            if(remove||paintKind(fixture))return;
        }
        if(remove||!fixturePresent(model,fixture))return;
        Object o=servicePosition(fixture,pt);
        if(!deck&&original&&fixture!=3&&model.moved[fixture]&&model.fixtures[fixture].z!=originals()[fixture].z)
            o.z=model.fixtures[fixture].z;
        if(!serviceFits(fixture,o,pt,-1,false,true)){message=tr(L"Keep clear of other items and doors.",L"请避开已有物件、隔板和开关。");refresh();return;}
        o.flip=model.fixtures[fixture].flip;
        o.hidden=model.fixtures[fixture].hidden;
        model.fixtures[fixture]=o;model.moved[fixture]=true;angle=o.yaw;
    }else if(pageIndex==Bins){
        if(i<0)return;
        model.bins[i]=90;selectedBin=i;
    }else{
        if((i==99||(i>=0&&i<3))&&grab<0&&!forceAdd()){message=tr(L"Fixed stock equipment.",L"原装设施的位置固定。");refresh();return;}
        if(remove){
            if(i<0)return;
            chosenCargo=-1;removeCargo(model,i);
        }else{
            if(first&&i>=0&&!forceAdd()){chosenExtra=-1;extraKind=0;nextFlip=0;chosenCargo=grab=i;angle=model.cargo[i].yaw;refresh();return;}
            if(!first&&grab<0)return;
            if(worldX(pt)>990||worldX(pt)<-1140||(!deck&&std::abs(worldY(pt))>195)){message=tr(L"Choose a point on this layer.",L"请在本层范围内放置。");refresh();return;}
            Object o=candidate(pt);Plan trial=model;
            if(grab>=0){
                trial.cargo[grab]=o;trial.cargoEdited=true;
            }
            else if(trial.cargo.size()<20){o.flip=nextFlip;trial.cargo.push_back(o);trial.cargoEdited=true;}
            else return;
            bool blocked=itemLayer(o)!=deck||!validItemLocation(o);
            if(blocked){message=tr(L"Objects need more clearance.",L"空间不足，请避开其他物品。");return;}
            if(grab<0)nextFlip=0;
            chosenCargo=grab>=0?grab:int(trial.cargo.size())-1;chosenExtra=-1;angle=o.yaw;
            model=trial;
        }
    }
    model.custom=true;message.clear();refresh();
}
inline void finishStroke(){
    if(!painting)return;
    painting=false;grab=-1;lastCell=-1;
    if(GetCapture()==panel)ReleaseCapture();
    savePlan(stroke);
}
inline void button(HDC dc,int id,int x,int y,int w,int h,const wstring& text,bool on=false,bool enabled=true){
    RECT r{x,y,x+w,y+h};
    if(enabled)targets.push_back({r,id});
    bool hot=enabled&&in(r,cursor);
    rect(dc,x,y,w,h,9,on?blue:hot?tint:paper,on?blue:hot?blue:line);
    label(dc,text,detail,on?paper:enabled?ink:RGB(153,160,172),x,y,w,h,DT_CENTER);
}
inline void glyph(Gdiplus::Graphics& g,float x,float y,double yaw,COLORREF c,float size=1.f){
    auto state=g.Save();g.TranslateTransform((float)x,(float)y);g.RotateTransform((float)yaw);
    g.ScaleTransform(size,size);Gdiplus::SolidBrush b(color(c));
    Gdiplus::PointF a[]={{-4,-5},{4,0},{-4,5},{-2,0}};
    g.FillPolygon(&b,a,4);g.Restore(state);
}
#include "tool_list.hpp"
#include "service_items.hpp"
#include "selection.hpp"
#include "object_pick.hpp"
#include "facing.hpp"
#include "plan_files.hpp"
#include "seat_actions.hpp"
#include "asset_menu.hpp"
#include "catalog.hpp"
#include "manipulator.hpp"
#include "map_actions.hpp"
#include "map_view.hpp"
#include "map_controls.hpp"
inline void paint(HDC out){
    auto dc=CreateCompatibleDC(out);auto bm=CreateCompatibleBitmap(out,panelWidth,panelHeight);auto old=SelectObject(dc,bm);
    contents(dc);BitBlt(out,0,0,panelWidth,panelHeight,dc,0,0,SRCCOPY);
    SelectObject(dc,old);DeleteObject(bm);DeleteDC(dc);
}
inline LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l){
    POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    auto startPan=[&](){
        if(painting||panning)return;
        anchor=pt;cursor=pt;panning=true;SetFocus(h);SetCapture(h);
        SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));refresh();
    };
    try{
        switch(msg){
        case WM_APP+44:
            finishStroke();eraseVisible(unsigned(w));showHandles=false;preview::view.update();refresh();return 0;
        case WM_CHAR:if(w==26){act(Undo);return 0;}break;
        case WM_APP+43:
            message=tr(L"Click inside the plane.",L"请点机内的空位。");refresh();return 0;
        case WM_APP+42:{
            if(editingDegrees)closeDegrees(true);
            if(w==WM_LBUTTONUP){
                spatial=false;
                if(painting){painting=false;grab=-1;lastCell=-1;savePlan(stroke);showHandles=activeObject()!=nullptr;preview::view.update();}
                return 0;
            }
            if(!validFile||!three||!l)return 0;
            lockerSelected=false;
            auto& pos=*(preview::V*)l;
            bool first=w!=WM_MOUSEMOVE;
            if(!painting&&!first)return 0;
            if(first){stroke=model;painting=true;erase=w==WM_RBUTTONDOWN;}
            spatial=true;hit={LONG(std::round(pos.x)),LONG(std::round(pos.y))};
            stamp({area.left+60,area.top+60},first);
            spatial=false;refresh();return 0;
        }
        case WM_GETDLGCODE:return DLGC_WANTCHARS|DLGC_WANTARROWS|DLGC_WANTALLKEYS;
        case WM_PAINT:{PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);paint(dc);EndPaint(h,&ps);return 0;}
        case WM_PRINTCLIENT:paint((HDC)w);return 0;
        case WM_ERASEBKGND:return 1;
        case WM_MBUTTONDOWN:
            if(!three&&!toolOpen&&in(area,pt))startPan();return 0;
        case WM_MBUTTONUP:
            if(panning){panning=false;ReleaseCapture();refresh();}return 0;
        case WM_MOUSEMOVE:{
            if(dragKind){dropPoint=pt;InvalidateRect(preview::view.hwnd,nullptr,FALSE);return 0;}
            if(toolGrip>=0){dragTools(pt);return 0;}
            if(boxing||translating){trackSelection(pt);return 0;}
            if(panning){
                shiftMap(float(anchor.x-pt.x),float(anchor.y-pt.y));
                cursor=anchor=pt;SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));refresh();return 0;
            }
            TRACKMOUSEEVENT ev{sizeof(ev),TME_LEAVE,h,0};TrackMouseEvent(&ev);
            cursor=pt;
            if(painting&&erase){sweepTo(pt);return 0;}
            if(painting){
                if(!itemDrag&&preview::moved(pressPoint,pt))itemDrag=true;
                if(itemDrag&&(pageIndex!=Galley||grab>=0))stamp(pt,false);
            }
            SetCursor(LoadCursorW(nullptr,(pick(pt)==EditHeading||pick(pt)==EditPitch||pick(pt)==EditRoll||(pick(pt)>=PositionX&&pick(pt)<=PositionZ))?IDC_IBEAM:pick(pt)?IDC_HAND:in(area,pt)&&pageIndex!=Tools?(handTool||spacePan?IDC_SIZEALL:IDC_CROSS):IDC_ARROW));
            refresh();return 0;
        }
        case WM_MOUSELEAVE:cursor={-1,-1};refresh();return 0;
        case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:
            SetFocus(h);cursor=pt;UpdateWindow(h);
            if(msg==WM_LBUTTONDOWN&&(toolClick(pt)||beginTile(pt)))return 0;
            if(int id=pick(pt)){if(msg==WM_LBUTTONDOWN)act(id);return 0;}
            if(toolOpen){if(!overTools(pt))act(CloseTools);return 0;}
            if(!three&&in(area,pt)&&(spacePan||handTool||GetKeyState(VK_SPACE)<0)){
                startPan();return 0;
            }
            if(!three&&(rubber||msg==WM_RBUTTONDOWN)&&in(area,pt)&&validFile){
                stroke=model;painting=erase=true;grab=-1;sweepFrom=pt;
                SetCapture(h);sweepTo(pt);return 0;
            }
            if(!three&&in(area,pt)&&!deck&&lockerHit(pt)&&!stacking()&&!boxMode&&!forceAdd()){selectLocker();return 0;}
            if(boxMode&&!three&&pageIndex==Seats&&in(area,pt)&&validFile){
                startSelection(pt);return 0;
            }
            if(!three&&pageIndex!=Tools&&in(area,pt)&&validFile){
                lockerSelected=false;
                stroke=model;painting=true;erase=msg==WM_RBUTTONDOWN;pressPoint=pt;itemDrag=false;grab=nextLayer=-1;
                SetCapture(h);stamp(pt,true);refresh();
            }
            return 0;
        case WM_MOUSEWHEEL:
            ScreenToClient(h,&pt);
            if(catalogWheel(pt,GET_WHEEL_DELTA_WPARAM(w)))return 0;
            if(toolOpen){toolWheel(GET_WHEEL_DELTA_WPARAM(w));return 0;}
            if(!three&&in(area,pt))zoomAt(GET_WHEEL_DELTA_WPARAM(w)>0?1.25f:.8f,pt);
            return 0;
        case WM_LBUTTONUP:case WM_RBUTTONUP:case WM_CANCELMODE:case WM_CAPTURECHANGED:
            if((msg==WM_RBUTTONUP||msg==WM_LBUTTONUP)&&painting&&erase&&(pt.x!=sweepFrom.x||pt.y!=sweepFrom.y))sweepTo(pt);
            if(dragKind){dropTile(pt,msg==WM_LBUTTONUP);return 0;}
            if(boxing||translating){endSelection(pt,msg==WM_LBUTTONUP);return 0;}
            if(toolGrip>=0){toolGrip=-1;if(GetCapture()==h)ReleaseCapture();refresh();return 0;}
            if(panning){
                panning=false;
                if(GetCapture()==h)ReleaseCapture();
                refresh();
            }
            if(painting&&msg==WM_LBUTTONUP&&pageIndex==Galley&&!erase){
                bool tap=!itemDrag&&!preview::moved(pressPoint,pt);
                if(tap&&nextLayer>=0)selectService(nextLayer);
                lastPick=tap?pt:POINT{-10000,-10000};nextLayer=-1;
            }
            if(painting&&msg==WM_LBUTTONUP&&pageIndex==Galley&&grab>=0&&
               (itemDrag||preview::moved(pressPoint,pt))&&(cursor.x!=pt.x||cursor.y!=pt.y))stamp(pt,false);
            finishStroke();return 0;
        case WM_KILLFOCUS:
            spacePan=false;
            if(panning){panning=false;if(GetCapture()==h)ReleaseCapture();}
            refresh();break;
        case WM_KEYUP:
            if(w==VK_SPACE){spacePan=false;refresh();return 0;}
            break;
        case WM_KEYDOWN:
            if(w==VK_ESCAPE&&dragKind){dropTile(pt,false);return 0;}
            if(toolOpen){if(w==VK_ESCAPE)act(CloseTools);else toolKey(w);return 0;}
            if(autoStack&&w==VK_ESCAPE){act(AutoStack);return 0;}
            if(rubber&&w==VK_ESCAPE){act(Eraser);return 0;}
            if(!three&&boxMode&&pageIndex==Seats){
                if(w==VK_ESCAPE){resetSelection();refresh();return 0;}
                if(w==VK_DELETE){deleteSelection();return 0;}
                if(!selection.empty()&&w>=VK_LEFT&&w<=VK_DOWN&&!spacePan){
                    int step=GetKeyState(VK_SHIFT)<0?10:1;
                    translateSelection(step*((w==VK_RIGHT)-(w==VK_LEFT)),step*((w==VK_DOWN)-(w==VK_UP)));return 0;
                }
            }
            if(!three){
                if(w==VK_SPACE){spacePan=true;SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));refresh();return 0;}
                if(w==VK_HOME||w=='0'||w==VK_NUMPAD0){act(Fit);return 0;}
                if(w=='H'&&!(l&(1L<<30))){act(PanMap);return 0;}
                if(w==VK_ESCAPE&&(handTool||panning)){
                    handTool=spacePan=panning=false;
                    if(GetCapture()==h)ReleaseCapture();refresh();return 0;
                }
                if(w>=VK_LEFT&&w<=VK_DOWN){
                    float step=GetKeyState(VK_SHIFT)<0?96.f:32.f;
                    shiftMap(step*((w==VK_RIGHT)-(w==VK_LEFT)),step*((w==VK_DOWN)-(w==VK_UP)));
                    refresh();return 0;
                }
            }
            if(w==VK_ESCAPE){if(three){changeView(false);}else if(studio)expandMap(false);else if(compact)act(BackToMain);else SetFocus(ctrl(Launch));return 0;}
            if(w==VK_DELETE){act(DeleteSeat);return 0;}
            if(!three){
                if(w=='Z'&&GetKeyState(VK_CONTROL)<0){act(Undo);return 0;}
                if(w=='Q'||w=='E')turn(w=='Q'?-90:90);
                if(w=='W'||w=='A'||w=='S'||w=='D')turn(0,w=='D'?0:w=='S'?90:w=='A'?180:270);
            }
            return 0;
        case WM_DESTROY:preview::shutdown();panel=nullptr;return 0;
        }
    }catch(...){message=tr(L"Could not change the layout.",L"无法更改布局。");refresh();return 0;}
    return DefWindowProcW(h,msg,w,l);
}
inline void arrange(){
    if(!mainWindow||IsIconic(mainWindow))return;
    RECT client{};GetClientRect(mainWindow,&client);
    int w=client.right,h=client.bottom;
    if(w<1||h<1)return;
    bool active=panel&&edition>=0;
    bool narrow=active&&w<1234;
    if(narrow&&!compact&&(studio||IsWindowVisible(panel))){
        studio=false;compactOpen=true;cover();
    }
    if(!narrow&&compactOpen){compactOpen=false;reveal();}
    if(narrow!=compact){
        compact=narrow;
        put(OpenMods,compact?tr(L"Design cabin",L"客舱设计"):offlineDesigner?tr(L"Design files",L"设计文件"):tr(L"Open Mods",L"模组目录"));
        enable(OpenMods,compact||FileExists(game.modsDir));
    }
    style::centerLauncher(active&&!compact?0:std::max(0,(w-680)/2),std::max(0,(h-638)/2),panel);
    InvalidateRect(mainWindow,nullptr,FALSE);
    if(!active)return;
    if(compact){
        put(OpenMods,tr(L"Design cabin",L"客舱设计"));enable(OpenMods,true);
        if(!compactOpen){ShowWindow(panel,SW_HIDE);return;}
    }
    int start=studio||compact?0:680;
    int nextWidth=std::max(554,w-start),nextHeight=std::max(638,h);
    if(panelWidth!=nextWidth||panelHeight!=nextHeight)closeDegrees(true);
    panelWidth=nextWidth;panelHeight=nextHeight;
    layoutArea();
    SetWindowPos(panel,HWND_TOP,start,0,panelWidth,panelHeight,SWP_SHOWWINDOW|SWP_NOACTIVATE);
    if(three&&preview::view.hwnd){
        SetWindowPos(preview::view.hwnd,nullptr,area.left,area.top,area.right-area.left,area.bottom-area.top,
                     SWP_NOACTIVATE|SWP_NOZORDER);
    }
    refresh();
}
inline void openCompact(){
    if(!panel||!compact)return;
    compactOpen=true;cover();arrange();SetFocus(three&&preview::view.hwnd?preview::view.hwnd:panel);
}
inline void sync(HWND parent,int current,const GamePaths& paths,bool valid){
    preview::handleInput=editHandles;preview::drawOverlay=decorateView;preview::selectSurface=selectVisible;preview::stackActive=stacking;
    bool active=valid&&(current==2||current==3);
    if(!active&&!panel){arrange();return;}
    if(!panel){
        WNDCLASSW wc{};wc.lpfnWndProc=proc;wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpszClassName=L"APBUCabinDesigner";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        RegisterClassW(&wc);
        panel=CreateWindowW(wc.lpszClassName,L"Cabin designer",WS_CHILD|WS_TABSTOP|WS_CLIPSIBLINGS|WS_CLIPCHILDREN,
            680,0,554,638,parent,nullptr,wc.hInstance,nullptr);
        if(!panel)return;
    }
    MONITORINFO mon{sizeof(MONITORINFO)};GetMonitorInfoW(MonitorFromWindow(parent,MONITOR_DEFAULTTONEAREST),&mon);
    RECT pos{},client{};GetWindowRect(parent,&pos);GetClientRect(parent,&client);
    int borders=pos.right-pos.left-client.right;
    bool wasActive=edition>=0;
    auto path=(current==2?paths.classicModDir:paths.fullModDir)/L"cabin-layout.txt";
    if(!active||edition!=current||path!=file ){
        resetSelection();showHandles=false;catalogScroll=0;
        closeDegrees(true);finishStroke();toolOpen=rubber=autoStack=false;chosenExtra=chosenCargo=-1;reveal();compactOpen=studio=false;deck=0;chosen=-1;rise=0;resetView();three=false;preview::hide();
        ShowWindow(panel,SW_HIDE);edition=active?current:-1;
        if(active){file=path;validFile=loadPlan();
            static bool first=true;
            if(first){first=false;if(!cabin_asset::nearby())message=tr(L"Invalid model pack",L"模型包无效");}
            pageIndex=brush=0;angle=0;seatPercent=100;preview::paintMode=false;preview::doorOpen=false;cursor={-1,-1};extraKind=0;preview::view.camera=preview::Orbit{};changeView(true);}
    }
    // Expand a new default-size window once. Keep manual sizes and maximized state intact.
    if(!IsZoomed(parent)&&!IsIconic(parent)&&wasActive!=active){
        int width=(active?1234:680)+borders;
        bool canGrow=active&&client.right==680&&mon.rcWork.right-mon.rcWork.left>=width;
        bool canShrink=!active&&expanded&&client.right==1234&&client.bottom==638;
        if(canGrow||canShrink){
            int left=std::clamp<int>(pos.left+(active?-277:277),mon.rcWork.left,std::max<LONG>(mon.rcWork.left,mon.rcWork.right-width));
            int y=std::clamp<int>(pos.top,mon.rcWork.top,std::max<LONG>(mon.rcWork.top,mon.rcWork.bottom-pos.bottom+pos.top));
            SetWindowPos(parent,nullptr,left,y,width,pos.bottom-pos.top,SWP_NOACTIVATE|SWP_NOZORDER);
        }
        expanded=canGrow;
    }
    arrange();
}
} // namespace cabin
