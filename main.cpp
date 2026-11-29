#include "audio.h"
#include <commctrl.h>
#include <shlobj.h>
#include <future>
#include <chrono>
#include "theme.h"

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
    HFONT titleFont=nullptr, sectionFont=nullptr;
    int preset=0;
    bool live=false;
    const wchar_t* keys[3] = {L"Game", L"Chat", L"Output"};
    explicit Window(HWND hwnd) : w(hwnd) {}
    ~Window() { DeleteObject(titleFont); DeleteObject(sectionFont); }
    LRESULT send(int id, UINT msg, WPARAM a=0, LPARAM b=0) {
        return SendDlgItemMessageW(w,id,msg,a,b);
    }
    void status(const wchar_t* message) { SetDlgItemTextW(w,19,message); }
    void refresh() {
        std::array<std::wstring,3> chosen;
        for(int i=0;i<3;++i) {
            int n=static_cast<int>(send(10+i,CB_GETCURSEL));
            if(n>=0 && static_cast<size_t>(n)<options.size()) chosen[i]=options[n].id;
        }
        auto current=devices();
        options=std::move(current);
        for (int i=0; i<3; ++i) {
            wchar_t saved[512]{};
            GetPrivateProfileStringW(L"Devices",keys[i],L"",saved,512,ini.c_str());
            const std::wstring wanted=chosen[i].empty()? saved : chosen[i];
            send(10+i,CB_RESETCONTENT);
            int selected = -1;
            for (size_t n=0; n<options.size(); ++n) {
                auto& d = options[n];
                send(10+i,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(d.name.c_str()));
                if (d.id == wanted) selected = static_cast<int>(n);
                if (wanted.empty() && i < 2 && d.name.find(i == 0 ? L"Voicemeeter Input" :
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
        int b=control.balance.load();
        std::wstring ratio=b==0 ? L"중앙" : (b<0? L"게임 +" : L"채팅 +")+std::to_wstring(std::abs(b));
        SetDlgItemTextW(w,25,ratio.c_str());
    }
    void readCurve() {
        Curve curve{};
        for (int i=0;i<static_cast<int>(bandHz.size());++i) {
            int db=-static_cast<int>(send(50+i,TBM_GETPOS));
            curve[i]=db; control.bands[i]=db;
            std::wstring value=(db>0 ? L"+" : L"")+std::to_wstring(db);
            SetDlgItemTextW(w,70+i,value.c_str());
        }
        preset=curve==flat ? 0 : curve==bass ? 1 : curve==footsteps ? 2 : -1;
        SetDlgItemTextW(w,34,preset<0 ? L"사용자 설정" : L"");
        for(int i=31;i<=33;++i) InvalidateRect(GetDlgItem(w,i),nullptr,FALSE);
    }
    void applyCurve(const Curve& curve) {
        for(int i=0;i<static_cast<int>(curve.size());++i) send(50+i,TBM_SETPOS,TRUE,-curve[i]);
        readCurve();
    }
    void enableEq(bool on) {
        control.eqOn=on;
        SetDlgItemTextW(w,30,on ? L"EQ 켜짐" : L"EQ 꺼짐");
        for(int i=0;i<static_cast<int>(bandHz.size());++i) EnableWindow(GetDlgItem(w,50+i),on);
        for(int id : {31,32,33}) EnableWindow(GetDlgItem(w,id),on);
        InvalidateRect(GetDlgItem(w,30),nullptr,FALSE);
    }
    HFONT heading(int id,int points) {
        LOGFONTW f{}; GetObjectW(reinterpret_cast<HFONT>(SendMessageW(w,WM_GETFONT,0,0)),sizeof(f),&f);
        HDC dc=GetDC(w); f.lfHeight=-MulDiv(points,GetDeviceCaps(dc,LOGPIXELSY),72); ReleaseDC(w,dc);
        f.lfWeight=FW_SEMIBOLD;
        HFONT font=CreateFontIndirectW(&f);
        send(id,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE); return font;
    }
    void init() {
        titleFont=heading(100,17); sectionFont=heading(102,12);
        for(int id : {103,104}) send(id,WM_SETFONT,reinterpret_cast<WPARAM>(sectionFont),TRUE);
        for(int id : {10,11,12}) {
            SetWindowSubclass(GetDlgItem(w,id),theme::comboProc,1,0);
            RECT height=theme::units(w,0,0,1,15);
            send(id,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),height.bottom);
            send(id,CB_SETITEMHEIGHT,0,height.bottom);
            send(id,CB_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"장치 선택"));
        }
        Curve curve{};
        for(int i=0;i<static_cast<int>(curve.size());++i) {
            int id=50+i;
            SetWindowSubclass(GetDlgItem(w,id),theme::sliderProc,1,0);
            send(id,TBM_SETRANGE,TRUE,MAKELONG(-12,12));
            int db=static_cast<int>(GetPrivateProfileIntW(L"GameEQ",std::to_wstring(bandHz[i]).c_str(),0,ini.c_str()));
            curve[i]=std::clamp(db,-12,12);
        }
        applyCurve(curve);
        enableEq(GetPrivateProfileIntW(L"GameEQ",L"Enabled",1,ini.c_str())!=0);
        const wchar_t* names[] = {L"Game", L"Chat", L"Balance"};
        for (int i=0; i<3; ++i) {
            SetWindowSubclass(GetDlgItem(w,13+i),theme::sliderProc,1,0);
            int lo = i == 2 ? -100 : 0;
            send(13+i,TBM_SETRANGE,TRUE,MAKELONG(lo,100));
            int saved = static_cast<int>(GetPrivateProfileIntW(L"Levels",names[i],i==2 ? 0 : 100,ini.c_str()));
            send(13+i,TBM_SETPOS,TRUE,std::clamp(saved,lo,100));
        }
        send(15,TBM_SETTICFREQ,100);
        sliders(); refresh();
    }
    void running(bool on) {
        live=on;
        RECT indicator=theme::units(w,14,328,18,332);
        InvalidateRect(w,&indicator,FALSE);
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
            MessageBoxA(w,error.what(),"Sound Divider - Audio",MB_ICONERROR);
        }
    }
    void close() {
        finish();
        for(size_t i=0;i<bandHz.size();++i)
            WritePrivateProfileStringW(L"GameEQ",std::to_wstring(bandHz[i]).c_str(),
                std::to_wstring(control.bands[i].load()).c_str(),ini.c_str());
        WritePrivateProfileStringW(L"GameEQ",L"Enabled",control.eqOn.load()? L"1" : L"0",ini.c_str());
        const wchar_t* names[] = {L"Game", L"Chat", L"Balance"};
        for (int i=0; i<3; ++i)
            WritePrivateProfileStringW(L"Levels",names[i],
                std::to_wstring(static_cast<int>(send(13+i,TBM_GETPOS))).c_str(),ini.c_str());
        EndDialog(w,0);
    }
};
INT_PTR CALLBACK dialog(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    Window* ui = reinterpret_cast<Window*>(GetWindowLongPtrW(w,DWLP_USER));
    try {
        if (msg == WM_INITDIALOG) {
            ui = new Window(w);
            SetWindowLongPtrW(w,DWLP_USER,reinterpret_cast<LONG_PTR>(ui));
            ui->init(); return TRUE;
        }
        if (!ui) return FALSE;
        switch (msg) {
        case WM_ERASEBKGND: theme::backdrop(w,reinterpret_cast<HDC>(wp),ui->live); return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps{}; HDC dc=BeginPaint(w,&ps); theme::backdrop(w,dc,ui->live); EndPaint(w,&ps); return TRUE;
        }
        case WM_PRINTCLIENT: theme::backdrop(w,reinterpret_cast<HDC>(wp),ui->live); return TRUE;
        case WM_CTLCOLORSTATIC: case WM_CTLCOLORLISTBOX: {
            HDC dc=reinterpret_cast<HDC>(wp); HWND child=reinterpret_cast<HWND>(lp);
            int id=GetDlgCtrlID(child);
            auto bg=msg==WM_CTLCOLORLISTBOX? theme::surface :
                (theme::onCard(w,child)? theme::panel : theme::background);
            auto fg=id==23 ? theme::purple : id==24 ? theme::mint :
                (id>=100 && id!=101)? theme::text : theme::muted;
            SetTextColor(dc,fg); SetBkColor(dc,bg); SetDCBrushColor(dc,bg);
            return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM:
            theme::item(*reinterpret_cast<DRAWITEMSTRUCT*>(lp),ui->preset,ui->control.eqOn.load(),ui->live);
            return TRUE;
        case WM_COMMAND:
            if(HIWORD(wp)==CBN_SELCHANGE || HIWORD(wp)==CBN_CLOSEUP) {
                InvalidateRect(reinterpret_cast<HWND>(lp),nullptr,FALSE);
                return TRUE;
            }
            switch (LOWORD(wp)) {
            case 16: if (ui->task.valid()) ui->finish(); else ui->start(); return TRUE;
            case 17: ui->refresh(); return TRUE;
            case 30: ui->enableEq(!ui->control.eqOn.load()); return TRUE;
            case 31: ui->applyCurve(flat); return TRUE;
            case 32: ui->applyCurve(bass); return TRUE;
            case 33: ui->applyCurve(footsteps); return TRUE;
            case IDCANCEL: ui->close(); return TRUE;
            } break;
        case WM_HSCROLL: ui->sliders(); return TRUE;
        case WM_VSCROLL: ui->readCurve(); return TRUE;
        case WM_TIMER:
            if (ui->task.valid() && ui->task.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                ui->finish();
            return TRUE;
        case WM_CLOSE: ui->close(); return TRUE;
        case WM_NCDESTROY: SetWindowLongPtrW(w,DWLP_USER,0); delete ui; break;
        }
    } catch (const std::exception& error) { MessageBoxA(w,error.what(),"Sound Divider",MB_ICONERROR); }
    return FALSE;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int) {
    HANDLE single = CreateMutexW(nullptr,FALSE,L"Local\\BudsMixer.Gui.1");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"#32770",L"Sound Divider");
        if (!existing) existing=FindWindowW(L"#32770",L"Buds Mixer");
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
    } catch (const std::exception& error) { MessageBoxA(nullptr,error.what(),"Sound Divider",MB_ICONERROR); code=1; }
    if (single) CloseHandle(single);
    return code;
}
