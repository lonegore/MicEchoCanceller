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
    right[1] = std::numeric_limits<float>::quiet_NaN();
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

static bool checkPauseAndResume() {
    Reference queue;
    Echo::Block tone{}, silence{}, l{}, r{};
    tone.fill(.125f);
    queue.push(silence.data(),silence.data(),480,true);
    queue.push(tone.data(),silence.data(),480,true);
    if (!queue.pull(l,&r) || !queue.pull(l,&r) || l!=tone || r!=silence) return false;
    queue.push(tone.data(),tone.data(),240,true);
    for (int i=0; i<10; ++i)
        if (queue.pull(l,&r) || l!=silence || r!=silence) return false;
    for (int i=0; i<2; ++i) queue.push(silence.data(),silence.data(),480,true);
    if (!queue.pull(l,&r) || l!=silence || r!=silence) return false;
    queue.clear();
    Stream stream;
    Reference* source[]{&queue};
    for (int i=0; i<3; ++i) queue.push(tone.data(),tone.data(),480);
    for (int i=0; i<6; ++i) stream.process(source,l.data(),nullptr,480);
    if (!stream.active) return false;
    for (int i=0; i<50; ++i) queue.push(tone.data(),tone.data(),480);
    stream.process(source,l.data(),nullptr,480);
    if (stream.active || stream.level!=0) return false;
    for (int i=0; i<3; ++i) queue.push(tone.data(),tone.data(),480);
    stream.process(source,l.data(),nullptr,480);
    if (!stream.active) return false;
    queue.interrupt();
    stream.process(source,l.data(),nullptr,480);
    return !stream.active && stream.level==0;
}

static bool checkQuietEcho(int hostBlock, int cableMask=0) {
    // Same 48 kHz reference and room, independent host and playback callbacks.
    Stream stream;
    Reference inputs[3];
    Reference* sources[]{inputs,inputs+1,inputs+2};
    const bool system = cableMask==0;
    const int count = system ? 1 : 3;
    const int delay = system ? 1536 : 2400;
    std::mt19937 rng(801);
    std::uniform_real_distribution<float> sample(-.03f,.03f);
    std::vector<float> playback[3], mic(48000*10);
    int sent = 0;
    double before = 0, after = 0;
    for (int j=0; j<count; ++j) {
        playback[j].resize(mic.size());
        for (int t=0; t<int(mic.size()); ++t) {
            playback[j][t] = sample(rng)*(system || (cableMask & (1<<j)));
            if (t>=delay) mic[t] += .04f*playback[j][t-delay];
        }
    }
    for (int t=384000; t<int(mic.size()); ++t) before += mic[t]*mic[t];
    for (int t=0; t<int(mic.size()); t+=hostBlock) {
        const int frames = std::min(hostBlock,int(mic.size())-t);
        while (sent+480<=t+frames) {
            for (int j=0; j<count; ++j)
                inputs[j].push(playback[j].data()+sent,playback[j].data()+sent,480,system);
            sent+=480;
        }
        stream.process({sources,size_t(count)},mic.data()+t,nullptr,frames,{100,100,0},system);
    }
    for (int t=384000; t<int(mic.size()); ++t) after += mic[t]*mic[t];
    std::printf("Quiet echo, host %d, VAC mask %d: %.1f dB reduction\n",hostBlock,cableMask,10*std::log10(before/after));
    return after < before*.01;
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

// A quiet speaker with reflections, and intermittent independent local sound.
// Compare against the known local component, including the first 30 ms of each burst.
static bool checkOverlap(float pickup, bool cables, bool drift=false, bool quietRoom=false) {
    std::mt19937 rng(8166);
    std::uniform_real_distribution<float> noise(-1.f,1.f);
    Stream stream;
    Reference refs[3];
    Reference* inputs[]{refs,refs+1,refs+2};
    const int count = cables ? 3 : 1;
    constexpr int frames = Echo::frame;
    std::vector<float> speaker(1400*frames), local(speaker.size());
    float far[3]{}, close = 0;
    double echo = 0, residue = 0, voice = 0, error = 0, onset = 0, onsetOut = 0;
    for (int n=0; n<1400; ++n) {
        Echo::Block playback[3]{}, mic{};
        for (int i=0; i<frames; ++i) {
            const int t = n*frames+i;
            for (int c=0; c<count; ++c) {
                far[c] = .86f*far[c] + .14f*noise(rng);
                playback[c][i] = (quietRoom ? .043f : .22f)*far[c];
                speaker[t] += playback[c][i] * (1.f-.25f*c);
            }
            close = .82f*close + .18f*noise(rng);
            if (n>=600 && n<1200 && n%50<31)
                local[t] = close*(n%50<3 || n%50>24 ? .019f : .07f);
            // Independent device clocks and background noise at the mic.
            const double shifted = t - (quietRoom ? 2688 : cables ? 2571 : 1167) - (drift ? t*.00004 : 0.);
            const int q = int(shifted);
            const auto heard = [&](int delay) {
                return std::lerp(speaker[q-delay],speaker[q-delay+1],float(shifted-q));
            };
            const float gain = n<1200 ? pickup : n<1300 ? 2*pickup : 0.f;
            const float returned = q<1211 ? 0.f : gain*(heard(0) + .45f*heard(267) - .27f*heard(1211));
            mic[i] = local[t]+returned;
            if (drift && n<1300) mic[i] += .00025f*noise(rng);
            if (n>=400 && n<590) echo += returned*returned;
        }
        for (int c=0; c<count; ++c)
            refs[c].push(playback[c].data(),playback[c].data(),frames,!cables);
        stream.process({inputs,size_t(count)},mic.data(),nullptr,frames,{100,100,0},!cables);
        for (int i=0; i<frames; ++i) {
            const int t = n*frames+i-Stream::latency;
            if (t<0) continue;
            const int original = t/frames;
            // Changing the volume is not local speech. A muted microphone
            // must never become a second source of playback.
            if (!std::isfinite(mic[i]) || (original>1310 && std::abs(mic[i])>1.e-6f)) return false;
            if (original>=400 && original<590) residue += mic[i]*mic[i];
            if (original>=600 && original<1200 && original%50<31) {
                voice += local[t]*local[t];
                error += (mic[i]-local[t])*(mic[i]-local[t]);
                if (original%50<3) {
                    onset += local[t]*local[t];
                    onsetOut += mic[i]*local[t];
                }
            }
        }
    }
    std::printf("%s%s pickup %.3f: attenuation %.1f dB; speech error %.1f dB; onset %.1f%%\n",
        cables?"VAC":"System",drift?" 40 ppm":"",pickup,10*std::log10((echo+1.e-16)/(residue+1.e-16)),
        10*std::log10(error/voice),100*onsetOut/onset);
    return (pickup==0.f ? residue==0 : residue<echo*(quietRoom ? .1 : .002)) &&
           error<voice*.025 && onsetOut>.8*onset && onsetOut<1.1*onset;
}

// A quiet video, mic noise comparable to the acoustic return, and independent
// USB timing. Measure the component of the result aligned with the loudspeaker.
static bool checkVideo(float pickup, bool bursts=false, int wordOffset=0) {
    const bool headphones = pickup==0;
    Stream stream;
    Reference system;
    Reference* sources[]{&system};
    std::mt19937 rng(9431);
    std::uniform_real_distribution<float> random(-1,1);
    constexpr int frames = Echo::frame;
    std::vector<float> playback(1600*frames), echo(playback.size()), speech(playback.size());
    float far = 0, near = 0, background = 0;
    double before = 0, after = 0, onset = 0, recovered = 0, words = 0, out = 0, quiet = 0, kept = 0;
    double loudest=0, peak=0, leadPower=0, leadOutput=0, mixedEcho=0, mixedOutput=0;
    for (int n=0; n<1600; ++n) {
        Echo::Block ref{}, mic{};
        for (int i=0; i<frames; ++i) {
            const int t = n*frames+i;
            far = .965f*far+.035f*random(rng);
            near = .87f*near+.13f*random(rng);
            background = .88f*background+.12f*random(rng);
            ref[i] = playback[t] = far*(.105f+.07f*std::sin(t*.00065f))*(n%167<146);
            // Short cuts to a much louder scene, including during local speech.
            if (bursts && n%81<9) ref[i] = playback[t] = far*.72f;
            const double delay = 2688 + t*.00004;
            const int k = int(delay);
            auto heard = [&](int d) {
                return std::lerp(playback[t-k-d],playback[t-k-d-1],float(delay-k));
            };
            if (!headphones && t>5000)
                echo[t] = pickup*(heard(0)+.65f*heard(245)-.42f*heard(891)+.31f*heard(1811));
            const int word = (t-wordOffset)/frames;
            if (word>=800 && word%100<40)
                speech[t] = near*(word%100<3 || word%100>=34 ? .005f : .042f);
            if (headphones && n<800) speech[t] = near*.002f;
            mic[i] = speech[t]+echo[t]+.0012f*background+.00014f*random(rng);
            if (bursts && n>=1480 && n<1500) mic[i]=0;
        }
        system.push(ref.data(),ref.data(),frames,true);
        stream.process(sources,mic.data(),nullptr,frames,{100,100,0},true);
        double input=0, output=0;
        for (int i=0; i<frames; ++i) {
            const int t = n*frames+i-Stream::latency;
            if (t<300*frames) continue;
            if (!std::isfinite(mic[i])) return false;
            // Measure the last 40 ms of mic silence separately. A short flash
            // of dry mic before speech is nearly invisible in a whole-file RMS.
            const int word = (t-wordOffset)/frames;
            if (word>=796 && word%100>=96 && word<1596) {
                leadPower += echo[t]*echo[t];
                leadOutput += mic[i]*mic[i];
            }
            if (bursts && t>=1490*frames && t<1499*frames && std::abs(mic[i])>1.e-6f) return false;
            if (t<800*frames) {
                before += echo[t]*echo[t];
                input += echo[t]*echo[t];
                output += mic[i]*mic[i];
                after += mic[i]*echo[t];
                quiet += speech[t]*speech[t];
                kept += mic[i]*speech[t];
            } else {
                words += speech[t]*speech[t];
                out += mic[i]*speech[t];
                if (word%100<3) {
                    onset += speech[t]*speech[t];
                    recovered += mic[i]*speech[t];
                    mixedEcho += echo[t]*echo[t];
                    mixedOutput += (mic[i]-speech[t])*echo[t];
                }
            }
        }
        peak=std::max(peak,input);
        loudest=std::max(loudest,output);
    }
    if (bursts) std::printf("Video bursts, worst 10 ms: %.1f dB\n",10*std::log10(loudest/peak));
    if (!headphones) std::printf("Video lead-in %.1f dB; onset echo %.1f dB\n",
        10*std::log10(leadOutput/leadPower),20*std::log10(std::abs(mixedOutput/mixedEcho)));
    std::printf("Video %s %.3f: %.1f dB; speech %.1f%%; onset %.1f%%\n", headphones?"headphones":"speaker",pickup,
        20*std::log10(headphones ? kept/quiet : std::abs(after/before)),100*out/words,100*recovered/onset);
    return (!bursts || (loudest<.01*peak && leadOutput<.05*leadPower &&
                        std::abs(mixedOutput)<.2*mixedEcho)) &&
           (headphones ? kept>.7*quiet : std::abs(after)<.04*before) && out>.9*words && recovered>.8*onset;
}

int main() {
    bool video = checkVideo(.008f);
    video &= checkVideo(.025f);
    video &= checkVideo(0.f);
    video &= checkVideo(.025f,true);
    video &= checkVideo(.025f,true,167); // Between callback boundaries.
    video &= checkVideo(.05f,true);
    bool overlap = true;
    for (const float pickup : {0.f,.025f,.14f})
        for (const bool cables : {false,true})
            overlap &= checkOverlap(pickup,cables);
    for (const bool cables : {false,true})
        overlap &= checkOverlap(.14f,cables,true);
    overlap &= checkOverlap(.025f,false,true,true);
    bool quiet = true;
    for (int mask : {0,1,2,4,7})
        for (int frames : {480,256}) quiet &= checkQuietEcho(frames,mask);
    return !checkGuided(true) || !checkGuided(false) || !checkQuietSyllable()
        || !checkOnset() || !checkPauses() || !checkRecovery() || !checkStream()
        || !checkDual(false) || !checkDual(true) || !checkMany() || checkRoom(0) || checkRoom(25)
        || !quiet || !checkPauseAndResume() || !overlap || !video;
}
