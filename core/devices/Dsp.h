// Small DSP building blocks. Allocation happens only in prepare().
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "vektur/Device.h"

namespace vektur::dsp {

inline constexpr float kPi = 3.14159265358979f;
inline float dbToGain(float db) { return std::pow(10.f, db * 0.05f); }
inline float gainToDb(float g) { return 20.f * std::log10(std::max(g, 1e-9f)); }
inline float onePole(double ms, double sr) { return static_cast<float>(1.0 - std::exp(-1.0 / (std::max(ms, 0.01) * 0.001 * sr))); }
inline bool isTick(int i) { return i % kCvStep == 0; }

// Note lengths in quarter notes, longest first.
inline constexpr double kDivision[] = {16.0, 8.0, 4.0, 2.0, 1.5, 1.0, 0.75, 2.0 / 3.0, 0.5, 0.375, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125};
inline constexpr int kDivisions = 14;  // 4 bars, 2 bars, 1/1, 1/2, 1/4., 1/4, 1/8., 1/4T, 1/8, 1/16., 1/8T, 1/16, 1/16T, 1/32
inline double division(float p) { return kDivision[std::clamp(static_cast<int>(p), 0, kDivisions - 1)]; }

struct Noise {  // xorshift, repeatable
    std::uint32_t s = 0x2545f491u;
    float next() {
        s ^= s << 13, s ^= s >> 17, s ^= s << 5;
        return static_cast<float>(s) / 2147483648.f - 1.f;
    }
};
inline float hashed(std::int64_t n, std::uint32_t seed) {  // -1..1, a pure function of n
    auto x = static_cast<std::uint32_t>(n) * 0x9e3779b1u ^ seed;
    x ^= x >> 15, x *= 0x85ebca77u, x ^= x >> 13, x *= 0xc2b2ae3du, x ^= x >> 16;
    return static_cast<float>(x) / 2147483648.f - 1.f;
}

// Trapezoidal state-variable filter: stable under fast modulation.
struct Svf {
    float ic1 = 0.f, ic2 = 0.f, lp = 0.f, bp = 0.f, hp = 0.f;
    void reset() { ic1 = ic2 = lp = bp = hp = 0.f; }
    static float warp(float hz, double sr) {
        return std::tan(kPi * std::clamp(hz, 10.f, static_cast<float>(sr * 0.45)) / static_cast<float>(sr));
    }
    void tick(float x, float g, float k) {
        const float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float v3 = x - ic2;
        bp = a1 * ic1 + a2 * v3;
        lp = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.f * bp - ic1;
        ic2 = 2.f * lp - ic2;
        hp = x - k * bp - lp;
    }
};

class DelayLine {
public:
    void prepare(int maxSamples) { b_.assign(static_cast<std::size_t>(maxSamples) + 4, 0.f), w_ = 0; }
    void reset() { std::fill(b_.begin(), b_.end(), 0.f), w_ = 0; }
    void write(float x) {
        b_[static_cast<std::size_t>(w_)] = x;
        if (++w_ == static_cast<int>(b_.size())) w_ = 0;
    }
    // d = 1 is the sample written last
    float read(float d) const {
        const int n = static_cast<int>(b_.size());
        d = std::clamp(d, 1.f, static_cast<float>(n - 3));
        const int whole = static_cast<int>(d);
        const float f = d - static_cast<float>(whole);
        int a = w_ - whole;
        if (a < 0) a += n;
        int b = a - 1;
        if (b < 0) b += n;
        const float x = b_[static_cast<std::size_t>(a)];
        return x + f * (b_[static_cast<std::size_t>(b)] - x);
    }
    float exact(int d) const {
        int a = w_ - d;
        if (a < 0) a += static_cast<int>(b_.size());
        return b_[static_cast<std::size_t>(a)];
    }

private:
    std::vector<float> b_;
    int w_ = 0;
};

// 4x oversampling with a 65-tap linear-phase FIR each way. Round trip: exactly 16 samples.
class Oversampler4 {
public:
    static constexpr int kLatency = 16;
    void prepare() {
        double sum = 0.0;
        for (int i = 0; i < kTaps; ++i) {
            const double x = i - (kTaps - 1) / 2.0, fc = 0.112;  // relative to the 4x rate
            const double sinc = x == 0.0 ? 2.0 * fc : std::sin(2.0 * M_PI * fc * x) / (M_PI * x);
            const double w = 0.42 - 0.5 * std::cos(2.0 * M_PI * (i + 0.5) / kTaps) + 0.08 * std::cos(4.0 * M_PI * (i + 0.5) / kTaps);
            h_[static_cast<std::size_t>(i)] = static_cast<float>(sinc * w);
            sum += sinc * w;
        }
        for (auto& v : h_) v = static_cast<float>(v / sum);
        reset();
    }
    void reset() { up_.fill(0.f), down_.fill(0.f), u_ = d_ = 0; }
    template <typename F>
    float process(float x, F&& shape) {
        u_ = (u_ + kUp - 1) % kUp;
        up_[static_cast<std::size_t>(u_)] = up_[static_cast<std::size_t>(u_ + kUp)] = x;
        for (int p = 0; p < 4; ++p) {
            float s = 0.f;
            for (int k = 0, t = p; t < kTaps; ++k, t += 4) s += h_[static_cast<std::size_t>(t)] * up_[static_cast<std::size_t>(u_ + k)];
            d_ = (d_ + kTaps - 1) % kTaps;
            down_[static_cast<std::size_t>(d_)] = down_[static_cast<std::size_t>(d_ + kTaps)] = shape(4.f * s);
            if (p == 0) {  // sampling at phase 0 makes the total delay a whole number of samples
                float y = 0.f;
                for (int k = 0; k < kTaps; ++k) y += h_[static_cast<std::size_t>(k)] * down_[static_cast<std::size_t>(d_ + k)];
                out_ = y;
            }
        }
        return out_;
    }

private:
    static constexpr int kTaps = 65, kUp = 17;
    std::array<float, kTaps> h_{};
    std::array<float, kUp * 2> up_{};
    std::array<float, kTaps * 2> down_{};
    int u_ = 0, d_ = 0;
    float out_ = 0.f;
};

// A bank of smoothed parameters that snaps on the first block.
template <int N>
class Smooth {
public:
    void prepare(double sr, double ms = 8.0) { for (auto& s : s_) s.prepare(sr, ms); }
    void reset() { first_ = true; }
    void set(int i, float v) {
        auto& s = s_[static_cast<std::size_t>(i)];
        first_ ? s.snap(v) : s.target(v);
    }
    void ready() { first_ = false; }
    void next() { for (auto& s : s_) s.next(); }
    float operator[](int i) const { return s_[static_cast<std::size_t>(i)].value(); }

private:
    std::array<Smoothed, static_cast<std::size_t>(N)> s_;
    bool first_ = true;
};

inline float blep(double t, double dt) {
    if (t < dt) { const double x = t / dt; return static_cast<float>(x + x - x * x - 1.0); }
    if (t > 1.0 - dt) { const double x = (t - 1.0) / dt; return static_cast<float>(x * x + x + x + 1.0); }
    return 0.f;
}

inline float lfoWave(int shape, double p, std::int64_t cycle, std::uint32_t seed) {
    const float x = static_cast<float>(p);
    switch (shape) {
        case 0: return std::sin(2.f * kPi * x);
        case 1: return x < 0.25f ? 4.f * x : x < 0.75f ? 2.f - 4.f * x : 4.f * x - 4.f;
        case 2: return 1.f - 2.f * x;
        case 3: return 2.f * x - 1.f;
        case 4: return x < 0.5f ? 1.f : -1.f;
        case 5: return hashed(cycle, seed);
        default: {
            const float a = hashed(cycle, seed), b = hashed(cycle + 1, seed), s = x * x * (3.f - 2.f * x);
            return a + s * (b - a);
        }
    }
}

inline void send(OutputPort& o, Event::Type t, int frame, int note, float v) {
    Event e;
    e.type = t;
    e.offset = static_cast<std::uint8_t>(frame);
    e.number = static_cast<std::uint8_t>(note);
    e.value = v;
    o.events.push(e);
}

}  // namespace vektur::dsp
