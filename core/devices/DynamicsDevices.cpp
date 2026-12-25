// CLAMP compressor, PEAKGUARD limiter, STEREO IMAGER, CONSOLE EQ, TRACER follower, patch bays.
#include "Devices.h"
#include "Dsp.h"

namespace vektur {
namespace {
using namespace dsp;

class Compressor : public Processor {
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr); }
    void reset() override { sm_.reset(), gr_ = 0.f, hp_[0].reset(), hp_[1].reset(); }
    void process(const ProcessContext& c, Io& io) override {
        const float thr = io.param(0), slope = 1.f - 1.f / io.param(1), knee = io.param(4);
        const float up = onePole(io.param(2), sr_), down = onePole(io.param(3), sr_);
        const float g = Svf::warp(io.param(7), sr_);
        sm_.set(0, dbToGain(io.param(5))), sm_.set(1, io.param(6)), sm_.ready();
        const auto& in = *io.in(0).audio;
        const auto& key = io.in(1).connected ? *io.in(1).audio : in;
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            float peak = 0.f;
            for (int ch = 0; ch < 2; ++ch) {
                hp_[ch].tick(key.ch[ch][i], g, 1.414f);
                peak = std::max(peak, std::fabs(io.param(7) > 20.5f ? hp_[ch].hp : key.ch[ch][i]));
            }
            const float over = gainToDb(peak) - thr;
            float want = 0.f;
            if (over >= knee * 0.5f) want = slope * over;
            else if (over > -knee * 0.5f) want = slope * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.f * knee);
            gr_ += (want > gr_ ? up : down) * (want - gr_);
            const float wet = dbToGain(-gr_) * sm_[0], gain = 1.f + sm_[1] * (wet - 1.f);
            for (int ch = 0; ch < 2; ++ch) io.out(0).audio.ch[ch][i] = in.ch[ch][i] * gain;
            if (isTick(i)) io.out(1).cv.v[i / kCvStep] = std::min(1.f, gr_ / 24.f);
        }
    }
    double sr_ = 48000.0;
    Smooth<2> sm_;
    Svf hp_[2];
    float gr_ = 0.f;
};

// Look-ahead peak limiter: the output never exceeds the ceiling.
class Limiter : public Processor {
    void prepare(double sr) override {
        sr_ = sr, n_ = static_cast<int>(sr * 0.004);
        for (auto& d : d_) d.prepare(n_ + kAhead + 2);
        for (int q = 0; q < 3; ++q) {  // windowed-sinc points a quarter, a half and three quarters of the way between samples
            float sum = 0.f;
            for (int k = 0; k < 12; ++k) { const float x = static_cast<float>(k) - 5.f - 0.25f * static_cast<float>(q + 1), w = 0.5f + 0.5f * std::cos(kPi * x / 6.5f); tap_[q][k] = w * std::sin(kPi * x) / (kPi * x), sum += tap_[q][k]; }
            for (auto& t : tap_[q]) t /= sum;
        }
        const auto size = static_cast<std::size_t>(n_ + 2);
        box_.assign(size, 1.f), val_.assign(size, 1.f), at_.assign(size, 0);
        sm_.prepare(sr);
    }
    void reset() override {
        for (auto& d : d_) d.reset();
        for (auto& h : hist_) std::fill_n(h, 12, 0.f);
        std::fill(box_.begin(), box_.end(), 1.f);
        head_ = count_ = pos_ = 0, now_ = 0, env_ = 1.f, sum_ = n_, sm_.reset();
    }
    int latency() const override { return n_ + kAhead; }
    void process(const ProcessContext& c, Io& io) override {
        const float rel = onePole(io.param(2), sr_);
        sm_.set(0, dbToGain(io.param(0))), sm_.set(1, dbToGain(io.param(1))), sm_.ready();
        const int size = static_cast<int>(val_.size());
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            const float x[2] = {io.in(0).audio->ch[0][i] * sm_[0], io.in(0).audio->ch[1][i] * sm_[0]};
            float peak = 0.f;  // of the stretch between two samples, kAhead samples ago
            for (int ch = 0; ch < 2; ++ch) {
                auto* h = hist_[ch];
                std::copy(h + 1, h + 12, h), h[11] = x[ch];
                peak = std::max(peak, std::max(std::fabs(h[5]), std::fabs(h[6])));
                if (io.param(3) > 0.5f) for (const auto& t : tap_) { float s = 0.f; for (int k = 0; k < 12; ++k) s += t[k] * h[k]; peak = std::max(peak, std::fabs(s)); }
            }
            const float need = peak > sm_[1] ? sm_[1] / peak : 1.f;
            // Sliding minimum over the look-ahead window (monotonic queue).
            while (count_ && val_[static_cast<std::size_t>((head_ + count_ - 1) % size)] >= need) --count_;
            const auto tail = static_cast<std::size_t>((head_ + count_) % size);
            val_[tail] = need, at_[tail] = now_, ++count_;
            while (at_[static_cast<std::size_t>(head_)] <= now_ - n_ - 1) head_ = (head_ + 1) % size, --count_;
            ++now_;
            const float low = val_[static_cast<std::size_t>(head_)];
            env_ = std::min(low, env_ + rel * (low - env_));
            sum_ += env_ - box_[static_cast<std::size_t>(pos_)];
            box_[static_cast<std::size_t>(pos_)] = env_;
            if (++pos_ == n_) {
                pos_ = 0, sum_ = 0.0;
                for (int k = 0; k < n_; ++k) sum_ += box_[static_cast<std::size_t>(k)];
            }
            const float gain = std::min(1.f, static_cast<float>(sum_ / n_));
            for (int ch = 0; ch < 2; ++ch) {
                d_[ch].write(x[ch]);
                io.out(0).audio.ch[ch][i] = std::clamp(d_[ch].exact(n_ + kAhead + 1) * gain, -sm_[1], sm_[1]);
            }
            if (isTick(i)) io.out(1).cv.v[i / kCvStep] = std::min(1.f, -gainToDb(gain) / 24.f);
        }
    }
    static constexpr int kAhead = 6;
    float tap_[3][12] = {}, hist_[2][12] = {};
    double sr_ = 48000.0, sum_ = 1.0;
    int n_ = 1, head_ = 0, count_ = 0, pos_ = 0;
    std::int64_t now_ = 0;
    float env_ = 1.f;
    DelayLine d_[2];
    std::vector<float> box_, val_;
    std::vector<std::int64_t> at_;
    Smooth<2> sm_;
};

class Imager : public Processor {
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr); }
    void reset() override { sm_.reset(), low_ = 0.f; }
    void process(const ProcessContext& c, Io& io) override {
        for (int k = 0; k < 4; ++k) sm_.set(k, io.param(k));
        sm_.ready();
        const auto& in = *io.in(0).audio;
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            const float l = in.ch[0][i], r = in.ch[1][i], mid = 0.5f * (l + r), side = 0.5f * (l - r);
            low_ += (1.f - std::exp(-2.f * kPi * sm_[0] / static_cast<float>(sr_))) * (side - low_);
            const float s = side + (sm_[1] - 1.f) * low_ + (sm_[2] - 1.f) * (side - low_);
            io.out(0).audio.ch[0][i] = (mid + s) * std::min(1.f, 1.f - sm_[3]);
            io.out(0).audio.ch[1][i] = (mid - s) * std::min(1.f, 1.f + sm_[3]);
        }
    }
    double sr_ = 48000.0;
    float low_ = 0.f;
    Smooth<4> sm_;
};

// High-pass, low shelf, two bells, high shelf, low-pass.
class Equaliser : public Processor {
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr); }
    void reset() override { sm_.reset(); for (auto& b : f_) b[0].reset(), b[1].reset(); }
    void process(const ProcessContext& c, Io& io) override {
        for (int k = 0; k < 12; ++k) {
            const bool freq = k == 0 || k == 1 || k == 3 || k == 6 || k == 9 || k == 11;
            sm_.set(k, freq ? std::log2(io.param(k)) : io.param(k));
        }
        sm_.ready();
        const float hpOn = io.param(0) > 20.5f ? 1.f : 0.f, lpOn = io.param(11) < 19999.f ? 1.f : 0.f;
        on_[0].target(hpOn), on_[1].target(lpOn);
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            const float mh = on_[0].next(), ml = on_[1].next();
            if (isTick(i) || !have_) coefficients();
            for (int ch = 0; ch < 2; ++ch) {
                float x = io.in(0).audio->ch[ch][i];
                auto& hp = f_[0][ch];
                hp.tick(x, g_[0], 1.414f);
                x += mh * (hp.hp - x);
                for (int b = 1; b < 5; ++b) {
                    auto& f = f_[b][ch];
                    const float a = a_[b];
                    f.tick(x, g_[b], k_[b]);
                    if (b == 1) x = x + k_[b] * (a - 1.f) * f.bp + (a * a - 1.f) * f.lp;
                    else if (b == 4) x = a * a * f.hp + k_[b] * a * f.bp + f.lp;
                    else x = x + k_[b] * (a * a - 1.f) * f.bp;
                }
                auto& lp = f_[5][ch];
                lp.tick(x, g_[5], 1.414f);
                x += ml * (lp.lp - x);
                io.out(0).audio.ch[ch][i] = x;
            }
        }
    }
    void coefficients() {
        have_ = true;
        const auto g = [&](int p) { return Svf::warp(std::exp2(sm_[p]), sr_); };
        const auto a = [](float db) { return std::pow(10.f, db / 40.f); };
        a_[1] = a(sm_[2]), g_[1] = g(1) / std::sqrt(a_[1]), k_[1] = 1.414f;
        a_[2] = a(sm_[4]), g_[2] = g(3), k_[2] = 1.f / (sm_[5] * a_[2]);
        a_[3] = a(sm_[7]), g_[3] = g(6), k_[3] = 1.f / (sm_[8] * a_[3]);
        a_[4] = a(sm_[10]), g_[4] = g(9) * std::sqrt(a_[4]), k_[4] = 1.414f;
        g_[0] = g(0), g_[5] = g(11);
    }
    double sr_ = 48000.0;
    Smooth<12> sm_;
    struct Fade { float y = 0.f, t = 0.f; void target(float v) { t = v; } float next() { return y += 0.003f * (t - y); } } on_[2];
    Svf f_[6][2];
    float g_[6] = {}, k_[6] = {}, a_[6] = {};
    bool have_ = false;
};

class Follower : public Processor {
    void prepare(double sr) override { sr_ = sr; }
    void reset() override { env_ = 0.f, high_ = false; }
    void process(const ProcessContext& c, Io& io) override {
        const float gain = dbToGain(io.param(0)), up = onePole(io.param(1), sr_), down = onePole(io.param(2), sr_), thr = io.param(3);
        for (int i = c.offset; i < c.end(); ++i) {
            const float x = gain * std::max(std::fabs(io.in(0).audio->ch[0][i]), std::fabs(io.in(0).audio->ch[1][i]));
            env_ += (x > env_ ? up : down) * (x - env_);
            if (isTick(i)) io.out(0).cv.v[i / kCvStep] = std::min(env_, 1.f), io.out(1).cv.v[i / kCvStep] = -std::min(env_, 1.f);
            if (high_ ? env_ < thr * 0.7f : env_ > thr) {
                high_ = !high_;
                send(io.out(2), high_ ? Event::GateOn : Event::GateOff, i, 0, high_ ? std::min(1.f, env_) : 0.f);
            }
        }
    }
    double sr_ = 48000.0;
    float env_ = 0.f;
    bool high_ = false;
};

// The two halves are separate sections, so one unit can split a signal and merge it back.
class AudioBay : public Processor {  // merge 4 -> 1, split 1 -> 4
    void prepare(double) override {}
    void reset() override {}
    void process(const ProcessContext& c, Io& io) override {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = c.offset; i < c.end(); ++i) {
                if (c.section == 0) io.out(0).audio.ch[ch][i] = io.in(0).audio->ch[ch][i] + io.in(1).audio->ch[ch][i] + io.in(2).audio->ch[ch][i] + io.in(3).audio->ch[ch][i];
                else for (int k = 1; k < 5; ++k) io.out(k).audio.ch[ch][i] = io.in(4).audio->ch[ch][i];
            }
    }
};

class CvBay : public Processor {  // merge 4 -> 1 with trims, split 1 -> 3 plus inverted
    void prepare(double) override {}
    void reset() override {}
    void process(const ProcessContext& c, Io& io) override {
        for (int i = c.offset; i < c.end(); ++i) {
            if (!isTick(i)) continue;
            const int s = i / kCvStep;
            if (c.section == 0) {
                float m = 0.f;
                for (int k = 0; k < 4; ++k) m += io.param(k) * io.in(k).cv->v[s];
                io.out(0).cv.v[s] = std::clamp(m, -1.f, 1.f);
            } else {
                const float x = io.in(4).cv->v[s];
                for (int k = 1; k < 4; ++k) io.out(k).cv.v[s] = x;
                io.out(4).cv.v[s] = -x;
            }
        }
    }
};

class GateBay : public Processor {  // split 1 -> 4
    void prepare(double) override {}
    void reset() override {}
    void process(const ProcessContext& c, Io& io) override {
        if (io.in(0).eventsReset) for (int k = 0; k < 4; ++k) send(io.out(k), Event::GateOff, c.offset, 0, 0.f);
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i)
            while (const auto* e = ev.take(i)) for (int k = 0; k < 4; ++k) io.out(k).events.push(*e);
    }
};

}  // namespace

void registerDynamicsDevices(Registry& r) {
    using C = ParamDesc::Curve;
    const PortDesc in{0, "Audio", Signal::Audio}, out{0, "Audio", Signal::Audio};
    r.add({"dyn.clamp", "CLAMP Compressor",
           {{0, "Threshold", -60.f, 0.f, -18.f, C::Linear, "dB"}, {1, "Ratio", 1.f, 20.f, 4.f, C::Log}, {2, "Attack", 0.1f, 200.f, 5.f, C::Log, "ms"},
            {3, "Release", 5.f, 2000.f, 120.f, C::Log, "ms"}, {4, "Knee", 0.1f, 24.f, 6.f, C::Linear, "dB"}, {5, "Make-up", 0.f, 24.f, 0.f, C::Linear, "dB"},
            {6, "Mix", 0.f, 1.f, 1.f}, {7, "Sidechain high-pass", 20.f, 1000.f, 20.f, C::Log, "Hz"}},
           {in, {1, "Sidechain", Signal::Audio}}, {out, {1, "Gain reduction CV", Signal::Cv}}},
          [] { return std::make_unique<Compressor>(); });
    r.add({"dyn.peakguard", "PEAKGUARD Limiter",
           {{0, "Drive", 0.f, 24.f, 0.f, C::Linear, "dB"}, {1, "Ceiling", -12.f, 0.f, -0.3f, C::Linear, "dB"}, {2, "Release", 5.f, 1000.f, 80.f, C::Log, "ms"}, {3, "True peak", 0.f, 1.f, 1.f, C::Stepped}},
           {in}, {out, {1, "Gain reduction CV", Signal::Cv}}},
          [] { return std::make_unique<Limiter>(); });
    r.add({"fx.imager", "STEREO IMAGER",
           {{0, "Crossover", 60.f, 6000.f, 300.f, C::Log, "Hz"}, {1, "Low width", 0.f, 2.f, 1.f}, {2, "High width", 0.f, 2.f, 1.f}, {3, "Balance", -1.f, 1.f, 0.f}},
           {in}, {out}},
          [] { return std::make_unique<Imager>(); });
    r.add({"fx.eq", "CONSOLE EQ",
           {{0, "High-pass", 20.f, 1000.f, 20.f, C::Log, "Hz"}, {1, "Low frequency", 30.f, 500.f, 100.f, C::Log, "Hz"}, {2, "Low gain", -18.f, 18.f, 0.f, C::Linear, "dB"},
            {3, "Low-mid frequency", 100.f, 3000.f, 400.f, C::Log, "Hz"}, {4, "Low-mid gain", -18.f, 18.f, 0.f, C::Linear, "dB"}, {5, "Low-mid Q", 0.3f, 8.f, 1.f, C::Log},
            {6, "High-mid frequency", 600.f, 9000.f, 2500.f, C::Log, "Hz"}, {7, "High-mid gain", -18.f, 18.f, 0.f, C::Linear, "dB"}, {8, "High-mid Q", 0.3f, 8.f, 1.f, C::Log},
            {9, "High frequency", 1500.f, 16000.f, 8000.f, C::Log, "Hz"}, {10, "High gain", -18.f, 18.f, 0.f, C::Linear, "dB"}, {11, "Low-pass", 1000.f, 20000.f, 20000.f, C::Log, "Hz"}},
           {in}, {out}},
          [] { return std::make_unique<Equaliser>(); });
    r.add({"mod.tracer", "TRACER Envelope Follower",
           {{0, "Gain", -12.f, 36.f, 6.f, C::Linear, "dB"}, {1, "Attack", 0.1f, 200.f, 3.f, C::Log, "ms"}, {2, "Release", 5.f, 2000.f, 120.f, C::Log, "ms"}, {3, "Gate threshold", 0.02f, 1.f, 0.3f}},
           {in}, {{0, "CV", Signal::Cv}, {1, "Inverted CV", Signal::Cv}, {2, "Gate", Signal::Gate}}},
          [] { return std::make_unique<Follower>(); });
    const auto halves = [](DeviceDesc d) { d.sections = 2; return d; };
    r.add(halves({"util.audio-bay", "AUDIO BAY", {},
           {{0, "Merge 1", Signal::Audio}, {1, "Merge 2", Signal::Audio}, {2, "Merge 3", Signal::Audio}, {3, "Merge 4", Signal::Audio}, {4, "Split in", Signal::Audio, 1}},
           {{0, "Merged", Signal::Audio}, {1, "Split 1", Signal::Audio, 1}, {2, "Split 2", Signal::Audio, 1}, {3, "Split 3", Signal::Audio, 1}, {4, "Split 4", Signal::Audio, 1}}}),
          [] { return std::make_unique<AudioBay>(); });
    r.add(halves({"util.cv-bay", "CV BAY",
           {{0, "Trim 1", -1.f, 1.f, 1.f}, {1, "Trim 2", -1.f, 1.f, 1.f}, {2, "Trim 3", -1.f, 1.f, 1.f}, {3, "Trim 4", -1.f, 1.f, 1.f}},
           {{0, "Merge 1", Signal::Cv}, {1, "Merge 2", Signal::Cv}, {2, "Merge 3", Signal::Cv}, {3, "Merge 4", Signal::Cv}, {4, "Split in", Signal::Cv, 1}},
           {{0, "Merged", Signal::Cv}, {1, "Split 1", Signal::Cv, 1}, {2, "Split 2", Signal::Cv, 1}, {3, "Split 3", Signal::Cv, 1}, {4, "Split inverted", Signal::Cv, 1}}}),
          [] { return std::make_unique<CvBay>(); });
    r.add({"util.gate-bay", "GATE BAY", {}, {{0, "Gate", Signal::Gate}},
           {{0, "Gate 1", Signal::Gate}, {1, "Gate 2", Signal::Gate}, {2, "Gate 3", Signal::Gate}, {3, "Gate 4", Signal::Gate}}},
          [] { return std::make_unique<GateBay>(); });
}

}  // namespace vektur
