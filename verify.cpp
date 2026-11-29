#include "audio.h"
#include <cstdio>
#include <future>
#include <chrono>

namespace {
constexpr double tau = 6.283185307179586;
const double frequencies[] = {937.5, 1500.0};
struct Tone {
    Endpoint out;
    double phase = 0, step;
    Tone(const std::wstring& id,double frequency) : out(id,false),step(tau*frequency/rate) { out.start(); }
    void pump() {
        out.write([&](float* p,unsigned n){
            for (unsigned i=0; i<n; ++i) {
                float v = static_cast<float>(0.09*std::sin(phase));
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
void verify() {
    auto available = devices();
    std::array<std::wstring,3> ids;
    const wchar_t* names[] = {L"Voicemeeter Input",L"Voicemeeter AUX Input",L"Voicemeeter VAIO3 Input"};
    for (int i=0;i<3;++i) {
        for (auto& d : available) if (d.name.find(names[i])==0) { ids[i]=d.id; break; }
        if (ids[i].empty()) throw std::runtime_error("Test requires three Voicemeeter virtual playback endpoints");
    }
    Tone game(ids[0],frequencies[0]),chat(ids[1],frequencies[1]);
    Endpoint monitor(ids[2],true); monitor.start();
    Controls gains;
    auto worker=std::async(std::launch::async,[&]{ ComScope com; mix(ids,gains); });
    try {
        const int balances[] = {0,-100,100,0,0,0,50};
        for (int i=0;i<7;++i) {
            gains.balance=balances[i]; gains.game=(i==3 ? 50 : 100); gains.chat=(i==3 ? 0 : 100);
            gains.bands[5]=(i>=4 ? -12 : 0);
            gains.bands[6]=(i>=4 ? -12 : 0);
            gains.eqOn=(i!=5 && i!=6);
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
            double g=strength(samples,frequencies[0]), c=strength(samples,frequencies[1]);
            printf("Mode %d: game %.4f, chat %.4f (%zu frames)\n",i,g,c,samples.size());
            static double baseline[2];
            if (i==0) { baseline[0]=g;baseline[1]=c; }
            if (baseline[0]<0.001 || baseline[1]<0.001) throw std::runtime_error("Missing reference signal");
            double expectedG=(i==2 ? 0 : i==3 || i==6 ? .5 : i==4 ? .21 : 1);
            double expectedC=(i==1 || i==3 ? 0 : 1);
            if (std::abs(g/baseline[0]-expectedG)>.12 || std::abs(c/baseline[1]-expectedC)>.12)
                throw std::runtime_error("Channel leakage or unexpected gain");
        }
    } catch (...) { gains.stop=true; if (worker.valid()) worker.get(); throw; }
    gains.stop=true; worker.get();
}
void verifyBands() {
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
    try { verifyBands(); if (argc==2 && std::string(argv[1])=="--dsp") return 0;
          ComScope com; verify(); puts("PASS"); }
    catch(const std::exception& e){ fprintf(stderr,"%s\n",e.what()); return 1; }
    return 0;
}
