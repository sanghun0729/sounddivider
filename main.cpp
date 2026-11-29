#include "audio.h"
#include <commctrl.h>
#include <shlobj.h>
#include <future>
#include <chrono>

namespace {
std::wstring settingsFile() {
    wchar_t dir[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, dir))) return {};
    std::wstring folder = std::wstring(dir) + L"\\BudsMixer";
    CreateDirectoryW(folder.c_str(), nullptr);
    return folder + L"\\settings.ini";
}
struct Window {
    HWND w;
    std::wstring ini = settingsFile();
    std::vector<Device> options;
    Controls control;
    std::future<void> task;
    const wchar_t* keys[3] = {L"Game", L"Chat", L"Output"};
    explicit Window(HWND hwnd) : w(hwnd) {}
    LRESULT send(int id, UINT msg, WPARAM a=0, LPARAM b=0) {
        return SendDlgItemMessageW(w,id,msg,a,b);
    }
    void status(const wchar_t* message) { SetDlgItemTextW(w,19,message); }
    void refresh() {
        options = devices();
        for (int i=0; i<3; ++i) {
            wchar_t saved[512]{};
            GetPrivateProfileStringW(L"Devices",keys[i],L"",saved,512,ini.c_str());
            send(10+i,CB_RESETCONTENT);
            int selected = -1;
            for (size_t n=0; n<options.size(); ++n) {
                auto& d = options[n];
                send(10+i,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(d.name.c_str()));
                if (d.id == saved) selected = static_cast<int>(n);
                if (!*saved && i < 2 && d.name.find(i == 0 ? L"Voicemeeter Input" :
                                                        L"Voicemeeter AUX Input") == 0)
                    selected = static_cast<int>(n);
            }
            send(10+i,CB_SETCURSEL,selected);
        }
        status(L"세 장치를 확인하고 믹싱을 시작하세요.");
    }
    void sliders() {
        int g = static_cast<int>(send(13,TBM_GETPOS)), c = static_cast<int>(send(14,TBM_GETPOS));
        control.game = g; control.chat = c; control.balance = static_cast<int>(send(15,TBM_GETPOS));
        SetDlgItemTextW(w,23,(std::to_wstring(g)+L"%").c_str());
        SetDlgItemTextW(w,24,(std::to_wstring(c)+L"%").c_str());
    }
    void init() {
        const wchar_t* names[] = {L"Game", L"Chat", L"Balance"};
        for (int i=0; i<3; ++i) {
            int lo = i == 2 ? -100 : 0;
            send(13+i,TBM_SETRANGE,TRUE,MAKELONG(lo,100));
            int saved = static_cast<int>(GetPrivateProfileIntW(L"Levels",names[i],i==2 ? 0 : 100,ini.c_str()));
            send(13+i,TBM_SETPOS,TRUE,std::clamp(saved,lo,100));
        }
        send(15,TBM_SETTICFREQ,100);
        sliders(); refresh();
    }
    void running(bool on) {
        for (int id : {10,11,12,17}) EnableWindow(GetDlgItem(w,id),!on);
        SetDlgItemTextW(w,16,on ? L"믹싱 중지" : L"믹싱 시작");
    }
    void start() {
        std::array<std::wstring,3> ids;
        for (int i=0; i<3; ++i) {
            int n = static_cast<int>(send(10+i,CB_GETCURSEL));
            if (n < 0) { status(L"게임, 디스코드, 이어폰 장치를 모두 선택하세요."); return; }
            ids[i] = options.at(n).id;
        }
        if (ids[0]==ids[1] || ids[0]==ids[2] || ids[1]==ids[2]) {
            status(L"가상 출력 두 개와 이어폰을 각각 다른 장치로 선택하세요."); return;
        }
        for (int i=0; i<3; ++i)
            WritePrivateProfileStringW(L"Devices",keys[i],ids[i].c_str(),ini.c_str());
        control.stop = false;
        task = std::async(std::launch::async,[this,ids] { ComScope com; mix(ids,control); });
        running(true); status(L"믹싱 중 · 게임과 채팅 볼륨을 조절하세요.");
        SetTimer(w,1,150,nullptr);
    }
    void finish() {
        if (!task.valid()) return;
        control.stop = true;
        KillTimer(w,1); running(false);
        try { task.get(); status(L"믹싱을 중지했습니다."); }
        catch (const std::exception& error) {
            status(L"장치 연결을 확인하고 새로 고침하세요.");
            MessageBoxA(w,error.what(),"Buds Mixer - Audio",MB_ICONERROR);
        }
    }
    void close() {
        finish();
        const wchar_t* names[] = {L"Game", L"Chat", L"Balance"};
        for (int i=0; i<3; ++i)
            WritePrivateProfileStringW(L"Levels",names[i],
                std::to_wstring(static_cast<int>(send(13+i,TBM_GETPOS))).c_str(),ini.c_str());
        EndDialog(w,0);
    }
};
INT_PTR CALLBACK dialog(HWND w, UINT msg, WPARAM wp, LPARAM) {
    Window* ui = reinterpret_cast<Window*>(GetWindowLongPtrW(w,DWLP_USER));
    try {
        if (msg == WM_INITDIALOG) {
            ui = new Window(w);
            SetWindowLongPtrW(w,DWLP_USER,reinterpret_cast<LONG_PTR>(ui));
            ui->init(); return TRUE;
        }
        if (!ui) return FALSE;
        switch (msg) {
        case WM_COMMAND:
            switch (LOWORD(wp)) {
            case 16: if (ui->task.valid()) ui->finish(); else ui->start(); return TRUE;
            case 17: ui->refresh(); return TRUE;
            case IDCANCEL: ui->close(); return TRUE;
            } break;
        case WM_HSCROLL: ui->sliders(); return TRUE;
        case WM_TIMER:
            if (ui->task.valid() && ui->task.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                ui->finish();
            return TRUE;
        case WM_CLOSE: ui->close(); return TRUE;
        case WM_NCDESTROY: SetWindowLongPtrW(w,DWLP_USER,0); delete ui; break;
        }
    } catch (const std::exception& error) { MessageBoxA(w,error.what(),"Buds Mixer",MB_ICONERROR); }
    return FALSE;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int) {
    HANDLE single = CreateMutexW(nullptr,FALSE,L"Local\\BudsMixer.Gui.1");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"#32770",L"Buds Mixer");
        if (existing) { ShowWindow(existing,SW_RESTORE); SetForegroundWindow(existing); }
        CloseHandle(single); return 0;
    }
    int code = 0;
    try {
        ComScope com;
        SetProcessDPIAware();
        INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_BAR_CLASSES};
        InitCommonControlsEx(&controls);
        if (DialogBoxParamW(instance,MAKEINTRESOURCEW(1),nullptr,dialog,0) == -1) code = 1;
    } catch (const std::exception& error) { MessageBoxA(nullptr,error.what(),"Buds Mixer",MB_ICONERROR); code=1; }
    if (single) CloseHandle(single);
    return code;
}
