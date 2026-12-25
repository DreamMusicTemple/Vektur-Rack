// Sound and modulation sources used to exercise the engine:
// sine oscillator, eight-voice test synth, LFO and 16-step sequencer.
#include <algorithm>
#include <array>
#include <cmath>

#include "Devices.h"

namespace vektur {
namespace {

constexpr float kPi = 3.14159265358979f;

class Sine : public Processor {
    void prepare(double sr) override {
        freq_.prepare(sr, 5.0);
        level_.prepare(sr, 5.0);
    }
    void reset() override { phase_ = 0.0, first_ = true; }
    void process(const ProcessContext& c, Io& io) override {
        freq_.target(io.param(0));
        level_.target(io.param(1));
        if (first_) freq_.snap(io.param(0)), level_.snap(io.param(1)), first_ = false;
        for (int i = c.offset; i < c.end(); ++i) {
            const float s = level_.next() * static_cast<float>(std::sin(2.0 * M_PI * phase_));
            phase_ += freq_.next() / c.sampleRate;
            phase_ -= std::floor(phase_);
            io.out(0).audio.ch[0][i] = io.out(0).audio.ch[1][i] = s;
        }
    }
    double phase_ = 0.0;
    Smoothed freq_, level_;
    bool first_ = true;
};

// Band-limited saw (PolyBLEP) -> attack/release envelope -> state-variable low-pass.
class TestSynth : public Processor {
    struct Voice {
        bool on = false, held = false;
        int note = 0;
        std::uint64_t born = 0;
        float vel = 0.f, target = 0.f, env = 0.f;
        double phase = 0.0, inc = 0.0;
    };

    void prepare(double sr) override {
        sr_ = sr;
        cutoff_.prepare(sr, 5.0);
        reso_.prepare(sr, 5.0);
        level_.prepare(sr, 5.0);
        cvGlide_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.001 * sr)));
    }
    void reset() override {
        voices_ = {};
        ic1_ = ic2_ = 0.f;
        bend_ = 0.f;
        first_ = true;
    }
    void noteOn(int note, float vel) {
        Voice* v = nullptr;
        for (auto& x : voices_)
            if (x.on && x.note == note) v = &x;           // retrigger the same key
        if (!v)
            for (auto& x : voices_)
                if (!x.on) { v = &x; break; }
        if (!v) {                                          // steal: quietest released, else oldest
            for (auto& x : voices_)
                if (!x.held && (!v || x.env < v->env)) v = &x;
            if (!v) v = &*std::min_element(voices_.begin(), voices_.end(),
                                           [](const Voice& a, const Voice& b) { return a.born < b.born; });
        }
        if (!v->on) v->phase = 0.5, v->env = 0.f, v->vel = vel;  // 0.5: the saw starts at zero
        v->on = v->held = true;
        v->note = note;
        v->target = vel;
        v->born = ++clock_;
        v->inc = 440.0 * std::pow(2.0, (note - 69) / 12.0) / sr_;
    }
    void handle(const Event& e) {
        switch (e.type) {
            case Event::NoteOn: noteOn(e.number, e.value); break;
            case Event::NoteOff:
                for (auto& v : voices_) if (v.note == e.number) v.held = false;
                break;
            case Event::AllOff: for (auto& v : voices_) v.held = false; break;
            case Event::PitchBend: bend_ = e.value * 2.f; break;
            default: break;
        }
    }
    static float blep(double t, double dt) {
        if (t < dt) { const double x = t / dt; return static_cast<float>(x + x - x * x - 1.0); }
        if (t > 1.0 - dt) { const double x = (t - 1.0) / dt; return static_cast<float>(x * x + x + x + 1.0); }
        return 0.f;
    }
    void process(const ProcessContext& c, Io& io) override {
        const auto& midi = io.in(0);
        const auto& cv = *io.in(1).cv;
        if (midi.eventsReset) for (auto& v : voices_) v.held = false;
        cutoff_.target(std::log2(io.param(0)));
        reso_.target(io.param(1));
        level_.target(io.param(5));
        if (first_) cutoff_.snap(std::log2(io.param(0))), reso_.snap(io.param(1)), level_.snap(io.param(5)), first_ = false;
        const float attack = 1.f / static_cast<float>(std::max(1.0, io.param(3) * 0.001 * sr_));
        const float release = static_cast<float>(std::exp(-6.9 / (io.param(4) * 0.001 * sr_)));
        const float velSlew = static_cast<float>(1.0 - std::exp(-1.0 / (0.003 * sr_)));
        double bendNow = std::pow(2.0, bend_ / 12.0);
        EventCursor ev(midi.events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = ev.take(i)) {
                handle(*e);
                if (e->type == Event::PitchBend) bendNow = std::pow(2.0, bend_ / 12.0);
            }
            float sum = 0.f;
            for (auto& v : voices_) {
                if (!v.on) continue;
                if (v.held) v.env = std::min(1.f, v.env + attack);
                else v.env *= release;
                v.vel += velSlew * (v.target - v.vel);
                const double inc = std::min(0.45, v.inc * bendNow);
                sum += v.env * v.vel * (static_cast<float>(2.0 * v.phase - 1.0) - blep(v.phase, inc));
                v.phase += inc;
                if (v.phase >= 1.0) v.phase -= 1.0;
                if (!v.held && v.env < 1e-5f) v.on = false;
            }
            const float oct = cutoff_.next() + io.param(2) * 4.f * cv.v[i / kCvStep];
            const float r = reso_.next();
            smoothOct_ += cvGlide_ * (oct - smoothOct_);        // glide between CV steps
            const float hz = std::clamp(std::exp2(smoothOct_), 20.f, static_cast<float>(sr_ * 0.45));
            const float g = std::tan(kPi * hz / static_cast<float>(sr_));
            const float k = 2.f - 1.9f * r;
            const float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
            const float x = sum * 0.35f;
            const float v3 = x - ic2_;
            const float v1 = a1 * ic1_ + a2 * v3;
            const float v2 = ic2_ + a2 * ic1_ + a3 * v3;
            ic1_ = 2.f * v1 - ic1_;
            ic2_ = 2.f * v2 - ic2_;
            const float y = v2 * level_.next();
            io.out(0).audio.ch[0][i] = io.out(0).audio.ch[1][i] = y;
        }
    }
    std::array<Voice, 8> voices_{};
    std::uint64_t clock_ = 0;
    double sr_ = 48000.0;
    Smoothed cutoff_, reso_, level_;
    float ic1_ = 0.f, ic2_ = 0.f, bend_ = 0.f, smoothOct_ = 11.f, cvGlide_ = 0.02f;
    bool first_ = true;
};

class Lfo : public Processor {
    void prepare(double) override {}
    void reset() override { phase_ = 0.0, retrig_ = false, held_ = 0.f, seed_ = 0x9e3779b9u; }
    float random() {
        seed_ ^= seed_ << 13, seed_ ^= seed_ >> 17, seed_ ^= seed_ << 5;
        return static_cast<float>(seed_) / 2147483648.f - 1.f;
    }
    void process(const ProcessContext& c, Io& io) override {
        EventCursor ev(io.in(0).events, c.offset);
        const int shape = static_cast<int>(io.param(1));
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = ev.take(i)) retrig_ = retrig_ || e->type == Event::GateOn || e->type == Event::Tick;
            if (i % kCvStep) continue;
            if (retrig_) phase_ = 0.0, held_ = random(), retrig_ = false;
            const float p = static_cast<float>(phase_);
            float v = 0.f;
            switch (shape) {
                case 0: v = std::sin(2.f * kPi * p); break;
                case 1: v = p < 0.25f ? 4.f * p : p < 0.75f ? 2.f - 4.f * p : 4.f * p - 4.f; break;
                case 2: v = 1.f - 2.f * p; break;
                case 3: v = p < 0.5f ? 1.f : -1.f; break;
                default: v = held_;
            }
            io.out(0).cv.v[i / kCvStep] = v * io.param(2);
            phase_ += io.param(0) * kCvStep / c.sampleRate;
            if (phase_ >= 1.0) phase_ -= std::floor(phase_), held_ = random();
        }
    }
    double phase_ = 0.0;
    bool retrig_ = false;
    float held_ = 0.f;
    std::uint32_t seed_ = 1;
};

// 16 steps of note + velocity (0 = rest). Follows the transport to the sample.
class StepSequencer : public Processor {
    void prepare(double) override {}
    void reset() override { last_ = kNone, note_ = -1; }
    void process(const ProcessContext& c, Io& io) override {
        static constexpr double kLen[] = {1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125};  // quarter notes
        const double len = kLen[std::clamp(static_cast<int>(io.param(0)), 0, 5)];
        const int steps = std::max(1, static_cast<int>(io.param(2)));
        for (int i = c.offset; i < c.end(); ++i) {
            const auto pos = c.position + (i - c.offset);
            const double at = c.ppqAt(pos) / len + 1e-7;
            const auto idx = static_cast<std::int64_t>(std::floor(at));
            const bool fresh = c.transport.playing && idx != last_;
            if (note_ >= 0 && (!c.transport.playing || fresh || at - static_cast<double>(idx) >= io.param(1))) {
                emit(io, i, Event::NoteOff, note_, 0.f);
                note_ = -1;
            }
            if (!c.transport.playing) { last_ = kNone; continue; }
            if (!fresh) continue;
            last_ = idx;
            const int s = static_cast<int>(((idx % steps) + steps) % steps);
            const float vel = io.param(3 + 16 + s);
            if (vel <= 0.f) continue;
            note_ = static_cast<int>(io.param(3 + s));
            emit(io, i, Event::NoteOn, note_, vel);
        }
    }
    static void emit(Io& io, int frame, Event::Type t, int note, float vel) {
        Event e;
        e.type = t;
        e.number = static_cast<std::uint8_t>(note);
        e.offset = static_cast<std::uint8_t>(frame);
        e.value = vel;
        io.out(0).events.push(e);
        e.type = t == Event::NoteOn ? Event::GateOn : Event::GateOff;
        io.out(1).events.push(e);
    }
    static constexpr std::int64_t kNone = INT64_MIN;
    std::int64_t last_ = kNone;
    int note_ = -1;
};

}  // namespace

void registerSourceDevices(Registry& r) {
    using C = ParamDesc::Curve;
    r.add({"test.sine", "Sine Source",
           {{0, "Frequency", 20.f, 20000.f, 440.f, C::Log, "Hz"}, {1, "Level", 0.f, 1.f, 0.5f}},
           {}, {{0, "Audio", Signal::Audio}}},
          [] { return std::make_unique<Sine>(); });
    r.add({"test.synth", "Test Synth",
           {{0, "Cutoff", 40.f, 16000.f, 2000.f, C::Log, "Hz"}, {1, "Resonance", 0.f, 1.f, 0.2f},
            {2, "Cutoff CV", -1.f, 1.f, 0.5f}, {3, "Attack", 0.5f, 5000.f, 3.f, C::Log, "ms"},
            {4, "Release", 5.f, 10000.f, 200.f, C::Log, "ms"}, {5, "Level", 0.f, 1.f, 0.8f}},
           {{0, "MIDI", Signal::Midi}, {1, "Cutoff CV", Signal::Cv}},
           {{0, "Audio", Signal::Audio}}},
          [] { return std::make_unique<TestSynth>(); });
    r.add({"mod.lfo", "LFO",
           {{0, "Rate", 0.01f, 50.f, 1.f, C::Log, "Hz"}, {1, "Shape", 0.f, 4.f, 0.f, C::Stepped},
            {2, "Depth", 0.f, 1.f, 1.f}},
           {{0, "Retrigger", Signal::Gate}}, {{0, "CV", Signal::Cv}}},
          [] { return std::make_unique<Lfo>(); });
    DeviceDesc seq{"seq.step16", "Step Sequencer",
                   {{0, "Resolution", 0.f, 5.f, 3.f, C::Stepped}, {1, "Gate", 0.05f, 1.f, 0.5f},
                    {2, "Steps", 1.f, 16.f, 16.f, C::Stepped}},
                   {}, {{0, "MIDI", Signal::Midi}, {1, "Gate", Signal::Gate}}};
    for (int s = 0; s < 16; ++s) seq.params.push_back({100 + s, "Note " + std::to_string(s + 1), 0.f, 127.f, 60.f, C::Stepped});
    for (int s = 0; s < 16; ++s) seq.params.push_back({200 + s, "Velocity " + std::to_string(s + 1), 0.f, 1.f, 0.f});
    r.add(seq, [] { return std::make_unique<StepSequencer>(); });
}

}  // namespace vektur
