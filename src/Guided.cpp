#include "Guided.h"
#include "SpeakerPath.h"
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

float detail(const Echo::Block& x) {
    float sum=0;
    for (int i=1; i<block; ++i) {
        const float delta=x[i]-x[i-1];
        sum+=delta*delta;
    }
    return sum/block;
}

// Below the room noise the adaptive filter may never get a reliable match
// in one 10 ms block. Look for a recurring delay over longer windows at 6 kHz.
struct QuietReturn {
    static constexpr int stride = 8, window = 8*block/stride, history = 14*block/stride;
    std::array<float,window> mic{};
    std::array<float,window+history> speaker{};
    int pos = 0, lastDelay = -history, confirmed = 0, hold = 0, lockedDelay = 0;
    float previousMic = 0, previousSpeaker = 0, recent = 0;
    float threshold = 0, recentDetail = 0;
    int independent = 0;

    void compare() {
        const float input = energy(mic.data(),window);
        float best = 0;
        int delay = -history;
        // Adjacent lags share all but two samples of reference power.
        float power = energy(speaker.data(),window);
        for (int j=0; j<=history; ++j) {
            if (j) power += speaker[j+window-1]*speaker[j+window-1]-speaker[j-1]*speaker[j-1];
            if (power < window*1.e-7f) continue;
            float cross = 0;
            for (int i=0; i<window; ++i) cross += mic[i]*speaker[j+i];
            const float score = cross*cross/(input*power+1.e-20f);
            if (score>best) { best=score; delay=history-j; }
        }
        // Require repeatable timing (2 ms tolerance, 15 ms for strong
        // reflections). Brief pauses in the video should not reset the path.
        const int change = std::abs(delay-lastDelay);
        if (best>.04f && (change<=12 || (best>.16f && change<=90))) {
            confirmed=150;
            lockedDelay=delay;
        }
        lastDelay = best>.04f ? delay : -history;
        if (confirmed || best>.09f) independent=0;
        else if (energy(speaker.data()+history,window)>window*1.e-7f)
            independent=std::min(30,independent+1);
        else if (recent<1.e-7f) independent=0;
        std::copy(speaker.begin()+window,speaker.end(),speaker.begin());
        pos=0;
    }

    // Even in the lead-in or tail of a word, a block that closely follows
    // the known speaker delay should not be restored as unprocessed speech.
    float blockMatch() const {
        constexpr int length = block/stride;
        const auto* x = mic.data()+pos-length;
        const float input = energy(x,length);
        float score = 0;
        for (int d=std::max(0,lockedDelay-4); d<=std::min(history,lockedDelay+4); ++d) {
            const auto* y = speaker.data()+history+pos-length-d;
            const float power = energy(y,length);
            if (power<length*1.e-7f || input>.015f*power) continue;
            float cross = 0;
            for (int i=0; i<length; ++i) cross += x[i]*y[i];
            score=std::max(score,cross*cross/(input*power+1.e-20f));
        }
        return std::clamp((score-.18f)*6.f,0.f,1.f);
    }

    float match = 0;
    float next(const Echo::Block& x, const Echo::Block& a, const Echo::Block& b, float local, float playback) {
        for (int i=0; i<block; i+=stride) {
            float m=0, p=0;
            for (int k=i; k<i+stride; ++k) {
                m+=x[k]/stride;
                p+=(a[k]+b[k])/(2*stride);
            }
            mic[pos]=m-.75f*previousMic;
            speaker[history+pos]=p-.75f*previousSpeaker;
            previousMic=m;
            previousSpeaker=p;
            ++pos;
        }
        match = confirmed ? blockMatch() : 0.f;
        if (pos==window) compare();
        // Track the playback envelope across the acoustic delay and reflections.
        recent = std::max(playback,.92f*recent);
        recentDetail = std::max({detail(a),detail(b),.92f*recentDetail});
        if (!confirmed) { threshold=0; hold=0; return 0; }
        --confirmed;
        // A loud cut in playback also raises the expected mic level. Keep
        // a short tail for genuine speech, not for the loudspeaker itself.
        threshold=std::clamp(.012f*recent,1.1e-6f,3.e-5f);
        if (local>threshold*1.35f) hold=10;
        else if (hold) --hold;
        return hold ? 0.f : std::clamp(4.f-3.f*local/threshold,0.f,1.f);
    }
};

// Protect weak syllables while the room filter is still learning.
struct Pickup {
    int count = 0, remaining = 0, quietHistory = 0, hold = 0;
    float micSum = 0, renderSum = 0;
    float ceiling = 0, recent = 0, rescue = 0, background = 0;
    bool next(float local, float playback, float match) {
        if (count==20) {
            const float m = micSum/count, p = renderSum/count;
            count = 0;
            micSum = renderSum = 0;
            if (m < std::min(2.e-6f,.0025f*p) && p>1.e-6f) {
                remaining = 500;
                quietHistory = p < 2.5e-5f ? 500 : 0;
                ceiling = std::min(.0063f,10*p);
                background = m;
            }
        }
        ++count;
        renderSum += playback;
        micSum += local;
        if (playback > ceiling || match > .5f) remaining = 0;

        // Keep weak syllables for up to 120 ms after speech, only on a quiet background.
        recent = std::max(.85f*recent,playback);
        if (recent > .00025f) quietHistory = 0;
        if (quietHistory && match < .5f) {
            --quietHistory;
            if (local > std::max(4.e-6f,.2f*recent)) hold = 12;
            else if (hold) --hold;
            const float onset = std::clamp(local/std::max(7.e-7f,.065f*recent)-1.f,0.f,1.f);
            const float tail = std::clamp(local/std::max(1.e-7f,.004f*recent)-1.f,0.f,1.f);
            rescue = std::max(onset,std::min(1.f,hold/2.f)*tail);
        } else {
            hold = 0;
            rescue = 0;
        }
        if (!remaining) return false;
        --remaining;
        // A quiet loudspeaker alone must not open the dry speech path.
        return local > std::max(5.f*background,.004f*recent);
    }
};
}

struct Guided::State {
    static_assert(SpeakerPath::capacity==Guided::separateInputs);
    SpeakerPath path;
    QuietReturn quiet;
    std::array<float,4096> recovered{}, protection{}, matched{}, pause{};
    float voiceMix = 0, attenuation = 1;
    int release = 0;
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
    // Work back from the vowel in 2.5 ms steps. Stop at the first return
    // to the room floor instead of replaying the entire look-ahead buffer.
    void protectLead(int ahead) {
        constexpr int step=block/4;
        const int end=pos+ahead+block;
        for (int i=0; i+step<=ahead+n+block; i+=step) {
            const int start=end-i-step;
            float high=0, power=0, match=0;
            for (int k=0; k<step; ++k) {
                const int j=(start+k+4096)%4096;
                const float v=recovered[j];
                const float d=v-recovered[(j+4095)%4096];
                high+=d*d;
                power+=v*v;
                match+=matched[j];
            }
            if (quiet.confirmed && high<step*6.e-8f && power<step*1.e-6f) break;
            const float keep=1.f-.4f*match/step;
            for (int k=0; k<step; ++k) {
                const int j=(start+k+4096)%4096;
                protection[j]=std::max(protection[j],keep);
                pause[j]=0;
            }
        }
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
    s.path.reset();
    s.quiet = {};
    s.protection.fill(0);
    s.matched.fill(0);
    s.voiceMix = 0;
    s.pause.fill(0);
    s.release = 0;
    s.attenuation = 1;
    s.pickup = {};
    s.fallback.fill(0);
    s.lastRescue = 0;
    s.gate.fill(0);
    s.lastGate = 0;
    s.renderL.fill(0);
    s.renderR.fill(0);
    for (auto& h : s.history) h.fill(0);
}

void Guided::reference(const Echo::Block& mic, const Echo::Block& left, const Echo::Block& right, int ahead,
                       std::span<const Echo::Block> playback, const Echo::Block* latest) {
    auto& s = *state;
    if (s.startup > ahead) return;
    const float local = energy(mic.data(),block)/block;
    const float render = std::max(energy(left.data(),block),energy(right.data(),block))/block;
    const float quiet = s.quiet.next(mic,left,right,local,render);
    // The newest mic block cues the backwards search. Check the aligned
    // signal independently so a vowel cannot open a preceding pause.
    const float latestPower = latest ? energy(latest->data(),block)/block : 0.f;
    // First differences distinguish a close consonant from a simultaneous
    // bass transient, even when their full-band powers are comparable.
    const float latestDetail = latest ? detail(*latest) : 0.f;
    const bool consonant = latestDetail>std::max(2.e-6f,.01f*s.quiet.recentDetail);
    const bool near = consonant || latestPower>std::max(5.e-6f,s.quiet.threshold*1.35f);
    const bool onset = near && !s.release && ((consonant && latestDetail>4*detail(mic)) ||
                                           (latestPower>4*local && latestPower>.02f*s.quiet.recent));
    if (near) s.release=5*block;
    s.path.analyse(mic,playback,s.release>0 && s.quiet.confirmed);
    const bool speech = s.path.speech>.5f && local>2.e-6f &&
                        energy(s.path.residual.data(),block)>block*1.e-6f;
    const float armed = s.pickup.next(local,render,s.path.match) ? 1.f : 0.f;
    // Let quiet independent speech through after 2.4 s without evidence
    // of speaker pickup, e.g. when listening on headphones.
    const float independent = s.quiet.independent==30 && s.path.match==0
        ? .55f*std::clamp(local/5.e-8f-1.f,0.f,1.f) : 0.f;
    // A held match may outlive the mic signal. Do not recover the filter's
    // prediction into a silent lead-in when the mic is unmuted.
    const float subtract = s.path.speech>0 ||
        (s.path.match>.5f && energy(s.path.residual.data(),block)<local*block)
        ? 1.f : s.quiet.confirmed ? s.path.subtraction : 0.f;
    for (int i=0; i<block; ++i) {
        const int j = (s.pos+ahead+i)%4096;
        s.recovered[j] = std::clamp(std::lerp(mic[i],s.path.residual[i],subtract),-1.f,1.f);
        // The adaptive residual has already had the predicted echo removed.
        // Block matches should only veto a fallback to raw microphone audio.
        s.protection[j] = std::max(independent*(1.f-s.quiet.match),s.path.speech);
        s.matched[j] = std::max(s.path.match,s.quiet.match);
        s.pause[j] = speech ? 0.f : quiet;
        s.renderL[j] = left[i];
        s.renderR[j] = right[i];
        const int prev = (j+4096-block)%4096;
        s.fallback[prev] = std::lerp(s.lastRescue,s.pickup.rescue,float(i)/block);
        s.gate[prev] = std::lerp(s.lastGate,armed,float(i)/block);
    }
    if (onset) s.protectLead(ahead);
    s.lastGate = armed;
    s.lastRescue = s.pickup.rescue;
}

void Guided::process(float dry, float& left, float& right, float strength) {
    auto& s = *state;
    const int j = s.pos%n;
    const float result = s.weight[j] > 1.e-5f ? s.sum[j]/s.weight[j] : s.l[j];
    const int sample = (s.pos+4096-n)%4096;
    const float pause = s.pause[sample];
    if (s.release) --s.release;
    s.voiceMix += std::clamp(s.protection[sample]*(1.f-pause)-s.voiceMix,-.01f,.025f);
    s.attenuation += std::clamp(1.f-std::max(.93f*s.matched[sample],.996f*pause)-s.attenuation,-.002f,.025f);
    const float protectedVoice = std::lerp(result*s.attenuation,s.recovered[sample],s.voiceMix);
    const float outL = std::lerp(s.l[j],protectedVoice,s.blend[j]);
    const float outR = std::lerp(s.r[j],protectedVoice,s.blend[j]);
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
