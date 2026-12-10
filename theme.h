#pragma once
#include <windows.h>
#include <commctrl.h>
#include <array>
#include <string>

namespace theme {
constexpr COLORREF background=RGB(19,21,29), panel=RGB(31,34,46), surface=RGB(43,47,63),
    border=RGB(59,64,81), rail=RGB(70,75,95), text=RGB(241,242,248), muted=RGB(175,180,200),
    purple=RGB(190,167,255), mint=RGB(116,223,202), warning=RGB(255,146,118);
inline void box(HDC dc, RECT r, COLORREF fill, COLORREF outline, int radius=0) {
    HGDIOBJ b=SelectObject(dc,GetStockObject(DC_BRUSH)), p=SelectObject(dc,GetStockObject(DC_PEN));
    SetDCBrushColor(dc,fill); SetDCPenColor(dc,outline);
    if (radius) RoundRect(dc,r.left,r.top,r.right,r.bottom,radius,radius);
    else Rectangle(dc,r.left,r.top,r.right,r.bottom);
    SelectObject(dc,p); SelectObject(dc,b);
}
inline RECT units(HWND w, int x,int y,int right,int bottom) {
    RECT r{x,y,right,bottom}; MapDialogRect(w,&r); return r;
}
inline void backdrop(HWND w,HDC dc,bool live,bool guide) {
    RECT client{}; GetClientRect(w,&client); box(dc,client,background,background);
    for (RECT r : {units(w,12,48,352,218),units(w,359,48,564,218),units(w,12,225,564,337)})
        box(dc,r,panel,border,16);
    RECT logo=units(w,14,11,37,35);
    box(dc,logo,purple,purple,9);
    for (int i=0;i<3;++i) {
        int x=19+i*5, h=(i==1?7:i==0?4:5);
        box(dc,units(w,x,23-h,x+2,23+h),background,background,2);
    }
    if(!guide) for(int y : {132,160,188}) box(dc,units(w,45,y,337,y+1),surface,surface);
    box(dc,units(w,374,146,550,147),surface,surface);
    box(dc,units(w,14,349,18,353),live ? mint : rail,live ? mint : rail,5);
}
inline bool onCard(HWND w, HWND child) {
    RECT r{}; GetWindowRect(child,&r);
    POINT pt{r.left,r.top}; ScreenToClient(w,&pt);
    RECT band=units(w,0,48,576,337);
    return pt.y>=band.top && pt.y<band.bottom;
}
inline void slider(HWND control,HDC dc) {
    RECT r{}, thumb{}; GetClientRect(control,&r);
    SendMessageW(control,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
    const int id=GetDlgCtrlID(control);
    bool vertical=id>=50 && id<60;
    int x=(r.left+r.right)/2,y=(r.top+r.bottom)/2;
    const bool enabled=IsWindowEnabled(control)!=FALSE;
    COLORREF accent=!enabled? rail : id==14? mint : purple;
    box(dc,r,panel,panel);
    int dot=std::max(4L,(vertical ? r.right : r.bottom)/5);
    if (vertical) {
        y=(thumb.top+thumb.bottom)/2; int mid=r.bottom/2;
        int inset=(thumb.bottom-thumb.top)/2;
        box(dc,{x-2,inset,x+2,r.bottom-inset},rail,rail,4);
        box(dc,{x-3,std::min(y,mid),x+3,std::max(y,mid)+1},accent,accent,4);
        box(dc,{x-dot,y-3,x+dot+1,y+4},accent,accent,5);
    } else {
        x=(thumb.left+thumb.right)/2; int inset=(thumb.right-thumb.left)/2;
        int start=id==15 ? r.right/2 : inset;
        box(dc,{inset,y-2,r.right-inset,y+3},rail,rail,5);
        if(id==15 && x>start) accent=mint;
        box(dc,{std::min(start,x),y-2,std::max(start,x)+1,y+3},accent,accent,5);
        if(id==15) box(dc,{start-1,y-5,start+1,y+6},muted,muted);
        box(dc,{x-dot,y-dot,x+dot+1,y+dot+1},text,text,dot*2+1);
    }
    if (GetFocus()==control && !(SendMessage(control,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS))
        DrawFocusRect(dc,&r);
}
inline LRESULT CALLBACK sliderProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==WM_ERASEBKGND) return 1;
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps{}; HDC dc=BeginPaint(w,&ps); slider(w,dc); EndPaint(w,&ps); return 0;
    }
    if(msg==WM_PRINTCLIENT) { slider(w,reinterpret_cast<HDC>(wp)); return 0; }
    LRESULT result=DefSubclassProc(w,msg,wp,lp);
    if(msg==TBM_SETPOS || msg==WM_ENABLE || msg==WM_SETFOCUS || msg==WM_KILLFOCUS)
        InvalidateRect(w,nullptr,FALSE);
    return result;
}
inline void comboFace(HWND w,HDC dc) {
    RECT r{}; GetClientRect(w,&r); box(dc,r,panel,panel);
    bool focus=GetFocus()==w; box(dc,r,surface,focus ? purple : border,8);
    int selected=static_cast<int>(SendMessageW(w,CB_GETCURSEL,0,0));
    std::wstring label=L"장치 선택";
    if(selected>=0) {
        LRESULT n=SendMessageW(w,CB_GETLBTEXTLEN,selected,0);
        if(n>=0) {
            label.resize(n+1);
            SendMessageW(w,CB_GETLBTEXT,selected,reinterpret_cast<LPARAM>(&label[0]));
            label.resize(n);
        }
    }
    auto old=SelectObject(dc,reinterpret_cast<HGDIOBJ>(SendMessageW(w,WM_GETFONT,0,0)));
    SetTextColor(dc,IsWindowEnabled(w) ? text : muted); SetBkMode(dc,TRANSPARENT);
    int x=r.right-14,y=r.bottom/2;
    RECT t{r.left+8,r.top,x-8,r.bottom};
    DrawTextW(dc,label.c_str(),-1,&t,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    auto pen=SelectObject(dc,GetStockObject(DC_PEN)); SetDCPenColor(dc,muted);
    MoveToEx(dc,x-4,y-2,nullptr); LineTo(dc,x,y+2); LineTo(dc,x+5,y-3);
    SelectObject(dc,pen); SelectObject(dc,old);
}
inline LRESULT CALLBACK comboProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps{}; HDC dc=BeginPaint(w,&ps); comboFace(w,dc); EndPaint(w,&ps); return 0;
    }
    if(msg==WM_PRINTCLIENT || msg==WM_PRINT) { comboFace(w,reinterpret_cast<HDC>(wp)); return 0; }
    if(msg==WM_ERASEBKGND) return 1;
    LRESULT result=DefSubclassProc(w,msg,wp,lp);
    if(msg==CB_SETCURSEL || msg==WM_SETFOCUS || msg==WM_KILLFOCUS || msg==WM_ENABLE ||
       msg==WM_KEYUP || msg==CB_SHOWDROPDOWN || msg==WM_LBUTTONUP)
        InvalidateRect(w,nullptr,FALSE);
    return result;
}
inline void meter(const DRAWITEMSTRUCT& d,int percent,bool clipped) {
    RECT r=d.rcItem;
    box(d.hDC,r,rail,rail,3);
    if(percent>0) {
        r.right=r.left+MulDiv(r.right-r.left,percent,100);
        COLORREF color=clipped? warning : d.CtlID==40? purple : d.CtlID==41? mint : text;
        box(d.hDC,r,color,color,3);
    }
}
inline void item(const DRAWITEMSTRUCT& d, int preset,bool enabledEq,bool running) {
    HDC dc=d.hDC; RECT r=d.rcItem;
    const int id=d.CtlID;
    bool combo=d.CtlType==ODT_COMBOBOX;
    bool active=(id==30 && enabledEq) || (id>=31 && id<=33 && id-31==preset);
    COLORREF fill=surface, fg=text;
    std::wstring label;
    if(combo) {
        if(d.itemID!=static_cast<UINT>(-1)) {
            LRESULT size=SendMessageW(d.hwndItem,CB_GETLBTEXTLEN,d.itemID,0);
            if(size>=0) {
                label.resize(size+1);
                SendMessageW(d.hwndItem,CB_GETLBTEXT,d.itemID,reinterpret_cast<LPARAM>(&label[0]));
                label.resize(size);
            }
        } else label=L"장치 선택";
        if (d.itemState&ODS_SELECTED) fill=border;
        box(dc,r,fill,fill);
        r.left+=5;
    } else {
        wchar_t buf[96]{}; GetWindowTextW(d.hwndItem,buf,96); label=buf;
        if(id==16 || id==115 || active) { fill=id==16 && running ? mint : purple; fg=background; }
        if(d.itemState&ODS_SELECTED) fill=muted;
        COLORREF bg=id==16 || id==44 ? background : panel;
        box(dc,r,bg,bg);
        box(dc,r,fill,active || id==16 ? fill : border,10);
    }
    if(d.itemState&ODS_DISABLED) fg=muted;
    SetTextColor(dc,fg); SetBkMode(dc,TRANSPARENT);
    DrawTextW(dc,label.c_str(),-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|
              (combo? DT_LEFT : DT_CENTER));
    if((d.itemState&ODS_FOCUS) && !(d.itemState&ODS_NOFOCUSRECT)) {
        InflateRect(&r,-3,-3); DrawFocusRect(dc,&r);
    }
}
}
