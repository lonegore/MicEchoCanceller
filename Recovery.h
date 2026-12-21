#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

// Mono AEC3: 125 Hz per bin.
using Spectrum65 = std::array<float, 65>;

// Keep a short history of the actual mic and speaker levels across AEC3
// filter resets. During retraining its fallback assumes unity echo gain.
class SpeechOnset {
    float background = 0, playback = 0, peak = 0;
    int warmup = 0;
    float confidence = 0;
public:
    void protect(float strength, float render, const Spectrum65& mic,
                 const Spectrum65& predicted, const Spectrum65& noise,
                 Spectrum65& residual) {
        float total = 1, echo = 1, floor = 1;
        for (int k = 1; k < 64; ++k) {
            total += mic[k];
            echo += predicted[k];
            floor += noise[k];
        }
        // 64 samples per block. Forget the history after sustained silence.
        peak = std::max(render, peak * .96f);
        if (strength <= 0 || peak < 6400.f) {
            *this = {};
            return;
        }
        if (warmup < 100) { // Measure the path for 400 ms before trusting it.
            ++warmup;
            background += (total - background) / warmup;
            playback += (peak - playback) / warmup;
            return;
        }
        const float expected = background * std::max(1.f, peak / playback);
        playback += .01f * (peak - playback);
        background += .01f * (std::min(total, 1.5f * background) - background);
        // The windowed 128-point FFT has ~64 times the time-domain power.
        // Require roughly 30 dB of acoustic loss relative to recent peaks.
        if (background > .0625f * playback) {
            confidence = 0;
            return;
        }
        const float margin = total / std::max({expected, echo, 4.f * floor});
        confidence = std::max(confidence * .98f, std::clamp((margin-6.f)/6.f, 0.f, 1.f));
        if (confidence < .1f || total < 4.f * expected || total < 1.4f * echo) return;
        const float scale = std::exp2(-14.f * strength * confidence);
        const float bound = std::min(1.f, expected / echo);
        for (int k = 0; k < 65; ++k)
            residual[k] = std::min(residual[k], predicted[k] * bound + scale * residual[k]);
    }
};

// AEC3 works in 4 ms blocks. Keep the adaptive filter and speech recovery
// untouched; attenuate only the final output when the echo explains the mic.
class PauseGain {
    float gain = 1.f;
    int hold = 0;
    float unexplained = 0.f;
public:
    std::pair<float, float> next(float strength, const Spectrum65& mic,
                                 const Spectrum65& predicted, const Spectrum65& noise) {
        if (strength <= 0.f) {
            const float start = gain;
            *this = {};
            return {start, gain};
        }
        // Allow for prediction error and stationary noise in each bin.
        float total = 1, echo = 0, other = 0;
        for (int k = 1; k < 64; ++k) {
            total += mic[k];
            echo += predicted[k];
            other += std::max(0.f, mic[k] - 3.f * predicted[k] - 4.f * noise[k]);
        }
        unexplained += .4f * (other / total - unexplained);
        if (echo < .25f * total || unexplained > .13f)
            hold = 16; // Protect short gaps in speech for 64 ms.
        else if (hold > 0) --hold;
        const float confidence = std::clamp((.13f - unexplained) / .09f, 0.f, 1.f);
        const float target = hold ? 1.f : 1.f - .75f * strength * confidence;
        const float start = gain;
        gain = std::max(target, gain - .08f); // Fade down in 40 ms, open in one block.
        return {start, gain};
    }
};

inline Spectrum65 recoverSpeech(float strength, bool dominant, const Spectrum65& signal,
                                const Spectrum65& echo, const Spectrum65& noise,
                                Spectrum65& gain, const Spectrum65& predicted) {
    float speech = 0, interference = 1, playback = 1;
    for (int k = 1; k < 64; ++k) {
        speech += signal[k];
        interference += echo[k] + 8.f * noise[k];
        playback += predicted[k];
    }
    const float ratio = speech / interference;
    const bool overlap = dominant && speech > .3f * playback && ratio > 1.5f;
    const float confidence = std::clamp(dominant ? (ratio - 2.f) / 2.f : (ratio - 8.f) / 8.f,
                                        0.f, 1.f);
    // A sibilant can be much stronger than the echo above 2 kHz while a
    // bass note still dominates the full-band estimate.
    float consonant = 0, masking = 1;
    for (int k = 16; k < 64; ++k) {
        consonant += signal[k];
        masking += echo[k] + 8.f * noise[k];
    }
    const float clarity = std::clamp((consonant / masking - 12.f) / 12.f, 0.f, 1.f);
    if (!overlap && confidence == 0.f && clarity == 0.f) return gain;
    float treble = 0, background = 1;
    for (int k = 1; k < 64; ++k) {
        const float floor = echo[k] + 4.f * noise[k] + 1.f;
        const float local = std::clamp((signal[k] / floor - 1.f) * .5f, 0.f, 1.f);
        // A loud vowel from the speakers can mask the global speech estimate.
        // Preserve locally clear harmonics and consonants during double-talk.
        const float clear = overlap ? std::clamp((signal[k] / (floor + predicted[k]) - 1.f) / 3.f, 0.f, 1.f) : 0.f;
        const float protect = k >= 16 ? std::max(confidence, clarity) : confidence;
        gain[k] = std::max(gain[k], strength * std::max(protect * local, clear));
        if (k >= 32) {
            treble += signal[k];
            background += floor;
        }
    }
    // One deep notch in 4-8 kHz would otherwise mute both bands above 8 kHz.
    // Only change their control signal, leaving actual notches intact.
    auto upper = gain;
    const float limit = strength * std::max(confidence, clarity) * std::clamp((treble / background - 2.f) / 6.f, 0.f, 1.f);
    for (int k = 32; k <= 64; ++k) upper[k] = std::max(upper[k], limit);
    return upper;
}
