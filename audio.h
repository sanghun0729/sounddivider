#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>
#include "equalizer.h"

using Microsoft::WRL::ComPtr;
struct AudioError : std::runtime_error {
    HRESULT code;
    AudioError(HRESULT result, const char* message) : std::runtime_error(message), code(result) {}
};
inline void check(HRESULT result, const char* step) {
    if (FAILED(result)) {
        char message[192];
        sprintf_s(message, "%s (0x%08lX)", step, static_cast<unsigned long>(result));
        throw AudioError(result,message);
    }
}
struct ComScope {
    ComScope() { check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "COM"); }
    ~ComScope() { CoUninitialize(); }
};
struct Device { std::wstring id, name, description, adapter; };
inline std::wstring deviceText(IPropertyStore* store,REFPROPERTYKEY key) {
    PROPVARIANT value{};
    std::wstring s;
    if (SUCCEEDED(store->GetValue(key,&value)) && value.vt==VT_LPWSTR) s=value.pwszVal;
    PropVariantClear(&value); return s;
}
inline ComPtr<IMMDeviceEnumerator> enumerator() {
    ComPtr<IMMDeviceEnumerator> e;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                           IID_PPV_ARGS(&e)), "Device enumerator");
    return e;
}
inline std::vector<Device> devices() {
    auto e = enumerator();
    ComPtr<IMMDeviceCollection> list;
    check(e->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list), "List outputs");
    UINT count = 0;
    check(list->GetCount(&count), "Output count");
    std::vector<Device> result;
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> d;
        ComPtr<IPropertyStore> props;
        if (FAILED(list->Item(i, &d)) || FAILED(d->OpenPropertyStore(STGM_READ, &props))) continue;
        LPWSTR id = nullptr;
        PROPVARIANT name{};
        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &name)) &&
            name.vt == VT_LPWSTR && SUCCEEDED(d->GetId(&id)))
            result.push_back({id, name.pwszVal,deviceText(props.Get(),PKEY_Device_DeviceDesc),
                               deviceText(props.Get(),PKEY_DeviceInterface_FriendlyName)});
        CoTaskMemFree(id);
        PropVariantClear(&name);
    }
    return result;
}
constexpr unsigned rate = 48000;
struct Endpoint {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    ComPtr<IAudioRenderClient> render;
    UINT32 capacity = 0, targetFrames = 0, periodFrames = 0;
    unsigned emptyWrites = 0;
    ULONGLONG windowStart = 0;
    unsigned sampleRate = rate;
    HANDLE ready = nullptr;
    Endpoint(const Endpoint&) = delete;
    Endpoint(const std::wstring& id, bool loopback, unsigned requestedRate=rate) {
        auto e = enumerator();
        ComPtr<IMMDevice> device;
        check(e->GetDevice(id.c_str(), &device), "Open device");
        check(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client), "Audio client");
        sampleRate=requestedRate;
        if (!sampleRate) {
            WAVEFORMATEX* native=nullptr;
            check(client->GetMixFormat(&native),"Read playback format");
            sampleRate=native->nSamplesPerSec; CoTaskMemFree(native);
        }
        WAVEFORMATEX format{WAVE_FORMAT_IEEE_FLOAT, 2, sampleRate, sampleRate * 8, 8, 32, 0};
        DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY |
            (loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : AUDCLNT_STREAMFLAGS_EVENTCALLBACK);
        check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 300000, 0, &format, nullptr),
              loopback ? "Open stereo loopback" : "Open stereo playback");
        check(client->GetBufferSize(&capacity), "Audio buffer");
        if (loopback) check(client->GetService(IID_PPV_ARGS(&capture)), "Capture service");
        else {
            check(client->GetService(IID_PPV_ARGS(&render)), "Playback service");
            HANDLE event = CreateEvent(nullptr, FALSE, FALSE, nullptr);
            if (!event) throw std::runtime_error("Playback event");
            HRESULT hr = client->SetEventHandle(event);
            if (FAILED(hr)) CloseHandle(event);
            check(hr, "Playback notification");
            ready = event;
        }
    }
    void start() { check(client->Start(), "Start audio"); }
    ~Endpoint() {
        if (client) client->Stop();
        render.Reset(); capture.Reset(); client.Reset();
        if (ready) CloseHandle(ready);
    }
    template<class Consume> void drain(Consume consume) {
        UINT32 next = 0;
        for (;;) {
            check(capture->GetNextPacketSize(&next), "Read capture status");
            if (!next) return;
            BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
            check(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr), "Read input");
            consume((flags & AUDCLNT_BUFFERFLAGS_SILENT) ? nullptr :
                    reinterpret_cast<float*>(data), frames);
            check(capture->ReleaseBuffer(frames), "Release input");
        }
    }
    void tunePlayback() {
        REFERENCE_TIME period=0;
        if(SUCCEEDED(client->GetDevicePeriod(&period,nullptr)) && period>0) {
            periodFrames=static_cast<UINT32>((period*sampleRate+9999999)/10000000);
            targetFrames=std::min(capacity,2*periodFrames);
        }
    }
    template<class Fill> UINT32 write(Fill fill) {
        UINT32 padding = 0;
        check(client->GetCurrentPadding(&padding), "Playback status");
        // Keep one engine period of headroom. Increase it if scheduling repeatedly drains the buffer.
        if(targetFrames) {
            auto now=GetTickCount64();
            if(now-windowStart>=30000) {
                if(windowStart && !emptyWrites && targetFrames>2*periodFrames)
                    targetFrames=std::max(2*periodFrames,targetFrames-periodFrames);
                windowStart=now;
                emptyWrites=0;
            }
            if(!padding && ++emptyWrites>=4) {
                targetFrames=std::min(capacity,targetFrames+periodFrames);
                emptyWrites=0;
                windowStart=now;
            }
        }
        UINT32 target=targetFrames ? targetFrames : capacity;
        if(padding>=target) return padding;
        UINT32 frames=target-padding;
        BYTE* data = nullptr;
        check(render->GetBuffer(frames, &data), "Write output");
        fill(reinterpret_cast<float*>(data), frames);
        check(render->ReleaseBuffer(frames, 0), "Release output");
        return padding+frames;
    }
};
// Independent device clocks may drift. Bound queued audio instead of accumulating latency.
class Channel {
    std::vector<Stereo> queue;
    size_t head = 0, size = 0;
public:
    explicit Channel(unsigned sampleRate) : queue(std::max(1u,sampleRate/12)) {}
    void push(const float* data, unsigned frames) {
        for (unsigned i = 0; i < frames; ++i) {
            if (size == queue.size()) { head = (head + 1) % queue.size(); --size; }
            auto& value = queue[(head + size++) % queue.size()];
            value = data ? Stereo{data[2*i], data[2*i+1]} : Stereo{};
        }
    }
    Stereo pop() {
        if (!size) return {};
        Stereo value = queue[head];
        head = (head + 1) % queue.size(); --size;
        return value;
    }
};
inline void playOutputTest(const std::wstring& id) {
    Endpoint out(id,false,0);
    unsigned frame=0, total=out.sampleRate/2;
    out.start();
    const auto deadline=GetTickCount64()+2500;
    while(frame<total) {
        if(GetTickCount64()>=deadline) throw std::runtime_error("Output test timed out");
        if(WaitForSingleObject(out.ready,100)!=WAIT_OBJECT_0) continue;
        out.write([&](float* p,unsigned count) {
            for(unsigned i=0;i<count;++i) {
                float sample=0;
                if(frame<total) {
                    // Fade in and out over 10 ms. Play independently of channel EQ and gains.
                    float envelope=std::min(1.f,std::min(frame,total-1-frame)*100.f/out.sampleRate);
                    sample=static_cast<float>(0.08*envelope*std::sin(6.283185307179586*440*frame/out.sampleRate));
                    ++frame;
                }
                *p++=sample; *p++=sample;
            }
        });
    }
    UINT32 pending=0;
    do {
        check(out.client->GetCurrentPadding(&pending),"Drain output test");
        if(pending) Sleep(5);
    } while(pending && GetTickCount64()<deadline);
    if(pending) throw std::runtime_error("Output test did not drain");
}
inline float peakOf(Stereo s) { return std::max(std::abs(s.left),std::abs(s.right)); }
struct PeakMeter {
    std::atomic<float> value{0};
    void observe(float peak) {
        float previous=value.load(std::memory_order_relaxed);
        while(previous<peak && !value.compare_exchange_weak(previous,peak,std::memory_order_relaxed)) {}
    }
    float take() { return value.exchange(0,std::memory_order_relaxed); }
};
// Interpolate gain changes over 5 ms, then use the exact requested gain.
class GainRamp {
    const unsigned duration;
    unsigned remaining=0;
    float gain=0, target=0, step=0;
    bool initialized=false;
public:
    explicit GainRamp(unsigned sampleRate) : duration(std::max(1u,sampleRate/200)) {}
    void set(float next) {
        if(!initialized) {
            gain=target=next;
            initialized=true;
        } else if(next!=target) {
            target=next;
            remaining=duration;
            step=(target-gain)/duration;
        }
    }
    float advance() {
        if(remaining) gain=--remaining ? gain+step : target;
        return gain;
    }
};
struct Controls {
    std::array<PeakMeter,3> peaks;
    std::atomic<unsigned> bufferedMs{0};
    std::atomic<int> game{100}, chat{100}, balance{0};
    std::atomic<bool> stop{false}, started{false};
    std::array<std::atomic<int>,bandHz.size()> bands{};
    std::atomic<bool> eqOn{true};
    Controls() { for (auto& band : bands) band.store(0); }
};
inline void mix(const std::array<std::wstring,3>& ids, Controls& control) {
    if (ids[0] == ids[1] || ids[1] == ids[2] || ids[0] == ids[2])
        throw std::runtime_error("Select three different endpoints");
    Endpoint output(ids[2], false, 0);
    Endpoint game(ids[0], true, output.sampleRate), chat(ids[1], true, output.sampleRate);
    Channel g(output.sampleRate), c(output.sampleRate);
    Equalizer eq;
    GainRamp gameLevel(output.sampleRate), chatLevel(output.sampleRate);
    unsigned timeouts=0;
    output.tunePlayback();
    game.start(); chat.start(); output.start();
    control.started=true;
    while (!control.stop.load()) {
        DWORD event=WaitForSingleObject(output.ready,250);
        if(event==WAIT_FAILED) throw std::runtime_error("Output event failed");
        // A sleeping USB device can stop signalling without returning a WASAPI error.
        timeouts=event==WAIT_TIMEOUT ? timeouts+1 : 0;
        if(timeouts>=12) throw AudioError(AUDCLNT_E_DEVICE_INVALIDATED,"Playback stalled");
        game.drain([&](const float* p, unsigned n){ g.push(p,n); });
        chat.drain([&](const float* p, unsigned n){ c.push(p,n); });
        int balance = control.balance.load();
        float gameGain = control.game.load() * (100 - (std::max)(0,balance)) / 10000.f;
        float chatGain = control.chat.load() * (100 + (std::min)(0,balance)) / 10000.f;
        gameLevel.set(gameGain);
        chatLevel.set(chatGain);
        Curve curve{};
        if (control.eqOn.load())
            for (size_t i=0;i<curve.size();++i) curve[i]=control.bands[i].load();
        eq.configure(curve,output.sampleRate);
        UINT32 queued=output.write([&](float* p, unsigned n){
            std::array<float,3> peaks{};
            for (unsigned i = 0; i < n; ++i) {
                Stereo gameSample=g.pop(), b=c.pop();
                peaks[0]=std::max(peaks[0],peakOf(gameSample));
                peaks[1]=std::max(peaks[1],peakOf(b));
                Stereo a=eq.process(gameSample);
                float gLevel=gameLevel.advance(), cLevel=chatLevel.advance();
                Stereo sum{a.left*gLevel+b.left*cLevel,a.right*gLevel+b.right*cLevel};
                peaks[2]=std::max(peaks[2],peakOf(sum));
                *p++ = std::clamp(sum.left,-1.f,1.f);
                *p++ = std::clamp(sum.right,-1.f,1.f);
            }
            for(size_t i=0;i<peaks.size();++i) control.peaks[i].observe(peaks[i]);
        });
        control.bufferedMs=(queued*1000+output.sampleRate/2)/output.sampleRate;
    }
}
