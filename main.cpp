#include "audio.h"
#include "device_events.h"
#include <commctrl.h>
#include <shlobj.h>
#include <future>
#include <chrono>
#include "theme.h"
#include "updater.h"
#include "version.h"
#include "channels.h"
#include "startup.h"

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
    std::future<std::optional<updates::Release>> updateCheck;
    std::future<std::filesystem::path> package;
    std::future<std::filesystem::path> driverSetup;
    std::future<DWORD> driverInstall;
    ULONGLONG detectUntil=0;
    ComPtr<IMMDeviceEnumerator> deviceSource;
    ComPtr<DeviceEvents> deviceEvents;
    std::array<std::wstring,3> route{};
    bool waiting=false, startupWait=false;
    std::future<void> tone;
    std::array<int,3> meterWidths{};
    ULONGLONG clipUntil=0;
    bool clipShown=false;
    std::optional<updates::Release> offered;
    HFONT titleFont=nullptr, sectionFont=nullptr;
    int preset=0;
    bool live=false, starting=false;
    const wchar_t* keys[3] = {L"Game", L"Chat", L"Output"};
    explicit Window(HWND hwnd) : w(hwnd) {}
    ~Window() {
        if(deviceSource && deviceEvents) deviceSource->UnregisterEndpointNotificationCallback(deviceEvents.Get());
        DeleteObject(titleFont); DeleteObject(sectionFont);
    }
    LRESULT send(int id, UINT msg, WPARAM a=0, LPARAM b=0) {
        return SendDlgItemMessageW(w,id,msg,a,b);
    }
    void status(const wchar_t* message) { SetDlgItemTextW(w,19,message); }
    void cancelAutoMixWait() {
        waiting=false; startupWait=false;
        if(!live) SetDlgItemTextW(w,16,L"믹싱 시작");
        KillTimer(w,4);
    }
    void changeStartupOption(int id) {
        bool checked=IsDlgButtonChecked(w,id)==BST_CHECKED;
        bool saved=id==36 ? startup::setRegistered(checked) :
            WritePrivateProfileStringW(L"Startup",L"AutoMix",checked? L"1":L"0",ini.c_str())!=FALSE;
        if(!saved) {
            CheckDlgButton(w,id,checked? BST_UNCHECKED:BST_CHECKED);
            status(L"시작 설정을 저장하지 못했습니다. 사용자 폴더의 쓰기 권한을 확인하세요.");
        } else if(id==37 && !checked && startupWait) {
            status(L"자동 믹싱 대기를 취소했습니다.");
            cancelAutoMixWait();
        }
    }
    void waitForRoute(bool atStartup) {
        waiting=true; startupWait=atStartup;
        SetDlgItemTextW(w,16,L"대기 취소");
        status(L"저장한 오디오 장치 연결을 기다리는 중입니다. 연결되면 믹싱을 시작합니다.");
        SetTimer(w,4,3000,nullptr); // Also recover when the audio service restarts without a notification.
    }
    bool routeAvailable(const std::vector<Device>& list) const {
        return std::all_of(route.begin(),route.end(),[&](const std::wstring& id) {
            return std::any_of(list.begin(),list.end(),[&](const Device& d){ return d.id==id; });
        });
    }
    void tryAutoMix() {
        if(!waiting || detectUntil) return;
        try {
            auto list=devices();
            if(!routeAvailable(list)) return;
            refresh(&route);
            if(!routeAvailable(options)) return;
            cancelAutoMixWait();
            launch();
        } catch(const AudioError&) { /* Windows audio can still be starting. */ }
    }
    void devicesChanged() {
        deviceEvents->acknowledge();
        if(waiting) { tryAutoMix(); return; }
        if(live) {
            try { if(routeAvailable(devices())) return; }
            catch(const AudioError&) { return; } // The audio worker also reports service loss.
            finish(false);
            waitForRoute(false);
        }
    }
    void checkForUpdate() {
        updateCheck=updates::checkAtStartup();
        SetTimer(w,2,220,nullptr);
    }
    void pollUpdate() {
        using namespace std::chrono_literals;
        if(updateCheck.valid() && updateCheck.wait_for(0ms)==std::future_status::ready) {
            KillTimer(w,2);
            try { offered=updateCheck.get(); }
            catch(const std::exception&) { return; } // Offline startup is normal.
            if(!offered) return;
            const std::string current=SD_VERSION_STR;
            std::wstring prompt=L"Sound Divider "+std::wstring(offered->version.begin(),offered->version.end())+
                 L" 버전이 있습니다. 지금 업데이트할까요?\n\n현재 버전 "+
                 std::wstring(current.begin(),current.end())+
                 L"\n업데이트하면 믹싱을 잠시 멈추고 새 버전으로 다시 시작합니다.";
            if(MessageBoxW(w,prompt.c_str(),L"Sound Divider 업데이트",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)
                return;
            status(L"업데이트를 다운로드하고 서명을 확인하는 중입니다…");
            package=updates::download(*offered);
            SetTimer(w,2,150,nullptr);
        }
        if(package.valid() && package.wait_for(0ms)==std::future_status::ready) {
            KillTimer(w,2);
            try {
                auto file=package.get();
                updates::startInstaller(file,*offered);
            } catch(const std::exception&) {
                status(L"업데이트 실패 · 현재 버전을 계속 사용할 수 있습니다.");
                MessageBoxW(w,L"새 버전을 설치할 수 없습니다. 서버 연결과 설치 폴더의 쓰기 권한을 확인하세요.",
                    L"Sound Divider 업데이트",MB_ICONWARNING); return;
            }
            close();
        }
    }
    void refresh(const std::array<std::wstring,3>* preferred=nullptr) {
        std::array<std::wstring,3> chosen;
        for(int i=0;i<3;++i) {
            int n=static_cast<int>(send(10+i,CB_GETCURSEL));
            if(n>=0 && static_cast<size_t>(n)<options.size()) chosen[i]=options[n].id;
        }
        options=devices();
        for (int i=0; i<3; ++i) {
            wchar_t saved[512]{};
            GetPrivateProfileStringW(L"Devices",keys[i],L"",saved,512,ini.c_str());
            const std::wstring wanted=preferred? (*preferred)[i] : chosen[i].empty()? saved : chosen[i];
            send(10+i,CB_RESETCONTENT);
            int selected = -1;
            for (size_t n=0; n<options.size(); ++n) {
                auto& d = options[n];
                int role=channels::role(d);
                const wchar_t* display=(role>=0 && d.description==channels::names[role]) ?
                    channels::names[role] : d.name.c_str();
                send(10+i,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(display));
                if (d.id == wanted) selected = static_cast<int>(n);
                if (wanted.empty() && i < 2 && role==i)
                    selected = static_cast<int>(n);
            }
            send(10+i,CB_SETCURSEL,selected);
        }
        status(channels::available(options) ? L"세 장치를 확인하고 믹싱을 시작하세요." :
            L"게임과 채팅용 장치가 없으면 ‘가상 오디오 설치’를 누르세요.");
    }
    void pendingNames(bool pending) {
        if(!WritePrivateProfileStringW(L"VirtualAudio",L"PendingNames",pending? L"1":L"0",ini.c_str()))
            throw std::runtime_error("Cannot save virtual audio setup state");
    }
    void configureChannels(const std::vector<Device>& list) {
        channels::applyNames(list);
        refresh();
        if(!channels::available(options)) throw std::runtime_error("Virtual endpoints are not ready");
        for(size_t n=0;n<options.size();++n) {
            int role=channels::role(options[n]);
            if(role<0) continue;
            send(10+role,CB_SETCURSEL,n);
            if(!WritePrivateProfileStringW(L"Devices",keys[role],options[n].id.c_str(),ini.c_str()))
                throw std::runtime_error("Cannot save virtual audio channels");
        }
        pendingNames(false);
        status(L"게임·채팅 채널을 설정했습니다. 출력 장치를 선택하고 믹싱을 시작하세요.");
    }
    void setupBusy(bool busy) {
        for(int id : {16,17,35}) EnableWindow(GetDlgItem(w,id),!busy);
    }
    void awaitChannels() {
        detectUntil=GetTickCount64()+30000;
        setupBusy(true);
        SetTimer(w,3,1000,nullptr);
        status(L"Windows에서 게임·채팅 장치를 확인하는 중입니다…");
    }
    void setupChannels() {
        auto list=devices();
        if(channels::available(list)) {
            if(MessageBoxW(w,L"기존 Voicemeeter 재생 장치 두 개를 사용합니다. Windows와 게임에 표시되는 이름을 변경할까요?\n\n게임   virtual audio(game)\n채팅   virtual audio(chat)",
                L"가상 오디오 설정",MB_YESNO|MB_ICONQUESTION)!=IDYES) return;
            pendingNames(true);
            configureChannels(list); return;
        }
        if(MessageBoxW(w,L"VB-Audio의 Voicemeeter Banana를 설치하고 게임·채팅 채널을 자동으로 설정할까요?\n\nWindows 관리자 승인이 필요합니다. 드라이버 설치 후 PC를 재시작하고 Sound Divider를 열면 설정을 이어갑니다.\n\nVoicemeeter는 후원형 소프트웨어입니다. 개발사 및 후원 안내: www.voicemeeter.com",
             L"가상 오디오 선택 설치",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return;
        driverSetup=updates::prepareDriverSetup();
        setupBusy(true);
        status(L"VB-Audio 공식 설치 프로그램을 다운로드하는 중입니다…");
        SetTimer(w,3,200,nullptr);
    }
    void pollDriver() {
        using namespace std::chrono_literals;
        try {
            if(driverSetup.valid()) {
                if(driverSetup.wait_for(0ms)!=std::future_status::ready) return;
                auto file=driverSetup.get();
                KillTimer(w,3);
                pendingNames(true);
                try { driverInstall=updates::installDriver(w,file); }
                catch(...) { pendingNames(false); throw; }
                if(!driverInstall.valid()) {
                    pendingNames(false); setupBusy(false); status(L"가상 오디오 설치를 취소했습니다."); return;
                }
                status(L"가상 오디오를 설치하는 중입니다…");
                SetTimer(w,3,500,nullptr); return;
            }
            if(driverInstall.valid()) {
                if(driverInstall.wait_for(0ms)!=std::future_status::ready) return;
                DWORD code=driverInstall.get();
                if(code!=ERROR_SUCCESS && code!=ERROR_SUCCESS_REBOOT_REQUIRED && code!=ERROR_SUCCESS_REBOOT_INITIATED) {
                    pendingNames(false);
                    throw std::runtime_error("VB-Audio installer exit code "+std::to_string(code));
                }
                awaitChannels();
            }
            if(!detectUntil) return;
            auto list=devices();
            if(channels::available(list)) {
                try { configureChannels(list); }
                catch(const std::exception&) { if(GetTickCount64()<detectUntil) return; throw; }
            } else if(GetTickCount64()<detectUntil) {
                return;
            } else {
                status(L"가상 장치가 아직 준비되지 않았습니다. PC를 재시작한 뒤 Sound Divider를 열어 주세요.");
            }
        } catch(const std::exception& error) {
            std::string reason=error.what();
            auto message=L"가상 오디오 설정을 완료하지 못했습니다. "+std::wstring(reason.begin(),reason.end());
            status(message.c_str());
        }
        detectUntil=0; KillTimer(w,3); setupBusy(false);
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
            int hi = i == 2 ? 100 : 200;
            send(13+i,TBM_SETRANGE,TRUE,MAKELONG(lo,hi));
            int saved = static_cast<int>(GetPrivateProfileIntW(L"Levels",names[i],i==2 ? 0 : 100,ini.c_str()));
            send(13+i,TBM_SETPOS,TRUE,std::clamp(saved,lo,hi));
        }
        send(15,TBM_SETTICFREQ,100);
        sliders();
        CheckDlgButton(w,36,startup::registered()? BST_CHECKED:BST_UNCHECKED);
        bool automatic=GetPrivateProfileIntW(L"Startup",L"AutoMix",0,ini.c_str())!=0;
        CheckDlgButton(w,37,automatic? BST_CHECKED:BST_UNCHECKED);
        try { refresh(); }
        catch(const std::exception&) { if(!automatic) throw; }
        if(GetPrivateProfileIntW(L"VirtualAudio",L"PendingNames",0,ini.c_str())) awaitChannels();
        // A periodic readiness check still works if notification registration is unavailable.
        try {
            deviceSource=enumerator();
            deviceEvents=Microsoft::WRL::Make<DeviceEvents>(w);
            if(deviceEvents) deviceSource->RegisterEndpointNotificationCallback(deviceEvents.Get());
        } catch(const AudioError&) {}
        if(automatic) {
            for(int i=0;i<3;++i) {
                wchar_t saved[512]{};
                GetPrivateProfileStringW(L"Devices",keys[i],L"",saved,512,ini.c_str());
                if(!saved[0]) {
                    status(L"세 장치를 선택하고 믹싱 시작을 한 번 누르면 다음 실행부터 자동으로 연결합니다.");
                    return;
                }
                route[i]=saved;
            }
            waitForRoute(true);
            tryAutoMix();
        }
    }
    void running(bool on) {
        live=on;
        RECT indicator=theme::units(w,14,349,18,353);
        InvalidateRect(w,&indicator,FALSE);
        for (int id : {10,11,12,17}) EnableWindow(GetDlgItem(w,id),!on);
        EnableWindow(GetDlgItem(w,35),!on && !driverSetup.valid());
        SetDlgItemTextW(w,16,on ? L"믹싱 중지" : L"믹싱 시작");
    }
    void start() {
        std::array<std::wstring,3> ids;
        for (int i=0; i<3; ++i) {
            int n = static_cast<int>(send(10+i,CB_GETCURSEL));
            if (n < 0) { status(L"게임, 채팅, 출력 장치를 모두 선택하세요."); return; }
            ids[i] = options.at(n).id;
        }
        if (ids[0]==ids[1] || ids[0]==ids[2] || ids[1]==ids[2]) {
            status(L"게임, 채팅, 출력 장치를 각각 다르게 선택하세요."); return;
        }
        for (int i=0; i<3; ++i)
            WritePrivateProfileStringW(L"Devices",keys[i],ids[i].c_str(),ini.c_str());
        route=ids;
        launch();
    }
    void launch() {
        control.stop = false;
        control.started=false;
        starting=true;
        task = std::async(std::launch::async,[this,ids=route] { ComScope com; mix(ids,control); });
        running(true); status(L"오디오 장치를 여는 중입니다…");
        SetTimer(w,1,80,nullptr);
    }
    void updateMeters() {
        if(live && starting && control.started.load()) {
            starting=false;
            status(L"믹싱 중 · 게임과 채팅 볼륨을 조절하세요.");
        }
        for(size_t i=0;i<meterWidths.size();++i) {
            float peak=control.peaks[i].take();
            if(i==2 && live && peak>1.f) clipUntil=GetTickCount64()+1200;
            // Display -60 to 0 dBFS. Only the display uses this logarithmic conversion.
            int width=live && peak>0 ? std::clamp(static_cast<int>((20*std::log10(peak)+60)*100/60),0,100) : 0;
            if(width!=meterWidths[i]) {
                meterWidths[i]=width;
                InvalidateRect(GetDlgItem(w,40+static_cast<int>(i)),nullptr,FALSE);
            }
        }
        bool clipped=live && GetTickCount64()<clipUntil;
        if(clipped!=clipShown) {
            clipShown=clipped;
            SetDlgItemTextW(w,43,clipped? L"소리 잘림" : L"");
            InvalidateRect(GetDlgItem(w,42),nullptr,FALSE);
        }
    }
    void testOutput() {
        if(tone.valid()) return;
        int n=static_cast<int>(send(12,CB_GETCURSEL));
        if(n<0) { status(L"테스트할 출력 장치를 먼저 선택하세요."); return; }
        tone=std::async(std::launch::async,[id=options.at(n).id]{ ComScope com; playOutputTest(id); });
        EnableWindow(GetDlgItem(w,38),FALSE);
        SetDlgItemTextW(w,38,L"재생 중…");
        SetTimer(w,5,100,nullptr);
    }
    void pollTone() {
        if(!tone.valid() || tone.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
        KillTimer(w,5);
        SetDlgItemTextW(w,38,L"출력 테스트음");
        EnableWindow(GetDlgItem(w,38),TRUE);
        try { tone.get(); }
        catch(const std::exception&) { status(L"테스트음을 재생할 수 없습니다. 선택한 출력 장치의 연결을 확인하세요."); }
    }
    void finish(bool workerEnded=false) {
        if (!task.valid()) return;
        control.stop = true;
        KillTimer(w,1); running(false);
        clipUntil=0;
        try { task.get(); status(L"믹싱을 중지했습니다."); }
        catch (const AudioError& error) {
            if(workerEnded) {
                if(error.code==AUDCLNT_E_DEVICE_INVALIDATED || error.code==AUDCLNT_E_RESOURCES_INVALIDATED ||
                   error.code==AUDCLNT_E_SERVICE_NOT_RUNNING || error.code==HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
                    waitForRoute(false);
                else status((L"믹싱을 시작할 수 없습니다. 장치 설정을 확인하세요. "+
                             std::wstring(error.what(),error.what()+strlen(error.what()))).c_str());
            }
        } catch(const std::exception&) { status(L"믹싱을 중지했습니다. 오디오 장치 설정을 확인하세요."); }
        updateMeters();
    }
    void close() {
        cancelAutoMixWait();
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
            ui->init();
            if(!lp) ui->checkForUpdate();
            return TRUE;
        }
        if (!ui) return FALSE;
        switch (msg) {
        case DeviceEvents::message: ui->devicesChanged(); return TRUE;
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
            auto fg=id==43 ? theme::warning : id==23 ? theme::purple : id==24 ? theme::mint :
                (id>=100 && id!=101)? theme::text : theme::muted;
            SetTextColor(dc,fg); SetBkColor(dc,bg); SetDCBrushColor(dc,bg);
            return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM:
            if(wp>=40 && wp<=42) {
                auto& d=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
                theme::meter(d,ui->meterWidths[wp-40],wp==42 && ui->clipShown);
                return TRUE;
            }
            theme::item(*reinterpret_cast<DRAWITEMSTRUCT*>(lp),ui->preset,ui->control.eqOn.load(),ui->live);
            return TRUE;
        case WM_COMMAND:
            if(HIWORD(wp)==CBN_SELCHANGE || HIWORD(wp)==CBN_CLOSEUP) {
                if(HIWORD(wp)==CBN_SELCHANGE && ui->waiting) {
                    ui->cancelAutoMixWait();
                    ui->status(L"장치를 선택한 후 믹싱 시작을 누르세요.");
                }
                InvalidateRect(reinterpret_cast<HWND>(lp),nullptr,FALSE);
                return TRUE;
            }
            switch (LOWORD(wp)) {
            case 16:
                if(ui->waiting) {
                    ui->cancelAutoMixWait(); ui->status(L"자동 연결 대기를 취소했습니다.");
                } else if(ui->task.valid()) ui->finish();
                else ui->start();
                return TRUE;
            case 38: ui->testOutput(); return TRUE;
            case 17: if(ui->waiting) ui->tryAutoMix(); else ui->refresh(); return TRUE;
            case 30: ui->enableEq(!ui->control.eqOn.load()); return TRUE;
            case 31: ui->applyCurve(flat); return TRUE;
            case 32: ui->applyCurve(bass); return TRUE;
            case 33: ui->applyCurve(footsteps); return TRUE;
            case 35: ui->cancelAutoMixWait(); ui->setupChannels(); return TRUE;
            case 36: case 37: ui->changeStartupOption(LOWORD(wp)); return TRUE;
            case IDCANCEL: ui->close(); return TRUE;
            } break;
        case WM_HSCROLL: ui->sliders(); return TRUE;
        case WM_VSCROLL: ui->readCurve(); return TRUE;
        case WM_TIMER:
            if(wp==2) { ui->pollUpdate(); return TRUE; }
            if(wp==3) { ui->pollDriver(); return TRUE; }
            if(wp==4) { ui->tryAutoMix(); return TRUE; }
            if(wp==5) { ui->pollTone(); return TRUE; }
            if(wp!=1) return FALSE;
            ui->updateMeters();
            if (ui->task.valid() && ui->task.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                ui->finish(true);
            return TRUE;
        case WM_CLOSE: ui->close(); return TRUE;
        case WM_NCDESTROY: SetWindowLongPtrW(w,DWLP_USER,0); delete ui; break;
        }
    } catch (const std::exception& error) { MessageBoxA(w,error.what(),"Sound Divider",MB_ICONERROR); }
    return FALSE;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR arguments,int) {
    if(auto result=updates::handleInstallerCommand()) return *result;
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
        bool skip=arguments && std::wstring(arguments)==L"--skip-update-once";
        if (DialogBoxParamW(instance,MAKEINTRESOURCEW(1),nullptr,dialog,skip) == -1) code = 1;
    } catch (const std::exception& error) { MessageBoxA(nullptr,error.what(),"Sound Divider",MB_ICONERROR); code=1; }
    if (single) CloseHandle(single);
    return code;
}
