#include <cstdio>
#include "Stream.h"
#include "Recovery.h"
#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

static bool checkStream() {
    static_assert(Stream::latency == 2400);
    Stream stream;
    Reference cable;
    std::array<float, 256> left{}, right{};
    left[0] = .25f;
    right[0] = -.12f;
    for (int n = 0; n < 20; ++n) {
        stream.process({}, left.data(), right.data(), 256);
        for (int i = 0; i < 256; ++i) {
            bool impulse = n*256 + i == Stream::latency;
            if (left[i] != (impulse ? .25f : 0.f) || right[i] != (impulse ? -.12f : 0.f)) return false;
        }
        left.fill(0);
        right.fill(0);
    }

    // Independent 10 ms render callbacks, 256-sample host callbacks.
    std::mt19937 rng(43);
    std::uniform_real_distribution<float> noise(-.3f,.3f);
    std::vector<float> signal(48000 * 12);
    float last = 0;
    for (auto& sample : signal) sample = last = .8f*last + .2f*noise(rng);
    double before = 0, after = 0;
    int sent = 0;
    for (int t = 0; t+256 <= int(signal.size()); t+=256) {
        while (sent+480 <= t+256) {
            cable.push(signal.data()+sent, signal.data()+sent, 480);
            sent += 480;
        }
        for (int i = 0; i < 256; ++i) {
            left[i] = t+i >= 2400 ? signal[t+i-2400] * .4f : 0.f;
            if (t > 480000) before += left[i]*left[i];
        }
        Reference* inputs[]{&cable};
        stream.process(inputs, left.data(), nullptr, 256);
        if (t > 480000) for (float v : left) after += v*v;
    }
    std::printf("Stream echo reduction: %.1f dB\n", 10*std::log10(before/after));
    return stream.active && after < before*.1;
}

static bool checkDual(bool loopback) {
    Stream stream;
    Reference first, second;
    std::mt19937 rng(37);
    std::uniform_real_distribution<float> noise(-.12f, .12f);
    Echo::Block a{}, b{}, mic{};
    std::vector<float> x(48000*16), y(x.size());
    double before[2]{}, after[2]{};
    for (int n=0; n<1600; ++n) {
        const int phase = n < 1200 ? 0 : 1;
        for (int i=0; i<Echo::frame; ++i) {
            const int t = n*Echo::frame+i;
            a[i] = x[t] = phase ? 0.f : noise(rng);
            b[i] = y[t] = noise(rng);
            const int d = loopback ? 200 : 2400;
            mic[i] = t > d+70 ? .32f*x[t-d] + .23f*y[t-d-70] : 0.f;
            if (n >= 1000 && (n<1200 || n>=1400)) before[phase] += mic[i]*mic[i];
        }
        first.push(a.data(), loopback ? b.data() : a.data(), Echo::frame, loopback);
        if (!loopback) second.push(b.data(), b.data(), Echo::frame);
        Reference* inputs[]{&first, &second};
        stream.process({inputs, loopback ? 1u : 2u}, mic.data(), nullptr, Echo::frame, {100,100,0}, loopback);
        if (n >= 1000 && (n<1200 || n>=1400))
            for (float v : mic) after[phase] += v*v;
    }
    std::printf("%s: simultaneous %.1f dB; second alone %.1f dB\n", loopback ? "Loopback" : "Two VACs",
                10*std::log10(before[0]/after[0]), 10*std::log10(before[1]/after[1]));
    return stream.active && after[0] < .1*before[0] && after[1] < .1*before[1];
}

static bool checkMany() {
    Stream stream;
    std::array<Reference, 5> queues;
    Reference* inputs[5];
    Echo::Block mic{}, block{};
    for (int i=0; i<5; ++i) inputs[i]=&queues[i];
    for (int n=0; n<8; ++n) {
        for (int i=0; i<5; ++i) {
            block.fill(i==4 ? .6f : 0.f);
            queues[i].push(block.data(), block.data(), Echo::frame);
        }
        stream.process(inputs, mic.data(), nullptr, Echo::frame);
    }
    return stream.active && std::abs(stream.level-.2f)<1.e-6f;
}

static bool checkGuided(bool jump) {
    Stream stream;
    Reference system;
    std::mt19937 rng(114);
    std::uniform_real_distribution<float> noise(-1.f,1.f);
    Echo::Block ref{}, mic{};
    std::vector<float> playback(48000*12), originalMic(playback.size());
    double before = 0, after = 0, voice = 0, error = 0;
    for (int n=0; n<1200; ++n) {
        for (int i=0; i<480; ++i) {
            const int t = n*480+i;
            playback[t] = ref[i] = noise(rng)*(!jump || n < 400 ? .05f : .25f);
            float v = t >= 2400 ? playback[t-2400]*(n < 405 ? .015f : .25f) : 0;
            if ((n>=100 && n<300) || (n>=380 && n<440)) v += .02f*noise(rng);
            originalMic[t] = mic[i] = v;
            if (n>=1000) before += v*v;
        }
        system.push(ref.data(),ref.data(),480,true);
        Reference* inputs[]{&system};
        stream.process(inputs,mic.data(),nullptr,480,{100,100,0},true);
        if (n>=110 && n<300) {
            for (int i=0; i<480; ++i) {
                const float v = originalMic[n*480+i-Stream::latency];
                error += (mic[i]-v)*(mic[i]-v);
                voice += v*v;
            }
        }
        if (n>=1000) for (float v : mic) after += v*v;
    }
    std::printf("Guided %s: speech error %.1f dB; louder echo reduction %.1f dB\n",
                jump ? "volume" : "path",10*std::log10(error/voice),10*std::log10(before/after));
    return error < voice*.1 && after < before*.01;
}

static bool checkQuietSyllable() {
    // Simulate WebRTC muting a whole phrase when quiet playback gets louder.
    Guided guided(480);
    Echo::Block mic{}, ref{}, delayed{};
    double quiet = 0, after = 0;
    for (int n=0; n<56; ++n) {
        ref.fill(n<25 ? .002f : .008f);
        const float amplitude = n<25 ? 0.f : n<30 ? .01f : .001f;
        for (int i=0; i<480; ++i)
            mic[i] = amplitude * std::sin(i*.15707963f);
        guided.reference(mic,ref,ref,480);
        for (int i=0; i<480; ++i) {
            float left = 0, right = 0;
            guided.process(delayed[i],left,right,1);
            if (n>=34 && n<39) quiet += left*left;
            if (n>=49 && n<54) after += left*left;
        }
        delayed = mic;
    }
    return quiet > .0008 && after < .00001;
}

static bool checkPauses() {
    PauseGain pause;
    Spectrum65 mic{}, echo{}, noise{};
    mic[3] = echo[3] = 100.f;
    for (int i = 0; i < 30; ++i) {
        if (pause.next(1.f, mic, {}, noise).second != 1.f) return false;
        if (pause.next(0.f, mic, echo, noise).second != 1.f) return false;
    }
    for (int i = 0; i < 30; ++i) {
        auto [start, end] = pause.next(1.f, mic, echo, noise);
        if (end > start || start - end > .081f || end < .25f) return false;
    }
    mic[22] = 100.f; // Local onset over the same echo.
    auto [start, end] = pause.next(1.f, mic, echo, noise);
    if (start != .25f || end != 1.f) return false;
    for (int i = 0; i < 12; ++i)
        if (pause.next(1.f, echo, echo, noise).second != 1.f) return false;
    return true;
}

static bool checkOnset() {
    SpeechOnset onset;
    Spectrum65 mic{}, prediction{}, fallback{};
    mic[2] = prediction[2] = 1000.f;
    fallback[2] = 1.e7f;
    for (int i = 0; i < 130; ++i)
        onset.protect(1.f, 100000.f, mic, prediction, {}, fallback);
    if (fallback[2] != 1.e7f) return false;
    // A louder passage in the music alone must not trigger protection.
    mic[2] *= 20;
    onset.protect(1.f, 2000000.f, mic, prediction, {}, fallback);
    if (fallback[2] != 1.e7f) return false;
    for (int i = 0; i < 100; ++i)
        onset.protect(1.f, 100000.f, prediction, prediction, {}, fallback);
    onset.protect(1.f, 100000.f, mic, prediction, {}, fallback);
    if (fallback[2] > 2000.f || fallback[3] != 0.f) return false;
    fallback[2] = 1.e7f;
    onset.protect(0.f, 100000.f, mic, prediction, {}, fallback);
    return fallback[2] == 1.e7f;
}

static bool checkRecovery() {
    Spectrum65 input{}, echo{}, noise{}, gain{};
    echo.fill(5.f);
    input.fill(4.f);
    if (recoverSpeech(1.f, true, input, echo, noise, gain, echo) != Spectrum65{} || gain != Spectrum65{}) return false;
    input[33] = 100.f;
    echo[3] = 500.f;
    recoverSpeech(1.f, true, input, echo, noise, gain, echo);
    if (gain != Spectrum65{}) return false;
    echo.fill(2.f);
    echo[3] = 90.f;
    recoverSpeech(1.f, true, input, echo, noise, gain, echo);
    if (gain[33] != 1.f || gain[3] != 0.f) return false;
    echo.fill(5.f);
    input.fill(100.f);
    input[40] = 2.f;
    auto upper = recoverSpeech(1.f, true, input, echo, noise, gain, echo);
    if (gain[40] != 0.f || gain[39] != 1.f || upper[40] != 1.f) return false;
    gain.fill(0.f);
    echo[2] = 1.e6f;
    input[33] = 1.e4f;
    recoverSpeech(1.f, false, input, echo, noise, gain, echo);
    return gain[33] == 1.f && gain[2] == 0.f;
}

static int checkRoom(int suppression) {
    Echo echo, tuned, clean, priority;
    Echo::Block ref{}, mic{};
    std::mt19937 rng(123);
    std::uniform_real_distribution<float> noise(-.5f,.5f);
    std::vector<float> playback(48000 * 16);
    double before = 0, after = 0, near = 0, both = 0;
    double switched = 0, originalError = 0, tunedError = 0;
    double protectedError = 0, protectedEcho = 0;
    float farSample = 0, closeSample = 0, peak = 0;
    int latency = -1;
    for (int n = 0; n < 1600; ++n) {
        Echo::Block local{};
        for (int i = 0; i < Echo::frame; ++i) {
            const int t = n * Echo::frame + i;
            farSample = .85f * farSample + .15f * noise(rng);
            closeSample = .9f * closeSample + .1f * noise(rng);
            ref[i] = playback[t] = n >= 100 ? farSample : 0.f;
            mic[i] = t == 4800 ? .5f : 0.f;
            if (t > 5000)
                mic[i] += .35f * playback[t - 2880] - .12f * playback[t - 3631] + .07f * playback[t - 4654];
            if (n >= 1000 && n < 1200) before += mic[i]*mic[i];
            if (n >= 1200) {
                local[i] = closeSample;
                mic[i] += closeSample;
            }
            if (n >= 1300) near += closeSample*closeSample;
        }
        auto modified = mic;
        auto protectedMic = mic;
        priority.process(ref, protectedMic, {100, 100, suppression});
        Tuning setting = n < 1000 ? original : n < 1050 ? voicePriority :
                         n < 1100 ? Tuning{0,100,100} : n < 1150 ? Tuning{100,0,0} : balanced;
        tuned.process(ref, modified, setting);
        echo.process(ref, mic);
        clean.process({}, local);
        if (n < 1000 && modified != mic) return 1;
        for (int i = 0; i < Echo::frame; ++i) {
            if (!std::isfinite(mic[i])) return 1;
            if (n < 100 && std::abs(mic[i]) > peak) {
                peak = std::abs(mic[i]);
                latency = n * Echo::frame + i - 4800;
            }
            if (n >= 1000 && n < 1200) after += mic[i]*mic[i];
            if (n >= 1000 && n < 1200) switched += modified[i]*modified[i];
            if (n >= 1000 && n < 1200) protectedEcho += protectedMic[i]*protectedMic[i];
            if (n >= 1300) {
                originalError += std::pow(mic[i]-local[i], 2);
                tunedError += std::pow(modified[i]-local[i], 2);
                protectedError += std::pow(protectedMic[i]-local[i], 2);
            }
            if (n >= 1300) both += mic[i]*mic[i];
        }
    }
    std::printf("AEC peak delay %d samples; echo reduction %.1f dB; double-talk output vs near %.1f dB\n",
                latency, 10*std::log10(before/after), 10*std::log10(both/near));
    std::printf("While switching: %.1f dB echo reduction; Balanced vs Original target error improvement: %.1f dB\n",
                10*std::log10(before/switched), 10*std::log10(originalError/tunedError));
    std::printf("100/100/%d: %.1f dB echo reduction; error improvement vs Balanced: %.1f dB\n",
                suppression, 10*std::log10(before/protectedEcho), 10*std::log10(tunedError/protectedError));
    return latency + 3*Echo::frame != Stream::baseLatency || after > before*.1 || both < near*.25 || both > near*2
        || !(protectedEcho < before*.01 && protectedError < tunedError)
        || !(switched < before*.01 && tunedError < originalError*.95);
}

int main() {
    return !checkGuided(true) || !checkGuided(false) || !checkQuietSyllable()
        || !checkOnset() || !checkPauses() || !checkRecovery() || !checkStream()
        || !checkDual(false) || !checkDual(true) || !checkMany() || checkRoom(0) || checkRoom(25);
}
