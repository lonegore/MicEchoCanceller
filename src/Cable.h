#pragma once
#include "Reference.h"
#include <juce_audio_devices/juce_audio_devices.h>

class Cable final : private juce::AudioIODeviceCallback, private juce::Timer {
    std::unique_ptr<juce::AudioIODeviceType> type;
    std::unique_ptr<juce::AudioIODevice> device;
    int retry = 0, missed = 0;
    std::atomic<bool> received{false};
    void audioDeviceAboutToStart(juce::AudioIODevice*) override { queue.interrupt(); }
    void audioDeviceStopped() override { online = false; }
    void audioDeviceIOCallbackWithContext(const float* const* input, int channels,
        float* const*, int, int size, const juce::AudioIODeviceCallbackContext&) override {
        if (channels > 0 && size > 0) {
            queue.push(input[0], input[channels > 1 ? 1 : 0], size);
            received = true;
        }
    }

    void close() {
        if (device) {
            device->stop();
            device->close();
            device.reset();
        }
        online = false;
    }

    void timerCallback() override {
        // isPlaying() can stay true when the device thread stops delivering blocks.
        if (online && device && device->isPlaying()) {
            if (received.exchange(false)) missed = 0;
            else if (++missed >= 6) online = false;
            if (online) return;
        }
        if (--retry > 0) return;
        close();
        retry = 12;
        type = makeType();
        if (!type) return;
        type->scanForDevices();
        if (!type->getDeviceNames(true).contains(name)) return;
        device.reset(type->createDevice({}, name));
        if (!device) return;
        juce::BigInteger inputs;
        inputs.setRange(0, juce::jmin(2, device->getInputChannelNames().size()), true);
        if (inputs.isZero() || device->open(inputs, {}, 48000, 480).isNotEmpty()) {
            close();
            return;
        }
        received = false;
        missed = 0;
        device->start(this);
        online = device->isPlaying();
        if (online) retry = 0;
    }

public:
    static bool allowed(const juce::String& name) {
        return name.containsIgnoreCase("Virtual Audio Cable") &&
               !name.startsWithIgnoreCase("AT Line 1 (");
    }
    const juce::String name;
    Reference queue;
    std::atomic<bool> online{false};
    explicit Cable(juce::String input) : name(std::move(input)) {
        if (allowed(name)) startTimer(200);
    }
    ~Cable() override { stopTimer(); close(); }
    static std::unique_ptr<juce::AudioIODeviceType> makeType() {
        return std::unique_ptr<juce::AudioIODeviceType>(
            juce::AudioIODeviceType::createAudioIODeviceType_WASAPI(juce::WASAPIDeviceMode::shared));
    }
    static juce::StringArray names() {
        auto type = makeType();
        juce::StringArray result;
        if (type) {
            type->scanForDevices();
            for (auto name : type->getDeviceNames(true))
                if (allowed(name)) result.add(name);
        }
        return result;
    }
};
