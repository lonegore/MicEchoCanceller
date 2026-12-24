#pragma once
#include <array>
#include <memory>

struct Tuning {
    int voice, sensitivity, suppression;
    bool operator==(const Tuning&) const = default;
};
inline constexpr Tuning original{0, 0, 50}, balanced{60, 60, 50}, voicePriority{100, 100, 50};

class Echo {
public:
    static constexpr int frame = 480;
    using Block = std::array<float, frame>;
    explicit Echo(bool dual = false);
    ~Echo();
    void pathChanged();
    void process(const Block& reference, Block& mic, Tuning tuning = original,
                 const Block* second = nullptr);
private:
    struct Engine;
    std::unique_ptr<Engine> engine;
};
