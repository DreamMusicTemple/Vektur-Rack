// VORTEX-VA (virtual analogue), SPECTRA (wavetable) and TESSERA (grain table).
// Each has its own oscillator engine; the filter, envelopes, LFOs and matrix are shared.
#include "Devices.h"
#include "Voice.h"
#include "Wavetable.h"

namespace vektur {
namespace {
using namespace dsp;

struct OscMod { double pitchA = 0, pitchB = 0; float shapeA = 0, shapeB = 0, mix = 0, fm = 0; };  // refreshed each CV step
struct Stereo { float l = 0.f, r = 0.f; };

// ---- VORTEX-VA oscillators ---------------------------------------------------
// Band-limited steps: a 16-point windowed-sinc correction is mixed in around every jump,
// wherever it falls between two samples. The signal is delayed by 8 samples to make room.
class BlepRing {
public:
    static constexpr int kHalf = 8, kFine = 128;
    static const std::array<float, 2 * kHalf * kFine + 2>& table() {
        static const auto t = [] {
            std::array<float, 2 * kHalf * kFine + 2> r{};
            std::array<double, 2 * kHalf * kFine + 2> sum{};
            double total = 0;
            for (std::size_t i = 0; i < r.size(); ++i) {
                const double x = static_cast<double>(i) / kFine - kHalf, w = std::fabs(x) >= kHalf ? 0.0 : 0.42 + 0.5 * std::cos(M_PI * x / kHalf) + 0.08 * std::cos(2 * M_PI * x / kHalf);
                total += w * (std::fabs(x) < 1e-9 ? 0.9 : std::sin(0.9 * M_PI * x) / (M_PI * x)), sum[i] = total;
            }
            for (std::size_t i = 0; i < r.size(); ++i) r[i] = static_cast<float>(sum[i] / total - (static_cast<double>(i) / kFine - kHalf >= 0.0 ? 1.0 : 0.0));
            return r;
        }();
        return t;
    }
    void step(float h, float d) {  // a jump of h, d samples ago (0..1)
        const auto& t = table();
        const float x = std::clamp(d, 0.f, 1.f) * kFine;
        const int i = std::min(static_cast<int>(x), kFine - 1);
        const float f = x - static_cast<float>(i);
        for (int k = 0; k < 2 * kHalf; ++k) {
            const auto a = static_cast<std::size_t>(k * kFine + i);
            // the correction itself jumps at the centre: do not interpolate across it
            const float v = k == kHalf - 1 && i == kFine - 1 ? t[a] : t[a] + f * (t[a + 1] - t[a]);
            r_[(at_ + k) & 31] += h * v;
        }
    }
    float next(float x) {
        r_[(at_ + kHalf) & 31] += x;
        const float y = r_[at_];
        r_[at_] = 0.f, at_ = (at_ + 1) & 31;
        return y;
    }

private:
    float r_[32] = {};
    int at_ = 0;
};

struct BlepOsc {
    double phase = 0.0;
    static float shape(int w, double p, float pw) {
        const float x = static_cast<float>(p);
        switch (w) {
            case 0: return 2.f * x - 1.f;
            case 1: return p < static_cast<double>(pw) ? 1.f : -1.f;
            case 2: return x < 0.5f ? 4.f * x - 1.f : 3.f - 4.f * x;
            default: return std::sin(2.f * kPi * x);
        }
    }
    // jump(height, samples ago) is called for every step. sync: how long ago the master wrapped, or -1.
    template <typename Jump>
    float tick(int w, double inc, float width, float sync, float* wrapped, Jump&& jump) {
        const double pw = static_cast<double>(width);
        double from = phase, late = 0.0;  // late: time left in this sample after the stretch
        const auto run = [&](double to) {
            if (w == 1 && from < pw && to >= pw) jump(-2.f, static_cast<float>((to - pw) / inc + late));
        };
        if (wrapped) *wrapped = -1.f;
        double end = from + inc;
        if (sync >= 0.f) {
            late = static_cast<double>(sync), end = from + inc * (1.0 - late);
        }
        if (end >= 1.0) {
            const double over = (end - 1.0) / inc + late, keep = late;
            late = over, run(1.0), late = keep;
            if (w == 0) jump(-2.f, static_cast<float>(over));
            if (w == 1) jump(2.f, static_cast<float>(over));
            if (wrapped) *wrapped = static_cast<float>(over);
            from = 0.0, end -= 1.0;
        }
        run(end);
        if (sync >= 0.f) {
            const float h = shape(w, 0.0, width) - shape(w, end, width);
            if (h != 0.f) jump(h, sync);
            late = 0.0, from = 0.0, end = inc * static_cast<double>(sync);
            run(end);
        }
        phase = end;
        return shape(w, phase, width);
    }
};

struct VortexSource {
    static constexpr int kUnison = 7, kParams = 18;
    static void describe(std::vector<ParamDesc>& p) {
        using C = ParamDesc::Curve;
        for (auto& d : std::vector<ParamDesc>{{0, "A wave", 0.f, 4.f, 0.f, C::Stepped}, {1, "A shape", 0.f, 1.f, 0.5f}, {2, "A octave", -3.f, 3.f, 0.f, C::Stepped}, {3, "A semitone", -12.f, 12.f, 0.f, C::Stepped, "st"},
                 {4, "A unison", 1.f, 7.f, 1.f, C::Stepped}, {5, "A detune", 0.f, 1.f, 0.25f}, {6, "A spread", 0.f, 1.f, 0.7f},
                 {7, "B wave", 0.f, 4.f, 0.f, C::Stepped}, {8, "B shape", 0.f, 1.f, 0.5f}, {9, "B octave", -3.f, 3.f, 0.f, C::Stepped}, {10, "B semitone", -12.f, 12.f, 0.f, C::Stepped, "st"}, {11, "B fine", -50.f, 50.f, 6.f, C::Linear, "ct"},
                 {12, "Mix A to B", 0.f, 1.f, 0.3f}, {13, "Sub level", 0.f, 1.f, 0.f}, {14, "Noise level", 0.f, 1.f, 0.f}, {15, "Sync A to B", 0.f, 1.f, 0.f, C::Stepped}, {16, "B to A FM", 0.f, 1.f, 0.f}, {17, "Digital table", 0.f, 11.f, 3.f, C::Stepped}}) p.push_back(d);
    }
    BlepOsc a[kUnison], b, sub;
    BlepRing left, right, both;
    double inc[kUnison] = {}, incB = 0.0;
    float gl[kUnison] = {}, gr[kUnison] = {}, pwA = 0.5f, pwB = 0.5f, mix = 0.f, fm = 0.f, last = 0.f;
    int n = 1, level = 0, levelB = 0;
    Noise noise;
    void prepare(double) { BlepRing::table(); }
    void start(float random, const float*) {
        left = right = both = {};
        for (int k = 0; k < kUnison; ++k) a[k] = {}, a[k].phase = k ? 0.5 + 0.5 * static_cast<double>(hashed(k, static_cast<std::uint32_t>(random * 1e6f) + 7u)) : 0.0, a[k].phase -= std::floor(a[k].phase);
        b = {}, sub = {}, last = 0.f, noise.s = static_cast<std::uint32_t>((random + 2.f) * 1e8f) | 1u;
    }
    void update(const float* p, const OscMod& m, double pitch, double sr) {
        n = static_cast<int>(p[4]);
        const float norm = 1.f / std::sqrt(static_cast<float>(n));
        for (int k = 0; k < n; ++k) {
            const float s = n > 1 ? 2.f * static_cast<float>(k) / static_cast<float>(n - 1) - 1.f : 0.f;
            const double cents = static_cast<double>(s * (0.7f + 0.3f * std::fabs(s)) * p[5] * 0.5f);
            inc[k] = std::min(0.45, 440.0 * std::exp2((pitch + m.pitchA + 12.0 * static_cast<double>(p[2]) + static_cast<double>(p[3]) + cents - 69.0) / 12.0) / sr);
            const float pan = s * p[6] * (k & 1 ? 1.f : -1.f);
            gl[k] = norm * std::min(1.f, 1.f - pan), gr[k] = norm * std::min(1.f, 1.f + pan);
        }
        incB = std::min(0.45, 440.0 * std::exp2((pitch + m.pitchB + 12.0 * static_cast<double>(p[9]) + static_cast<double>(p[10]) + 0.01 * static_cast<double>(p[11]) - 69.0) / 12.0) / sr);
        pwA = std::clamp(p[1] + m.shapeA, 0.03f, 0.97f), pwB = std::clamp(p[8] + m.shapeB, 0.03f, 0.97f);
        mix = std::clamp(p[12] + m.mix, 0.f, 1.f), fm = std::clamp(p[16] + m.fm, 0.f, 1.f);
        level = Wavetables::levelFor(inc[n - 1] * static_cast<double>(1.f + 3.f * fm)), levelB = Wavetables::levelFor(incB);
    }
    Stereo tick(const float* p) {
        const auto& w = Wavetables::get();
        const int wa = static_cast<int>(p[0]), wb = static_cast<int>(p[7]), table = static_cast<int>(p[17]);
        float wrap = -1.f;
        const float yb = b.tick(wb, incB, pwB, -1.f, &wrap, [&](float h, float d) { both.step(h * mix, d); });
        const float vb = wb == 4 ? w.read(table, levelB, pwB, b.phase) : yb, sync = p[15] > 0.5f ? wrap : -1.f, mixA = 1.f - mix;
        Stereo s;
        for (int k = 0; k < n; ++k) {
            const double i = std::clamp(inc[k] * static_cast<double>(1.f + 3.f * fm * last), 1e-7, 0.45);
            const float y = a[k].tick(wa, i, pwA, sync, nullptr, [&](float h, float d) { left.step(h * gl[k] * mixA, d), right.step(h * gr[k] * mixA, d); });
            const float v = wa == 4 ? w.read(table, level, pwA, a[k].phase) : y;
            s.l += gl[k] * v, s.r += gr[k] * v;
        }
        last = vb;
        const float o = p[13] > 0.f ? p[13] * sub.tick(1, inc[0] * 0.5, 0.5f, -1.f, nullptr, [&](float h, float d) { both.step(h * p[13], d); }) : 0.f;
        const float c = both.next(mix * vb + o) + p[14] * noise.next();
        return {left.next(s.l * mixA) + c, right.next(s.r * mixA) + c};
    }
};

// ---- SPECTRA oscillators -------------------------------------------------------
struct SpectraSource {
    static constexpr int kUnison = 5, kParams = 19;
    static void describe(std::vector<ParamDesc>& p) {
        using C = ParamDesc::Curve;
        for (int k = 0; k < 2; ++k) {
            const std::string n = k ? "B " : "A ";
            p.push_back({k * 8, n + "table", 0.f, 11.f, k ? 6.f : 2.f, C::Stepped}), p.push_back({k * 8 + 1, n + "position", 0.f, 1.f, 0.f});
            p.push_back({k * 8 + 2, n + "warp mode", 0.f, 6.f, 0.f, C::Stepped}), p.push_back({k * 8 + 3, n + "warp amount", 0.f, 1.f, 0.f});
            p.push_back({k * 8 + 4, n + "semitone", -36.f, 36.f, 0.f, C::Stepped, "st"}), p.push_back({k * 8 + 5, n + "unison", 1.f, 5.f, k ? 1.f : 3.f, C::Stepped});
            p.push_back({k * 8 + 6, n + "detune", 0.f, 1.f, 0.2f}), p.push_back({k * 8 + 7, n + "spread", 0.f, 1.f, 0.7f});
        }
        p.push_back({16, "Mix A to B", 0.f, 1.f, 0.35f}), p.push_back({17, "B to A phase modulation", 0.f, 1.f, 0.f}), p.push_back({18, "Phase scatter", 0.f, 1.f, 1.f});
    }
    struct Osc { double phase[kUnison] = {}, inc[kUnison] = {}; float gl[kUnison] = {}, gr[kUnison] = {}, pos = 0.f, posTo = 0.f, warp = 0.f, warpTo = 0.f; int n = 1, level = 0; } o[2];
    float mix = 0.f, pm = 0.f, last = 0.f;
    void prepare(double) {}
    void start(float random, const float* p) {
        for (int k = 0; k < 2; ++k) {
            for (int u = 0; u < kUnison; ++u) o[k].phase[u] = static_cast<double>(p[18]) * (0.5 + 0.4999 * static_cast<double>(hashed(u + 8 * k, static_cast<std::uint32_t>((random + 2.f) * 1e6f))));
            o[k].pos = -1.f;
        }
        last = 0.f;
    }
    void update(const float* p, const OscMod& m, double pitch, double sr) {
        for (int k = 0; k < 2; ++k) {
            auto& c = o[k];
            const float* q = p + 8 * k;
            c.n = static_cast<int>(q[5]);
            c.posTo = std::clamp(q[1] + (k ? m.shapeB : m.shapeA), 0.f, 1.f), c.warpTo = q[3];
            if (c.pos < 0.f) c.pos = c.posTo, c.warp = c.warpTo;
            const float norm = 1.f / std::sqrt(static_cast<float>(c.n));
            for (int u = 0; u < c.n; ++u) {
                const float s = c.n > 1 ? 2.f * static_cast<float>(u) / static_cast<float>(c.n - 1) - 1.f : 0.f, pan = s * q[7];
                c.inc[u] = std::min(0.45, 440.0 * std::exp2((pitch + (k ? m.pitchB : m.pitchA) + static_cast<double>(q[4] + 0.4f * s * q[6]) - 69.0) / 12.0) / sr);
                c.gl[u] = norm * std::min(1.f, 1.f - pan), c.gr[u] = norm * std::min(1.f, 1.f + pan);
            }
            const int mode = static_cast<int>(q[2]);  // warping adds harmonics, so read a duller level
            const float stretch = mode == 1 ? 1.f + 7.f * c.warpTo : mode == 0 ? 1.f : mode == 5 ? 1.f : 1.f + 2.f * c.warpTo;
            c.level = Wavetables::levelFor(c.inc[c.n - 1] * static_cast<double>(stretch * (k ? 1.f : 1.f + 2.f * pm)));
        }
        mix = std::clamp(p[16] + m.mix, 0.f, 1.f), pm = std::clamp(p[17] + m.fm, 0.f, 1.f);
    }
    static float warpPhase(int mode, float x, float w, float& gain) {
        gain = 1.f;
        switch (mode) {
            case 1: { gain = std::min(1.f, 12.f * (1.f - x)); const float y = x * (1.f + 7.f * w); return y - std::floor(y); }          // Sync, windowed at the reset
            case 2: { const float b = 0.5f - 0.45f * w; return x < b ? 0.5f * x / b : 0.5f + 0.5f * (x - b) / (1.f - b); }            // Bend
            case 3: { const float y = x < 0.5f ? 2.f * x : 2.f - 2.f * x; return x + w * (0.9999f * y - x); }                        // Mirror
            case 4: { const float d = 1.f - 0.9f * w; return x < d ? x / d : 0.f; }                                                  // Squeeze
            case 5: { const float q = std::exp2(9.f - 7.f * w); return w > 0.f ? std::floor(x * q) / q : x; }                        // Steps
            case 6: { const float y = x + 0.35f * w * std::sin(2.f * kPi * x); return y - std::floor(y); }                          // Phase distortion
            default: return x;
        }
    }
    Stereo tick(const float* p) {
        const auto& w = Wavetables::get();
        Stereo s[2];
        for (int k = 1; k >= 0; --k) {
            auto& c = o[k];
            c.pos += 0.01f * (c.posTo - c.pos), c.warp += 0.01f * (c.warpTo - c.warp);
            const int table = static_cast<int>(p[8 * k]), mode = static_cast<int>(p[8 * k + 2]);
            for (int u = 0; u < c.n; ++u) {
                double x = c.phase[u];
                if (k == 0 && pm > 0.f) x += static_cast<double>(pm * last), x -= std::floor(x);
                float gain;
                const float y = warpPhase(mode, static_cast<float>(x), c.warp, gain), v = gain * w.read(table, c.level, c.pos, static_cast<double>(y));
                s[k].l += c.gl[u] * v, s[k].r += c.gr[u] * v;
                c.phase[u] += c.inc[u], c.phase[u] -= std::floor(c.phase[u]);
            }
            if (k == 1) last = 0.5f * (s[1].l + s[1].r);
        }
        return {s[0].l * (1.f - mix) + s[1].l * mix, s[0].r * (1.f - mix) + s[1].r * mix};
    }
};

// ---- TESSERA oscillators -------------------------------------------------------
// Two windowed grains per period: pitch sets how often they start, Formant how fast they read.
struct TesseraSource {
    static constexpr int kParams = 15;
    static void describe(std::vector<ParamDesc>& p) {
        using C = ParamDesc::Curve;
        for (int k = 0; k < 2; ++k) {
            const std::string n = k ? "B " : "A ";
            p.push_back({k * 7, n + "grain table", 0.f, 11.f, k ? 8.f : 2.f, C::Stepped}), p.push_back({k * 7 + 1, n + "index", 0.f, 1.f, 0.f}), p.push_back({k * 7 + 2, n + "motion", -2.f, 2.f, k ? 0.1f : 0.25f});
            p.push_back({k * 7 + 3, n + "formant", -24.f, 24.f, 0.f, C::Linear, "st"}), p.push_back({k * 7 + 4, n + "semitone", -36.f, 36.f, 0.f, C::Stepped, "st"});
            p.push_back({k * 7 + 5, n + "scatter", 0.f, 1.f, 0.f}), p.push_back({k * 7 + 6, n + "width", 0.f, 1.f, 0.5f});
        }
        p.push_back({14, "Mix A to B", 0.f, 1.f, 0.3f});
    }
    struct Grain { double phase = 0.0; float index = 0.f, pan = 0.f; };
    struct Osc { double phase = 0.0, inc = 0.0, read = 0.0, travel = 0.0; Grain g[2]; int cur = 0, level = 0; float index = 0.f, width = 0.f; } o[2];
    float mix = 0.f;
    double step = 0.0;
    Noise noise;
    void prepare(double sr) { step = 1.0 / sr; }
    void start(float random, const float*) { for (auto& c : o) c = {}, c.g[1].phase = 0.5; noise.s = static_cast<std::uint32_t>((random + 2.f) * 1e8f) | 1u; }
    void update(const float* p, const OscMod& m, double pitch, double sr) {
        step = 1.0 / sr;
        for (int k = 0; k < 2; ++k) {
            auto& c = o[k];
            const float* q = p + 7 * k;
            c.inc = std::min(0.45, 440.0 * std::exp2((pitch + (k ? m.pitchB : m.pitchA) + static_cast<double>(q[4]) - 69.0) / 12.0) / sr);
            c.read = std::min(0.45, c.inc * std::exp2(static_cast<double>(q[3]) / 12.0));
            c.index = q[1] + (k ? m.shapeB : m.shapeA), c.width = q[6], c.level = Wavetables::levelFor(c.read);
        }
        mix = std::clamp(p[14] + m.mix, 0.f, 1.f);
    }
    Stereo tick(const float* p) {
        const auto& w = Wavetables::get();
        Stereo s[2];
        for (int k = 0; k < 2; ++k) {
            auto& c = o[k];
            const float* q = p + 7 * k;
            c.travel += static_cast<double>(q[2]) * step;
            for (int g = 0; g < 2; ++g) {
                auto& r = c.g[g];
                const float at = static_cast<float>(c.phase) * 0.5f + (g == c.cur ? 0.f : 0.5f);  // place in a two-period window
                const float window = 0.5f - 0.5f * std::cos(2.f * kPi * at), v = window * w.read(static_cast<int>(q[0]), c.level, r.index, r.phase);
                s[k].l += v * std::min(1.f, 1.f - r.pan), s[k].r += v * std::min(1.f, 1.f + r.pan);
                r.phase += c.read, r.phase -= std::floor(r.phase);
            }
            c.phase += c.inc;
            if (c.phase >= 1.0) {
                c.phase -= 1.0, c.cur ^= 1;
                auto& r = c.g[c.cur];
                double x = static_cast<double>(c.index + 0.5f * q[5] * noise.next()) + c.travel;
                x -= 2.0 * std::floor(x * 0.5);
                r.index = static_cast<float>(x > 1.0 ? 2.0 - x : x);  // travels back and forth
                r.phase = c.phase / c.inc * c.read, r.phase -= std::floor(r.phase), r.pan = c.width * noise.next();
            }
        }
        return {s[0].l * (1.f - mix) + s[1].l * mix, s[0].r * (1.f - mix) + s[1].r * mix};
    }
};

// ---- Shared voice path -----------------------------------------------------------
template <typename Source>
class MatrixSynth : public Processor {
    static constexpr int B = Source::kParams, kMatrix = 6;
    // Offsets of the shared parameters from B
    enum { Mode, Cutoff, Reso, Track, EnvAmt, Drive, LowCut, A1, D1, S1, R1, A2, D2, S2, R2, A3, D3, S3, R3,
           Rate1, Sync1, Div1, Shape1, Rate2, Sync2, Div2, Shape2, Glide, PlayMode, Voices, VelAmp, Shaper, ShaperAmt, Volume, Matrix };
    static constexpr int kTotal = B + Matrix + 3 * kMatrix;

public:
    static DeviceDesc describe(const char* type, const char* name) {
        using C = ParamDesc::Curve;
        DeviceDesc d{type, name, {}, {{0, "MIDI", Signal::Midi}, {1, "CV A", Signal::Cv}, {2, "CV B", Signal::Cv}}, {{0, "Audio", Signal::Audio}, {1, "LFO 1 CV", Signal::Cv}}};
        Source::describe(d.params);
        const auto add = [&](const std::string& n, float lo, float hi, float v, C c = C::Linear, const char* u = "") { d.params.push_back({100 + static_cast<int>(d.params.size()) - B, n, lo, hi, v, c, u}); };
        add("Filter mode", 0, 7, 0, C::Stepped), add("Cutoff", 30, 18000, 3000, C::Log, "Hz"), add("Resonance", 0, 1, 0.15f), add("Key tracking", 0, 1, 0.3f), add("Filter envelope", -1, 1, 0.25f), add("Filter drive", 0, 24, 0, C::Linear, "dB"), add("Low cut", 20, 2000, 20, C::Log, "Hz");
        for (int k = 0; k < 3; ++k) {
            const std::string n = k == 0 ? "Amp " : k == 1 ? "Filter env " : "Mod env ";
            add(n + "attack", 0.5f, 10000, k ? 2.f : 4.f, C::Log, "ms"), add(n + "decay", 5, 20000, 500, C::Log, "ms"), add(n + "sustain", 0, 1, k ? 0.3f : 0.8f), add(n + "release", 5, 20000, 300, C::Log, "ms");
        }
        for (int k = 1; k <= 2; ++k) {
            const std::string n = "LFO " + std::to_string(k) + " ";
            add(n + "rate", 0.02f, 40, k == 1 ? 0.5f : 5.f, C::Log, "Hz"), add(n + "sync", 0, 1, 0, C::Stepped), add(n + "division", 0, 13, 4, C::Stepped), add(n + "shape", 0, 6, 0, C::Stepped);
        }
        add("Glide", 0.1f, 2000, 0.1f, C::Log, "ms"), add("Play mode", 0, 2, 0, C::Stepped), add("Voices", 1, 12, 8, C::Stepped), add("Velocity to level", 0, 1, 0.6f), add("Shaper", 0, 5, 0, C::Stepped), add("Shaper amount", 0, 1, 0.3f), add("Volume", -48, 12, -6, C::Linear, "dB");
        for (int m = 1; m <= kMatrix; ++m) {
            const std::string n = "Mod " + std::to_string(m) + " ";
            add(n + "source", 0, kSources - 1, 0, C::Stepped), add(n + "target", 0, kTargets - 1, 0, C::Stepped), add(n + "amount", -1, 1, 0);
        }
        return d;
    }

private:
    static constexpr int kComb = 4096;
    struct Voice : VoiceBase {
        Source src;
        Adsr env[3];
        Svf f[2][2], low[2];
        std::vector<float> comb;
        int w = 0;
        float cut = 0.f, cutTo = 0.f, g = 0.1f, g2 = 0.f, gLow = 0.01f, reso = 0.f, amp = 1.f, ampTo = 1.f, pan = 0.f, panTo = 0.f, combDelay = 100.f, vowel = 0.f;
        bool fresh = false;
        const float* p = nullptr;
        void start(bool legato) {
            for (auto& e : env) e.on();
            if (legato) return;
            for (auto& e : env) e.v = 0.f;
            for (auto& s : f) for (auto& x : s) x.reset();
            for (auto& x : low) x.reset();
            std::fill(comb.begin(), comb.end(), 0.f);
            w = 0, fresh = true, src.start(random, p);
        }
    };

    void prepare(double sr) override {
        sr_ = sr, notes_.prepare(sr), out_.prepare(sr, 8.0);
        Wavetables::get();
        for (auto& v : notes_.voices) v.comb.assign(kComb * 2, 0.f), v.src.prepare(sr);
    }
    void reset() override {
        notes_.reset(), first_ = true, ph_[0] = ph_[1] = 0.0, cyc_[0] = cyc_[1] = 0, lfo_[0] = lfo_[1] = 0.f, rateMod_ = 0.f, dcX_[0] = dcX_[1] = dcY_[0] = dcY_[1] = 0.f;
    }
    void lfos(const ProcessContext& c, int i, const float* q) {
        for (int k = 0; k < 2; ++k) {
            const float* l = q + (k ? Rate2 : Rate1);
            double p = ph_[k];
            std::int64_t n = cyc_[k];
            if (l[1] > 0.5f) {
                const double at = c.ppqAt(c.position + i - c.offset) / division(l[2]) + 1e-9;
                n = static_cast<std::int64_t>(std::floor(at)), p = at - std::floor(at);
            } else {
                ph_[k] += std::min(0.5, static_cast<double>(l[0] * (k ? 1.f : std::exp2(4.f * rateMod_))) * kCvStep / sr_);
                if (ph_[k] >= 1.0) ph_[k] -= 1.0, ++cyc_[k];
            }
            lfo_[k] = lfoWave(static_cast<int>(l[3]), p, n, 0x3517u + static_cast<std::uint32_t>(k));
        }
    }
    void refresh(Voice& v, const float* p, const float* q, float cvA, float cvB) {
        const float src[kSources] = {0.f, lfo_[0], lfo_[1], v.env[1].v, v.env[2].v, v.velocity, static_cast<float>(v.note - 60) / 60.f, notes_.wheel, notes_.pressure, cvA, cvB, v.random};
        float to[kTargets] = {};
        for (int m = 0; m < kMatrix; ++m) {
            const float* s = q + Matrix + 3 * m;
            to[static_cast<int>(s[1])] += s[2] * src[static_cast<int>(s[0])];
        }
        rateMod_ = to[ToRate1];
        OscMod o;
        o.pitchA = static_cast<double>(24.f * to[ToPitch]), o.pitchB = o.pitchA + static_cast<double>(24.f * to[ToPitchB]);
        o.shapeA = to[ToShapeA], o.shapeB = to[ToShapeB], o.mix = to[ToMix], o.fm = to[ToFm];
        const double pitch = v.pitch + 2.0 * static_cast<double>(notes_.bend);
        v.src.update(p, o, pitch, sr_);
        v.cutTo = std::log2(q[Cutoff]) + q[Track] * static_cast<float>(pitch - 60.0) / 12.f + 7.f * q[EnvAmt] * v.env[1].v + 5.f * to[ToCutoff];
        v.reso = std::clamp(q[Reso] + to[ToResonance], 0.f, 1.f);
        v.ampTo = std::max(0.f, 1.f + to[ToLevel]) * (1.f - q[VelAmp] * (1.f - v.velocity));
        v.panTo = std::clamp(to[ToPan], -1.f, 1.f);
        v.gLow = Svf::warp(q[LowCut], sr_);
        if (v.fresh) v.cut = v.cutTo, v.amp = v.ampTo, v.pan = v.panTo;
        const float hz = std::exp2(std::clamp(v.cut, 4.f, 14.6f));
        v.g = Svf::warp(hz, sr_);
        v.vowel = std::clamp((v.cut - 7.f) / 7.f, 0.f, 0.999f);
        const float delay = std::clamp(static_cast<float>(sr_) / hz, 2.f, static_cast<float>(kComb - 4));
        v.combDelay = v.fresh ? delay : v.combDelay + 0.2f * (delay - v.combDelay);
        v.fresh = false;
    }
    float filter(Voice& v, int ch, float x, int mode) {
        auto &a = v.f[0][ch], &b = v.f[1][ch];
        const float k = 2.f - 1.94f * v.reso;
        switch (mode) {
            case 0: a.tick(x, v.g, k), b.tick(a.lp, v.g, 1.6f); return b.lp;
            case 1: a.tick(x, v.g, k); return a.lp;
            case 2: a.tick(x, v.g, k); return a.bp * k;
            case 3: a.tick(x, v.g, k); return a.hp;
            case 4: a.tick(x, v.g, k); return a.lp + a.hp;
            case 5: case 6: {  // comb, tuned by Cutoff
                float r = static_cast<float>(v.w) - v.combDelay;
                if (r < 0.f) r += kComb;
                const int i = static_cast<int>(r), j = (i + 1) & (kComb - 1);
                const auto* d = &v.comb[static_cast<std::size_t>(ch * kComb)];
                const float y = d[i & (kComb - 1)] + (r - static_cast<float>(i)) * (d[j] - d[i & (kComb - 1)]);
                v.comb[static_cast<std::size_t>(ch * kComb + v.w)] = std::tanh(x + (mode == 5 ? 1.f : -1.f) * (0.3f + 0.67f * v.reso) * y);
                return 0.7f * (x + (mode == 5 ? y : -y));
            }
            default: {  // vowel: two formants, Cutoff moves a - e - i - o - u
                static constexpr float F[6][2] = {{730.f, 1090.f}, {530.f, 1840.f}, {270.f, 2290.f}, {570.f, 840.f}, {300.f, 870.f}, {300.f, 870.f}};
                const float s = v.vowel * 5.f;
                const int i = std::min(static_cast<int>(s), 4);
                const float f = s - static_cast<float>(i), q = 0.35f - 0.27f * v.reso;
                a.tick(x, Svf::warp(F[i][0] + f * (F[i + 1][0] - F[i][0]), sr_), q), b.tick(x, Svf::warp(F[i][1] + f * (F[i + 1][1] - F[i][1]), sr_), q);
                return (a.bp + 0.7f * b.bp) * q * 2.2f;
            }
        }
    }
    static float shaper(int mode, float x, float a, Noise& n) {
        switch (mode) {
            case 1: return x + a * (std::sin(kPi * std::clamp(x * (1.f + 2.f * a), -4.f, 4.f)) - x);  // Sine
            case 2: { const float d = 1.f + 9.f * a; return std::tanh(d * x) / std::sqrt(d); }        // Saturate
            case 3: { const float t = 1.f - 0.92f * a; return std::clamp(x, -t, t) / std::sqrt(t); }  // Clip
            case 4: { const float q = std::exp2(9.f - 7.f * a); return std::round(x * q) / q; }       // Quantise
            case 5: return x * (1.f + 1.5f * a * n.next());                                           // Noise
            default: return x;
        }
    }
    void process(const ProcessContext& c, Io& io) override {
        float p[kTotal];
        for (int k = 0; k < kTotal; ++k) p[k] = io.param(k);
        const float* q = p + B;
        notes_.configure(static_cast<int>(q[Voices]), static_cast<int>(q[PlayMode]));
        const AdsrRates e[3] = {{q[A1], q[D1], q[S1], q[R1], sr_}, {q[A2], q[D2], q[S2], q[R2], sr_}, {q[A3], q[D3], q[S3], q[R3], sr_}};
        const float glide = onePole(q[Glide] * 0.4, sr_), drive = dbToGain(q[Drive]), smooth = onePole(1.0, sr_), dc = 1.f - static_cast<float>(2.0 * M_PI * 6.0 / sr_);
        const int mode = static_cast<int>(q[Mode]), shape = static_cast<int>(q[Shaper]);
        const float volume = 0.35f * dbToGain(q[Volume]);
        out_.target(volume);
        if (first_) out_.snap(volume), first_ = false;
        for (auto& v : notes_.voices) v.p = p;
        if (io.in(0).eventsReset) notes_.releaseAll();
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* x = ev.take(i)) notes_.handle(*x);
            if (isTick(i)) lfos(c, i, q), io.out(1).cv.v[i / kCvStep] = lfo_[0];
            Stereo sum;
            for (auto& v : notes_.voices) {
                if (!v.on) continue;
                const float kill = notes_.advance(v, glide);
                if (isTick(i) || v.fresh) refresh(v, p, q, io.in(1).cv->v[i / kCvStep], io.in(2).cv->v[i / kCvStep]);
                v.cut += smooth * (v.cutTo - v.cut), v.amp += smooth * (v.ampTo - v.amp), v.pan += smooth * (v.panTo - v.pan);
                const float amp = v.env[0].tick(v.held, e[0].a, e[0].d, e[0].s, e[0].r) * v.amp * kill;
                v.env[1].tick(v.held, e[1].a, e[1].d, e[1].s, e[1].r), v.env[2].tick(v.held, e[2].a, e[2].d, e[2].s, e[2].r);
                const Stereo s = v.src.tick(p);
                float y[2] = {s.l, s.r};
                for (int ch = 0; ch < 2; ++ch) {
                    v.low[ch].tick(y[ch], v.gLow, 1.414f);
                    const float x = q[Drive] > 0.f ? std::tanh(v.low[ch].hp * drive * 0.6f) / 0.6f : v.low[ch].hp;
                    y[ch] = shaper(shape, filter(v, ch, x, mode), q[ShaperAmt], noise_);
                }
                if (++v.w == kComb) v.w = 0;
                sum.l += y[0] * amp * std::min(1.f, 1.f - v.pan), sum.r += y[1] * amp * std::min(1.f, 1.f + v.pan);
                if (!v.held && v.env[0].v < 2e-5f) v.on = false;
            }
            const float g = out_.next(), in[2] = {sum.l, sum.r};
            for (int ch = 0; ch < 2; ++ch) {  // FM and odd shapes can leave an offset
                dcY_[ch] = in[ch] - dcX_[ch] + dc * dcY_[ch], dcX_[ch] = in[ch];
                io.out(0).audio.ch[ch][i] = g * dcY_[ch];
            }
        }
    }
    double sr_ = 48000.0, ph_[2] = {};
    std::int64_t cyc_[2] = {};
    float lfo_[2] = {}, rateMod_ = 0.f, dcX_[2] = {}, dcY_[2] = {};
    bool first_ = true;
    Notes<Voice, 12> notes_;
    Smoothed out_;
    Noise noise_;
};

}  // namespace

std::unique_ptr<Processor> makeVortex() { return std::make_unique<MatrixSynth<VortexSource>>(); }

void registerSynthDevices(Registry& r) {
    r.add(MatrixSynth<VortexSource>::describe("inst.vortex", "VORTEX-VA"), makeVortex);
    r.add(MatrixSynth<SpectraSource>::describe("inst.spectra", "SPECTRA"), [] { return std::make_unique<MatrixSynth<SpectraSource>>(); });
    r.add(MatrixSynth<TesseraSource>::describe("inst.tessera", "TESSERA"), [] { return std::make_unique<MatrixSynth<TesseraSource>>(); });
}

}  // namespace vektur
