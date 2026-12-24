#pragma once
#include "Reference.h"
#include "Guided.h"
#include <span>

// 20 ms mic look-ahead for the independently buffered VAC capture, 10 ms
// framing, plus the measured AEC3/filter-bank group delay at 48 kHz.
class Stream {
public:
    static constexpr int baseLatency = 3 * Echo::frame + 430;
    static constexpr int latency = 5 * Echo::frame; // 50 ms at 48 kHz
    static constexpr int padding = latency - baseLatency - Guided::latency;
    static_assert(padding > 0);
    float level = 0;
    bool active = false;
    void resetReference() {
        guided.resetReference();
        echo.pathChanged();
        dual.pathChanged();
        tail = 0;
        active = false;
        level = 0;
    }
    void process(std::span<Reference* const> sources, float* left, float* right, int count,
                 Tuning tuning = original, bool loopback = false) {
        const float strength = std::clamp((tuning.voice-60)/40.f, 0.f, 1.f);
        for (int i = 0; i < count; ++i) {
            const float mic = std::isfinite(left[i]) ? left[i] : 0;
            const float dryL = dry[0][index], dryR = dry[1][index];
            dry[0][index] = mic;
            dry[1][index] = right && std::isfinite(right[i]) ? right[i] : mic;
            index = (index + 1) % baseLatency;
            mix = std::clamp(mix + (active ? .002f : -.002f), 0.f, 1.f);
            left[i] = std::lerp(dryL, output[offset], mix);
            float r = std::lerp(dryR, output[offset], mix);
            guided.process(dryL, left[i], r, mix*strength);
            // Pad both paths equally without changing the reference alignment.
            std::swap(left[i], delay[0][pad]);
            std::swap(r, delay[1][pad]);
            pad = (pad+1) % padding;
            if (right) right[i] = r;
            input[slot][offset] = std::clamp(mic, -1.f, 1.f);
            if (++offset != Echo::frame) continue;

            offset = 0;
            slot = (slot+1) % 3;
            output = input[slot];
            Echo::Block ref{}, other{};
            const bool useDual = sources.size() > 1 || loopback;
            bool changed = useDual != previousDual || loopback != previousSystem;
            for (auto* source : sources)
                if (source->takeInterruption()) {
                    source->clear();
                    changed = true;
                }
            if (changed) resetReference();
            const auto render = pull(sources, loopback, ref, other);
            level = 0;
            for (float x : ref) level = std::max(level, std::abs(x));
            for (float x : other) level = std::max(level, std::abs(x));
            if (level > .00003f) tail = 60;
            else if (tail > 0) --tail;
            // Preserve the echo tail across short WASAPI gaps, including VAC.
            active = !sources.empty() && tail > 0;
            previousSystem = loopback;
            // Undo Reference::pull's target buffering for the spectral comparison.
            const int frames = loopback ? 2 : 3;
            guided.reference(input[(slot+3-frames)%3], ref, useDual ? other : ref,
                             baseLatency - frames*Echo::frame, render, &input[(slot+2)%3]);
            auto& current = useDual ? dual : echo;
            if (useDual != previousDual) {
                // Prime the new filter bank while fading out the old one.
                active = false;
                auto prime = output;
                current.process(ref, prime, tuning, &other);
                if (mix > 0) (previousDual ? dual : echo).process({}, output, tuning);
                previousDual = useDual;
            } else current.process(ref, output, tuning, &other);
        }
    }
private:
    std::array<Echo::Block,Guided::separateInputs> renderBlocks{};
    std::span<const Echo::Block> pull(std::span<Reference* const> sources, bool loopback,
                                      Echo::Block& left, Echo::Block& right) {
        if (sources.empty()) return {};
        if (loopback) {
            sources.front()->pull(left, &right);
            renderBlocks[0] = left;
            renderBlocks[1] = right;
            return {renderBlocks.data(),2};
        }
        // Keep separate clocks and alternate cables between two render channels.
        // Fixed averaging avoids clipping and level jumps when a cable goes silent.
        Echo::Block mono{};
        for (size_t i = 0; i < sources.size(); ++i) {
            sources[i]->pull(mono);
            if (sources.size()<=renderBlocks.size()) renderBlocks[i] = mono;
            auto& channel = i%2 ? right : left;
            const auto groupSize = i%2 ? sources.size()/2 : (sources.size()+1)/2;
            const float scale = 1.f / float(groupSize);
            for (int j=0; j<Echo::frame; ++j) channel[j] += scale*mono[j];
        }
        if (sources.size()<=renderBlocks.size()) return {renderBlocks.data(),sources.size()};
        renderBlocks[0] = left;
        renderBlocks[1] = right;
        return {renderBlocks.data(),2};
    }
    float delay[2][padding]{};
    int pad = 0;
    Guided guided{baseLatency};
    bool previousSystem = false;
    Echo echo, dual{true};
    Echo::Block input[3]{}, output{};
    float dry[2][baseLatency]{};
    int slot = 0, index = 0, offset = 0, tail = 0;
    float mix = 0;
    bool previousDual = false;
};
