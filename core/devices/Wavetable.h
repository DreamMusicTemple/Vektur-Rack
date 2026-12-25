// Original wavetables, computed from formulas when first needed. Band-limited per octave.
#pragma once
#include "Dsp.h"

namespace vektur::dsp {

// In-place radix-2 FFT.
void fft(float* re, float* im, int n, bool inverse);

class Wavetables {
public:
    static constexpr int kTables = 12, kFrames = 16, kSize = 2048, kLevels = 9;  // level 0 holds 512 harmonics
    static const Wavetables& get();  // control thread the first time; read-only afterwards
    static const char* name(int table);

    static int levelFor(double inc) {  // inc: cycles per sample
        int l = 0;
        for (double harmonics = 0.5 / std::max(inc, 1e-6); harmonics < 512 >> l && l < kLevels - 1;) ++l;
        return l;
    }
    // position 0..1 through the frames; phase 0..1
    float read(int table, int level, float position, double phase) const {
        const float p = std::clamp(position, 0.f, 1.f) * (kFrames - 1);
        const int a = std::min(static_cast<int>(p), kFrames - 2);
        const float x = static_cast<float>(phase) * kSize;
        const int i = static_cast<int>(x) & (kSize - 1);
        const float f = x - std::floor(x), g = p - static_cast<float>(a);
        const float* u = at(table, a, level);
        const float* v = at(table, a + 1, level);
        const float s = u[i] + f * (u[i + 1] - u[i]), t = v[i] + f * (v[i + 1] - v[i]);
        return s + g * (t - s);
    }

private:
    Wavetables();
    const float* at(int t, int f, int l) const { return &data_[static_cast<std::size_t>(((t * kFrames + f) * kLevels + l) * (kSize + 1))]; }
    std::vector<float> data_;
};

}  // namespace vektur::dsp
