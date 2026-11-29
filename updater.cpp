#include "updater.h"
#include "version.h"
#include <bcrypt.h>
#include <shlobj.h>
#include <winhttp.h>
#include <urlmon.h>
#include <charconv>
#include <chrono>
#include <cwctype>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace updates {
namespace fs=std::filesystem;
using Bytes=std::vector<unsigned char>;
namespace {
constexpr size_t maxPackage=16*1024*1024;
const std::wstring releasesPath=L"/sanghun0729/sounddivider/releases/";
struct Close { void operator()(HANDLE h) const { CloseHandle(h); } };
struct HttpClose { void operator()(HINTERNET h) const { WinHttpCloseHandle(h); } };
using Handle=std::unique_ptr<void,Close>;
using Http=std::unique_ptr<void,HttpClose>;
void require(bool ok,const char* error) { if(!ok) throw std::runtime_error(error); }
template<typename F> auto background(F fn) {
    std::packaged_task<decltype(fn())()> task(std::move(fn));
    auto result=task.get_future();
    std::thread(std::move(task)).detach();
    return result;
}
Bytes fetch(const std::wstring& path,size_t limit) {
    Http session(WinHttpOpen(L"SoundDivider",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                             WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    require(bool(session),"Open network session");
    WinHttpSetTimeouts(session.get(),5000,10000,15000,15000);
    Http conn(WinHttpConnect(session.get(),L"github.com",INTERNET_DEFAULT_HTTPS_PORT,0));
    require(bool(conn),"Connect to update server");
    Http req(WinHttpOpenRequest(conn.get(),L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,
                                WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH));
    require(bool(req),"Open update request");
    DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    require(WinHttpSetOption(req.get(),WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy))!=0,"Redirect policy");
    require(WinHttpSendRequest(req.get(),WINHTTP_NO_ADDITIONAL_HEADERS,0,nullptr,0,0,0) &&
            WinHttpReceiveResponse(req.get(),nullptr),"Update server unavailable");
    DWORD code=0,bytes=sizeof(code);
    require(WinHttpQueryHeaders(req.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                nullptr,&code,&bytes,nullptr) && code==200,"Update file unavailable");
    Bytes body;
    std::array<unsigned char,32768> chunk;
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(45);
    for(;;) {
        DWORD n=0;
        require(WinHttpReadData(req.get(),chunk.data(),static_cast<DWORD>(chunk.size()),&n)!=0,"Read download");
        if(!n) return body;
        require(body.size()+n<=limit && std::chrono::steady_clock::now()<deadline,"Download limit");
        body.insert(body.end(),chunk.begin(),chunk.begin()+n);
    }
}
Bytes digest(const Bytes& data) {
    BCRYPT_ALG_HANDLE alg=nullptr;
    require(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0,"Open SHA-256");
    Bytes result(32);
    NTSTATUS s=BCryptHash(alg,nullptr,0,const_cast<PUCHAR>(data.data()),static_cast<ULONG>(data.size()),
                          result.data(),static_cast<ULONG>(result.size()));
    BCryptCloseAlgorithmProvider(alg,0);
    require(s==0,"Compute SHA-256"); return result;
}
Bytes unhex(const std::string& s,size_t count) {
    require(s.size()==count*2 && s.find_first_not_of("0123456789abcdef")==s.npos,"Invalid feed encoding");
    Bytes bytes(count);
    for(size_t i=0;i<count;++i) {
        unsigned v=0; std::from_chars(s.data()+2*i,s.data()+2*i+2,v,16);
        bytes[i]=static_cast<unsigned char>(v);
    }
    return bytes;
}
std::array<unsigned,3> version(const std::string& s) {
    std::array<unsigned,3> v{}; const char *p=s.data(), *end=p+s.size();
    for(size_t i=0;i<v.size();++i) {
        auto part=std::from_chars(p,end,v[i]);
        require(part.ec==std::errc{} && v[i]<=65535,"Invalid release version");
        p=part.ptr;
        if(i+1<v.size()) { require(p!=end && *p=='.',"Invalid release version"); ++p; }
    }
    require(p==end,"Invalid release version"); return v;
}
Release manifest(const Bytes& bytes) {
    std::string input(bytes.begin(),bytes.end()),type,v,h,sig;
    std::istringstream stream(input);
    std::getline(stream,type); std::getline(stream,v); std::getline(stream,h); std::getline(stream,sig);
    std::string payload=type+"\n"+v+"\n"+h+"\n";
    require(type=="SoundDivider/windows-x64/stable" && input==payload+sig+"\n","Unexpected release channel");
    version(v); unhex(h,32); auto signature=unhex(sig,64); auto hash=digest(Bytes(payload.begin(),payload.end()));
    HRSRC resource=FindResourceW(nullptr,MAKEINTRESOURCEW(200),RT_RCDATA);
    require(resource!=nullptr,"Missing publisher key");
    auto blob=static_cast<PUCHAR>(LockResource(LoadResource(nullptr,resource)));
    BCRYPT_ALG_HANDLE alg=nullptr; BCRYPT_KEY_HANDLE key=nullptr;
    require(blob && BCryptOpenAlgorithmProvider(&alg,BCRYPT_ECDSA_P256_ALGORITHM,nullptr,0)==0,"Open publisher key");
    NTSTATUS status=BCryptImportKeyPair(alg,nullptr,BCRYPT_ECCPUBLIC_BLOB,&key,blob,SizeofResource(nullptr,resource),0);
    if(status==0) {
        status=BCryptVerifySignature(key,nullptr,hash.data(),32,signature.data(),64,0);
        BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(alg,0);
    require(status==0,"Invalid publisher signature"); return {v,h};
}
std::wstring uniqueName() {
    GUID guid{}; require(SUCCEEDED(CoCreateGuid(&guid)),"Create staging name");
    wchar_t name[40]; StringFromGUID2(guid,name,40); return name;
}
struct Temp {
    fs::path path;
    ~Temp(){ if(!path.empty()) DeleteFileW(path.c_str()); }
};
fs::path module() {
    wchar_t path[32768]; DWORD n=GetModuleFileNameW(nullptr,path,32768);
    require(n>0 && n<32768,"Find current executable"); return path;
}
std::string fileVersion(const fs::path& path) {
    DWORD unused=0, size=GetFileVersionInfoSizeW(path.c_str(),&unused);
    require(size>0 && size<1024*1024,"Missing executable version");
    Bytes data(size);
    require(GetFileVersionInfoW(path.c_str(),0,size,data.data())!=0,"Read executable version");
    VS_FIXEDFILEINFO *info=nullptr; UINT length=0;
    require(VerQueryValueW(data.data(),L"\\",reinterpret_cast<void**>(&info),&length) &&
            length>=sizeof(*info) && info->dwSignature==VS_FFI_SIGNATURE,"Invalid executable version");
    wchar_t* product=nullptr;
    require(VerQueryValueW(data.data(),L"\\StringFileInfo\\040904b0\\ProductName",
            reinterpret_cast<void**>(&product),&length) && product && std::wstring(product)==L"Sound Divider",
            "Unexpected product");
    return std::to_string(HIWORD(info->dwProductVersionMS))+"."+std::to_string(LOWORD(info->dwProductVersionMS))+
        "."+std::to_string(HIWORD(info->dwProductVersionLS));
}
Handle lockedHash(const fs::path& path,const std::string& expected,size_t limit) {
    HANDLE raw=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    require(raw!=INVALID_HANDLE_VALUE,"Open staged package");
    Handle lock(raw); LARGE_INTEGER size{};
    require(GetFileSizeEx(raw,&size) && size.QuadPart>0 && static_cast<ULONGLONG>(size.QuadPart)<=limit,"Invalid package size");
    Bytes bytes(static_cast<size_t>(size.QuadPart)); DWORD n=0;
    require(ReadFile(raw,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr) && n==bytes.size() &&
        digest(bytes)==unhex(expected,32),"Package hash verification failed");
    return lock;
}
Handle lockedPackage(const fs::path& path,const Release& release) {
    auto lock=lockedHash(path,release.hash,maxPackage);
    require(fileVersion(path)==release.version,"Staged version differs from manifest"); return lock;
}
bool launch(const fs::path& app,std::wstring args,HANDLE inherited=nullptr) {
    std::wstring line=L"\""+app.wstring()+L"\" "+args;
    STARTUPINFOEXW si{}; si.StartupInfo.cb=inherited? sizeof(si) : sizeof(STARTUPINFOW);
    std::vector<unsigned char> buffer;
    if(inherited) {
        SIZE_T size=0; InitializeProcThreadAttributeList(nullptr,1,0,&size);
        buffer.resize(size); si.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
        if(!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size)) return false;
        if(!UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                &inherited,sizeof(inherited),nullptr,nullptr)) {
            DeleteProcThreadAttributeList(si.lpAttributeList); return false;
        }
    }
    PROCESS_INFORMATION pi{};
    BOOL ok=CreateProcessW(app.c_str(),line.data(),nullptr,nullptr,inherited!=nullptr,
          inherited ? EXTENDED_STARTUPINFO_PRESENT : 0,nullptr,nullptr,&si.StartupInfo,&pi);
    if(inherited) DeleteProcThreadAttributeList(si.lpAttributeList);
    if(ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    return ok!=FALSE;
}
void finish(HANDLE parent) {
    wchar_t path[32768]; DWORD size=32768;
    require(GetProcessId(parent)!=GetCurrentProcessId() && QueryFullProcessImageNameW(parent,0,path,&size),
            "Find running client");
    fs::path target(path), source=module();
    require(version(fileVersion(target))<version(fileVersion(source)),"Installed version changed");
    Temp next{target.parent_path()/(uniqueName()+L".tmp")};
    require(CopyFileW(source.c_str(),next.path.c_str(),TRUE)!=0,"Cannot write to application directory");
    require(WaitForSingleObject(parent,30000)==WAIT_OBJECT_0,"Previous client is still running");
    // Keep the previous file until the replacement can be started.
    fs::path backup=target.parent_path()/(uniqueName()+L".previous");
    require(CopyFileW(target.c_str(),backup.c_str(),TRUE)!=0,"Cannot back up client");
    bool moved=false;
    for(int i=0;i<20 && !moved;++i) {
        moved=MoveFileExW(next.path.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
        if(!moved && GetLastError()!=ERROR_SHARING_VIOLATION) break;
        if(!moved) Sleep(100);
    }
    if(!moved) {
        DeleteFileW(backup.c_str()); launch(target,L"--skip-update-once");
        throw std::runtime_error("Cannot replace installed file");
    }
    if(!launch(target,L"")) {
        require(MoveFileExW(backup.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,
                "Recovery failed; previous executable is saved beside the application");
        launch(target,L"--skip-update-once"); throw std::runtime_error("Previous version restored");
    }
    DeleteFileW(backup.c_str());
}
}
std::future<std::optional<Release>> checkAtStartup() {
    return background([]()->std::optional<Release>{
        Release r=manifest(fetch(releasesPath+L"latest/download/manifest",2048));
        if(version(r.version)>version(SD_VERSION_STR)) return r;
        return {};
    });
}
std::future<fs::path> download(const Release& r) {
    return background([r] {
        std::wstring hash(r.hash.begin(),r.hash.end());
        std::wstring tag(r.version.begin(),r.version.end());
        Bytes body=fetch(releasesPath+L"download/v"+tag+L"/SoundDivider.exe",maxPackage);
        require(digest(body)==unhex(r.hash,32),"Downloaded package hash mismatch");
        wchar_t local[MAX_PATH]{};
        require(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,local)),"Find update cache");
        fs::path dir=fs::path(local)/L"SoundDivider"/L"Updates";
        fs::create_directories(dir); fs::path file=dir/(hash+L".exe");
        if(fs::exists(file)) {
            try { lockedPackage(file,r); return file; } catch(const std::exception&) {}
        }
        Temp temp{dir/(uniqueName()+L".tmp")};
        HANDLE raw=CreateFileW(temp.path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        require(raw!=INVALID_HANDLE_VALUE,"Create download file");
        Handle handle(raw); DWORD n=0;
        require(WriteFile(raw,body.data(),static_cast<DWORD>(body.size()),&n,nullptr) && n==body.size() &&
                FlushFileBuffers(raw),"Save download");
        handle.reset();
        require(fileVersion(temp.path)==r.version,"Package version differs from manifest");
        require(MoveFileExW(temp.path.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,
                "Finalize staged package");
        return file;
    });
}
void startInstaller(const fs::path& file,const Release& release) {
    auto lock=lockedPackage(file,release);
    auto target=module();
    DWORD attributes=GetFileAttributesW(target.c_str());
    require(attributes!=INVALID_FILE_ATTRIBUTES && !(attributes&FILE_ATTRIBUTE_READONLY),"Read-only executable");
    fs::path probe=target.parent_path()/(uniqueName()+L".tmp");
    HANDLE writable=CreateFileW(probe.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    require(writable!=INVALID_HANDLE_VALUE,"Cannot write to the install folder"); CloseHandle(writable);
    Handle parent(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,TRUE,GetCurrentProcessId()));
    require(bool(parent),"Prepare updater");
    require(launch(file,L"--finish-update "+std::to_wstring(reinterpret_cast<uintptr_t>(parent.get())),parent.get()),
            "Start verified installer");
}
std::optional<int> handleInstallerCommand() {
    int argc=0; LPWSTR* args=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!args) return {};
    bool installer=argc==3 && std::wstring(args[1])==L"--finish-update";
    uintptr_t value=installer? static_cast<uintptr_t>(_wcstoui64(args[2],nullptr,10)) : 0;
    LocalFree(args); if(!installer) return {};
    try { Handle parent(reinterpret_cast<HANDLE>(value)); finish(parent.get()); return 0; }
    catch(const std::exception& e) {
        std::string reason=e.what();
        std::wstring message=L"업데이트를 완료하지 못했습니다.\n"+std::wstring(reason.begin(),reason.end());
        MessageBoxW(nullptr,message.c_str(),L"Sound Divider 업데이트",MB_ICONERROR); return 1;
    }
}
namespace {
constexpr char driverExeHash[]="87c6056cb1078fbbe2eee19fb3fe545cdfc7f2da2b967bdc77122733abed9ec8";
constexpr char driverZipHash[]="ee8b1f6cd4728233c8ae52897128c9af02367c091b88f55a1996d424e04d3965";
constexpr size_t maxDriverBytes=64*1024*1024;
}
std::future<fs::path> prepareDriverSetup() {
    return background([] {
        wchar_t local[MAX_PATH]{};
        require(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,local)),"Find driver cache");
        fs::path dir=fs::path(local)/L"SoundDivider"/L"Drivers"/L"2.1.3.0";
        fs::create_directories(dir);
        fs::path exe=dir/L"voicemeeterprosetup.exe";
        try { lockedHash(exe,driverExeHash,maxDriverBytes); return exe; } catch(const std::exception&) {}
        Temp zip{dir/(uniqueName()+L".zip")};
        require(SUCCEEDED(URLDownloadToFileW(nullptr,
            L"https://download.vb-audio.com/Download_CABLE/VoicemeeterSetup_v2130.zip",
            zip.path.c_str(),0,nullptr)),"Download official driver installer");
        auto archiveLock=lockedHash(zip.path,driverZipHash,maxDriverBytes);
        wchar_t sys[MAX_PATH]{};
        require(GetSystemDirectoryW(sys,MAX_PATH)>0,"Find Windows archive tool");
        fs::path tar=fs::path(sys)/L"tar.exe";
        std::wstring command=L"\""+tar.wstring()+L"\" -xf \""+zip.path.wstring()+L"\" -C \""+
                             dir.wstring()+L"\" voicemeeterprosetup.exe";
        STARTUPINFOW si{}; si.cb=sizeof(si); PROCESS_INFORMATION pi{};
        require(CreateProcessW(tar.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
            nullptr,nullptr,&si,&pi)!=0,"Open Windows archive tool");
        Handle process(pi.hProcess), thread(pi.hThread);
        DWORD code=1;
        require(WaitForSingleObject(process.get(),120000)==WAIT_OBJECT_0 &&
            GetExitCodeProcess(process.get(),&code) && code==0,"Extract official installer");
        lockedHash(exe,driverExeHash,maxDriverBytes); return exe;
    });
}
std::future<DWORD> installDriver(HWND owner,const fs::path& path) {
    auto lock=lockedHash(path,driverExeHash,maxDriverBytes);
    SHELLEXECUTEINFOW info{}; info.cbSize=sizeof(info); info.hwnd=owner; info.lpVerb=L"runas";
    info.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    info.lpFile=path.c_str(); info.lpParameters=L"-i -h"; info.nShow=SW_HIDE;
    if(!ShellExecuteExW(&info)) {
        if(GetLastError()==ERROR_CANCELLED) return {};
        throw std::runtime_error("Cannot start elevated VB-Audio installer");
    }
    require(info.hProcess!=nullptr,"No driver installer process handle");
    return background([process=Handle(info.hProcess)] {
        DWORD code=0;
        require(WaitForSingleObject(process.get(),INFINITE)==WAIT_OBJECT_0 &&
                GetExitCodeProcess(process.get(),&code),"Cannot read driver installation result");
        return code;
    });
}
}
