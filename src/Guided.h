#pragma once
#include "Echo.h"
#include <span>

class Guided {
public:
    static constexpr int latency = 512;
    static constexpr int separateInputs = 4;
    explicit Guided(int baseLatency);
    ~Guided();
    void resetReference();
    void reference(const Echo::Block& mic, const Echo::Block& left, const Echo::Block& right, int ahead,
                   std::span<const Echo::Block> playback = {}, const Echo::Block* latest = nullptr);
    void process(float dry, float& left, float& right, float strength);
private:
    struct State;
    std::unique_ptr<State> state;
};
