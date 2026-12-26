#include "vektur/Bounce.h"

#include <algorithm>
#include <cmath>

namespace vektur {

Bounce::Bounce(const Registry& r, const RackState& s, double sr, double from, double to, double tail) : engine_(r) {
    auto state = s;
    state.song.loop = false;
    engine_.prepare(sr);
    engine_.rack().restore(state);
    engine_.setTempo(state.tempo), engine_.locate(from);
    engine_.commit();
    stopAt_ = static_cast<std::int64_t>(std::llround(std::max(0.0, to - from) * 60.0 * sr / engine_.tempo()));
    total_ = stopAt_ + static_cast<std::int64_t>(std::max(0.0, tail) * sr);
    engine_.setPlaying(true), engine_.start();
    skip_ = engine_.latency();
}

int Bounce::next(float* l, float* r, int max) {
    float a[256], b[256];
    float* out[2] = {a, b};
    int n = 0;
    while (n < max && done_ < total_) {
        if (skip_ <= 0 && done_ + engine_.latency() >= stopAt_) engine_.setPlaying(false);
        const auto until = stopAt_ - engine_.latency() - done_;  // stop on the exact sample
        int k = skip_ > 0 ? static_cast<int>(std::min<std::int64_t>(256, skip_)) : static_cast<int>(std::min<std::int64_t>({256, max - n, total_ - done_, until > 0 ? until : 256}));
        engine_.render(nullptr, out, k);
        engine_.pump();
        if (skip_ > 0) { skip_ -= k; continue; }  // line the first note up with the start of the file
        std::copy_n(a, k, l + n), std::copy_n(b, k, r + n);
        n += k, done_ += k;
    }
    return n;
}

}  // namespace vektur
