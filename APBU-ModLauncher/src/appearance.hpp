#pragma once
// Painted native controls keep their Win32 input, keyboard and accessibility behavior.
namespace style {
using namespace Gdiplus;
constexpr COLORREF bg=RGB(245,246,249),paper=RGB(255,255,255),line=RGB(222,226,234),
    ink=RGB(26,31,43),note=RGB(91,101,119),blue=RGB(0,107,227),tint=RGB(232,243,255);
inline HBRUSH background;
inline HWND hot=nullptr;
inline HFONT detail=nullptr;
inline Color color(COLORREF c){return Color(255,GetRValue(c),GetGValue(c),GetBValue(c));}
inline void shape(Graphics& g,float x,float y,float w,float h,float radius,COLORREF fill,COLORREF edge,float width=1.f){
    GraphicsPath p;float d=radius*2;
    p.AddArc(x,y,d,d,180,90);p.AddArc(x+w-d,y,d,d,270,90);
    p.AddArc(x+w-d,y+h-d,d,d,0,90);p.AddArc(x,y+h-d,d,d,90,90);p.CloseFigure();
    SolidBrush brush(color(fill));g.FillPath(&brush,&p);
    if(edge!=fill){Pen pen(color(edge),width);g.DrawPath(&pen,&p);}
}
inline void rect(HDC dc,int x,int y,int w,int h,int r,COLORREF fill,COLORREF edge,float stroke=1){
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
    shape(g,float(x)+.5f,float(y)+.5f,float(w)-1,float(h)-1,float(r),fill,edge,stroke);
}
inline void label(HDC dc,std::wstring s,HFONT font,COLORREF color,int x,int y,int w,int h,UINT align=DT_LEFT){
    auto prev=SelectObject(dc,font);SetTextColor(dc,color);SetBkMode(dc,TRANSPARENT);RECT rc{x,y,x+w,y+h};
    DrawTextW(dc,s.c_str(),-1,&rc,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS|align);
    SelectObject(dc,prev);
}
inline void jet(Graphics& g,float x,float y,float size,COLORREF c,float tilt=40.f){
    auto state=g.Save();g.TranslateTransform(x,y);g.RotateTransform(tilt);g.ScaleTransform(size/28.f,size/28.f);
    const PointF pts[]={{0,-14},{1.4f,-13},{2,-11},{2,-4},{13,3},{13,5.8f},{2,2.8f},{1.5f,10},{5,12},{5,14},{0,13},{-5,14},{-5,12},{-1.5f,10},{-2,2.8f},{-13,5.8f},{-13,3},{-2,-4},{-2,-11},{-1.4f,-13}};
    SolidBrush b(color(c));g.FillPolygon(&b,pts,static_cast<int>(std::size(pts)));g.Restore(state);
}
inline void mark(Graphics& g,float x,float y,float size,bool selected,COLORREF c){
    SolidBrush b(color(c));Pen border(color(RGB(174,183,196)),1.4f);
    if(!selected){g.DrawEllipse(&border,x,y,size,size);return;}
    g.FillEllipse(&b,x,y,size,size);
    Pen p(color(paper),2.f);p.SetStartCap(LineCapRound);p.SetEndCap(LineCapRound);
    g.DrawLine(&p,x+5.f,y+10.f,x+8.5f,y+13.5f);g.DrawLine(&p,x+8.5f,y+13.5f,x+15.f,y+6.5f);
}
inline void brand(Graphics& g,int ox,int oy){
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    LinearGradientBrush b(Point(ox,oy),Point(ox+50,oy+50),Color(255,50,169,255),Color(255,0,86,207));
    GraphicsPath path;
    path.AddArc(ox,oy,28,28,180,90);path.AddArc(ox+24,oy,28,28,270,90);
    path.AddArc(ox+24,oy+24,28,28,0,90);path.AddArc(ox,oy+24,28,28,90,90);path.CloseFigure();
    g.FillPath(&b,&path);jet(g,ox+26.f,oy+26.f,34.f,paper);
}
inline HICON appIcon(){
    Bitmap b(54,54,PixelFormat32bppARGB);
    {Graphics g(&b);g.Clear(Color(0,0,0,0));brand(g,1,1);}
    HICON icon=nullptr;b.GetHICON(&icon);return icon;
}
inline int offsetX=0,offsetY=0;
inline void centerLauncher(int x,int y,HWND designer){
    if(x==offsetX&&y==offsetY)return;
    int dx=x-offsetX,dy=y-offsetY;
    offsetX=x;offsetY=y;
    auto positions=BeginDeferWindowPos(32);
    for(auto child=GetWindow(mainWindow,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){
        if(child==designer)continue;
        RECT bounds{};GetWindowRect(child,&bounds);
        POINT corner{bounds.left,bounds.top};ScreenToClient(mainWindow,&corner);
        positions=DeferWindowPos(positions,child,nullptr,corner.x+dx,corner.y+dy,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    if(positions)EndDeferWindowPos(positions);
}
inline void backgroundPaint(HDC dc){
    int x=offsetX,y=offsetY;
    RECT r{};GetClientRect(mainWindow,&r);FillRect(dc,&r,background);
    {Graphics g(dc);brand(g,x+29,y+22);}
    rect(dc,x+28,y+118,496,39,11,paper,line);
    if(!setup){
        rect(dc,x+28,y+459,624,76,16,paper,line);
        rect(dc,x+230,y+478,72,38,10,bg,line);
        rect(dc,x+508,y+478,126,38,10,bg,line);
        RECT bar{x+328,y+476,x+329,y+518};SetDCBrushColor(dc,line);FillRect(dc,&bar,(HBRUSH)GetStockObject(DC_BRUSH));
    }else if(page!=1){
        rect(dc,28,177,624,357,18,paper,line);
        {Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
        if(page==2)mark(g,55,207,20,true,RGB(27,161,93));
        else jet(g,66,217,23,blue);}
        for(int i=0;i<3;++i)rect(dc,56+190*i,492,176,6,2,i<=page?blue:line,i<=page?blue:line);
        label(dc,page==2?tr(L"Ready to play",L"已准备就绪"):tr(L"Game location",L"游戏位置"),detail,note,56,458,520,24);
    }
    RECT sep{x+29,y+552,x+651,y+553};SetDCBrushColor(dc,line);FillRect(dc,&sep,(HBRUSH)GetStockObject(DC_BRUSH));
}
inline int textWidth(HDC dc,HFONT font,const std::wstring& text){
    auto prev=SelectObject(dc,font);
    RECT bounds{};
    DrawTextW(dc,text.c_str(),-1,&bounds,DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX);
    SelectObject(dc,prev);
    return bounds.right-bounds.left;
}
inline void modeHeading(HDC dc,int id,int available,bool enabled){
    const auto text=get(id);
    const auto split=id==Full?text.find(L"  |  "):std::wstring::npos;
    const auto titleColor=enabled?ink:note;
    if(split==std::wstring::npos){
        label(dc,text,bold,titleColor,71,8,available,23);
        return;
    }
    // Keep the complete warning in the accessible radio caption and prioritize it over a long title.
    const auto title=text.substr(0,split);
    const auto warning=text.substr(split+5);
    const int gap=8;
    const int badgeWidth=std::min(available-gap,textWidth(dc,detail,warning)+14);
    const int titleWidth=std::clamp(textWidth(dc,bold,title)+2,0,available-badgeWidth-gap);
    const int x=71+titleWidth+gap;
    label(dc,title,bold,titleColor,71,8,titleWidth,23);
    rect(dc,x,8,badgeWidth,23,10,enabled?RGB(255,242,218):RGB(247,242,233),
         enabled?RGB(245,203,133):RGB(222,213,196));
    label(dc,warning,detail,enabled?RGB(136,69,0):RGB(112,92,63),x+4,8,badgeWidth-8,23,DT_CENTER);
}
inline void drawButton(HWND h,HDC dc){
    RECT rc{};GetClientRect(h,&rc);int w=rc.right,height=rc.bottom,id=GetDlgCtrlID(h);
    const bool enabled=IsWindowEnabled(h)!=FALSE,over=hot==h&&enabled;
    const bool pressed=(SendMessageW(h,BM_GETSTATE,0,0)&BST_PUSHED)!=0;
    const bool focus=GetFocus()==h&&!(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS);
    FillRect(dc,&rc,background);
    if(id>=Vanilla&&id<=Full){
        int i=id-Vanilla;
        const bool selected=IsDlgButtonChecked(mainWindow,id)==BST_CHECKED;
        auto fill=selected?tint:over?RGB(250,253,255):paper;
        rect(dc,1,1,w-2,height-2,14,fill,focus||selected?blue:over?RGB(174,198,229):line,selected?1.7f:1.f);
        const COLORREF tiles[]={RGB(233,237,243),RGB(224,245,238),RGB(224,237,255),RGB(239,232,255)};
        const COLORREF tones[]={RGB(90,105,127),RGB(0,132,98),blue,RGB(115,76,209)};
        auto tone=enabled?tones[i]:note;
        rect(dc,16,12,40,40,11,tiles[i],tiles[i]);
        {Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
        if(i==1){
            Pen p(color(tone),2.f);p.SetStartCap(LineCapRound);p.SetEndCap(LineCapRound);
            for(int y:{25,32,39}){g.DrawLine(&p,26,y,27,y);g.DrawLine(&p,32,y,46,y);}
        }else if(i==3){jet(g,31,27,17,tone);jet(g,41,37,17,tone);}
        else jet(g,36,32,25,tone,i==0?0.f:40.f);
        mark(g,float(w-41),22.f,20.f,selected,enabled?blue:note);}
        modeHeading(dc,id,w-132,enabled);
        label(dc,get(300+i),detail,enabled?note:RGB(128,137,150),71,31,w-132,23);
    }else if(id==Language){
        rect(dc,32,6,45,24,11,blue,blue);
        rect(dc,35+int(21*position+.5f),9,18,18,8,paper,paper);
        label(dc,L"中",bold,zh?ink:note,0,1,29,33,DT_CENTER);
        label(dc,L"EN",bold,zh?note:ink,81,1,29,33,DT_CENTER);
        if(focus)DrawFocusRect(dc,&rc);
    }else if(id==Shortcut){
        bool check=IsDlgButtonChecked(mainWindow,id)==BST_CHECKED;
        rect(dc,1,1,w-2,height-2,14,paper,focus?blue:line);
        label(dc,get(id),normal,ink,20,0,w-102,height);
        auto track=check?blue:RGB(189,194,202);
        rect(dc,w-65,19,45,24,11,track,track);
        rect(dc,w-62+(check?21:0),22,18,18,8,paper,paper);
    }else{
        bool primary=id==Launch;
        COLORREF fill=primary?(enabled?(pressed?RGB(1,77,170):over?RGB(0,122,248):blue):RGB(167,194,228)):
            (over||pressed?tint:paper);
        rect(dc,1,1,w-2,height-2,11,fill,focus?RGB(16,69,157):primary?fill:line,focus?2.f:1.f);
        label(dc,get(id),primary?bold:normal,primary?paper:enabled?ink:note,3,0,w-6,height,DT_CENTER);
    }
}
// Only paint the closed surface. The native list and edit window handle input.
inline LRESULT CALLBACK dropdown(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,dropdown,id);
    auto result=DefSubclassProc(h,msg,w,l);
    if(msg==WM_PAINT||msg==WM_PRINTCLIENT||msg==WM_PRINT){
        auto dc=msg==WM_PAINT?GetDC(h):(HDC)w;
        if(!dc)return result;
        RECT r{};GetClientRect(h,&r);
        auto saved=SaveDC(dc);
        const bool keys=GetDlgCtrlID(h)==KeyBox;
        if(!keys){
            COMBOBOXINFO info{sizeof(info)};
            if(GetComboBoxInfo(h,&info)&&info.hwndItem){
                RECT edit{};GetWindowRect(info.hwndItem,&edit);
                MapWindowPoints(nullptr,h,(POINT*)&edit,2);
                ExcludeClipRect(dc,edit.left,edit.top,edit.right,edit.bottom);
            }
        }
        SetDCBrushColor(dc,keys?bg:paper);FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
        if(keys){
            label(dc,get(KeyBox),bold,IsWindowEnabled(h)?ink:note,5,0,r.right-29,r.bottom,DT_CENTER);
            if(GetFocus()==h&&!(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)){
                RECT f{3,0,r.right-24,r.bottom};DrawFocusRect(dc,&f);
            }
        }
        {Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
        Pen p(color(IsWindowEnabled(h)?blue:note),1.8f);p.SetStartCap(LineCapRound);p.SetEndCap(LineCapRound);
        int x=r.right-12,y=r.bottom/2;
        g.DrawLine(&p,x-4,y-2,x,y+2);g.DrawLine(&p,x,y+2,x+4,y-2);}
        RestoreDC(dc,saved);
        if(msg==WM_PAINT)ReleaseDC(h,dc);
    }
    if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS||msg==CB_SETCURSEL||msg==WM_ENABLE||msg==CB_SHOWDROPDOWN)
        InvalidateRect(h,nullptr,FALSE);
    return result;
}
inline LRESULT CALLBACK drawn(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(msg==WM_NCDESTROY){RemoveWindowSubclass(h,drawn,id);if(hot==h)hot=nullptr;}
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_SETCURSOR&&IsWindowEnabled(h)){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}
    if(msg==WM_MOUSEMOVE&&hot!=h){
        hot=h;TRACKMOUSEEVENT trk{sizeof(trk),TME_LEAVE,h,0};TrackMouseEvent(&trk);InvalidateRect(h,nullptr,FALSE);
    }
    if(msg==WM_MOUSELEAVE){if(hot==h)hot=nullptr;InvalidateRect(h,nullptr,FALSE);}
    if(msg==WM_PAINT||msg==WM_PRINTCLIENT||msg==WM_PRINT){
        PAINTSTRUCT ps{};HDC dc=msg==WM_PAINT?BeginPaint(h,&ps):(HDC)w;
        RECT r{};GetClientRect(h,&r);auto mem=CreateCompatibleDC(dc);
        auto bm=CreateCompatibleBitmap(dc,r.right,r.bottom);auto prev=SelectObject(mem,bm);
        drawButton(h,mem);BitBlt(dc,0,0,r.right,r.bottom,mem,0,0,SRCCOPY);
        SelectObject(mem,prev);DeleteObject(bm);DeleteDC(mem);
        if(msg==WM_PAINT)EndPaint(h,&ps);
        return 0;
    }
    auto result=DefSubclassProc(h,msg,w,l);
    if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS||msg==BM_SETCHECK||msg==BM_SETSTATE||msg==WM_ENABLE||msg==WM_SETTEXT)
        InvalidateRect(h,nullptr,FALSE);
    return result;
}
}
