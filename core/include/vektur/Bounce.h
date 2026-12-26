// Renders a song faster than real time, on an engine of its own, so playback is never disturbed.
#pragma once
#include "vektur/Engine.h"

namespace vektur {

class Bounce {
public:
    // from and to are in quarter notes. The tail lets echoes and reverbs ring out.
    Bounce(const Registry&, const RackState&, double sampleRate, double from, double to, double tailSeconds);
    std::int64_t frames() const { return total_; }
    int next(float* left, float* right, int max);  // frames written, 0 when finished

private:
    Engine engine_;
    std::int64_t total_ = 0, done_ = 0, stopAt_ = 0, skip_ = 0;
};

}  // namespace vektur
