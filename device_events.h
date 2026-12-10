#pragma once
#include <mmdeviceapi.h>
#include <wrl/implements.h>
#include <atomic>

// Callbacks run outside the UI thread. Coalesce bursts of endpoint changes.
class DeviceEvents final : public Microsoft::WRL::RuntimeClass<
        Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient> {
    HWND window;
    std::atomic<bool> posted{false};
    HRESULT changed() {
        if(!posted.exchange(true) && !PostMessageW(window,message,0,0)) posted=false;
        return S_OK;
    }
public:
    static constexpr UINT message=WM_APP+7;
    explicit DeviceEvents(HWND w) : window(w) {}
    void acknowledge() { posted=false; }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR,DWORD) override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow,ERole,LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR,const PROPERTYKEY) override { return S_OK; }
};
