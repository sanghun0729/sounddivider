#pragma once
#include "audio.h"

namespace channels {
inline constexpr const wchar_t* names[]={L"virtual audio(game)",L"virtual audio(chat)"};
inline int role(const Device& d) {
    if(d.adapter.find(L"Voicemeeter")==d.adapter.npos) return -1;
    for(int i=0;i<2;++i)
        if(d.description==names[i] || d.description==(i==0? L"Voicemeeter Input":L"Voicemeeter AUX Input")) return i;
    return -1;
}
inline bool available(const std::vector<Device>& list) {
    int count[2]{};
    for(const auto& d:list) { int i=role(d); if(i>=0) ++count[i]; }
    return count[0]==1 && count[1]==1;
}
// Audio policy interface used by the Windows 10/11 endpoint property sheet.
struct __declspec(uuid("F8679F50-850A-41CF-9C72-430F290290C8")) Policy : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR,WAVEFORMATEX**)=0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR,BOOL,WAVEFORMATEX**)=0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR)=0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR,WAVEFORMATEX*,WAVEFORMATEX*)=0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR,BOOL,INT64*,INT64*)=0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR,INT64*)=0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR,void*)=0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR,void*)=0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR,BOOL,REFPROPERTYKEY,PROPVARIANT*)=0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR,BOOL,REFPROPERTYKEY,const PROPVARIANT*)=0;
};
inline void applyNames(const std::vector<Device>& list) {
    if(!available(list)) throw std::runtime_error("Expected one Game and one AUX playback endpoint");
    const CLSID clsid={0x870af99c,0x171d,0x4f9e,{0xaf,0x0d,0xe6,0x3d,0xf4,0x0c,0x2b,0xc9}};
    ComPtr<Policy> policy;
    check(CoCreateInstance(clsid,nullptr,CLSCTX_ALL,IID_PPV_ARGS(&policy)),"Audio device settings");
    for(const auto& d:list) {
        int i=role(d); if(i<0 || d.description==names[i]) continue;
        PROPVARIANT v{}; v.vt=VT_LPWSTR; v.pwszVal=const_cast<LPWSTR>(names[i]);
        check(policy->SetPropertyValue(d.id.c_str(),FALSE,PKEY_Device_DeviceDesc,&v),"Rename virtual audio endpoint");
    }
    auto updated=devices();
    for(int i=0;i<2;++i)
        if(std::none_of(updated.begin(),updated.end(),[&](const Device& d){return role(d)==i && d.description==names[i];}))
            throw std::runtime_error("Windows has not applied the channel names");
}
}
