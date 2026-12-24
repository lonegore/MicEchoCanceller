#pragma once
#include "Echo.h"
#include <juce_dsp/juce_dsp.h>
#include <span>

// Full-band estimate for protecting speech during playback. AEC3 remains the
// fallback while the acoustic path is unknown, drifting or nonlinear.
class SpeakerPath {
public:
    static constexpr int capacity = 4;
private:
    static constexpr int block = Echo::frame, size = 1024, bins = size/2+1;
    static constexpr int parts = 14; // 140 ms, including VAC monitoring delay.
    using Complex = std::complex<float>;
    using Spectrum = std::array<Complex,bins>;
    struct Channel {
        Echo::Block previous{};
        Spectrum history[parts]{}, filter[parts]{};
    };
    juce::dsp::FFT fft{10};
    std::array<float,2*size> work{};
    std::array<float,bins> power{};
    Spectrum estimate{}, error{};
    int head = 0, age = 0, channels = 0;
    float confidence = 0, floor = 1, drift = 0, coherence = 0, background = 0;
    float prediction = 0;
    int voiceHold = 0;
    Channel paths[capacity]{};
public:
    Echo::Block residual{};
    float speech = 0, match = 0, subtraction = 0;

    void reset() {
        for (int c=0; c<channels; ++c) {
            paths[c].previous.fill(0);
            for (auto& f : paths[c].filter) f.fill({});
        }
        age = channels = 0;
        confidence = speech = match = drift = coherence = background = 0;
        prediction = subtraction = 0;
        voiceHold = 0;
        floor = 1;
    }

    void analyse(const Echo::Block& mic, std::span<const Echo::Block> playback, bool onset) {
        if (playback.size() > capacity) playback = {};
        if (channels != int(playback.size())) reset();
        channels = int(playback.size());
        match = speech = 0;
        if (!channels) {
            residual.fill(0);
            return;
        }
        head = (head+1)%parts;
        age = std::min(age+1,parts);
        power.fill(1.e-6f);
        estimate.fill({});
        // Overlap-save. The final 480 samples have no circular wrap.
        for (int c=0; c<channels; ++c) {
            auto& ch = paths[c];
            std::fill_n(work.begin(),size-2*block,0.f);
            std::copy(ch.previous.begin(),ch.previous.end(),work.begin()+size-2*block);
            std::copy(playback[c].begin(),playback[c].end(),work.begin()+size-block);
            ch.previous = playback[c];
            fft.performRealOnlyForwardTransform(work.data(),true);
            for (int k=0; k<bins; ++k) ch.history[head][k] = {work[2*k],work[2*k+1]};
            for (int p=0; p<age; ++p) {
                const auto& x = ch.history[(head+parts-p)%parts];
                for (int k=0; k<bins; ++k) {
                    estimate[k] += x[k]*ch.filter[p][k];
                    power[k] += std::norm(x[k]);
                }
            }
        }
        inverse(estimate);
        float micPower = 0, echoPower = 0, errorPower = 0, cross = 0;
        for (int i=0; i<block; ++i) {
            const auto y = work[size-block+i];
            residual[i] = mic[i]-y;
            micPower += mic[i]*mic[i];
            echoPower += y*y;
            errorPower += residual[i]*residual[i];
            cross += y*mic[i];
        }
        if (!std::isfinite(errorPower) || errorPower > 4*block) {
            reset();
            return;
        }
        const float ratio = errorPower/(echoPower+1.e-10f);
        const float correlation = cross/std::sqrt(echoPower*micPower+1.e-20f);
        // A quiet loudspeaker may never dominate the room noise. Validate
        // its estimate during pauses, then freeze it across the first syllable.
        subtraction = errorPower < 1.25f*micPower ? prediction : 0.f;
        if (!onset && echoPower>1.e-8f)
            prediction += .08f*(std::clamp(cross/echoPower,0.f,1.f)-prediction);
        // A distant speaker can be only slightly louder than the room noise.
        // Track the quiet mic level only while a matching echo is present.
        coherence += .06f*(correlation-coherence);
        if (coherence>.2f && micPower>1.e-9f) {
            if (background==0) background=micPower;
            background += (micPower < background ? .06f : .012f)*
                          (std::min(micPower,2.f*background)-background);
        }
        if (background>0 && micPower>4*background) voiceHold = 12;
        else if (voiceHold) --voiceHold;
        // A USB mic and the playback device can advance at different rates.
        // Measure the error along the time derivative of the echo estimate.
        // During double-talk keep the last rate, without learning the voice.
        float shift = drift;
        if (correlation > .78f && echoPower > 1.e-7f) {
            float slope = 0, powerSlope = 0;
            for (int i=1; i<block-1; ++i) {
                const int t = size-block+i;
                const float d = (work[t-1]-work[t+1])*.5f;
                slope += residual[i]*d;
                powerSlope += d*d;
            }
            if (powerSlope>echoPower*.002f) {
                const float offset = std::clamp(slope/powerSlope,-.2f,.2f);
                drift = std::clamp(drift+.025f*offset,-.1f,.1f);
                shift = drift+.55f*offset;
            }
        }
        if (std::abs(shift)>.0001f) align(shift);
        // Validate on new samples before adapting. Never restore an unverified
        // prediction into a quiet or unrelated microphone.
        const bool reliable = echoPower > 1.e-8f && correlation > .85f && ratio < .3f;
        match = reliable ? std::clamp(1.f-4.f*ratio,0.f,1.f) : 0.f;
        if (!voiceHold && background>0 && micPower<block*2.e-6f) {
            const float quiet = std::clamp(3.f-micPower/background,0.f,1.f);
            match = std::max(match,quiet*std::clamp((coherence-.15f)*5.f,0.f,1.f));
        }
        if (reliable) {
            confidence += .12f*(1.f-confidence);
            floor += (ratio < floor ? .2f : .002f)*(ratio-floor);
        } else confidence *= .985f;
        const bool talking = confidence > .45f && ratio > std::max(.004f,4.f*floor);
        const bool dominant = micPower > 16.f*echoPower && micPower > 1.e-6f;
        if (talking && micPower > 1.e-7f && std::abs(correlation) < .998f &&
            (dominant || (errorPower < micPower && correlation > .15f))) {
            // A volume step also raises the prediction error, but stays
            // parallel to the speaker signal. Protect only independent energy.
            const float independent = micPower*(1.f-correlation*correlation);
            speech = std::clamp((independent/(echoPower*std::max(.001f,floor)+1.e-10f)-4.f)*.25f,0.f,1.f);
        }
        // A reflection moving across a 10 ms partition can resemble speech.
        // Keep tracking slowly while the prediction still explains the mic.
        if ((onset && prediction>.45f && correlation<.5f) ||
            (talking && !reliable && correlation < .998f) || micPower < 1.e-10f) return;
        const float rate = talking && correlation < .998f ? .18f : .75f;
        // Normalised block LMS, with one partition projected onto its causal
        // impulse response per callback to bound the work on the audio thread.
        std::fill_n(work.begin(),size-block,0.f);
        std::copy(residual.begin(),residual.end(),work.begin()+size-block);
        fft.performRealOnlyForwardTransform(work.data(),true);
        for (int k=0; k<bins; ++k)
            error[k] = Complex(work[2*k],work[2*k+1])*(rate/power[k]);
        for (int c=0; c<channels; ++c) {
            auto& ch = paths[c];
            for (int p=0; p<age; ++p) {
                const auto& x = ch.history[(head+parts-p)%parts];
                for (int k=0; k<bins; ++k)
                    ch.filter[p][k] += std::conj(x[k])*error[k];
            }
            auto& h = ch.filter[head];
            inverse(h);
            std::fill(work.begin()+block,work.begin()+size,0.f);
            fft.performRealOnlyForwardTransform(work.data(),true);
            for (int k=0; k<bins; ++k) h[k] = {work[2*k],work[2*k+1]};
        }
    }
private:
    void align(float shift) {
        const auto rotation = std::polar(1.f,-juce::MathConstants<float>::twoPi*shift/size);
        Spectrum phase;
        phase[0] = phase[bins-1] = {1,0};
        for (int k=1; k<bins-1; ++k) phase[k] = phase[k-1]*rotation;
        for (int c=0; c<channels; ++c)
            for (auto& h : paths[c].filter)
                for (int k=1; k<bins-1; ++k) h[k] *= phase[k];
    }

    void inverse(const Spectrum& spectrum) {
        for (int k=0; k<bins; ++k) {
            work[2*k] = spectrum[k].real();
            work[2*k+1] = spectrum[k].imag();
        }
        fft.performRealOnlyInverseTransform(work.data());
    }
};
