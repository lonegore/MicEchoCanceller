#include "Echo.h"
#include "api/echo_canceller3_factory.h"
#include "api/environment.h"
#include "audio_processing/audio_buffer.h"
#include <algorithm>
#include <cmath>

struct Echo::Engine {
    using Config = webrtc::EchoCanceller3Config;
    webrtc::Environment env;
    webrtc::AudioBuffer render;
    webrtc::AudioBuffer capture{48000, 1, 48000, 1, 48000, 1};
    Config::LiveSuppressor live;
    Tuning current = original;
    bool changed = false;
    std::unique_ptr<webrtc::EchoControl> aec;
    explicit Engine(int channels) : render(48000, channels, 48000, channels, 48000, channels) {
        Config config = channels == 2 ? Config::CreateDefaultMultichannelConfig() : Config{};
        // Keep both filters trained even when only one cable is playing.
        config.multi_channel.detect_stereo_content = false;
        config.live_suppressor = &live;
        aec = webrtc::EchoCanceller3Factory(config).Create(env, 48000, channels, 1);
    }

    void update(Tuning target) {
        if (target == current) return;
        // Slew preset changes over at most 100 ms, on the capture thread.
        auto step = [](int& value, int goal) {
            value += std::clamp(std::clamp(goal, 0, 100) - value, -10, 10);
        };
        step(current.voice, target.voice);
        step(current.sensitivity, target.sensitivity);
        step(current.suppression, target.suppression);
        auto& s = live.settings;
        const float sensitivity = current.sensitivity * .01f;
        auto& detector = s.dominant_nearend_detection;
        detector.enr_threshold = .25f + .5f * sensitivity;
        detector.trigger_threshold = std::max(4, 12 - current.sensitivity / 10);
        detector.hold_duration = 50 + current.sensitivity / 3;

        const float voice = current.voice * .01f;
        const float protection = std::max(0, current.voice - 60) / 40.f;
        live.pause_strength = protection;
        s.voice_recovery = protection * std::min(1.f, (100 - current.suppression) / 75.f);
        const float scale = std::exp2((50 - current.suppression) / 50.f);
        auto& near = s.nearend_tuning;
        near.max_inc_factor = 2.f + voice / .6f;
        near.mask_hf.enr_transparent = (.1f + .25f * voice) * scale;
        near.mask_hf.enr_suppress = (.3f + .35f * voice / .6f) * scale;
        near.mask_lf.enr_transparent = 1.09f * scale;
        near.mask_lf.enr_suppress = 1.1f * scale;
        auto& normal = s.normal_tuning;
        normal.mask_lf.enr_transparent = .3f * scale;
        normal.mask_lf.enr_suppress = .4f * scale;
        normal.mask_hf.enr_transparent = .07f * scale;
        normal.mask_hf.enr_suppress = .1f * scale;
        ++live.revision;
    }
};

Echo::Echo(bool dual) : engine(std::make_unique<Engine>(dual ? 2 : 1)) {}
Echo::~Echo() = default;
void Echo::pathChanged() { engine->changed = true; }

void Echo::process(const Block& reference, Block& mic, Tuning tuning, const Block* second) {
    auto& e = *engine;
    e.update(tuning);
    // AudioBuffer::channels() uses signed 16-bit scale, stored as floats.
    for (int i = 0; i < frame; ++i) {
        e.render.channels()[0][i] = reference[i] * 32768.f;
        if (e.render.num_channels() == 2)
            e.render.channels()[1][i] = second ? (*second)[i] * 32768.f : 0.f;
        e.capture.channels()[0][i] = mic[i] * 32768.f;
    }
    e.render.SplitIntoFrequencyBands();
    e.aec->AnalyzeRender(&e.render);
    e.aec->AnalyzeCapture(&e.capture);
    e.capture.SplitIntoFrequencyBands();
    e.aec->ProcessCapture(&e.capture, e.changed);
    e.changed = false;
    e.capture.MergeFrequencyBands();
    for (int i = 0; i < frame; ++i) {
        float sample = e.capture.channels()[0][i] / 32768.f;
        mic[i] = std::isfinite(sample) ? std::clamp(sample, -1.f, 1.f) : 0.f;
    }
}
