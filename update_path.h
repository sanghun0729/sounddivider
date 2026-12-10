#pragma once
#include <windows.h>
#include <filesystem>
#include <stdexcept>

namespace updates {
inline std::filesystem::path previousClient(HANDLE parent) {
    DWORD pid=GetProcessId(parent);
    if(!pid || pid==GetCurrentProcessId()) throw std::runtime_error("Invalid client handle");
    wchar_t path[32768];
    DWORD size=32768;
    if(QueryFullProcessImageNameW(parent,0,path,&size)) return path;

    // Older clients can exit before the helper runs. Their inherited process handle
    // still identifies the executable by its native device path after Win32 lookup fails.
    size=32768;
    if(!QueryFullProcessImageNameW(parent,PROCESS_NAME_NATIVE,path,&size)) throw std::runtime_error("Find previous client");
    std::wstring native(path,size);
    if(native.rfind(L"\\Device\\",0)!=0) throw std::runtime_error("Unexpected client device path");
    wchar_t drive[]=L"A:";
    wchar_t mapping[32768];
    for(;drive[0]<=L'Z';++drive[0]) {
        if(!QueryDosDeviceW(drive,mapping,32768)) continue;
        size_t length=wcslen(mapping);
        if(native.size()>length && native[length]==L'\\' && !_wcsnicmp(native.c_str(),mapping,length))
            return std::wstring(drive)+native.substr(length);
    }
    return L"\\\\?\\GLOBALROOT"+native;
}
}
