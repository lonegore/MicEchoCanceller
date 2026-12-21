#pragma once
#include "Echo.h"

class Guided {
public:
    static constexpr int latency = 512;
    explicit Guided(int baseLatency);
    ~Guided();
    void resetReference();
    void reference(const Echo::Block& mic, const Echo::Block& left, const Echo::Block& right, int ahead);
    void process(float dry, float& left, float& right, float strength);
private:
    struct State;
    std::unique_ptr<State> state;
};
