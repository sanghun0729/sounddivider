#pragma once
#include <shellapi.h>

namespace tray {
constexpr UINT callback=WM_APP+12;
inline const UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
inline void show(HWND w) {
    ShowWindow(w,SW_RESTORE);
    SetForegroundWindow(GetLastActivePopup(w));
}
inline NOTIFYICONDATAW data(HWND w) {
    NOTIFYICONDATAW icon{};
    icon.cbSize=sizeof(icon);
    icon.hWnd=w;
    icon.uID=1;
    return icon;
}
inline bool add(HWND w) {
    auto icon=data(w);
    icon.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;
    icon.uCallbackMessage=callback;
    icon.hIcon=LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(201));
    if(!icon.hIcon) icon.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    wcscpy_s(icon.szTip,L"Sound Divider · 우클릭으로 열기 또는 종료");
    return Shell_NotifyIconW(NIM_ADD,&icon) || Shell_NotifyIconW(NIM_MODIFY,&icon);
}
inline void remove(HWND w) {
    auto icon=data(w);
    Shell_NotifyIconW(NIM_DELETE,&icon);
}
inline void explain(HWND w) {
    auto icon=data(w);
    icon.uFlags=NIF_INFO;
    icon.dwInfoFlags=NIIF_INFO;
    wcscpy_s(icon.szInfoTitle,L"Sound Divider가 계속 실행 중입니다");
    wcscpy_s(icon.szInfo,L"작업 표시줄 알림 영역의 아이콘을 클릭하면 창이 열립니다. 완전히 종료하려면 우클릭 후 종료를 선택하세요.");
    Shell_NotifyIconW(NIM_MODIFY,&icon);
}
inline void menu(HWND w,bool active,bool waiting,bool busy) {
    HMENU menu=CreatePopupMenu();
    if(!menu) return;
    AppendMenuW(menu,MF_STRING,1,L"Sound Divider 열기");
    AppendMenuW(menu,busy? MF_GRAYED : MF_STRING,2,waiting? L"대기 취소" : active? L"믹싱 중지" : L"믹싱 시작");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,3,L"종료");
    POINT p{};
    GetCursorPos(&p);
    SetForegroundWindow(w);
    int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_BOTTOMALIGN,p.x,p.y,0,w,nullptr);
    DestroyMenu(menu);
    PostMessageW(w,WM_NULL,0,0);
    if(choice==1) show(w);
    if(choice==2) PostMessageW(w,WM_COMMAND,16,0);
    if(choice==3) PostMessageW(w,WM_COMMAND,109,0);
}
}
