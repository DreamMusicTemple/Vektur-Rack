// ORBIT dual LFO and CURVE step modulator.
#include "Devices.h"
#include "Dsp.h"

namespace vektur {
namespace {
using namespace dsp;

class Orbit : public Processor {
    void prepare(double) override {}
    void reset() override { ph_[0] = ph_[1] = 0.0, cycle_[0] = cycle_[1] = 0, retrig_ = false, last_ = 0.f; }
    void process(const ProcessContext& c, Io& io) override {
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = ev.take(i)) retrig_ = retrig_ || e->type == Event::GateOn || e->type == Event::Tick;
            if (!isTick(i)) continue;
            if (retrig_) ph_[0] = ph_[1] = 0.0, ++cycle_[0], ++cycle_[1], retrig_ = false;
            for (int k = 1; k >= 0; --k) {  // LFO 2 first: it can bend LFO 1
                const int b = k * 6;
                double p = ph_[k];
                std::int64_t n = cycle_[k];
                const bool sync = io.param(b + 1) > 0.5f;
                if (sync) {
                    const double at = c.ppqAt(c.position + i - c.offset) / division(io.param(b + 2)) + 1e-9;
                    n = static_cast<std::int64_t>(std::floor(at)), p = at - std::floor(at);
                } else {
                    float bendOct = 4.f * io.in(1 + k).cv->v[i / kCvStep];
                    if (k == 0) bendOct += 4.f * io.param(12) * last_;
                    ph_[k] += std::min(0.5, io.param(b) * std::exp2(bendOct) * kCvStep / c.sampleRate);
                    if (ph_[k] >= 1.0) ph_[k] -= 1.0, ++cycle_[k];
                }
                p += io.param(b + 5);
                if (p >= 1.0) p -= 1.0;
                float v = lfoWave(static_cast<int>(io.param(b + 3)), p, n, k ? 0x51ed270bu : 0x2f9be6cdu);
                if (k == 1) last_ = v;
                v *= io.param(b + 4);
                io.out(k).cv.v[i / kCvStep] = v;
            }
        }
    }
    double ph_[2] = {};
    std::int64_t cycle_[2] = {};
    float last_ = 0.f;
    bool retrig_ = false;
};

// Three 16-point drawn curves locked to tempo. Each goes out as CV, and any of them can
// shape drive, level, filter, pan and echo for audio passing through.
class Curve : public Processor {
    static constexpr int kCurves = 3;
    void prepare(double sr) override {
        sr_ = sr, sm_.prepare(sr), time_.prepare(sr, 100.0);
        for (auto& l : line_) l.prepare(static_cast<int>(sr * 2.05));
    }
    void reset() override { std::fill_n(v_, kCurves, 0.f), first_ = true, sm_.reset(); for (int c = 0; c < 2; ++c) lp_[c].reset(), line_[c].reset(); }
    void process(const ProcessContext& c, Io& io) override {
        static constexpr int kPoints[kCurves] = {5, 21, 37}, kLength[kCurves] = {0, 53, 54};
        const float slide = io.param(1), k = onePole(1.5, sr_);
        const auto pick = [&](int i) { return std::clamp(static_cast<int>(io.param(i)), 0, kCurves - 1); };
        const int level = pick(55), filter = pick(56), drive = pick(58), echo = pick(60), pan = pick(62);
        sm_.set(0, io.param(2)), sm_.set(1, io.param(3)), sm_.set(2, io.param(4)), sm_.set(3, io.param(57)), sm_.set(4, io.param(59)), sm_.set(5, io.param(61)), sm_.ready();
        const float t = static_cast<float>(std::min(2.0, division(io.param(63)) * 60.0 / c.transport.bpm) * sr_);
        first_ ? time_.snap(t) : time_.target(t);
        for (int i = c.offset; i < c.end(); ++i) {
            const double ppq = c.ppqAt(c.position + i - c.offset);
            for (int n = 0; n < kCurves; ++n) {
                const double at = ppq / division(io.param(kLength[n])) + 1e-9, x = (at - std::floor(at)) * 16.0;
                const int a = std::min(15, static_cast<int>(x));
                const float f = static_cast<float>(x) - static_cast<float>(a), here = io.param(kPoints[n] + a), next = io.param(kPoints[n] + (a + 1) % 16);
                const float target = here + (slide > 0.f ? std::clamp((f - 1.f + slide) / slide, 0.f, 1.f) : 0.f) * (next - here);
                first_ ? v_[n] = target : v_[n] += k * (target - v_[n]);
            }
            first_ = false;
            sm_.next();
            if (isTick(i)) {
                const int s = i / kCvStep;
                io.out(1).cv.v[s] = 2.f * v_[0] - 1.f, io.out(2).cv.v[s] = v_[0], io.out(3).cv.v[s] = v_[1], io.out(4).cv.v[s] = v_[2];
                g_ = Svf::warp(std::exp2(7.f + 7.2f * v_[filter]), sr_);
            }
            const float dirt = sm_[3] * v_[drive], push = 1.f + 20.f * dirt * dirt, back = 1.f / std::sqrt(push), gain = 1.f - sm_[0] * (1.f - v_[level]);
            const float side = sm_[5] * (2.f * v_[pan] - 1.f), late = time_.next(), send = sm_[4] * v_[echo];
            for (int ch = 0; ch < 2; ++ch) {
                float x = io.in(0).audio->ch[ch][i];
                x += std::min(1.f, 5.f * dirt) * (std::tanh(x * push) * back * 1.3f - x);
                x *= gain;
                lp_[ch].tick(x, g_, 1.f);
                x += sm_[1] * (lp_[ch].lp - x);
                x *= ch ? std::min(1.f, 1.f + side) : std::min(1.f, 1.f - side);
                const float wet = line_[ch].read(late);
                line_[ch].write(send * x + 0.5f * wet);
                io.out(0).audio.ch[ch][i] = (x + (sm_[4] > 0.f ? wet : 0.f)) * sm_[2];
            }
        }
    }
    double sr_ = 48000.0;
    float v_[kCurves] = {}, g_ = 0.5f;
    Svf lp_[2];
    DelayLine line_[2];
    Smooth<6> sm_;
    Smoothed time_;
    bool first_ = true;
};

}  // namespace

void registerModulationDevices(Registry& r) {
    using C = ParamDesc::Curve;
    DeviceDesc d{"mod.orbit", "ORBIT Dual LFO", {},
                 {{0, "Retrigger", Signal::Gate}, {1, "Rate 1 CV", Signal::Cv}, {2, "Rate 2 CV", Signal::Cv}},
                 {{0, "CV 1", Signal::Cv}, {1, "CV 2", Signal::Cv}}};
    for (int k = 0; k < 2; ++k) {
        const std::string n = "LFO " + std::to_string(k + 1) + " ";
        d.params.push_back({k * 10, n + "rate", 0.01f, 100.f, k ? 0.2f : 1.f, C::Log, "Hz"});
        d.params.push_back({k * 10 + 1, n + "sync", 0.f, 1.f, 0.f, C::Stepped});
        d.params.push_back({k * 10 + 2, n + "division", 0.f, 13.f, 5.f, C::Stepped});
        d.params.push_back({k * 10 + 3, n + "shape", 0.f, 6.f, 0.f, C::Stepped});
        d.params.push_back({k * 10 + 4, n + "depth", -1.f, 1.f, 1.f});
        d.params.push_back({k * 10 + 5, n + "phase", 0.f, 1.f, 0.f});
    }
    d.params.push_back({30, "LFO 2 to rate 1", -1.f, 1.f, 0.f});
    r.add(d, [] { return std::make_unique<Orbit>(); });

    DeviceDesc v{"mod.curve", "CURVE Step Modulator",
                 {{0, "Length", 0.f, 13.f, 5.f, C::Stepped}, {1, "Slide", 0.f, 1.f, 1.f}, {2, "Level depth", 0.f, 1.f, 1.f}, {3, "Filter depth", 0.f, 1.f, 0.f}, {4, "Output", 0.f, 1.f, 1.f}},
                 {{0, "Audio", Signal::Audio}}, {{0, "Audio", Signal::Audio}, {1, "CV", Signal::Cv}, {2, "Positive CV", Signal::Cv}, {3, "B CV", Signal::Cv}, {4, "C CV", Signal::Cv}}};
    for (int s = 0; s < 16; ++s) v.params.push_back({100 + s, "Point " + std::to_string(s + 1), 0.f, 1.f, std::min(1.f, static_cast<float>(s) / 10.f)});
    for (int s = 0; s < 16; ++s) v.params.push_back({200 + s, "B point " + std::to_string(s + 1), 0.f, 1.f, 1.f - std::fabs(static_cast<float>(s) - 8.f) / 8.f});
    for (int s = 0; s < 16; ++s) v.params.push_back({300 + s, "C point " + std::to_string(s + 1), 0.f, 1.f, s % 4 == 0 ? 1.f : s % 4 == 2 ? 0.4f : 0.f});
    for (auto& p : std::vector<ParamDesc>{{10, "B length", 0.f, 13.f, 2.f, C::Stepped}, {11, "C length", 0.f, 13.f, 2.f, C::Stepped}, {12, "Level curve", 0.f, 2.f, 0.f, C::Stepped}, {13, "Filter curve", 0.f, 2.f, 0.f, C::Stepped}, {14, "Drive depth", 0.f, 1.f, 0.f}, {15, "Drive curve", 0.f, 2.f, 1.f, C::Stepped},
             {16, "Echo depth", 0.f, 1.f, 0.f}, {17, "Echo curve", 0.f, 2.f, 2.f, C::Stepped}, {18, "Pan depth", 0.f, 1.f, 0.f}, {19, "Pan curve", 0.f, 2.f, 1.f, C::Stepped}, {20, "Echo division", 0.f, 13.f, 6.f, C::Stepped}}) v.params.push_back(p);
    r.add(v, [] { return std::make_unique<Curve>(); });
}

}  // namespace vektur
