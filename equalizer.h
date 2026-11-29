#pragma once
#include <array>
#include <cmath>

inline constexpr std::array<int,10> bandHz{32,64,125,250,500,1000,2000,4000,8000,16000};
using Curve = std::array<int,bandHz.size()>;
inline constexpr Curve flat{}, bass{5,4,3,1,0,0,0,0,0,0},
    footsteps{-4,-3,-2,-1,0,2,4,3,1,0};

struct Stereo { float left = 0, right = 0; };

class Equalizer {
    struct Biquad {
        double b0=1, b1=0, b2=0, a1=0, a2=0;
        struct Memory { double z1=0, z2=0; } left, right;
        bool active=false;
        void set(int hz, int db, unsigned sampleRate) {
            *this = {};
            active = db != 0 && static_cast<unsigned>(hz)*2 < sampleRate;
            if (!active) return;
            // Constant-Q peaking filter, approximately one octave per band.
            double w = 6.283185307179586 * hz / sampleRate;
            double a = std::pow(10.0, db / 40.0), alpha = std::sin(w) / (2 * 1.41421356237);
            double norm = 1 / (1 + alpha/a);
            b0=(1+alpha*a)*norm; b1=-2*std::cos(w)*norm; b2=(1-alpha*a)*norm;
            a1=b1; a2=(1-alpha/a)*norm;
        }
        float sample(float x, Memory& m) {
            double y=b0*x+m.z1;
            m.z1=b1*x-a1*y+m.z2; m.z2=b2*x-a2*y;
            if (std::abs(m.z1)+std::abs(m.z2)<1e-24) m={};
            return static_cast<float>(y);
        }
    };
    using Bank=std::array<Biquad,bandHz.size()>;
    Bank bank{}, old{};
    Curve curve{};
    int remaining=0;
    bool active=false, oldActive=false;
    static constexpr int transition=240;
    static Stereo apply(Bank& filters, Stereo s) {
        for (auto& f: filters) if (f.active) {
            s.left=f.sample(s.left,f.left); s.right=f.sample(s.right,f.right);
        }
        return s;
    }
public:
    void configure(const Curve& next, unsigned sampleRate) {
        if (curve==next) return;
        old=bank; oldActive=active;
        for (size_t i=0; i<curve.size(); ++i)
            if (next[i]!=curve[i]) bank[i].set(bandHz[i], next[i], sampleRate);
        curve=next; active=curve!=flat; remaining=transition;
    }
    Stereo process(Stereo input) {
        Stereo now=active ? apply(bank,input) : input;
        if (!remaining) return now;
        Stereo before=oldActive ? apply(old,input) : input;
        float blend=static_cast<float>(remaining--)/transition;
        return {now.left+(before.left-now.left)*blend, now.right+(before.right-now.right)*blend};
    }
};
