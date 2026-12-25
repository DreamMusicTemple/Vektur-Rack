// DISTORTION LAB, DELAY MATRIX, SPACE VERB, FILTER BANK, PATINA.
#include "Devices.h"
#include "Dsp.h"

namespace vektur {
namespace {
using namespace dsp;

class Distortion : public Processor {
    void prepare(double sr) override {
        sr_ = sr, sm_.prepare(sr);
        for (auto& c : ch_) c.os.prepare(), c.dry.prepare(Oversampler4::kLatency + 2);
    }
    void reset() override {
        sm_.reset(), env_ = 0.f, now_ = -1, fade_ = 1.f;
        for (auto& c : ch_) c.os.reset(), c.dry.reset(), c.tone.reset(), c.held = c.count = c.tape = c.dcX = c.dcY = 0.f;
    }
    int latency() const override { return Oversampler4::kLatency; }
    struct Channel {
        Oversampler4 os;
        DelayLine dry;
        Svf tone;
        float held = 0.f, count = 0.f, tape = 0.f, dcX = 0.f, dcY = 0.f;
    };
    // x is driven; p is the Shape control, 0..1
    static float shape(int a, float x, float p, Channel& c) {
        switch (a) {
            case 0: { const float n = 1.5f + 4.f * p; return x / std::pow(1.f + std::pow(std::fabs(x), n), 1.f / n); }  // Warm: soft to firm knee
            case 1: { const float b = 0.7f * p; return std::tanh(x + b) - std::tanh(b); }  // Tube
            case 2: {  // Tape: the lows saturate first and the highs soften
                c.tape += (0.35f - 0.3f * p) * (x - c.tape);
                return 0.8f * std::tanh(1.6f * c.tape) + 0.45f * std::tanh(x - c.tape);
            }
            case 3: return (2.f / kPi) * std::atan(x * (1.f + 4.f * p));              // Overdrive
            case 4: { const float s = x < 0.f ? -1.f : 1.f; return s * (1.f - std::exp(-std::fabs(x) * (1.f + 8.f * p))); }  // Fuzz
            case 5: { const float t = 1.f - 0.8f * p; return std::clamp(x, -t, t) / t; }  // Clip
            case 6: return std::sin(x * (1.f + 3.f * p));                             // Fold
            case 7: { const float y = std::tanh(x); return y + p * (std::fabs(y) - y); }  // Rectify
            case 8: { const float q = std::exp2(1.f + 11.f * (1.f - p)); return std::round(std::clamp(x, -1.f, 1.f) * q) / q; }  // Bits
            default:                                                                  // Rate
                if ((c.count += 1.f) >= 4.f + 156.f * p) c.count = 0.f, c.held = std::clamp(x, -1.f, 1.f);
                return c.held;
        }
    }
    void process(const ProcessContext& c, Io& io) override {
        const int algo = static_cast<int>(io.param(0));
        if (now_ < 0) now_ = was_ = algo;
        if (algo != now_ && fade_ >= 1.f) was_ = now_, now_ = algo, fade_ = 0.f;
        sm_.set(0, io.param(1)), sm_.set(1, io.param(2)), sm_.set(2, std::log2(io.param(3))), sm_.set(3, dbToGain(io.param(4))), sm_.set(4, io.param(5)), sm_.ready();
        const float step = 1.f / static_cast<float>(0.01 * sr_), up = onePole(2.0, sr_), down = onePole(120.0, sr_);
        const float dc = 1.f - static_cast<float>(2.0 * M_PI * 8.0 / sr_);
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            if (isTick(i)) {
                cv_ = io.in(1).cv->v[i / kCvStep];
                g_ = Svf::warp(std::exp2(sm_[2]), sr_);
            }
            cvSmooth_ += 0.02f * (cv_ - cvSmooth_);
            const float drive = dbToGain(sm_[0] + 24.f * cvSmooth_), p = sm_[1];
            float peak = 0.f;
            for (int k = 0; k < 2; ++k) {
                auto& s = ch_[k];
                const float x = io.in(0).audio->ch[k][i];
                peak = std::max(peak, std::fabs(x));
                const float f = fade_;
                float y = s.os.process(x * drive, [&](float v) {
                    const float a = shape(now_, v, p, s);
                    return f >= 1.f ? a : shape(was_, v, p, s) * (1.f - f) + a * f;
                });
                s.dcY = y - s.dcX + dc * s.dcY, s.dcX = y;
                s.tone.tick(s.dcY, g_, 1.414f);
                s.dry.write(x);
                const float d = s.dry.exact(Oversampler4::kLatency + 1);
                io.out(0).audio.ch[k][i] = d + sm_[4] * (s.tone.lp * sm_[3] - d);
            }
            fade_ = std::min(1.f, fade_ + step);
            env_ += (peak > env_ ? up : down) * (peak - env_);
            if (isTick(i)) io.out(1).cv.v[i / kCvStep] = std::min(1.f, env_ * 2.f);
        }
    }
    double sr_ = 48000.0;
    Smooth<5> sm_;
    Channel ch_[2];
    float env_ = 0.f, fade_ = 1.f, cv_ = 0.f, cvSmooth_ = 0.f, g_ = 0.5f;
    int now_ = -1, was_ = 0;
};

class Echo : public Processor {
    void prepare(double sr) override {
        sr_ = sr, sm_.prepare(sr), time_.prepare(sr, 120.0);
        for (auto& d : d_) d.prepare(static_cast<int>(sr * 4.1));
    }
    void reset() override {
        sm_.reset(), first_ = true, phase_ = 0.0, duck_ = 0.f, gate_ = false, roll_ = 0.f, open_ = 1.f;
        for (int k = 0; k < 2; ++k) d_[k].reset(), lp_[k].reset(), hp_[k].reset();
    }
    void process(const ProcessContext& c, Io& io) override {
        const double ms = io.param(1) > 0.5f ? division(io.param(2)) * 60000.0 / c.transport.bpm : io.param(0);
        const float target = static_cast<float>(std::clamp(ms, 1.0, 4000.0) * 0.001 * sr_);
        first_ ? time_.snap(target) : time_.target(target);
        first_ = false;
        sm_.set(0, io.param(3)), sm_.set(1, std::log2(io.param(4))), sm_.set(2, std::log2(io.param(5))), sm_.set(3, dbToGain(io.param(6)));
        sm_.set(4, io.param(7)), sm_.set(5, io.param(9)), sm_.set(6, io.param(10)), sm_.set(7, io.param(11)), sm_.set(8, io.param(12)), sm_.ready();
        const float up = onePole(5.0, sr_), down = onePole(250.0, sr_), swift = onePole(2.0, sr_);
        const bool triggered = io.param(14) > 0.5f;
        if (io.in(2).eventsReset) gate_ = false;
        EventCursor ev(io.in(2).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = ev.take(i)) gate_ = e->type == Event::GateOn ? true : e->type == Event::GateOff ? false : gate_;
            // Roll repeats what is in the line and shuts the input. Triggered: the gate opens the input instead.
            roll_ += swift * ((io.param(13) > 0.5f || (gate_ && !triggered) ? 1.f : 0.f) - roll_), open_ += swift * ((!triggered || gate_ ? 1.f : 0.f) - open_);
            sm_.next();
            if (isTick(i)) {
                const float cv = io.in(1).cv->v[i / kCvStep];
                gh_ = Svf::warp(std::exp2(sm_[1]), sr_), gl_ = Svf::warp(std::exp2(sm_[2] + 4.f * cv), sr_);
            }
            const float t = time_.next();
            const float mod = sm_[4] * 0.004f * static_cast<float>(sr_);
            const float in[2] = {io.in(0).audio->ch[0][i], io.in(0).audio->ch[1][i]};
            float wet[2];
            for (int k = 0; k < 2; ++k) {
                const float wob = mod * (1.f + std::sin(2.f * kPi * (static_cast<float>(phase_) + 0.25f * static_cast<float>(k))));
                const float x = d_[k].read(t * (k ? 1.f + 0.05f * sm_[5] : 1.f) + wob);
                hp_[k].tick(x, gh_, 1.414f), lp_[k].tick(hp_[k].hp, gl_, 1.414f);
                wet[k] = lp_[k].lp + roll_ * (x - lp_[k].lp);  // a roll does not wear away
            }
            phase_ += io.param(8) / sr_;
            phase_ -= std::floor(phase_);
            const float pp = sm_[6], mono = 0.5f * (in[0] + in[1]);
            const float feed[2] = {in[0] + pp * (mono - in[0]), in[1] * (1.f - pp)};
            const float back[2] = {wet[0] + pp * (wet[1] - wet[0]), wet[1] + pp * (wet[0] - wet[1])};
            for (int k = 0; k < 2; ++k) {
                const float x = feed[k] * open_ * (1.f - roll_) + (sm_[0] + roll_ * (1.f - sm_[0])) * back[k], y = std::tanh(x * sm_[3]) / sm_[3];
                d_[k].write(y + roll_ * (std::clamp(x, -2.f, 2.f) - y));  // the loop saturates, so it can self-oscillate safely
            }
            const float peak = std::max(std::fabs(in[0]), std::fabs(in[1]));
            duck_ += (peak > duck_ ? up : down) * (peak - duck_);
            const float level = sm_[8] * (1.f - sm_[7] * std::min(1.f, 3.f * duck_));
            for (int k = 0; k < 2; ++k) io.out(0).audio.ch[k][i] = in[k] * std::min(1.f, 2.f - 2.f * sm_[8]) + wet[k] * std::min(1.f, 2.f * level);
        }
    }
    double sr_ = 48000.0, phase_ = 0.0;
    Smooth<9> sm_;
    Smoothed time_;
    DelayLine d_[2];
    Svf lp_[2], hp_[2];
    float gh_ = 0.01f, gl_ = 0.5f, duck_ = 0.f, roll_ = 0.f, open_ = 1.f;
    bool first_ = true, gate_ = false;
};

// Eight-line feedback delay network with input diffusion and an optional gate.
class Reverb : public Processor {
    static constexpr int kN = 8;
    static constexpr float kMs[kN] = {29.7f, 34.3f, 38.9f, 43.7f, 50.9f, 57.1f, 63.3f, 71.9f};
    static constexpr float kDiffuse[4] = {4.31f, 7.13f, 11.37f, 16.83f};
    void prepare(double sr) override {
        sr_ = sr, sm_.prepare(sr), size_.prepare(sr, 200.0);
        for (auto& l : line_) l.prepare(static_cast<int>(sr * 0.13));
        for (auto& d : diff_) for (auto& l : d) l.prepare(static_cast<int>(sr * 0.02));
        for (auto& l : pre_) l.prepare(static_cast<int>(sr * 0.26));
    }
    void reset() override {
        for (auto& l : line_) l.reset();
        for (auto& d : diff_) for (auto& l : d) l.reset();
        for (auto& l : pre_) l.reset();
        damp_.fill(0.f), low_[0] = low_[1] = 0.f, sm_.reset(), first_ = true, phase_ = 0.0, env_ = 0.f, gate_ = 1.f, hold_ = 0;
    }
    void process(const ProcessContext& c, Io& io) override {
        first_ ? size_.snap(io.param(1)) : size_.target(io.param(1));
        first_ = false;
        sm_.set(0, static_cast<float>(io.param(0) * 0.001 * sr_)), sm_.set(1, io.param(3)), sm_.set(2, io.param(5)), sm_.set(3, io.param(6)), sm_.set(4, io.param(10)), sm_.ready();
        const float cut = onePole(1000.0 / (2.0 * M_PI * io.param(4)), sr_);
        const bool gated = io.param(7) > 0.5f;
        const float thr = dbToGain(io.param(8)), fall = onePole(12.0, sr_), rise = onePole(1.0, sr_), envDown = onePole(20.0, sr_);
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            const float size = size_.next();
            if (isTick(i))
                for (int n = 0; n < kN; ++n) {
                    len_[n] = kMs[n] * 0.001f * static_cast<float>(sr_) * size;
                    gain_[n] = std::pow(10.f, -3.f * len_[n] / static_cast<float>(io.param(2) * sr_));
                }
            float x[2];
            float peak = 0.f;
            for (int k = 0; k < 2; ++k) {
                const float in = io.in(0).audio->ch[k][i];
                peak = std::max(peak, std::fabs(in));
                pre_[k].write(in);
                float y = pre_[k].read(1.f + sm_[0]);
                low_[k] += cut * (y - low_[k]);
                y -= low_[k];
                for (int d = 0; d < 4; ++d) {  // Schroeder all-pass diffusers
                    const float z = diff_[k][d].read(kDiffuse[d] * (k ? 1.07f : 1.f) * 0.001f * static_cast<float>(sr_));
                    const float v = y - 0.62f * z;
                    diff_[k][d].write(v);
                    y = z + 0.62f * v;
                }
                x[k] = y;
            }
            float v[kN];
            const float m = sm_[2] * 0.0006f * static_cast<float>(sr_);
            for (int n = 0; n < kN; ++n) {
                const float w = n < 4 ? m * (1.f + std::sin(2.f * kPi * (static_cast<float>(phase_) + 0.25f * static_cast<float>(n)))) : 0.f;
                const float r = line_[n].read(len_[n] + w) * gain_[n];
                damp_[static_cast<std::size_t>(n)] += (1.f - 0.95f * sm_[1]) * (r - damp_[static_cast<std::size_t>(n)]);
                v[n] = damp_[static_cast<std::size_t>(n)];
            }
            phase_ += 0.7 / sr_;
            phase_ -= std::floor(phase_);
            const float left = 0.5f * (v[0] - v[2] + v[4] - v[6]), right = 0.5f * (v[1] - v[3] + v[5] - v[7]);
            for (int s = 1; s < kN; s <<= 1)  // Hadamard mix, energy-preserving
                for (int a = 0; a < kN; a += 2 * s)
                    for (int b = a; b < a + s; ++b) {
                        const float p = v[b], q = v[b + s];
                        v[b] = p + q, v[b + s] = p - q;
                    }
            for (int n = 0; n < kN; ++n) line_[n].write(v[n] * 0.35355339f + 0.5f * x[n & 1]);
            env_ += (peak > env_ ? 1.f : envDown) * (peak - env_);
            if (env_ > thr) hold_ = static_cast<int>(io.param(9) * 0.001 * sr_);
            else if (hold_ > 0) --hold_;
            const float want = !gated || hold_ > 0 ? 1.f : 0.f;
            gate_ += (want > gate_ ? rise : fall) * (want - gate_);
            const float mid = 0.5f * (left + right), side = 0.5f * (left - right) * sm_[3];
            const float wet[2] = {(mid + side) * gate_, (mid - side) * gate_};
            for (int k = 0; k < 2; ++k)
                io.out(0).audio.ch[k][i] = io.in(0).audio->ch[k][i] * std::min(1.f, 2.f - 2.f * sm_[4]) + wet[k] * std::min(1.f, 2.f * sm_[4]);
        }
    }
    double sr_ = 48000.0, phase_ = 0.0;
    Smooth<5> sm_;
    Smoothed size_;
    DelayLine line_[kN], diff_[2][4], pre_[2];
    std::array<float, kN> damp_{};
    float len_[kN] = {}, gain_[kN] = {}, low_[2] = {}, env_ = 0.f, gate_ = 1.f;
    int hold_ = 0;
    bool first_ = true;
};

class Filter : public Processor {
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr), glide_ = onePole(1.0, sr); }
    void reset() override { sm_.reset(), env_ = 0.f, open_ = false, first_ = true; for (auto& f : f_) f[0].reset(), f[1].reset(); }
    void process(const ProcessContext& c, Io& io) override {
        const int mode = static_cast<int>(io.param(0));
        for (int m = 0; m < 5; ++m) sm_.set(m, m == mode ? 1.f : 0.f);
        sm_.set(5, std::log2(io.param(1))), sm_.set(6, io.param(2)), sm_.set(7, dbToGain(io.param(3))), sm_.ready();
        const float up = onePole(2.0, sr_), down = onePole(io.param(6), sr_);
        EventCursor ev(io.in(2).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = ev.take(i)) if (e->type == Event::GateOn) open_ = true;
            sm_.next();
            env_ += open_ ? up * (1.05f - env_) : down * (0.f - env_);
            if (env_ >= 1.f) open_ = false;
            const float oct = sm_[5] + 5.f * io.param(4) * io.in(1).cv->v[i / kCvStep] + 5.f * io.param(5) * env_;
            first_ ? cut_ = oct : cut_ += glide_ * (oct - cut_);
            first_ = false;
            const float g = Svf::warp(std::exp2(std::clamp(cut_, 4.f, 14.5f)), sr_), k = 2.f - 1.94f * sm_[6];
            for (int ch = 0; ch < 2; ++ch) {
                const float x = std::tanh(io.in(0).audio->ch[ch][i] * sm_[7]) / std::min(sm_[7], 4.f);
                auto &a = f_[0][ch], &b = f_[1][ch];
                a.tick(x, g, k), b.tick(a.lp, g, 1.6f);
                io.out(0).audio.ch[ch][i] = sm_[0] * b.lp + sm_[1] * a.lp + sm_[2] * a.bp * k + sm_[3] * a.hp + sm_[4] * (a.lp + a.hp);
            }
        }
    }
    double sr_ = 48000.0;
    Smooth<8> sm_;
    Svf f_[2][2];
    float env_ = 0.f, cut_ = 10.f, glide_ = 0.02f;
    bool open_ = false, first_ = true;
};

// One-knob vintage colour. Every character is a setting of one chain, so changes morph.
class Patina : public Processor {
    struct Look { float hp, lp, drive, wow, rate, hiss, dust, crush, width; };
    static constexpr Look kLooks[16] = {
        {30.f, 14000.f, 8.f, 0.10f, 0.6f, 0.0010f, 0.f, 0.f, 1.f},     // Reel
        {60.f, 9000.f, 5.f, 0.35f, 0.55f, 0.0010f, 0.05f, 0.f, 0.8f},  // Groove
        {90.f, 6500.f, 12.f, 0.60f, 1.3f, 0.0035f, 0.f, 0.f, 0.9f},    // Cassette
        {350.f, 3200.f, 16.f, 0.f, 0.5f, 0.0040f, 0.f, 0.f, 0.f},      // Wireless
        {500.f, 2600.f, 22.f, 0.f, 0.5f, 0.0015f, 0.f, 0.5f, 0.f},     // Handset
        {120.f, 4200.f, 3.f, 1.f, 0.35f, 0.0010f, 0.f, 0.f, 1.5f},     // Haze
        {80.f, 5500.f, 26.f, 0.9f, 3.1f, 0.0050f, 0.08f, 0.3f, 0.6f},  // Damaged
        {40.f, 7000.f, 6.f, 0.f, 0.5f, 0.f, 0.f, 1.f, 1.f},            // Arcade
        {180.f, 5000.f, 18.f, 0.f, 0.5f, 0.0060f, 0.02f, 0.f, 0.f},    // Newsreel
        {70.f, 8000.f, 10.f, 0.45f, 2.2f, 0.0020f, 0.f, 0.15f, 1.2f},  // Dictaphone
        {25.f, 2200.f, 9.f, 0.25f, 0.2f, 0.0004f, 0.f, 0.f, 1.3f},     // Next door
        {250.f, 12000.f, 28.f, 0.f, 0.5f, 0.0010f, 0.f, 0.2f, 0.7f},   // Megaphone
        {35.f, 11000.f, 4.f, 0.8f, 0.9f, 0.0003f, 0.f, 0.f, 1.8f},     // Seasick
        {100.f, 7500.f, 14.f, 0.15f, 0.55f, 0.0020f, 0.35f, 0.f, 0.3f},  // Shellac
        {45.f, 4800.f, 20.f, 0.05f, 0.4f, 0.0008f, 0.f, 0.55f, 0.9f},  // Sampler
        {30.f, 16000.f, 18.f, 0.f, 0.5f, 0.0002f, 0.f, 0.f, 1.2f}};    // Console
    void prepare(double sr) override {
        sr_ = sr, sm_.prepare(sr, 40.0), base_ = static_cast<int>(sr * 0.008);
        for (auto& d : d_) d.prepare(2 * base_ + 8);
        for (auto& d : dry_) d.prepare(base_ + 4);
    }
    int latency() const override { return base_; }
    void reset() override {
        sm_.reset(), phase_ = 0.0, noise_ = {}, dust_ = 0.f;
        for (int k = 0; k < 2; ++k) d_[k].reset(), dry_[k].reset(), hp_[k].reset(), lp_[k].reset(), held_[k] = 0.f;
        count_ = 0.f;
    }
    void process(const ProcessContext& c, Io& io) override {
        const auto& l = kLooks[std::clamp(static_cast<int>(io.param(0)), 0, 15)];
        const float a = io.param(1);
        const auto mix = [&](float from, float to) { return from + a * (to - from); };
        sm_.set(0, mix(std::log2(12.f), std::log2(l.hp))), sm_.set(1, mix(std::log2(20000.f), std::log2(l.lp))), sm_.set(2, a * l.drive), sm_.set(3, a * l.wow);
        sm_.set(4, l.rate), sm_.set(5, a * l.hiss), sm_.set(6, a * l.dust), sm_.set(7, a * l.crush), sm_.set(8, mix(1.f, l.width)), sm_.set(9, io.param(2)), sm_.set(10, dbToGain(io.param(3)));
        sm_.set(11, std::min(1.f, a * 20.f)), sm_.ready();
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            if (isTick(i)) gh_ = Svf::warp(std::exp2(sm_[0]), sr_), gl_ = Svf::warp(std::exp2(sm_[1]), sr_), drive_ = dbToGain(sm_[2]);
            const float p = static_cast<float>(phase_);
            const float wob = sm_[3] * 0.0025f * static_cast<float>(sr_) * (0.7f * std::sin(2.f * kPi * p) + 0.3f * std::sin(2.f * kPi * 7.f * p));
            phase_ += sm_[4] / sr_;
            phase_ -= std::floor(phase_);
            const float r = noise_.next();
            if (r > 1.f - 0.0008f * sm_[6] * static_cast<float>(48000.0 / sr_) * 10.f) dust_ = 0.4f * noise_.next();
            dust_ *= 0.75f;
            const float hold = 1.f + 10.f * sm_[7];
            const bool fresh = (count_ += 1.f) >= hold;
            if (fresh) count_ -= hold;
            float y[2];
            for (int k = 0; k < 2; ++k) {
                const float x = io.in(0).audio->ch[k][i];
                d_[k].write(x), dry_[k].write(x);
                float v = d_[k].read(static_cast<float>(base_ + 1) + wob);
                hp_[k].tick(v, gh_, 1.414f), lp_[k].tick(hp_[k].hp, gl_, 1.414f);
                v = std::tanh(lp_[k].lp * drive_) / std::sqrt(drive_);
                if (fresh) held_[k] = std::round(v * 48.f) / 48.f;
                v += sm_[7] * (held_[k] - v);
                y[k] = v + sm_[5] * noise_.next() + dust_;
            }
            const float mid = 0.5f * (y[0] + y[1]), side = 0.5f * (y[0] - y[1]) * sm_[8];
            const float wet[2] = {mid + side, mid - side};
            for (int k = 0; k < 2; ++k) {
                const float d = dry_[k].exact(base_ + 1);
                io.out(0).audio.ch[k][i] = (d + sm_[9] * sm_[11] * (wet[k] - d)) * sm_[10];
            }
        }
    }
    double sr_ = 48000.0, phase_ = 0.0;
    Smooth<12> sm_;
    DelayLine d_[2], dry_[2];
    Svf hp_[2], lp_[2];
    Noise noise_;
    float held_[2] = {}, gh_ = 0.01f, gl_ = 0.9f, drive_ = 1.f, dust_ = 0.f, count_ = 0.f;
    int base_ = 1;
};

}  // namespace

void registerEffectDevices(Registry& r) {
    using C = ParamDesc::Curve;
    const PortDesc in{0, "Audio", Signal::Audio}, out{0, "Audio", Signal::Audio};
    r.add({"fx.distortion", "DISTORTION LAB",
           {{0, "Algorithm", 0.f, 9.f, 0.f, C::Stepped}, {1, "Drive", 0.f, 48.f, 12.f, C::Linear, "dB"}, {2, "Shape", 0.f, 1.f, 0.3f}, {3, "Tone", 200.f, 18000.f, 12000.f, C::Log, "Hz"},
            {4, "Output", -36.f, 12.f, -6.f, C::Linear, "dB"}, {5, "Mix", 0.f, 1.f, 1.f}},
           {in, {1, "Drive CV", Signal::Cv}}, {out, {1, "Envelope CV", Signal::Cv}}},
          [] { return std::make_unique<Distortion>(); });
    r.add({"fx.delay-matrix", "DELAY MATRIX",
           {{0, "Time", 1.f, 2000.f, 350.f, C::Log, "ms"}, {1, "Sync", 0.f, 1.f, 1.f, C::Stepped}, {2, "Division", 0.f, 13.f, 6.f, C::Stepped}, {3, "Feedback", 0.f, 1.1f, 0.4f},
            {4, "Low cut", 20.f, 2000.f, 80.f, C::Log, "Hz"}, {5, "High cut", 300.f, 18000.f, 6000.f, C::Log, "Hz"}, {6, "Loop drive", 0.f, 24.f, 3.f, C::Linear, "dB"},
            {7, "Wobble depth", 0.f, 1.f, 0.1f}, {8, "Wobble rate", 0.05f, 8.f, 0.6f, C::Log, "Hz"}, {9, "Offset", 0.f, 1.f, 0.f}, {10, "Ping-pong", 0.f, 1.f, 0.f}, {11, "Ducking", 0.f, 1.f, 0.f}, {12, "Mix", 0.f, 1.f, 0.3f},
            {13, "Roll", 0.f, 1.f, 0.f, C::Stepped}, {14, "Gate use", 0.f, 1.f, 0.f, C::Stepped}},
           {in, {1, "High cut CV", Signal::Cv}, {2, "Gate", Signal::Gate}}, {out}},
          [] { return std::make_unique<Echo>(); });
    r.add({"fx.space-verb", "SPACE VERB",
           {{0, "Pre-delay", 0.f, 250.f, 15.f, C::Linear, "ms"}, {1, "Size", 0.3f, 1.6f, 1.f}, {2, "Decay", 0.2f, 20.f, 2.2f, C::Log, "s"}, {3, "Damping", 0.f, 1.f, 0.4f}, {4, "Low cut", 20.f, 1000.f, 120.f, C::Log, "Hz"},
            {5, "Movement", 0.f, 1.f, 0.3f}, {6, "Width", 0.f, 1.5f, 1.f}, {7, "Gate", 0.f, 1.f, 0.f, C::Stepped}, {8, "Gate threshold", -60.f, 0.f, -24.f, C::Linear, "dB"}, {9, "Gate hold", 10.f, 1000.f, 200.f, C::Log, "ms"}, {10, "Mix", 0.f, 1.f, 0.25f}},
           {in}, {out}},
          [] { return std::make_unique<Reverb>(); });
    r.add({"fx.filter-bank", "FILTER BANK",
           {{0, "Mode", 0.f, 4.f, 0.f, C::Stepped}, {1, "Cutoff", 30.f, 18000.f, 1200.f, C::Log, "Hz"}, {2, "Resonance", 0.f, 1.f, 0.3f}, {3, "Drive", 0.f, 30.f, 0.f, C::Linear, "dB"},
            {4, "CV amount", -1.f, 1.f, 0.5f}, {5, "Envelope amount", -1.f, 1.f, 0.f}, {6, "Envelope decay", 10.f, 5000.f, 250.f, C::Log, "ms"}},
           {in, {1, "Cutoff CV", Signal::Cv}, {2, "Envelope gate", Signal::Gate}}, {out}},
          [] { return std::make_unique<Filter>(); });
    r.add({"fx.patina", "PATINA",
           {{0, "Character", 0.f, 15.f, 0.f, C::Stepped}, {1, "Amount", 0.f, 1.f, 0.5f}, {2, "Mix", 0.f, 1.f, 1.f}, {3, "Output", -24.f, 12.f, 0.f, C::Linear, "dB"}},
           {in}, {out}},
          [] { return std::make_unique<Patina>(); });
}

}  // namespace vektur
