#pragma once
#include "Echo.h"
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>

// One WASAPI producer, one host audio consumer. Neither waits for the other.
class Reference {
    static constexpr unsigned capacity = 16384;
    std::array<float, capacity> samples{}, rightSamples{};
    std::atomic<uint32_t> write{0}, read{0};
    std::atomic<bool> interrupted{false};
    bool primed = false;
    unsigned pending = 0, stalled = 0;
    double phase = 0, average = 0;
public:
    void push(const float* left, const float* right, int count, bool stereo = false) {
        auto pos = write.load(std::memory_order_relaxed);
        if (count <= 0) return;
        if (unsigned(count) > capacity - (pos - read.load(std::memory_order_acquire))) {
            interrupt();
            return;
        }
        for (int i = 0; i < count; ++i) {
            const float s = stereo ? left[i] : (left[i] + right[i]) * .5f;
            const auto idx = pos++ % capacity;
            samples[idx] = std::isfinite(s) ? std::clamp(s, -1.f, 1.f) : 0;
            if (stereo)
                rightSamples[idx] = std::isfinite(right[i]) ? std::clamp(right[i], -1.f, 1.f) : 0;
        }
        write.store(pos, std::memory_order_release);
    }

    // Producer signals a gap; only the consumer may discard queued samples.
    void interrupt() { interrupted.store(true, std::memory_order_release); }
    bool takeInterruption() { return interrupted.load() && interrupted.exchange(false); }

    void clear() {
        read.store(write.load());
        primed = false;
        pending = stalled = 0;
        phase = average = 0;
    }

    bool pull(Echo::Block& dest, Echo::Block* right = nullptr) {
        // Loopback arrives closer to the acoustic echo than a monitored VAC.
        const unsigned target = (right ? 2 : 3) * Echo::frame;
        auto pos = read.load(std::memory_order_relaxed);
        unsigned available = write.load(std::memory_order_acquire) - pos;
        if (available > 2 * target) {
            pos += available - target;
            available = target;
            phase = average = 0;
        }
        if (available < Echo::frame + 2 || (!primed && available < target)) {
            // Loopback can stop without a final silence packet. Drain the last
            // frame without interpolation instead of replaying it on resume.
            const bool drain = primed && available > 0;
            primed = false;
            phase = average = 0;
            dest.fill(0);
            if (right) right->fill(0);
            if (drain) {
                for (unsigned i=0; i<std::min<unsigned>(available, Echo::frame); ++i) {
                    dest[i] = samples[(pos+i)%capacity];
                    if (right) (*right)[i] = rightSamples[(pos+i)%capacity];
                }
                read.store(pos+available, std::memory_order_release);
                return true;
            }
            if (available != pending) { pending = available; stalled = 0; }
            if (available && ++stalled == 3) {
                read.store(pos+available, std::memory_order_release);
                pending = stalled = 0;
            }
            return false;
        }
        pending = stalled = 0;
        primed = true;
        // Correct small differences between the cable and host sample clocks.
        average += .01 * (double(available) - target - average);
        const double step = 1.0 + std::clamp(average / 480000., -.001, .001);
        for (int i = 0; i < Echo::frame; ++i) {
            const auto idx = pos + unsigned(phase);
            const auto frac = float(phase - unsigned(phase));
            dest[i] = std::lerp(samples[idx % capacity], samples[(idx+1) % capacity], frac);
            if (right) (*right)[i] = std::lerp(rightSamples[idx % capacity],
                                               rightSamples[(idx+1) % capacity], frac);
            phase += step;
        }
        read.store(pos + unsigned(phase), std::memory_order_release);
        phase -= unsigned(phase);
        return true;
    }
};
