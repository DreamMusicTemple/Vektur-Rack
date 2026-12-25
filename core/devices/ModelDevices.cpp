// HEXAFM six-operator synthesizer and RESONATOR physical model.
#include "Devices.h"
#include "Voice.h"

namespace vektur {
namespace {
using namespace dsp;

class HexaFm : public Processor {
    static constexpr int kPer = 11, kGlobal = 12;  // per operator: level, ratio, fixed, frequency, detune, A, D, S, R, velocity, feedback
    // For each algorithm: which operators modulate operator n (bits), then which are heard.
    static constexpr std::uint8_t kAlgo[20][7] = {
        {2, 4, 8, 16, 32, 0, 1}, {2, 4, 0, 16, 32, 0, 9}, {2, 0, 8, 0, 32, 0, 21}, {2, 4, 8, 0, 32, 0, 17}, {62, 0, 0, 0, 0, 0, 1}, {6, 0, 0, 48, 0, 0, 9}, {2, 12, 0, 0, 32, 0, 17},
        {2, 0, 32, 32, 32, 0, 29}, {4, 4, 0, 32, 32, 0, 27}, {32, 32, 32, 32, 32, 0, 31}, {2, 0, 0, 0, 0, 0, 61}, {2, 0, 8, 0, 0, 0, 53}, {2, 4, 0, 0, 0, 0, 57}, {14, 0, 0, 32, 32, 0, 1},
        {2, 28, 0, 0, 32, 0, 1}, {6, 8, 8, 0, 32, 0, 17}, {2, 4, 56, 0, 0, 0, 1}, {0, 4, 8, 0, 32, 0, 19}, {0, 0, 0, 16, 32, 0, 15}, {0, 0, 0, 0, 0, 0, 63}};
    struct Voice : VoiceBase {
        Adsr env[6];
        double ph[6] = {}, inc[6] = {};
        float out[6] = {}, old[6] = {}, lev[6] = {}, levTo[6] = {};
        bool fresh = false;
        void start(bool legato) {
            for (auto& e : env) e.on();
            if (legato) return;
            for (int k = 0; k < 6; ++k) env[k].v = 0.f, ph[k] = 0.0, out[k] = old[k] = 0.f;
            fresh = true;
        }
    };

public:
    static DeviceDesc describe() {
        using C = ParamDesc::Curve;
        DeviceDesc d{"inst.hexafm", "HEXAFM", {}, {{0, "MIDI", Signal::Midi}, {1, "Index CV", Signal::Cv}, {2, "Pitch CV", Signal::Cv}}, {{0, "Audio", Signal::Audio}}};
        static constexpr float kLevel[6] = {1.f, 0.45f, 0.f, 0.f, 0.f, 0.f}, kRatio[6] = {1.f, 2.f, 3.f, 1.f, 1.f, 14.f};
        for (int o = 0; o < 6; ++o) {
            const std::string n = "Op " + std::to_string(o + 1) + " ";
            const int b = o * 20;
            for (auto& p : std::vector<ParamDesc>{{b, n + "level", 0.f, 1.f, kLevel[o]}, {b + 1, n + "ratio", 0.125f, 32.f, kRatio[o], C::Log}, {b + 2, n + "fixed", 0.f, 1.f, 0.f, C::Stepped}, {b + 3, n + "frequency", 0.1f, 10000.f, 440.f, C::Log, "Hz"},
                     {b + 4, n + "detune", -50.f, 50.f, 0.f, C::Linear, "ct"}, {b + 5, n + "attack", 0.5f, 10000.f, 2.f, C::Log, "ms"}, {b + 6, n + "decay", 5.f, 20000.f, 900.f, C::Log, "ms"}, {b + 7, n + "sustain", 0.f, 1.f, o ? 0.2f : 0.6f},
                     {b + 8, n + "release", 5.f, 20000.f, 300.f, C::Log, "ms"}, {b + 9, n + "velocity", 0.f, 1.f, 0.5f}, {b + 10, n + "feedback", 0.f, 1.f, 0.f}}) d.params.push_back(p);
        }
        for (auto& p : std::vector<ParamDesc>{{200, "Algorithm", 0.f, 19.f, 0.f, C::Stepped}, {201, "Index", 0.f, 2.f, 1.f}, {202, "LFO rate", 0.05f, 30.f, 5.f, C::Log, "Hz"}, {203, "LFO shape", 0.f, 6.f, 0.f, C::Stepped}, {204, "LFO to pitch", 0.f, 1.f, 0.f}, {205, "LFO to index", 0.f, 1.f, 0.f},
                 {206, "Wheel to vibrato", 0.f, 1.f, 0.2f}, {207, "Key scaling", 0.f, 1.f, 0.3f}, {208, "Glide", 0.1f, 2000.f, 0.1f, C::Log, "ms"}, {209, "Play mode", 0.f, 2.f, 0.f, C::Stepped}, {210, "Voices", 1.f, 12.f, 12.f, C::Stepped}, {211, "Volume", -48.f, 12.f, -6.f, C::Linear, "dB"}}) d.params.push_back(p);
        return d;
    }

private:
    void prepare(double sr) override { sr_ = sr, notes_.prepare(sr), out_.prepare(sr, 8.0); }
    void reset() override { notes_.reset(), first_ = true, ph_ = 0.0, cyc_ = 0; }
    void process(const ProcessContext& c, Io& io) override {
        float p[6 * kPer + kGlobal];
        for (int k = 0; k < 6 * kPer + kGlobal; ++k) p[k] = io.param(k);
        const float* q = p + 6 * kPer;
        const auto& algo = kAlgo[static_cast<int>(q[0])];
        int carriers = 0;
        for (int o = 0; o < 6; ++o) carriers += algo[6] >> o & 1;
        const float volume = 0.3f * dbToGain(q[11]) / std::sqrt(static_cast<float>(carriers));
        out_.target(volume);
        if (first_) out_.snap(volume), first_ = false;
        notes_.configure(static_cast<int>(q[10]), static_cast<int>(q[9]));
        std::array<AdsrRates, 6> e{{{p[5], p[6], p[7], p[8], sr_}, {p[16], p[17], p[18], p[19], sr_}, {p[27], p[28], p[29], p[30], sr_}, {p[38], p[39], p[40], p[41], sr_}, {p[49], p[50], p[51], p[52], sr_}, {p[60], p[61], p[62], p[63], sr_}}};
        const float glide = onePole(q[8] * 0.4, sr_), smooth = onePole(1.5, sr_);
        if (io.in(0).eventsReset) notes_.releaseAll();
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* x = ev.take(i)) notes_.handle(*x);
            if (isTick(i)) {
                ph_ += static_cast<double>(q[2]) * kCvStep / sr_;
                if (ph_ >= 1.0) ph_ -= 1.0, ++cyc_;
                lfo_ = lfoWave(static_cast<int>(q[3]), ph_, cyc_, 0x77u);
            }
            float sum = 0.f;
            for (auto& v : notes_.voices) {
                if (!v.on) continue;
                const float kill = notes_.advance(v, glide);
                if (isTick(i) || v.fresh) {
                    const double pitch = v.pitch + 2.0 * static_cast<double>(notes_.bend) + 12.0 * static_cast<double>(io.in(2).cv->v[i / kCvStep]) + static_cast<double>(lfo_ * (q[4] * q[4] * 12.f + q[6] * notes_.wheel));
                    const double hz = 440.0 * std::exp2((pitch - 69.0) / 12.0);
                    const float index = std::max(0.f, q[1] * (1.f + q[5] * lfo_) + 2.f * io.in(1).cv->v[i / kCvStep]);
                    for (int o = 0; o < 6; ++o) {
                        const float* t = p + o * kPer;
                        const double f = (t[2] > 0.5f ? static_cast<double>(t[3]) : hz * static_cast<double>(t[1])) * std::exp2(static_cast<double>(t[4]) / 1200.0);
                        v.inc[o] = f / sr_;
                        const bool heard = algo[6] >> o & 1;
                        float l = t[0] * (1.f - t[9] * (1.f - v.velocity));
                        if (!heard) l = l * l * 1.6f * index * std::exp2(-q[7] * static_cast<float>(pitch - 60.0) / 12.f);  // cycles of phase
                        if (f > 0.47 * sr_) l = 0.f;
                        v.levTo[o] = l;
                        if (v.fresh) v.lev[o] = l;
                    }
                    v.fresh = false;
                }
                float mix = 0.f;
                bool alive = false;
                for (int o = 5; o >= 0; --o) {
                    const float env = v.env[o].tick(v.held, e[static_cast<std::size_t>(o)].a, e[static_cast<std::size_t>(o)].d, e[static_cast<std::size_t>(o)].s, e[static_cast<std::size_t>(o)].r);
                    v.lev[o] += smooth * (v.levTo[o] - v.lev[o]);
                    float m = 0.f;
                    for (int s = o + 1; s < 6; ++s) if (algo[o] >> s & 1) m += v.out[s];
                    const float fb = p[o * kPer + 10], x = static_cast<float>(v.ph[o]) + m + 0.55f * fb * fb * v.old[o];
                    const float y = std::sin(2.f * kPi * x);
                    v.old[o] = 0.5f * (v.old[o] + y);  // averaging tames feedback
                    v.out[o] = y * env * v.lev[o];
                    v.ph[o] += v.inc[o], v.ph[o] -= std::floor(v.ph[o]);
                    if (algo[6] >> o & 1) mix += v.out[o], alive = alive || env > 2e-5f;
                }
                sum += mix * kill;
                if (!v.held && !alive) v.on = false;
            }
            const float y = sum * out_.next();
            io.out(0).audio.ch[0][i] = io.out(0).audio.ch[1][i] = y;
        }
    }
    double sr_ = 48000.0, ph_ = 0.0;
    std::int64_t cyc_ = 0;
    float lfo_ = 0.f;
    bool first_ = true;
    Notes<Voice, 12> notes_;
    Smoothed out_;
};

// Strings and pipes are waveguides; bars, bells, plates and skins are banks of tuned modes.
class Resonator : public Processor {
    static constexpr int kModes = 14, kLine = 8192;
    static constexpr float kRatio[4][kModes] = {
        {1.f, 2.756f, 5.404f, 8.933f, 13.34f, 18.64f, 24.81f, 31.87f, 39.81f, 48.6f, 58.3f, 68.9f, 80.4f, 92.7f},               // free bar
        {1.f, 1.183f, 1.506f, 2.f, 2.514f, 2.662f, 3.011f, 4.166f, 5.433f, 6.796f, 8.215f, 9.5f, 11.1f, 13.2f},                // bell
        {1.f, 1.45f, 2.02f, 2.31f, 3.05f, 3.89f, 4.22f, 5.11f, 5.98f, 6.73f, 7.92f, 9.31f, 10.4f, 12.2f},                       // plate
        {1.f, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f, 3.156f, 3.501f, 3.6f, 3.652f, 4.06f, 4.154f, 4.601f, 4.903f}};           // skin
    struct Voice : VoiceBase {
        std::vector<float> line;
        int w = 0, age = 0;
        float lp = 0.f, ap = 0.f, lastIn = 0.f, delay = 100.f, gain = 1.f, soft = 0.f, noiseLp = 0.f, level = 0.f, breath = 0.f, dcX = 0.f, dcY = 0.f;
        float re[kModes] = {}, im[kModes] = {}, cr[kModes] = {}, ci[kModes] = {}, a[kModes] = {};
        bool fresh = false;
        Noise n;
        void start(bool legato) {
            age = 0, breath = 0.f, n.s = static_cast<std::uint32_t>((random + 2.f) * 1e8f) | 1u;
            if (legato) return;
            std::fill(line.begin(), line.end(), 0.f);
            w = 0, lp = ap = lastIn = noiseLp = dcX = dcY = 0.f, level = 1.f, fresh = true;
            for (int k = 0; k < kModes; ++k) re[k] = im[k] = 0.f;
        }
        float tap(float d) const {
            float r = static_cast<float>(w) - d;
            if (r < 0.f) r += kLine;
            const int i = static_cast<int>(r);
            const float f = r - static_cast<float>(i);
            const auto at = [&](int k) { return line[static_cast<std::size_t>(k & (kLine - 1))]; };
            const float A = at(i - 1), B = at(i), C = at(i + 1), D = at(i + 2);  // cubic keeps the top end in tune
            return B + 0.5f * f * (C - A + f * (2.f * A - 5.f * B + 4.f * C - D + f * (3.f * (B - C) + D - A)));
        }
    };

public:
    static DeviceDesc describe() {
        using C = ParamDesc::Curve;
        return {"inst.resonator", "RESONATOR",
                {{0, "Model", 0.f, 5.f, 0.f, C::Stepped}, {1, "Excitation", 0.f, 3.f, 0.f, C::Stepped}, {2, "Hardness", 0.f, 1.f, 0.6f}, {3, "Position", 0.02f, 0.5f, 0.2f}, {4, "Decay", 0.05f, 30.f, 3.f, C::Log, "s"}, {5, "Material", 0.f, 1.f, 0.4f},
                 {6, "Damping", 0.005f, 5.f, 0.25f, C::Log, "s"}, {7, "Stiffness", 0.f, 1.f, 0.f}, {8, "Body size", 0.f, 1.f, 0.5f}, {9, "Body level", 0.f, 1.f, 0.3f}, {10, "Breath level", 0.f, 1.f, 0.5f}, {11, "Vibrato", 0.f, 1.f, 0.f},
                 {12, "Vibrato rate", 0.5f, 12.f, 5.f, C::Log, "Hz"}, {13, "Spread", 0.f, 1.f, 0.3f}, {14, "Play mode", 0.f, 2.f, 0.f, C::Stepped}, {15, "Glide", 0.1f, 1000.f, 0.1f, C::Log, "ms"}, {16, "Volume", -48.f, 12.f, -6.f, C::Linear, "dB"}},
                {{0, "MIDI", Signal::Midi}, {1, "Audio excitation", Signal::Audio}, {2, "Material CV", Signal::Cv}}, {{0, "Audio", Signal::Audio}}};
    }

private:
    void prepare(double sr) override {
        sr_ = sr, notes_.prepare(sr), out_.prepare(sr, 8.0);
        for (auto& v : notes_.voices) v.line.assign(kLine, 0.f);
    }
    void reset() override { notes_.reset(), first_ = true, ph_ = 0.0; for (auto& b : body_) for (auto& f : b) f.reset(); }
    void refresh(Voice& v, const float* p, float cv) {
        const int model = static_cast<int>(p[0]);
        const double pitch = v.pitch + 2.0 * static_cast<double>(notes_.bend) + static_cast<double>(p[11] * p[11] * 0.7f + 0.3f * notes_.wheel) * std::sin(2.0 * M_PI * ph_);
        const float hz = static_cast<float>(440.0 * std::exp2((pitch - 69.0) / 12.0)), material = std::clamp(p[5] + cv, 0.f, 1.f);
        const float t60 = v.held ? p[4] : std::min(p[4], p[6]);
        if (model < 2) {
            v.soft = 0.02f + 0.6f * material * material;  // loop low-pass
            const float w = 2.f * kPi * hz / static_cast<float>(sr_), s = 1.f - v.soft;
            const float lag = std::atan2(v.soft * std::sin(w), 1.f - v.soft * std::cos(w)) / w;
            const float a = 0.72f * p[7];
            // Phase delay of the all-pass (z^-1 - a) / (1 - a z^-1), in samples
            const float ap = p[7] > 0.f ? 1.f + 2.f * std::atan2(a * std::sin(w), 1.f - a * std::cos(w)) / w : 0.f;
            const float period = static_cast<float>(sr_) / hz * (model == 1 ? 0.5f : 1.f);
            v.delay = std::clamp(period - lag - ap, 3.f, static_cast<float>(kLine - 4));
            const float loss = s / std::sqrt(1.f - 2.f * v.soft * std::cos(w) + v.soft * v.soft);  // undo the filter's loss at the fundamental
            v.gain = std::min(0.99995f, std::pow(10.f, -3.f * period / (t60 * static_cast<float>(sr_))) / std::max(loss, 0.2f));
        } else {
            const float* r = kRatio[model - 2];
            for (int k = 0; k < kModes; ++k) {
                const float f = hz * (r[k] * (1.f + p[7] * 0.06f * static_cast<float>(k)));
                if (f > 0.45f * static_cast<float>(sr_)) { v.cr[k] = v.ci[k] = v.a[k] = 0.f; continue; }
                const float d = std::pow(10.f, -3.f * (1.f + material * 1.6f * (r[k] - 1.f)) / (t60 * static_cast<float>(sr_)));
                const float w = 2.f * kPi * f / static_cast<float>(sr_);
                v.cr[k] = d * std::cos(w), v.ci[k] = d * std::sin(w);
                v.a[k] = std::sin(kPi * std::min(0.98f, p[3] * (0.6f + r[k]) * 0.5f)) * std::exp(-(1.f - p[2]) * 0.35f * (r[k] - 1.f));
            }
        }
    }
    void process(const ProcessContext& c, Io& io) override {
        float p[17];
        for (int k = 0; k < 17; ++k) p[k] = io.param(k);
        const int model = static_cast<int>(p[0]), kind = static_cast<int>(p[1]);
        notes_.configure(10, static_cast<int>(p[14]));
        out_.target(dbToGain(p[16]));
        if (first_) out_.snap(dbToGain(p[16])), first_ = false;
        const float glide = onePole(p[15] * 0.4, sr_), hard = 0.03f + 0.95f * p[2] * p[2], stiff = 0.72f * p[7];
        const int burst = static_cast<int>(sr_ * (kind == 0 ? 0.0035 : 0.0008 + 0.005 * static_cast<double>(1.f - p[2])));
        const float rise = onePole(25.0, sr_), fall = onePole(60.0, sr_), dc = 1.f - static_cast<float>(2.0 * M_PI * 12.0 / sr_);
        static constexpr float kBody[3] = {105.f, 215.f, 410.f};
        const float scale = std::exp2(1.2f - 2.4f * p[8]);
        const float bg[3] = {Svf::warp(kBody[0] * scale, sr_), Svf::warp(kBody[1] * scale, sr_), Svf::warp(kBody[2] * scale, sr_)};
        // Longer strikes add up in a mode, so scale by their length.
        const float strike = kind == 1 ? 1.1f / static_cast<float>(burst) : kind == 0 ? 0.9f / std::sqrt(static_cast<float>(burst)) : 0.12f;
        if (io.in(0).eventsReset) notes_.releaseAll();
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* x = ev.take(i)) notes_.handle(*x);
            if (isTick(i)) ph_ += static_cast<double>(p[12]) * kCvStep / sr_, ph_ -= std::floor(ph_);
            const float ext = 0.5f * (io.in(1).audio->ch[0][i] + io.in(1).audio->ch[1][i]);
            float l = 0.f, r = 0.f;
            for (auto& v : notes_.voices) {
                if (!v.on) continue;
                const float kill = notes_.advance(v, glide);
                if (isTick(i) || v.fresh) refresh(v, p, io.in(2).cv->v[i / kCvStep]), v.fresh = false;
                // Excitation: 0 pluck, 1 mallet, 2 breath, 3 audio input
                float x = 0.f;
                v.noiseLp += hard * (v.n.next() - v.noiseLp);
                if (kind == 0 && v.age < burst) x = 1.4f * v.noiseLp * v.velocity;
                else if (kind == 1 && v.age < burst) x = 0.9f * std::sin(kPi * static_cast<float>(v.age) / static_cast<float>(burst)) * v.velocity;
                else if (kind == 2) v.breath += v.held ? rise * (v.velocity - v.breath) : -fall * v.breath, x = 0.16f * p[10] * v.breath * (0.35f + v.noiseLp * 2.f);
                else if (kind == 3) x = 0.5f * ext * v.velocity * (v.held ? 1.f : 0.f);
                ++v.age;
                float y = 0.f;
                if (model < 2) {
                    const float back = v.tap(v.delay);
                    v.lp += (1.f - v.soft) * (back - v.lp);
                    float z = v.lp;
                    if (p[7] > 0.f) { const float t = z + stiff * v.ap; const float o = v.ap - stiff * t; v.ap = t; z = o; }  // dispersion
                    v.line[static_cast<std::size_t>(v.w)] = std::clamp(x + (model == 1 ? -1.f : 1.f) * v.gain * z, -4.f, 4.f);
                    if (++v.w == kLine) v.w = 0;
                    y = z - v.tap(std::max(2.f, v.delay * p[3]));  // listening point notches harmonics, like a pickup or pluck position
                    y *= 0.7f;
                } else {
                    for (int k = 0; k < kModes; ++k) {
                        const float a = v.cr[k] * v.re[k] - v.ci[k] * v.im[k] + x * v.a[k] * strike, b = v.ci[k] * v.re[k] + v.cr[k] * v.im[k];
                        v.re[k] = a, v.im[k] = b, y += b;
                    }
                    if (kind >= 2) y *= 0.35f;
                }
                v.dcY = y - v.dcX + dc * v.dcY, v.dcX = y, y = v.dcY;
                v.level = std::max(std::fabs(y), v.level * 0.9997f);
                if ((v.level < 1e-5f && v.age > static_cast<int>(sr_ * 0.2)) && !(v.held && kind >= 2)) v.on = false;
                const float pan = p[13] * std::clamp(static_cast<float>(v.note - 60) / 30.f, -1.f, 1.f);
                l += y * kill * std::min(1.f, 1.f - pan), r += y * kill * std::min(1.f, 1.f + pan);
            }
            const float g = out_.next(), s[2] = {l, r};
            for (int ch = 0; ch < 2; ++ch) {
                float b = 0.f;
                for (int k = 0; k < 3; ++k) body_[ch][k].tick(s[ch], bg[k], 0.12f), b += body_[ch][k].bp * 0.3f;
                io.out(0).audio.ch[ch][i] = g * std::clamp(s[ch] * (1.f - 0.4f * p[9]) + p[9] * b, -4.f, 4.f);
            }
        }
    }
    double sr_ = 48000.0, ph_ = 0.0;
    bool first_ = true;
    Notes<Voice, 10> notes_;
    Smoothed out_;
    Svf body_[2][3];
};

}  // namespace

std::unique_ptr<Processor> makeHexaFm() { return std::make_unique<HexaFm>(); }
std::unique_ptr<Processor> makeResonator() { return std::make_unique<Resonator>(); }

void registerModelDevices(Registry& r) {
    r.add(HexaFm::describe(), makeHexaFm);
    r.add(Resonator::describe(), makeResonator);
}

}  // namespace vektur
