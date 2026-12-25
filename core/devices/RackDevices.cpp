// NEXUS macros, KEY ZONES, SKETCHPAD preset module, PULSE-MATRIX and STEP-FORGE sequencers, STUDIO-8 mixer.
#include "Devices.h"
#include "Dsp.h"

namespace vektur {
namespace {
using namespace dsp;

class Nexus : public Processor {  // twelve controls sent out as CV and, through macro links, to any parameter
    void prepare(double) override {}
    void reset() override {}
    void process(const ProcessContext& c, Io& io) override {
        for (int i = c.offset; i < c.end(); ++i)
            if (isTick(i)) for (int k = 0; k < 12; ++k) io.out(k).cv.v[i / kCvStep] = std::clamp(io.param(k) + (k < 8 ? io.in(k).cv->v[i / kCvStep] : 0.f), 0.f, 1.f);
    }
};

class KeyZones : public Processor {
    void prepare(double) override {}
    void reset() override { for (auto& z : sent_) z.fill(-1); }
    void clear(Io& io, int f) { for (int z = 0; z < 4; ++z) for (auto& n : sent_[z]) if (n >= 0) send(io.out(z), Event::NoteOff, f, n, 0.f), n = -1; }
    void process(const ProcessContext& c, Io& io) override {
        if (io.in(0).eventsReset) clear(io, c.offset);
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i)
            while (const auto* e = ev.take(i)) {
                if (e->type == Event::AllOff) { clear(io, i); continue; }
                for (int z = 0; z < 4; ++z) {
                    if (e->type != Event::NoteOn && e->type != Event::NoteOff) { io.out(z).events.push(*e); continue; }
                    auto& n = sent_[z][e->number];
                    if (n >= 0) send(io.out(z), Event::NoteOff, i, n, 0.f), n = -1;
                    if (e->type == Event::NoteOff) continue;
                    const auto p = [&](int k) { return static_cast<int>(io.param(5 * z + k)); };
                    const int vel = static_cast<int>(std::lround(e->value * 127.f)), out = e->number + p(4);
                    if (e->number < p(0) || e->number > p(1) || vel < p(2) || vel > p(3) || out < 0 || out > 127) continue;
                    n = static_cast<std::int16_t>(out), send(io.out(z), Event::NoteOn, i, out, e->value);
                }
            }
    }
    std::array<std::array<std::int16_t, 128>, 4> sent_{};
};

// ---- PULSE-MATRIX -----------------------------------------------------------------
// data: pattern * 32 steps * 4 values (note, velocity, tie, curve), then 16 chain entries.
class PulseMatrix : public Processor {
public:
    static constexpr int kPatterns = 32, kSteps = 32, kData = kPatterns * kSteps * 4 + 16;
private:
    void prepare(double) override {}
    void reset() override { last_ = INT64_MIN, note_ = -1, pattern_ = -1; }
    void stop(Io& io, int f) {
        if (note_ >= 0) send(io.out(0), Event::NoteOff, f, note_, 0.f), send(io.out(2), Event::GateOff, f, 0, 0.f);
        note_ = -1;
    }
    void process(const ProcessContext& c, Io& io) override {
        const double len = division(io.param(1));
        const int steps = static_cast<int>(io.param(2)), chain = static_cast<int>(io.param(6));
        for (int i = c.offset; i < c.end(); ++i) {
            const double raw = c.ppqAt(c.position + i - c.offset) / len + 1e-7;
            const double pair = std::floor(raw * 0.5) * 2.0, split = 1.0 + 0.5 * static_cast<double>(io.param(4)), in = raw - pair;  // shuffle
            const auto idx = static_cast<std::int64_t>(pair) + (in >= split ? 1 : 0);
            const double into = in >= split ? in - split : in;
            if (!c.transport.playing) { stop(io, i), last_ = INT64_MIN, pattern_ = -1; hold(io, i); continue; }
            const bool fresh = idx != last_;
            if (note_ >= 0 && !tied_ && into >= static_cast<double>(io.param(3))) stop(io, i);
            if (fresh) {
                last_ = idx;
                const auto pass = static_cast<std::int64_t>(std::floor(static_cast<double>(idx) / steps));
                const int s = static_cast<int>(idx - pass * steps);
                // A new pattern waits for the downbeat, or for the end of this one if it is not a full bar.
                if (pattern_ < 0 || s == 0) {
                    pattern_ = static_cast<int>(io.param(0)) - 1;
                    if (chain > 0) pattern_ = std::clamp(static_cast<int>(io.data(kPatterns * kSteps * 4 + static_cast<int>(((pass % chain) + chain) % chain))), 0, kPatterns - 1);
                }
                const int at = (pattern_ * kSteps + s) * 4;
                const float vel = io.data(at + 1);
                const int n = std::clamp(static_cast<int>(io.data(at)) + static_cast<int>(io.param(5)), 0, 127);
                curve_ = io.data(at + 3);
                const bool was = tied_ && note_ >= 0;
                if (vel > 0.f) {
                    if (was && n == note_) {}  // a tie into the same note just holds
                    else {
                        const int old = note_;
                        send(io.out(0), Event::NoteOn, i, n, vel);
                        if (was) send(io.out(0), Event::NoteOff, i, old, 0.f);  // overlap: legato glide
                        else { if (old >= 0) send(io.out(0), Event::NoteOff, i, old, 0.f), send(io.out(2), Event::GateOff, i, 0, 0.f); send(io.out(2), Event::GateOn, i, 0, vel); }
                        note_ = n;
                    }
                    pitch_ = std::clamp(static_cast<float>(n - 60) / 60.f, -1.f, 1.f);
                } else stop(io, i);
                tied_ = vel > 0.f && io.data(at + 2) > 0.5f;
            }
            hold(io, i);
        }
    }
    void hold(Io& io, int i) { if (isTick(i)) io.out(1).cv.v[i / kCvStep] = pitch_, io.out(3).cv.v[i / kCvStep] = std::clamp(curve_, -1.f, 1.f); }
    std::int64_t last_ = INT64_MIN;
    int note_ = -1, pattern_ = -1;
    bool tied_ = false;
    float pitch_ = 0.f, curve_ = 0.f;
};

// ---- STEP-FORGE ------------------------------------------------------------------
// data: lane * 32 steps * 5 values (note, velocity, probability offset, ratchets - 1, modulation)
class StepForge : public Processor {
public:
    static constexpr int kLanes = 4, kSteps = 32, kValues = 5;
private:
    struct Lane { std::int64_t last = INT64_MIN; int note = -1, count = 1, struck = 0; float vel = 0.f, mod = 0.f; };
    void prepare(double) override {}
    void reset() override { for (auto& l : lane_) l = {}; }
    void stop(Io& io, int f, int l) {
        auto& a = lane_[l];
        if (a.note >= 0) send(io.out(0), Event::NoteOff, f, a.note, 0.f), send(io.out(1 + l), Event::GateOff, f, 0, 0.f);
        a.note = -1;
    }
    void process(const ProcessContext& c, Io& io) override {
        for (int i = c.offset; i < c.end(); ++i)
            for (int l = 0; l < kLanes; ++l) {
                auto& a = lane_[l];
                const auto p = [&](int k) { return io.param(l * 5 + k); };
                if (isTick(i)) io.out(5 + l).cv.v[i / kCvStep] = a.mod;
                if (!c.transport.playing) { stop(io, i, l), a.last = INT64_MIN; continue; }
                const double at = c.ppqAt(c.position + i - c.offset) / division(p(1)) + 1e-7;
                const auto idx = static_cast<std::int64_t>(std::floor(at));
                const double in = at - std::floor(at);
                const int steps = static_cast<int>(p(0)), s = static_cast<int>(((idx % steps) + steps) % steps), d = (l * kSteps + s) * kValues;
                if (idx != a.last) {
                    a.last = idx, a.struck = 0, a.count = 0;
                    a.vel = io.data(d + 1);
                    // Stored as an offset from "always", so an empty step still means 100%.
                    if (a.vel > 0.f && 0.5f + 0.5f * hashed(idx * 7 + l, 0xF06Eu) < 1.f + io.data(d + 2)) a.count = 1 + std::clamp(static_cast<int>(io.data(d + 3)), 0, 7);
                    if (a.vel > 0.f || io.data(d + 4) != 0.f) a.mod = std::clamp(io.data(d + 4), -1.f, 1.f);
                }
                const double part = in * std::max(1, a.count);
                if (a.note >= 0 && (part - (a.struck - 1) >= static_cast<double>(p(2)) || a.count == 0)) stop(io, i, l);
                if (a.struck < a.count && part + 1e-7 >= a.struck) {
                    stop(io, i, l);
                    a.note = std::clamp(static_cast<int>(io.data(d)) + static_cast<int>(p(3)), 0, 127);
                    const float v = std::clamp(a.vel * (1.f - p(4) * static_cast<float>(a.struck) / 8.f), 0.05f, 1.f);
                    send(io.out(0), Event::NoteOn, i, a.note, v), send(io.out(1 + l), Event::GateOn, i, 0, v), ++a.struck;
                }
            }
    }
    Lane lane_[kLanes];
};

// ---- STUDIO-8 ---------------------------------------------------------------------
// Channel parameters: level, pan, mute, solo, send A, send B, width, low cut.
// Returns and the master fader, as a second section so that sends do not form a loop.
class Studio8 : public Processor {
    static constexpr int kCh = 8, kPer = 8;
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr), master_.prepare(sr); }
    void reset() override { sm_.reset(), master_.reset(); for (auto& f : f_) f[0].reset(), f[1].reset(); std::fill_n(mix_, kCh, 0.f); }
    void process(const ProcessContext& c, Io& io) override {
        if (c.section == 1) {
            master_.set(0, io.param(64)), master_.set(1, io.param(65)), master_.set(2, io.param(66) * io.param(66) * 2.f), master_.ready();
            for (int i = c.offset; i < c.end(); ++i) {
                master_.next();
                for (int ch = 0; ch < 2; ++ch) io.out(0).audio.ch[ch][i] = master_[2] * (bus_[ch][i] + master_[0] * io.in(8).audio->ch[ch][i] + master_[1] * io.in(9).audio->ch[ch][i] + io.in(10).audio->ch[ch][i]);
            }
            return;
        }
        bool solo = false;
        for (int k = 0; k < kCh; ++k) solo = solo || io.param(k * kPer + 3) > 0.5f;
        for (int k = 0; k < kCh; ++k) {
            const auto p = [&](int n) { return io.param(k * kPer + n); };
            const float g = p(2) < 0.5f && (!solo || p(3) > 0.5f) ? p(0) * p(0) * 2.f : 0.f;  // 0.707 is unity
            sm_.set(k * 6, g * std::min(1.f, 1.f - p(1))), sm_.set(k * 6 + 1, g * std::min(1.f, 1.f + p(1))), sm_.set(k * 6 + 2, p(4) * p(4)), sm_.set(k * 6 + 3, p(5) * p(5)), sm_.set(k * 6 + 4, p(6)), sm_.set(k * 6 + 5, std::log2(p(7)));
        }
        sm_.ready();
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            float sum[3][2] = {};
            for (int k = 0; k < kCh; ++k) {
                if (!io.in(k).connected) continue;
                const auto& in = *io.in(k).audio;
                if (isTick(i) || c.offset == i) g_[k] = Svf::warp(std::exp2(sm_[k * 6 + 5]), sr_);
                mix_[k] += 0.002f * ((io.param(k * kPer + 7) > 20.5f ? 1.f : 0.f) - mix_[k]);
                float x[2] = {in.ch[0][i], in.ch[1][i]};
                for (int ch = 0; ch < 2; ++ch) f_[k][ch].tick(x[ch], g_[k], 1.414f), x[ch] += mix_[k] * (f_[k][ch].hp - x[ch]);
                const float mid = 0.5f * (x[0] + x[1]), side = 0.5f * (x[0] - x[1]) * sm_[k * 6 + 4], y[2] = {(mid + side) * sm_[k * 6], (mid - side) * sm_[k * 6 + 1]};
                for (int ch = 0; ch < 2; ++ch) sum[0][ch] += y[ch], sum[1][ch] += y[ch] * sm_[k * 6 + 2], sum[2][ch] += y[ch] * sm_[k * 6 + 3];
            }
            for (int ch = 0; ch < 2; ++ch) bus_[ch][i] = sum[0][ch], io.out(1).audio.ch[ch][i] = sum[1][ch], io.out(2).audio.ch[ch][i] = sum[2][ch];
        }
    }
    double sr_ = 48000.0;
    float g_[kCh] = {}, mix_[kCh] = {}, bus_[2][kGrid] = {};
    Svf f_[kCh][2];
    Smooth<48> sm_;
    Smooth<3> master_;
};

// ---- SKETCHPAD ----------------------------------------------------------------------
// Sixteen ready sounds, each a setting of one of the synthesizers inside.
struct Setting { int engine; std::vector<std::pair<int, float>> values; };
const std::vector<Setting>& sketches();

class SketchPad : public Processor {
public:
    explicit SketchPad() {
        Registry r;
        registerSynthDevices(r), registerModelDevices(r), registerInstrumentDevices(r);
        static constexpr const char* kTypes[4] = {"inst.hexafm", "inst.vortex", "inst.resonator", "inst.impact16"};
        for (int k = 0; k < 4; ++k) {
            auto& e = engine_[k];
            e.processor = k == 0 ? makeHexaFm() : k == 1 ? makeVortex() : k == 2 ? makeResonator() : makeImpact();
            e.desc = *r.find(kTypes[k]);
            e.params.reset(new std::atomic<float>[e.desc.params.size() + 1]), e.data.reset(new std::atomic<float>[1]);
            e.data[0] = 0.f;
            e.in.resize(e.desc.inputs.size()), e.out.resize(e.desc.outputs.size());
            for (std::size_t p = 0; p < e.desc.params.size(); ++p) e.params[p] = e.desc.params[p].def;
        }
        for (const auto& s : sketches()) {  // resolve permanent ids once, off the audio thread
            auto& t = table_.emplace_back();
            t.engine = s.engine;
            const auto& d = engine_[s.engine].desc.params;
            for (std::size_t p = 0; p < d.size(); ++p) {
                t.value.push_back(d[p].def);
                for (const auto& v : s.values) if (v.first == d[p].id) t.value.back() = std::clamp(v.second, d[p].min, d[p].max);
            }
        }
    }
private:
    struct Engine { std::unique_ptr<Processor> processor; DeviceDesc desc; std::unique_ptr<std::atomic<float>[]> params, data; std::vector<InputView> in; std::vector<OutputPort> out; int quiet = 1 << 30; };
    struct Table { int engine = 0; std::vector<float> value; };
    void prepare(double sr) override { for (auto& e : engine_) e.processor->prepare(sr); sm_.prepare(sr); lp_[0].reset(), lp_[1].reset(); sr_ = sr; }
    void reset() override { for (auto& e : engine_) e.processor->reset(), e.quiet = 1 << 30; now_ = -1, sm_.reset(), lp_[0].reset(), lp_[1].reset(); }
    void process(const ProcessContext& c, Io& io) override {
        static const AudioBuf silence{};
        static const CvBuf zero{};
        static const EventBuf none{};
        const int want = static_cast<int>(io.param(0));
        bool changed = false;
        if (want != now_) {
            const auto& t = table_[static_cast<std::size_t>(want)];
            for (std::size_t p = 0; p < t.value.size(); ++p) engine_[t.engine].params[p].store(t.value[p], std::memory_order_relaxed);
            now_ = want, changed = true;
        }
        const int active = table_[static_cast<std::size_t>(now_)].engine;
        sm_.set(0, dbToGain(io.param(2))), sm_.set(1, std::log2(200.f) + 6.6f * io.param(1)), sm_.ready();
        for (int ch = 0; ch < 2; ++ch) std::fill_n(mix_[ch] + c.offset, c.frames, 0.f);
        for (int k = 0; k < 4; ++k) {
            auto& e = engine_[k];
            if (k == active) e.quiet = 0;
            if (e.quiet > static_cast<int>(sr_) * 12) continue;  // silent long enough to rest
            e.quiet += c.frames;
            if (c.offset == 0) for (auto& o : e.out) o.events.clear();
            for (std::size_t p = 0; p < e.in.size(); ++p) {
                auto& v = e.in[p];
                v.audio = &silence, v.cv = &zero, v.events = &none, v.connected = false, v.eventsReset = false;
                if (p == 0) v.events = k == active ? io.in(0).events : &none, v.eventsReset = io.in(0).eventsReset || changed, v.connected = true;
            }
            Io inner(e.in, e.out, e.params.get(), e.data.get());
            e.processor->process(c, inner);
            for (int ch = 0; ch < 2; ++ch) for (int i = c.offset; i < c.end(); ++i) mix_[ch][i] += e.out[0].audio.ch[ch][i];
        }
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            if (isTick(i)) g_ = Svf::warp(std::exp2(sm_[1]), sr_);
            for (int ch = 0; ch < 2; ++ch) lp_[ch].tick(mix_[ch][i], g_, 1.414f), io.out(0).audio.ch[ch][i] = lp_[ch].lp * sm_[0];
        }
    }
    Engine engine_[4];
    std::vector<Table> table_;
    int now_ = -1;
    double sr_ = 48000.0;
    float mix_[2][kGrid] = {}, g_ = 0.5f;
    Svf lp_[2];
    Smooth<2> sm_;
};

const std::vector<Setting>& sketches() {
    // HEXAFM ids: operator * 20 + (level 0, ratio 1, detune 4, A 5, D 6, S 7, R 8, velocity 9, feedback 10); globals from 200.
    // VORTEX-VA ids: oscillators 0-17; shared from 100 in the order of its panel.
    static const std::vector<Setting> s = {
        {0, {{200, 11}, {0, .9f}, {1, 1}, {6, 3200}, {7, 0}, {8, 350}, {20, .52f}, {21, 1}, {26, 900}, {27, .1f}, {29, .8f}, {40, .5f}, {41, 1}, {44, 4}, {46, 2600}, {47, 0}, {60, .34f}, {61, 14}, {66, 180}, {67, 0}, {80, .25f}, {81, 2}, {86, 1500}, {87, 0}, {100, 0}, {211, 0}}},   // Electric piano
        {0, {{200, 1}, {0, 1}, {1, 1}, {6, 4500}, {7, 0}, {8, 260}, {20, .42f}, {21, 3}, {26, 700}, {27, 0}, {40, .3f}, {41, 7}, {46, 250}, {47, 0}, {60, .7f}, {61, 2}, {64, 3}, {66, 3000}, {67, 0}, {80, .5f}, {81, 1}, {86, 500}, {87, 0}, {100, .4f}, {101, 5}, {106, 90}, {107, 0}, {207, .7f}, {211, -3}}},  // Bright keys
        {0, {{200, 19}, {0, .8f}, {1, .5f}, {7, 1}, {8, 40}, {20, .8f}, {21, 1}, {27, 1}, {28, 40}, {40, .6f}, {41, 1.5f}, {47, 1}, {48, 40}, {60, .5f}, {61, 2}, {67, 1}, {68, 40}, {80, .35f}, {81, 3}, {87, 1}, {88, 40}, {100, .3f}, {101, 4}, {107, 1}, {108, 40}, {9, 0}, {29, 0}, {49, 0}, {69, 0}, {89, 0}, {109, 0}, {202, 6.2f}, {204, .06f}, {211, -3}}},  // Drawbar organ
        {0, {{200, 10}, {0, 1}, {1, 1}, {6, 6000}, {7, 0}, {8, 2500}, {20, .5f}, {21, 3.5f}, {26, 2500}, {27, 0}, {40, .35f}, {41, 2.76f}, {46, 2600}, {47, 0}, {48, 1500}, {60, .2f}, {61, 5.4f}, {66, 1200}, {67, 0}, {80, 0}, {100, 0}, {211, 1}}},                       // Glass bell
        {1, {{0, 0}, {4, 5}, {5, .22f}, {6, .8f}, {7, 0}, {11, 7}, {12, .45f}, {101, 2400}, {104, .1f}, {107, 180}, {109, .9f}, {110, 900}, {133, 0}}},                                                                                    // String section
        {1, {{0, 0}, {4, 3}, {7, 1}, {8, .3f}, {12, .4f}, {101, 900}, {104, .45f}, {107, 25}, {109, .8f}, {110, 160}, {111, 45}, {112, 420}, {113, .45f}, {133, 0}}},                                                                      // Brass
        {1, {{0, 2}, {4, 5}, {5, .3f}, {7, 0}, {12, .25f}, {101, 1200}, {104, .15f}, {107, 900}, {109, .9f}, {110, 2200}, {119, .2f}, {134, 1}, {135, 7}, {136, .12f}, {133, 5}}},                                                        // Warm pad
        {2, {{0, 0}, {1, 0}, {2, .75f}, {3, .14f}, {4, 5}, {5, .22f}, {6, .2f}, {8, .55f}, {9, .5f}, {16, -5}}},                                                                                                                              // Steel guitar
        {2, {{0, 0}, {1, 0}, {2, .42f}, {3, .28f}, {4, 3.5f}, {5, .5f}, {6, .18f}, {8, .65f}, {9, .7f}, {16, 3}}},                                                                                                                           // Nylon guitar
        {2, {{0, 0}, {1, 1}, {2, .35f}, {3, .12f}, {4, 4}, {5, .62f}, {6, .12f}, {8, .9f}, {9, .4f}, {14, 1}, {16, -3}}},                                                                                                                     // Finger bass
        {1, {{0, 0}, {2, -1}, {7, 1}, {9, -1}, {12, .4f}, {13, .6f}, {101, 260}, {102, .3f}, {104, .4f}, {108, 600}, {109, .7f}, {110, 60}, {112, 220}, {113, .1f}, {128, 2}, {133, -3}}},                                                     // Synth bass
        {2, {{0, 2}, {1, 1}, {2, .55f}, {3, .3f}, {4, 1.6f}, {5, .5f}, {6, 1.2f}, {8, .4f}, {9, .3f}, {16, 5}}},                                                                                                                             // Marimba
        {2, {{0, 2}, {1, 1}, {2, .8f}, {3, .22f}, {4, 7}, {5, .12f}, {6, 1}, {9, .1f}, {11, .15f}, {16, 2}}},                                                                                                                                // Vibraphone
        {2, {{0, 1}, {1, 2}, {2, .5f}, {3, .5f}, {4, 1.2f}, {5, .45f}, {6, .08f}, {9, .15f}, {10, .7f}, {11, .25f}, {16, -5}}},                                                                                                               // Flute
        {1, {{0, 0}, {4, 3}, {5, .3f}, {7, 0}, {9, 1}, {12, .35f}, {101, 5000}, {102, .25f}, {109, .8f}, {110, 220}, {127, 60}, {128, 2}, {134, 2}, {135, 1}, {136, .012f}, {133, 0}}},                                                     // Lead
        {3, {}}};                                                                                                                                                                                                                             // Drum kit
    return s;
}

}  // namespace

void registerRackDevices(Registry& r) {
    using C = ParamDesc::Curve;
    const PortDesc midiIn{0, "MIDI", Signal::Midi};
    DeviceDesc n{"macro.nexus", "NEXUS Macros", {}, {}, {}};
    for (int k = 0; k < 12; ++k) {
        const std::string t = k < 8 ? "Knob " + std::to_string(k + 1) : "Button " + std::to_string(k - 7);
        n.params.push_back({k, t, 0.f, 1.f, 0.f, k < 8 ? C::Linear : C::Stepped}), n.outputs.push_back({k, t, Signal::Cv});
        if (k < 8) n.inputs.push_back({k, t + " CV", Signal::Cv});
    }
    r.add(n, [] { return std::make_unique<Nexus>(); });

    DeviceDesc z{"macro.key-zones", "KEY ZONES", {}, {midiIn}, {}};
    for (int k = 0; k < 4; ++k) {
        const std::string t = "Zone " + std::to_string(k + 1);
        z.outputs.push_back({k, t, Signal::Midi});
        z.params.push_back({k * 10, t + " low key", 0.f, 127.f, 0.f, C::Stepped}), z.params.push_back({k * 10 + 1, t + " high key", 0.f, 127.f, 127.f, C::Stepped});
        z.params.push_back({k * 10 + 2, t + " low velocity", 0.f, 127.f, 0.f, C::Stepped}), z.params.push_back({k * 10 + 3, t + " high velocity", 0.f, 127.f, 127.f, C::Stepped}), z.params.push_back({k * 10 + 4, t + " transpose", -48.f, 48.f, 0.f, C::Stepped, "st"});
    }
    r.add(z, [] { return std::make_unique<KeyZones>(); });

    r.add({"inst.sketchpad", "SKETCHPAD", {{0, "Sound", 0.f, 15.f, 0.f, C::Stepped}, {1, "Brightness", 0.f, 1.f, 1.f}, {2, "Volume", -48.f, 12.f, 0.f, C::Linear, "dB"}}, {midiIn}, {{0, "Audio", Signal::Audio}}},
          [] { return std::make_unique<SketchPad>(); });

    DeviceDesc m{"seq.pulse-matrix", "PULSE-MATRIX",
                 {{0, "Pattern", 1.f, 32.f, 1.f, C::Stepped}, {1, "Division", 0.f, 13.f, 11.f, C::Stepped}, {2, "Steps", 1.f, 32.f, 16.f, C::Stepped}, {3, "Gate", 0.05f, 1.f, 0.5f}, {4, "Shuffle", 0.f, 1.f, 0.f}, {5, "Transpose", -36.f, 36.f, 0.f, C::Stepped, "st"}, {6, "Chain length", 0.f, 16.f, 0.f, C::Stepped}},
                 {}, {{0, "MIDI", Signal::Midi}, {1, "Note CV", Signal::Cv}, {2, "Gate", Signal::Gate}, {3, "Curve CV", Signal::Cv}}};
    m.dataSize = PulseMatrix::kData;
    r.add(m, [] { return std::make_unique<PulseMatrix>(); });

    DeviceDesc f{"seq.step-forge", "STEP-FORGE", {}, {}, {{0, "MIDI", Signal::Midi}}};
    for (int l = 0; l < 4; ++l) {
        const std::string t = "Lane " + std::to_string(l + 1) + " ";
        f.params.push_back({l * 10, t + "steps", 1.f, 32.f, 16.f, C::Stepped}), f.params.push_back({l * 10 + 1, t + "division", 0.f, 13.f, 11.f, C::Stepped}), f.params.push_back({l * 10 + 2, t + "gate", 0.05f, 0.98f, 0.5f});
        f.params.push_back({l * 10 + 3, t + "transpose", -36.f, 36.f, 0.f, C::Stepped, "st"}), f.params.push_back({l * 10 + 4, t + "ratchet fade", 0.f, 1.f, 0.3f});
        f.outputs.push_back({1 + l, t + "gate", Signal::Gate});
    }
    for (int l = 0; l < 4; ++l) f.outputs.push_back({5 + l, "Lane " + std::to_string(l + 1) + " CV", Signal::Cv});
    f.dataSize = StepForge::kLanes * StepForge::kSteps * StepForge::kValues;
    r.add(f, [] { return std::make_unique<StepForge>(); });

    DeviceDesc s{"mix.studio8", "STUDIO-8 Mixer", {}, {}, {{0, "Main", Signal::Audio, 1}, {1, "Send A", Signal::Audio}, {2, "Send B", Signal::Audio}}};
    for (int k = 0; k < 8; ++k) {
        const std::string t = "Ch " + std::to_string(k + 1) + " ";
        s.inputs.push_back({k, t + "in", Signal::Audio});
        const int id = k * 10;
        for (auto& p : std::vector<ParamDesc>{{id, t + "level", 0.f, 1.f, 0.70710678f}, {id + 1, t + "pan", -1.f, 1.f, 0.f}, {id + 2, t + "mute", 0.f, 1.f, 0.f, C::Stepped}, {id + 3, t + "solo", 0.f, 1.f, 0.f, C::Stepped}, {id + 4, t + "send A", 0.f, 1.f, 0.f}, {id + 5, t + "send B", 0.f, 1.f, 0.f}, {id + 6, t + "width", 0.f, 2.f, 1.f}, {id + 7, t + "low cut", 20.f, 1000.f, 20.f, C::Log, "Hz"}}) s.params.push_back(p);
    }
    s.params.push_back({100, "Return A", 0.f, 1.f, 1.f}), s.params.push_back({101, "Return B", 0.f, 1.f, 1.f}), s.params.push_back({102, "Master", 0.f, 1.f, 0.70710678f});
    s.inputs.push_back({8, "Return A", Signal::Audio, 1}), s.inputs.push_back({9, "Return B", Signal::Audio, 1}), s.inputs.push_back({10, "Chain in", Signal::Audio, 1});
    s.sections = 2;
    r.add(s, [] { return std::make_unique<Studio8>(); });
}

const char* sketchName(int k) {
    static const char* n[16] = {"Electric piano", "Bright keys", "Drawbar organ", "Glass bell", "String section", "Brass", "Warm pad", "Steel guitar", "Nylon guitar", "Finger bass", "Synth bass", "Marimba", "Vibraphone", "Flute", "Lead", "Drum kit"};
    return k >= 0 && k < 16 ? n[k] : "";
}

}  // namespace vektur
