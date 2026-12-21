#include "Guided.h"
#include <juce_dsp/juce_dsp.h>

namespace {
using FFT = juce::dsp::FFT;
constexpr int block = Echo::frame;
constexpr int n = Guided::latency, hop = n/4, bins = n/2+1;
using Band = std::array<float,bins>;
using Buffer = std::array<float,2*n>;

float energy(const float* x, int length) {
    float sum = 0;
    for (int i=0; i<length; ++i) sum += x[i]*x[i];
    return sum;
}

// Arm on quiet pickup, then check every 100 ms for a changed speaker path.
struct Pickup {
    static constexpr int half = 10*block, size = 16384;
    using Complex = std::complex<float>;
    FFT fft{14};
    std::array<Complex,size> work{}, micFFT{}, stereoFFT{};
    std::array<float,2*half> mic{}, l{}, r{};
    int count = 0, remaining = 0, quietHistory = 0, hold = 0;
    float ceiling = 0, recent = 0, rescue = 0;

    bool strongEcho() {
        const int start = count == 10 ? 0 : half;
        const float m = energy(mic.data()+start,half);
        if (m <= half*4.e-6f) return false;
        // Pack L/R into real/imaginary parts. Only fully overlapping lags are valid.
        for (int i=0; i<half; ++i) work[i] = mic[start+i];
        std::fill(work.begin()+half,work.end(),Complex{});
        fft.perform(work.data(),micFFT.data(),false);
        for (int i=0; i<2*half; ++i) {
            const int j = (i+start+half)%(2*half);
            work[i] = {l[j],r[j]};
        }
        fft.perform(work.data(),stereoFFT.data(),false);
        for (int i=0; i<size; ++i) stereoFFT[i] *= std::conj(micFFT[i]);
        fft.perform(stereoFFT.data(),work.data(),true);
        const float a = .08f*m*energy(l.data(),2*half);
        const float b = .08f*m*energy(r.data(),2*half);
        for (int i=0; i<=half; ++i) {
            const auto v = work[i];
            if ((a>0 && v.real()*v.real()>a) || (b>0 && v.imag()*v.imag()>b)) return true;
        }
        return false;
    }

    bool next(const Echo::Block& x, const Echo::Block& a, const Echo::Block& b) {
        if (count==20) {
            const float m = energy(mic.data(),2*half)/(2*half);
            const float p = std::max(energy(l.data(),2*half),energy(r.data(),2*half))/(2*half);
            if (m < std::min(2.e-6f,.0025f*p) && p>1.e-6f) {
                remaining = 500;
                quietHistory = p < 2.5e-5f ? 500 : 0;
                ceiling = std::min(.0063f,10*p);
            }
        }
        const float playback = std::max(energy(a.data(),block),energy(b.data(),block));
        if (remaining && (playback > ceiling*block || (count%10==0 && strongEcho()))) remaining = 0;

        // Keep weak syllables for up to 120 ms after speech, only on a quiet background.
        recent = std::max(.85f*recent,playback/block);
        if (recent > .00025f) quietHistory = 0;
        if (quietHistory) {
            --quietHistory;
            const float local = energy(x.data(),block)/block;
            if (local > std::max(4.e-6f,.2f*recent)) hold = 12;
            else if (hold) --hold;
            const float onset = std::clamp(local/std::max(7.e-7f,.065f*recent)-1.f,0.f,1.f);
            const float tail = std::clamp(local/std::max(1.e-7f,.004f*recent)-1.f,0.f,1.f);
            rescue = std::max(onset,std::min(1.f,hold/2.f)*tail);
        } else {
            hold = 0;
            rescue = 0;
        }
        if (count==20) count=0;
        const int pos = block*count++;
        std::copy(x.begin(),x.end(),mic.begin()+pos);
        std::copy(a.begin(),a.end(),l.begin()+pos);
        std::copy(b.begin(),b.end(),r.begin()+pos);
        if (!remaining) return false;
        --remaining;
        return true;
    }
};
}

struct Guided::State {
    Pickup pickup;
    FFT fft{9};
    Buffer dry{}, wet{}, refL{}, refR{};
    std::array<float,n> window{}, x{}, l{}, r{}, blend{}, sum{}, weight{};
    std::array<float,4096> renderL{}, renderR{}, gate{}, fallback{};
    std::array<Band,41> history{}; // 40 hops of playback history (~107 ms).
    Band previous{};
    int pos = 0, row = 0, startup = 0;
    float lastGate = 0, lastRescue = 0, amount = 0;
    bool first = true;
    State() {
        for (int i=0; i<n; ++i)
            window[i] = .5f-.5f*std::cos(juce::MathConstants<double>::twoPi*i/n);
    }
    void transform() {
        for (int i=0; i<n; ++i) {
            const int j = (pos+i)%n, k = (pos+4096-n+i)%4096;
            dry[i] = x[j]*window[i];
            wet[i] = l[j]*window[i];
            refL[i] = renderL[k]*window[i];
            refR[i] = renderR[k]*window[i];
        }
        const int center = (pos+4096-n/2)%4096;
        const float retained = energy(wet.data(),n)/(energy(dry.data(),n)+1.e-12f);
        const float extra = fallback[center]*std::clamp((.35f-retained)/.25f,0.f,1.f);
        const float protect = std::max(gate[center],extra);
        fft.performRealOnlyForwardTransform(dry.data(),true);
        fft.performRealOnlyForwardTransform(wet.data(),true);
        fft.performRealOnlyForwardTransform(refL.data(),true);
        fft.performRealOnlyForwardTransform(refR.data(),true);
        auto power = [](const Buffer& v,int i) {
            return (v[2*i]*v[2*i]+v[2*i+1]*v[2*i+1])/(.25f*n*n);
        };
        Band peak{};
        for (int i=0; i<bins; ++i)
            history[row][i] = .5f*(power(refL,i)+power(refR,i));
        row = (row+1)%history.size();
        for (const auto& past : history)
            for (int i=0; i<bins; ++i) peak[i] = std::max(peak[i],past[i]);
        for (int i=0; i<bins; ++i) {
            const float p = power(dry,i);
            const float background = (peak[std::max(i-1,0)]+peak[i]+peak[std::min(i+1,bins-1)])/3;
            const float keep = p/(p+.003f*background+1.e-14f);
            const float ratio = std::sqrt(power(wet,i))/(std::sqrt(p)+1.e-10f);
            const float gain = std::max(std::min(1.f,ratio),protect*keep*keep);
            const float smoothed = first ? gain : .5f*(gain+previous[i]);
            previous[i] = gain;
            dry[2*i] *= smoothed;
            dry[2*i+1] *= smoothed;
        }
        first = false;
        fft.performRealOnlyInverseTransform(dry.data());
        for (int i=0; i<n; ++i) {
            const int j = (pos+i)%n;
            sum[j] += dry[i]*window[i];
            weight[j] += window[i]*window[i];
        }
    }
};

Guided::Guided(int baseLatency) : state(std::make_unique<State>()) {
    state->startup = baseLatency;
    state->pos = 4096-baseLatency;
}
Guided::~Guided() = default;

void Guided::resetReference() {
    auto& s = *state;
    s.pickup.remaining = s.pickup.count = 0;
    s.pickup.quietHistory = s.pickup.hold = 0;
    s.pickup.recent = s.pickup.rescue = 0;
    s.fallback.fill(0);
    s.lastRescue = 0;
    s.gate.fill(0);
    s.lastGate = 0;
    s.renderL.fill(0);
    s.renderR.fill(0);
    for (auto& h : s.history) h.fill(0);
}

void Guided::reference(const Echo::Block& mic, const Echo::Block& left, const Echo::Block& right, int ahead) {
    auto& s = *state;
    if (s.startup > ahead) return;
    const float armed = s.pickup.next(mic,left,right) ? 1.f : 0.f;
    for (int i=0; i<block; ++i) {
        const int j = (s.pos+ahead+i)%4096;
        s.renderL[j] = left[i];
        s.renderR[j] = right[i];
        const int prev = (j+4096-block)%4096;
        s.fallback[prev] = std::lerp(s.lastRescue,s.pickup.rescue,float(i)/block);
        s.gate[prev] = std::lerp(s.lastGate,armed,float(i)/block);
    }
    s.lastGate = armed;
    s.lastRescue = s.pickup.rescue;
}

void Guided::process(float dry, float& left, float& right, float strength) {
    auto& s = *state;
    const int j = s.pos%n;
    const float result = s.weight[j] > 1.e-5f ? s.sum[j]/s.weight[j] : s.l[j];
    const float outL = std::lerp(s.l[j],result,s.blend[j]);
    const float outR = std::lerp(s.r[j],result,s.blend[j]);
    s.sum[j] = s.weight[j] = 0;
    s.x[j] = dry;
    s.l[j] = left;
    s.r[j] = right;
    s.amount += std::clamp(strength-s.amount,-.002f,.002f);
    s.blend[j] = s.amount;
    left = outL;
    right = outR;
    s.pos = (s.pos+1)%4096;
    if (s.startup>0) --s.startup;
    else if (s.pos%hop==0 && (!s.first || s.pos==n/2)) s.transform();
}
