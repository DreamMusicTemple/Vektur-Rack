// Routing and effect devices used to exercise the engine.
#include <algorithm>
#include <cmath>
#include <vector>

#include "Devices.h"

namespace vektur {
namespace {

class Gain : public Processor {
    void prepare(double sr) override { gain_.prepare(sr, 5.0), pan_.prepare(sr, 5.0); }
    void reset() override { first_ = true; }
    void process(const ProcessContext& c, Io& io) override {
        const auto& in = *io.in(0).audio;
        const auto& cv = *io.in(1).cv;
        pan_.target(io.param(1));
        for (int i = c.offset; i < c.end(); ++i) {
            const float level = std::clamp(io.param(0) + io.param(2) * cv.v[i / kCvStep], 0.f, 2.f);
            gain_.target(level);
            if (first_) gain_.snap(level), pan_.snap(io.param(1)), first_ = false;
            const float g = gain_.next(), p = pan_.next();
            io.out(0).audio.ch[0][i] = in.ch[0][i] * g * std::min(1.f, 1.f - p);  // balance law
            io.out(0).audio.ch[1][i] = in.ch[1][i] * g * std::min(1.f, 1.f + p);
        }
    }
    Smoothed gain_, pan_;
    bool first_ = true;
};

class Mixer4 : public Processor {
    void prepare(double sr) override { for (auto& l : level_) l.prepare(sr, 5.0); }
    void reset() override { first_ = true; }
    void process(const ProcessContext& c, Io& io) override {
        for (int k = 0; k < 4; ++k) {
            level_[k].target(io.param(k));
            if (first_) level_[k].snap(io.param(k));
        }
        first_ = false;
        auto& o = io.out(0).audio;
        for (int i = c.offset; i < c.end(); ++i) {
            float l = 0.f, r = 0.f;
            for (int k = 0; k < 4; ++k) {
                const float g = level_[k].next();
                l += g * io.in(k).audio->ch[0][i];
                r += g * io.in(k).audio->ch[1][i];
            }
            o.ch[0][i] = l, o.ch[1][i] = r;
        }
    }
    Smoothed level_[4];
    bool first_ = true;
};

class Splitter : public Processor {
    void prepare(double) override {}
    void reset() override {}
    void process(const ProcessContext& c, Io& io) override {
        for (int k = 0; k < 3; ++k)
            for (int ch = 0; ch < 2; ++ch)
                std::copy_n(io.in(0).audio->ch[ch] + c.offset, c.frames, io.out(k).audio.ch[ch] + c.offset);
    }
};

class Delay : public Processor {
    void prepare(double sr) override {
        size_ = static_cast<int>(sr * 2.0) + 4;
        for (auto& b : buf_) b.assign(static_cast<std::size_t>(size_), 0.f);
        time_.prepare(sr, 60.0), fb_.prepare(sr, 5.0), mix_.prepare(sr, 5.0);
    }
    void reset() override {
        for (auto& b : buf_) std::fill(b.begin(), b.end(), 0.f);
        w_ = 0, first_ = true;
    }
    void process(const ProcessContext& c, Io& io) override {
        const float samples = std::clamp(static_cast<float>(io.param(0) * 0.001 * c.sampleRate), 1.f, static_cast<float>(size_ - 3));
        time_.target(samples), fb_.target(io.param(1)), mix_.target(io.param(2));
        if (first_) time_.snap(samples), fb_.snap(io.param(1)), mix_.snap(io.param(2)), first_ = false;
        const auto& in = *io.in(0).audio;
        for (int i = c.offset; i < c.end(); ++i) {
            const float t = time_.next(), fb = fb_.next(), m = mix_.next();
            float rp = static_cast<float>(w_) - t;
            if (rp < 0.f) rp += static_cast<float>(size_);
            const int a = static_cast<int>(rp) % size_, b = (a + 1) % size_;
            const float f = rp - std::floor(rp);
            float wet[2];
            for (int ch = 0; ch < 2; ++ch) {
                const auto& d = buf_[ch];
                wet[ch] = d[static_cast<std::size_t>(a)] + f * (d[static_cast<std::size_t>(b)] - d[static_cast<std::size_t>(a)]);
            }
            const bool cross = io.param(3) > 0.5f;  // ping-pong
            for (int ch = 0; ch < 2; ++ch) {
                const float x = in.ch[ch][i];
                const float feed = cross ? (ch == 0 ? 0.5f * (in.ch[0][i] + in.ch[1][i]) : 0.f) : x;
                buf_[ch][static_cast<std::size_t>(w_)] = feed + fb * wet[cross ? 1 - ch : ch];
                io.out(0).audio.ch[ch][i] = x * (1.f - m) + wet[ch] * m;
            }
            if (++w_ == size_) w_ = 0;
        }
    }
    std::vector<float> buf_[2];
    int size_ = 0, w_ = 0;
    Smoothed time_, fb_, mix_;
    bool first_ = true;
};

// Reports a real 256-sample latency, like a look-ahead processor. Proves delay compensation.
class Lookahead : public Processor {
    static constexpr int kN = 256;
    void prepare(double) override {}
    void reset() override {
        for (auto& b : buf_) std::fill_n(b, kN, 0.f);
        w_ = 0;
    }
    int latency() const override { return kN; }
    void process(const ProcessContext& c, Io& io) override {
        for (int i = c.offset; i < c.end(); ++i) {
            for (int ch = 0; ch < 2; ++ch) {
                io.out(0).audio.ch[ch][i] = buf_[ch][w_];
                buf_[ch][w_] = io.in(0).audio->ch[ch][i];
            }
            w_ = (w_ + 1) % kN;
        }
    }
    float buf_[2][kN] = {};
    int w_ = 0;
};

}  // namespace

void registerUtilityDevices(Registry& r) {
    using C = ParamDesc::Curve;
    const PortDesc in{0, "Audio", Signal::Audio}, out{0, "Audio", Signal::Audio};
    r.add({"util.gain", "Gain",
           {{0, "Level", 0.f, 2.f, 1.f}, {1, "Balance", -1.f, 1.f, 0.f}, {2, "Level CV", -1.f, 1.f, 1.f}},
           {in, {1, "Level CV", Signal::Cv}}, {out}},
          [] { return std::make_unique<Gain>(); });
    r.add({"util.mixer4", "Mixer 4",
           {{0, "Level 1", 0.f, 1.f, 0.8f}, {1, "Level 2", 0.f, 1.f, 0.8f}, {2, "Level 3", 0.f, 1.f, 0.8f}, {3, "Level 4", 0.f, 1.f, 0.8f}},
           {{0, "Input 1", Signal::Audio}, {1, "Input 2", Signal::Audio}, {2, "Input 3", Signal::Audio}, {3, "Input 4", Signal::Audio}},
           {out}},
          [] { return std::make_unique<Mixer4>(); });
    r.add({"util.split", "Audio Splitter", {}, {in},
           {{0, "Output 1", Signal::Audio}, {1, "Output 2", Signal::Audio}, {2, "Output 3", Signal::Audio}}},
          [] { return std::make_unique<Splitter>(); });
    r.add({"fx.delay", "Delay",
           {{0, "Time", 1.f, 2000.f, 375.f, C::Log, "ms"}, {1, "Feedback", 0.f, 0.95f, 0.35f}, {2, "Mix", 0.f, 1.f, 0.3f},
            {3, "Ping-pong", 0.f, 1.f, 0.f, C::Stepped}},
           {in}, {out}},
          [] { return std::make_unique<Delay>(); });
    r.add({"test.lookahead", "Lookahead 256", {}, {in}, {out}}, [] { return std::make_unique<Lookahead>(); });
}

}  // namespace vektur
