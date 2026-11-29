#pragma once
#include <filesystem>
#include <shlobj.h>
#include <wrl/client.h>

namespace startup {
inline std::filesystem::path shortcut() {
    PWSTR folder=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Startup,0,nullptr,&folder))) return {};
    std::filesystem::path path(folder);
    CoTaskMemFree(folder);
    return path/L"Sound Divider Auto Start.lnk";
}
inline bool registered() {
    auto path=shortcut();
    return !path.empty() && GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES;
}
inline bool setRegistered(bool enable) {
    auto path=shortcut();
    if(path.empty()) return false;
    if(!enable) return DeleteFileW(path.c_str()) || GetLastError()==ERROR_FILE_NOT_FOUND;

    wchar_t exe[32768];
    DWORD size=GetModuleFileNameW(nullptr,exe,32768);
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> file;
    if(!size || size>=32768 || FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&link))) || FAILED(link->SetPath(exe)) || FAILED(link.As(&file))) return false;
    // Replace the existing entry only after the new shortcut is complete.
    auto temp=path;
    temp+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    bool ok=SUCCEEDED(file->Save(temp.c_str(),TRUE)) &&
            MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
    if(!ok) DeleteFileW(temp.c_str());
    return ok;
}
}
