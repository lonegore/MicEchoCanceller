#pragma once
#include "Reference.h"
#include <juce_events/juce_events.h>

class Loopback final : private juce::Thread, private juce::Timer {
    juce::CriticalSection lock;
    juce::String deviceName;
    void run() override;
    void timerCallback() override {
        if (running && !isThreadRunning()) startThread(Priority::high);
    }
public:
    Reference queue;
    std::atomic<bool> running{false}, online{false};
    std::atomic<unsigned> generation{0};
    Loopback() : Thread("Mic Echo Canceller loopback") { startTimer(200); }
    ~Loopback() override { stopTimer(); stopThread(-1); }
    juce::String name() {
        juce::ScopedLock guard(lock);
        return deviceName;
    }
};
