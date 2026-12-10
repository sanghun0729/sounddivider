#include "audio.h"
#include "channels.h"
#include "update_path.h"
#include <cstdio>
#include <future>
#include <chrono>

namespace {
constexpr double tau = 6.283185307179586;
const double frequencies[] = {937.5, 1500.0};
struct Tone {
    Endpoint out;
    double phase = 0, step, amplitude = 0.09;
    Tone(const std::wstring& id,double frequency) : out(id,false),step(tau*frequency/rate) { out.start(); }
    void pump() {
        out.write([&](float* p,unsigned n){
            for (unsigned i=0; i<n; ++i) {
                float v = static_cast<float>(amplitude*std::sin(phase));
                *p++=v; *p++=v;
                phase += step; if (phase >= tau) phase -= tau;
            }
        });
    }
};
double strength(const std::vector<float>& samples,double hz) {
    std::vector<double> readings;
    for (size_t base=0; base+512<=samples.size(); base+=512) {
        double re=0, im=0;
        for (int i=0; i<512; ++i) {
            re+=samples[base+i]*std::cos(tau*i*hz/rate);
            im+=samples[base+i]*std::sin(tau*i*hz/rate);
        }
        readings.push_back(std::hypot(re,im)/256);
    }
    if (readings.empty()) throw std::runtime_error("No loopback samples");
    std::sort(readings.begin(),readings.end());
    return readings[readings.size()/2];
}
// Compare the WASAPI timestamps of the same pulse at both loopback endpoints.
struct PulseTimes {
    std::vector<double> ms, observed;
    // Match the opposite-polarity 1 kHz probe over two cycles, ignoring unrelated audio peaks.
    std::array<double,96> cosine{},sine{};
    unsigned position=0;
    double real=0,imaginary=0;
    bool detect(float left,float right) {
        double sample=(left-right)*.5;
        double angle=tau*1000*position/rate;
        real-=cosine[position];
        imaginary-=sine[position];
        cosine[position]=sample*std::cos(angle);
        sine[position]=sample*std::sin(angle);
        real+=cosine[position];
        imaginary+=sine[position];
        position=(position+1)%96;
        return real*real+imaginary*imaginary>4;
    }
    void collect(Endpoint& input) {
        for(;;) {
            BYTE* data=nullptr;
            UINT32 count=0;
            DWORD flags=0;
            UINT64 time=0;
            HRESULT hr=input.capture->GetBuffer(&data,&count,&flags,nullptr,&time);
            if(hr==AUDCLNT_S_BUFFER_EMPTY) return;
            check(hr,"Read latency probe");
            if(!(flags&(AUDCLNT_BUFFERFLAGS_SILENT|AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR))) {
                auto samples=reinterpret_cast<const float*>(data);
                for(unsigned i=0;i<count;++i) {
                    if(!detect(samples[2*i],samples[2*i+1])) continue;
                    double timestamp=time/10000.0+i*1000.0/rate;
                    if(ms.empty() || timestamp-ms.back()>100) {
                        ms.push_back(timestamp);
                        auto now=std::chrono::steady_clock::now().time_since_epoch();
                        observed.push_back(std::chrono::duration<double,std::milli>(now).count());
                    }
                }
            }
            check(input.capture->ReleaseBuffer(count),"Release latency probe");
        }
    }
};
void measureDelay(const std::array<std::wstring,3>& ids) {
    Endpoint source(ids[0],false), input(ids[0],true), output(ids[2],true);
    Controls controls;
    PulseTimes in,out;
    input.start(); output.start(); source.start();
    auto worker=std::async(std::launch::async,[&]{ ComScope com; mix(ids,controls); });
    unsigned frame=0;
    auto start=GetTickCount64();
    try {
        while(frame<rate*6 && GetTickCount64()-start<10000) {
            source.write([&](float* samples,unsigned count){
                for(unsigned i=0;i<count;++i,++frame) {
                    unsigned phase=frame%(rate/5);
                    float value=frame>=rate/2 && frame<rate*9/2 && phase<rate/25
                        ? static_cast<float>(.1*std::sin(tau*1000*phase/rate)) : 0.f;
                    *samples++=value; *samples++=-value;
                }
            });
            in.collect(input); out.collect(output);
            Sleep(2);
        }
    } catch(...) { controls.stop=true; worker.wait(); throw; }
    controls.stop=true; worker.get();
    if(in.ms.size()!=20 || out.ms.size()!=20)
        throw std::runtime_error("Unexpected pulse counts: input "+std::to_string(in.ms.size())+
                                 ", output "+std::to_string(out.ms.size()));
    std::vector<double> delays;
    for(size_t i=0;i<in.ms.size();++i) delays.push_back(out.ms[i]-in.ms[i]);
    std::vector<double> arrivals;
    for(size_t i=0;i<in.observed.size();++i) arrivals.push_back(out.observed[i]-in.observed[i]);
    std::sort(arrivals.begin(),arrivals.end());
    printf("Observed packet arrival median %.2f ms\n",(arrivals[9]+arrivals[10])/2);
    std::sort(delays.begin(),delays.end());
    printf("Loopback 20/20 pulses: median %.2f ms, min %.2f ms, max %.2f ms\n",
        (delays[9]+delays[10])/2,delays.front(),delays.back());
}
void verify(bool latencyOnly) {
    auto available = devices();
    std::array<std::wstring,3> ids;
    const wchar_t* names[] = {L"Voicemeeter Input",L"Voicemeeter AUX Input",L"Voicemeeter VAIO3 Input"};
    for (int i=0;i<3;++i) {
        for (auto& d : available) if ((i<2 && channels::role(d)==i) || d.name.find(names[i])==0) { ids[i]=d.id; break; }
        if (ids[i].empty()) throw std::runtime_error("Test requires three Voicemeeter virtual playback endpoints");
    }
    if(latencyOnly) { measureDelay(ids); return; }
    Tone game(ids[0],frequencies[0]),chat(ids[1],frequencies[1]);
    Endpoint monitor(ids[2],true); monitor.start();
    Controls gains;
    auto worker=std::async(std::launch::async,[&]{ ComScope com; mix(ids,gains); });
    try {
        const int balances[] = {0,-100,100,0,0,0,50,0,0};
        for (int i=0;i<9;++i) {
            gains.balance=balances[i];
            gains.game=(i==3 ? 50 : i==7 ? 200 : 100);
            gains.chat=(i==3 ? 0 : i==8 ? 200 : 100);
            gains.bands[5]=(i>=4 ? -12 : 0);
            gains.bands[6]=(i>=4 ? -12 : 0);
            gains.eqOn=(i<5);
            for(auto& m:gains.peaks) m.take();
            std::vector<float> samples;
            auto start=GetTickCount64();
            while (GetTickCount64()-start<1150) {
                if(worker.wait_for(std::chrono::seconds(0))==std::future_status::ready) worker.get();
                game.pump(); chat.pump();
                monitor.drain([&](const float* p,unsigned n){
                    if (GetTickCount64()-start>300)
                        for(unsigned j=0;j<n;++j) samples.push_back(p ? p[2*j] : 0);
                });
                Sleep(2);
            }
            if(gains.peaks[0].take()<.02f || gains.peaks[1].take()<.02f || gains.peaks[2].take()>1.f)
                throw std::runtime_error("Input peaks must survive mute and balance. Quiet output must not clip.");
            double g=strength(samples,frequencies[0]), c=strength(samples,frequencies[1]);
            printf("Mode %d: game %.4f, chat %.4f (%zu frames)\n",i,g,c,samples.size());
            static double baseline[2];
            if (i==0) { baseline[0]=g;baseline[1]=c; }
            if (baseline[0]<0.001 || baseline[1]<0.001) throw std::runtime_error("Missing reference signal");
            double expectedG=(i==2 ? 0 : i==3 || i==6 ? .5 : i==4 ? .21 : i==7 ? 2 : 1);
            double expectedC=(i==1 || i==3 ? 0 : i==8 ? 2 : 1);
            if (std::abs(g/baseline[0]-expectedG)>.12 || std::abs(c/baseline[1]-expectedC)>.12)
                throw std::runtime_error("Channel leakage or unexpected gain");
        }
        gains.game=200; gains.chat=0; game.amplitude=.85;
        gains.peaks[2].take();
        auto start=GetTickCount64();
        while(GetTickCount64()-start<650) { game.pump(); Sleep(2); }
        if(gains.peaks[2].take()<=1.f) throw std::runtime_error("Missed pre-clamp output overload");
    } catch (...) { gains.stop=true; if (worker.valid()) worker.get(); throw; }
    gains.stop=true; worker.get();
    puts("Pre-fader input peaks, quiet output and 200% clipping PASS");

    Endpoint gameMonitor(ids[0],true), chatMonitor(ids[1],true);
    gameMonitor.start(); chatMonitor.start();
    monitor.drain([](const float*,unsigned){});
    auto test=std::async(std::launch::async,[&]{ ComScope com; playOutputTest(ids[2]); });
    std::array<std::vector<float>,3> recording;
    auto start=GetTickCount64();
    while(GetTickCount64()-start<900) {
        size_t index=0;
        for(auto* input : {&gameMonitor,&chatMonitor,&monitor}) {
            input->drain([&](const float* p,unsigned n) {
                for(unsigned i=0;i<n;++i) recording[index].push_back(p? p[2*i] : 0);
            });
            ++index;
        }
        Sleep(3);
    }
    test.get();
    // Silent loopback streams can return no packets at all.
    for(int i=0;i<2;++i)
        if(recording[i].size()>=512 && strength(recording[i],440)>.012)
            throw std::runtime_error("Test tone leaked into an input");
    auto& rendered=recording[2];
    bool found=false;
    for(size_t i=0;i+4096<=rendered.size();i+=4096) {
        std::vector<float> block(rendered.begin()+i,rendered.begin()+i+4096);
        if(strength(block,440)>.025) found=true;
    }
    if(!found) throw std::runtime_error("Missing test tone on selected output");
    puts("Output-only 440 Hz tone, mixer stopped PASS");
}
void verifyExitedClient() {
    wchar_t exe[32768]{};
    if(!GetModuleFileNameW(nullptr,exe,32768)) throw std::runtime_error("Find test executable");
    std::wstring command=L"\""+std::wstring(exe)+L"\" --exit-immediately";
    STARTUPINFOW startup{};
    startup.cb=sizeof(startup);
    PROCESS_INFORMATION child{};
    if(!CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                       nullptr,nullptr,&startup,&child)) throw std::runtime_error("Launch update path test");
    CloseHandle(child.hThread);
    HANDLE limited=nullptr;
    BOOL copied=DuplicateHandle(GetCurrentProcess(),child.hProcess,GetCurrentProcess(),&limited,
                                SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,TRUE,0);
    CloseHandle(child.hProcess);
    if(!copied) throw std::runtime_error("Duplicate client handle");
    try {
        if(WaitForSingleObject(limited,10000)!=WAIT_OBJECT_0 ||
           !std::filesystem::equivalent(updates::previousClient(limited),exe))
            throw std::runtime_error("Wrong update target after client exit");
    } catch(...) { CloseHandle(limited); throw; }
    CloseHandle(limited);
    puts("Update target after client exit PASS");
}
void verifyBands() {
    for(unsigned hz : {44100u,48000u,96000u}) {
        GainRamp ramp(hz);
        ramp.set(1.f);
        if(ramp.advance()!=1.f) throw std::runtime_error("Initial gain changed");
        ramp.set(0.f);
        float previous=1.f;
        for(unsigned i=0;i<hz/200;++i) {
            ramp.set(0.f);
            float next=ramp.advance();
            if(next>previous || previous-next>.006f) throw std::runtime_error("Abrupt gain step");
            previous=next;
        }
        if(previous!=0.f) throw std::runtime_error("Mute did not reach zero");
        ramp.set(2.f);
        for(unsigned i=0;i<hz/200;++i) ramp.advance();
        if(ramp.advance()!=2.f) throw std::runtime_error("Gain drift");
        Equalizer flatEq; flatEq.configure(flat,hz); uint32_t seed=17;
        for(unsigned i=0;i<hz;++i) {
            seed=1664525u*seed+1013904223u;
            Stereo original{static_cast<float>(seed>>8)/8388608.f-1.f,
                            static_cast<float>(seed&65535)/32768.f-1.f};
            Stereo copy=flatEq.process(original);
            if(memcmp(&original,&copy,sizeof(Stereo))!=0) throw std::runtime_error("Flat PCM differs");
        }
    }
    puts("Flat stereo PCM is bit-identical at 44.1 / 48 / 96 kHz");
    for(size_t band=0;band<bandHz.size();++band) {
        for(int db : {-12,12}) {
            Equalizer eq;
            Curve curve{}; curve[band]=db; eq.configure(curve,rate);
            double before=0,after=0;
            for(unsigned i=0;i<rate;++i) {
                float x=static_cast<float>(0.05*std::sin(tau*i*bandHz[band]/rate));
                Stereo y=eq.process({x,0});
                if(y.right!=0 || !std::isfinite(y.left)) throw std::runtime_error("Stereo isolation");
                if(i>rate/2) { before+=x*x; after+=y.left*y.left; }
            }
            if(std::abs(10*std::log10(after/before)-db)>.05) throw std::runtime_error("Band gain");
            eq.configure(flat,rate);
            for(int i=0;i<250;++i) eq.process({});
            Stereo pass=eq.process({.125f,-.25f});
            if(pass.left!=.125f || pass.right!=-.25f) throw std::runtime_error("EQ bypass");
        }
    }
    puts("10 bands: +/-12 dB, stereo isolation, flat bypass PASS");
}
}
int main(int argc,char** argv) {
    if(argc==2 && std::string(argv[1])=="--exit-immediately") return 0;
    try { verifyExitedClient(); verifyBands(); if (argc==2 && std::string(argv[1])=="--dsp") return 0;
          ComScope com; verify(argc==2 && std::string(argv[1])=="--latency"); puts("PASS"); }
    catch(const std::exception& e){ fprintf(stderr,"%s\n",e.what()); return 1; }
    return 0;
}
