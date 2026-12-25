// LOWLINE bass synthesizer and IMPACT-16 drum machine (synthesis engines).
#include "Devices.h"
#include "Dsp.h"

namespace vektur {
namespace {
using namespace dsp;

class Lowline : public Processor {
    void prepare(double sr) override {
        sr_ = sr, sm_.prepare(sr);
        os_.prepare();
    }
    int latency() const override { return Oversampler4::kLatency; }
    void reset() override {
        count_ = 0, phase_ = 0.5, sub_ = 0.5, amp_ = fenv_ = 0.f, gate_ = false, a_.reset(), b_.reset(), os_.reset(), sm_.reset(), pitch_ = target_ = 45.0, bend_ = 0.f;
    }
    void press(int note, float vel) {
        release(note, false);
        if (count_ == kStack) std::copy(stack_ + 1, stack_ + kStack, stack_), --count_;
        stack_[count_++] = note;
        const bool legato = gate_;
        target_ = note;
        if (!legato) pitch_ = target_;
        if (!legato) strike_ = true, vel_ = vel;  // legato notes glide without retriggering
        gate_ = true;
    }
    void release(int note, bool update = true) {
        int w = 0;
        for (int k = 0; k < count_; ++k) if (stack_[k] != note) stack_[w++] = stack_[k];
        count_ = w;
        if (!update) return;
        if (count_) target_ = stack_[count_ - 1];
        else gate_ = false;
    }
    void process(const ProcessContext& c, Io& io) override {
        for (int k = 0; k < 4; ++k) sm_.set(k, io.param(k));
        sm_.set(4, std::log2(io.param(4))), sm_.set(5, io.param(5)), sm_.set(6, io.param(11)), sm_.set(7, io.param(12)), sm_.set(8, dbToGain(io.param(10))), sm_.ready();
        const float glide = onePole(io.param(9) * 0.4, sr_), fdec = onePole(io.param(7), sr_), rel = onePole(io.param(8) * 0.3, sr_), up = onePole(1.2, sr_), smooth = onePole(1.0, sr_);
        const auto& midi = io.in(0);
        if (midi.eventsReset) count_ = 0, gate_ = false;
        EventCursor ev(midi.events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = ev.take(i)) {
                if (e->type == Event::NoteOn) press(e->number, e->value);
                else if (e->type == Event::NoteOff) release(e->number);
                else if (e->type == Event::AllOff) count_ = 0, gate_ = false;
                else if (e->type == Event::PitchBend) bend_ = 2.f * e->value;
            }
            sm_.next();
            pitch_ += glide * (target_ - pitch_);
            const double inc = std::min(0.4, 440.0 * std::exp2((pitch_ + bend_ - 69.0) / 12.0) / sr_);
            const float pw = 0.5f - 0.45f * sm_[1];
            const float saw = static_cast<float>(2.0 * phase_ - 1.0) - blep(phase_, inc);
            double ph2 = phase_ + pw;
            ph2 -= std::floor(ph2);
            const float saw2 = static_cast<float>(2.0 * ph2 - 1.0) - blep(ph2, inc);
            const float pulse = saw - saw2;
            double subNext = sub_ + inc * 0.5;
            const float subWave = (sub_ < 0.5 ? 1.f : -1.f) + blep(sub_, inc * 0.5) - blep(sub_ < 0.5 ? sub_ + 0.5 : sub_ - 0.5, inc * 0.5);
            sub_ = subNext - std::floor(subNext);
            phase_ += inc;
            phase_ -= std::floor(phase_);
            if (strike_) velSm_ = vel_ * sm_[7] + 1.f - sm_[7], strike_ = false, ftarget_ = 1.f;
            if (ftarget_ > 0.f) { fenv_ += onePoleFast_ * (1.02f - fenv_); if (fenv_ >= 1.f) ftarget_ = 0.f; }
            else fenv_ -= fdec * fenv_;
            amp_ += gate_ ? up * (1.f - amp_) : rel * (0.f - amp_);
            velNow_ += up * (velSm_ - velNow_);
            const float mixed = (saw + sm_[0] * (pulse - saw)) + sm_[2] * subWave;
            const float oct = sm_[4] + 5.f * sm_[6] * io.in(1).cv->v[i / kCvStep] + 5.f * io.param(6) * fenv_ * velNow_;
            cut_ += smooth * (oct - cut_);
            const float g = Svf::warp(std::exp2(std::clamp(cut_, 4.5f, 14.f)), sr_);
            a_.tick(mixed * 0.4f, g, 2.f - 1.9f * sm_[5]);
            b_.tick(a_.lp, g, 1.3f);
            const float drive = 1.f + 9.f * sm_[3];
            const float y = os_.process(b_.lp * amp_ * velNow_, [&](float v) { return std::tanh(v * drive) / std::sqrt(drive); }) * sm_[8];
            io.out(0).audio.ch[0][i] = io.out(0).audio.ch[1][i] = y;
        }
    }
    static constexpr int kStack = 16;
    int stack_[kStack + 1] = {}, count_ = 0;
    double sr_ = 48000.0, phase_ = 0.5, sub_ = 0.5, pitch_ = 45.0, target_ = 45.0;
    float amp_ = 0.f, fenv_ = 0.f, ftarget_ = 0.f, vel_ = 1.f, velSm_ = 1.f, velNow_ = 1.f, bend_ = 0.f, cut_ = 9.f;
    static constexpr float onePoleFast_ = 0.03f;
    bool gate_ = false, strike_ = false;
    Smooth<9> sm_;
    Svf a_, b_;
    Oversampler4 os_;
};

class Impact16 : public Processor {
public:
    void setSample(int slot, std::shared_ptr<const Sample> s) override { slot_[static_cast<std::size_t>(slot)].set(std::move(s)); }
    static constexpr int kPads = 16, kPer = 8, kExtra = 6;  // model, tune, decay, tone, level, pan, choke, output
private:
    struct Hit {
        bool on = false;
        int model = 0, n = 0;
        float vel = 0.f, tune = 1.f, tone = 0.f, decay = 0.f, env = 0.f, fade = 1.f, fadeStep = 0.f;
        double ph[6] = {};
        Svf f1, f2;
        SampleRef s;
        double pos = 0.0;
    };
    struct Pad { Hit hit[4]; int cur = 0; float fast = 0.f, slow = 0.f, count = 0.f, held[2] = {}; };  // two sounds, each with a fading predecessor
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr), fastUp_ = onePole(0.3, sr), slowUp_ = onePole(12.0, sr), down_ = onePole(60.0, sr); }
    void reset() override { pads_ = {}, noise_ = {}, sm_.reset(); }
    void kill(Hit& h, double ms) { h.fadeStep = std::max(h.fadeStep, static_cast<float>(1.0 / (ms * 0.001 * sr_))); }
    void strike(Io& io, int p, float vel) {
        const int choke = static_cast<int>(io.param(p * kPer + 6));
        if (choke > 0)
            for (int q = 0; q < kPads; ++q)
                if (q != p && static_cast<int>(io.param(q * kPer + 6)) == choke) for (auto& h : pads_[q].hit) kill(h, 4.0);
        auto& pad = pads_[static_cast<std::size_t>(p)];
        kill(pad.hit[pad.cur], 2.0), kill(pad.hit[2 + pad.cur], 2.0);
        pad.cur ^= 1;
        const float decay = io.param(p * kPer + 2), tone = io.param(p * kPer + 3), tune = io.param(p * kPer + 1);
        const int b = kPads * kPer + p * kExtra, layer = static_cast<int>(io.param(b + 2)) - 1;
        begin(pad.hit[pad.cur], static_cast<int>(io.param(p * kPer)), vel, tune, decay, tone, now_[p]);
        if (layer >= 0) begin(pad.hit[2 + pad.cur], layer, vel * io.param(b + 3), tune + io.param(b + 4), decay, tone, now_[kPads + p]);
    }
    void begin(Hit& h, int model, float vel, float tune, float decay, float tone, const Sample* sample) {
        h = Hit{};
        h.on = true, h.model = model, h.vel = vel, h.tune = std::exp2(tune / 12.f), h.tone = tone, h.env = 1.f;
        static constexpr float kBase[11] = {0.45f, 0.18f, 0.22f, 0.05f, 0.40f, 0.35f, 0.03f, 0.12f, 1.2f, 0.10f, 0.5f};
        h.decay = std::exp(-1.f / (kBase[model] * std::exp2(4.f * decay - 2.f) * static_cast<float>(sr_) * 0.45f));
        if (model == 10) {
            h.s.set(sample);
            if (!h.s) h.on = false;
            else if (decay >= 0.95f) h.decay = 1.f;  // full decay plays the whole sample
        }
    }
    // Pad effects in order: punch (transient shaping), drive, crush
    void effects(Pad& pad, float& l, float& r, float punch, float drive, float crush) {
        const float peak = std::max(std::fabs(l), std::fabs(r));
        pad.fast += (peak > pad.fast ? fastUp_ : down_) * (peak - pad.fast), pad.slow += (peak > pad.slow ? slowUp_ : down_) * (peak - pad.slow);
        if (punch != 0.f) { const float g = std::clamp(1.f + 1.6f * punch * (pad.fast - pad.slow) / (pad.slow + 0.02f), 0.15f, 1.7f); l *= g, r *= g; }
        if (drive > 0.f) { const float d = 1.f + 24.f * drive * drive, m = 1.f / std::sqrt(d); l += drive * 4.f > 1.f ? std::tanh(l * d) * m * 1.4f - l : drive * 4.f * (std::tanh(l * d) * m * 1.4f - l), r += drive * 4.f > 1.f ? std::tanh(r * d) * m * 1.4f - r : drive * 4.f * (std::tanh(r * d) * m * 1.4f - r); }
        if (crush > 0.f) {
            if ((pad.count += 1.f) >= 1.f + 30.f * crush * crush) pad.count = 0.f, pad.held[0] = l, pad.held[1] = r;
            const float q = std::exp2(10.f - 7.f * crush);
            l = std::round(pad.held[0] * q) / q, r = std::round(pad.held[1] * q) / q;
        }
    }
    float osc(Hit& h, int k, double hz) {
        h.ph[k] += hz * h.tune / sr_;
        h.ph[k] -= std::floor(h.ph[k]);
        return static_cast<float>(h.ph[k]);
    }
    static float sine(float p) { return std::sin(2.f * kPi * p); }
    float metal(Hit& h, float base) {
        static constexpr float kRatio[6] = {1.f, 1.3417f, 1.7032f, 1.9471f, 2.5123f, 2.6718f};
        float s = 0.f;
        for (int k = 0; k < 6; ++k) s += osc(h, k, static_cast<double>(base * kRatio[k])) < 0.5f ? 1.f : -1.f;
        return s / 6.f;
    }
    float render(Hit& h) {
        side_ = 0.f;
        const float t = static_cast<float>(h.n) / static_cast<float>(sr_);
        const float w = noise_.next();
        const auto hz = [&](float f) { return Svf::warp(f, sr_); };
        float y = 0.f;
        switch (h.model) {
            case 0: {  // Kick: pitch sweep, click, saturation
                const float s = sine(osc(h, 0, 48.0 * (1.0 + (3.0 + 4.0 * h.tone) * std::exp(-t / 0.028f) + 5.0 * std::exp(-t / 0.004f))));
                y = std::tanh((s * h.env + 0.5f * h.tone * w * std::exp(-t / 0.002f)) * (1.2f + 2.f * h.tone)) * 0.85f;
                break;
            }
            case 1: {  // Snare: two shell modes plus noise
                const float body = (sine(osc(h, 0, 182.0 * (1.0 + 0.6 * std::exp(-t / 0.01f)))) + 0.6f * sine(osc(h, 1, 331.0))) * std::exp(-t / 0.07f);
                h.f1.tick(w, hz(1400.f), 1.2f);
                y = 0.55f * (1.f - 0.6f * h.tone) * body + (0.25f + 0.45f * h.tone) * h.f1.hp * h.env;
                break;
            }
            case 2: {  // Clap: three bursts, then the room
                const float burst = t < 0.03f ? std::exp(-std::fmod(t, 0.0105f) / 0.0035f) : 0.f;
                h.f1.tick(w, hz(1100.f * h.tune + 900.f * h.tone), 0.7f);
                y = 1.3f * h.f1.bp * (burst + 0.55f * h.env * std::min(1.f, t / 0.02f));
                break;
            }
            case 3: case 4: case 8: {  // Closed hat, open hat, cymbal
                h.f1.tick(metal(h, h.model == 8 ? 298.f : 341.f) * 0.8f + 0.35f * w, hz((h.model == 8 ? 3800.f : 6200.f) + 3000.f * h.tone), 0.9f);
                h.f2.tick(h.f1.hp, hz(14000.f), 1.4f);
                y = 0.7f * h.f2.lp * h.env;
                break;
            }
            case 5:  // Tom
                y = 0.8f * h.env * sine(osc(h, 0, 98.0 * (1.0 + 0.9 * std::exp(-t / 0.05f)))) + 0.12f * h.tone * w * std::exp(-t / 0.012f);
                break;
            case 6:  // Rim
                y = 0.6f * h.env * (sine(osc(h, 0, 1720.0)) + 0.7f * sine(osc(h, 1, 498.0)) + 0.5f * h.tone * w);
                break;
            case 7: {  // Bell
                const float s = (osc(h, 0, 547.0) < 0.5f ? 1.f : -1.f) + (osc(h, 1, 811.0) < 0.5f ? 1.f : -1.f);
                h.f1.tick(s, hz(1300.f + 2500.f * h.tone), 0.8f);
                y = 0.45f * h.f1.bp * h.env;
                break;
            }
            case 10: {  // Sample; Tone darkens below the middle and thins above it
                const double step = h.s->rate / sr_ * static_cast<double>(h.tune);
                h.f1.tick(h.s->read(0, h.pos, step), hz(h.tone < 0.5f ? 300.f * std::exp2(12.f * h.tone) : 20.f * std::exp2(14.f * (h.tone - 0.5f))), 1.3f);
                h.f2.tick(h.s->read(1, h.pos, step), hz(h.tone < 0.5f ? 300.f * std::exp2(12.f * h.tone) : 20.f * std::exp2(14.f * (h.tone - 0.5f))), 1.3f);
                side_ = 0.5f * h.env * (h.tone < 0.5f ? h.f1.lp - h.f2.lp : h.f1.hp - h.f2.hp);
                y = 0.5f * h.env * (h.tone < 0.5f ? h.f1.lp + h.f2.lp : h.f1.hp + h.f2.hp);
                h.pos += step;
                if (h.pos >= h.s->frames) h.env = 0.f;
                break;
            }
            default:  // Zap
                y = 0.6f * h.env * sine(osc(h, 0, 90.0 + (1500.0 + 4500.0 * h.tone) * std::exp(-t / 0.018f)));
        }
        const float attack = std::min(1.f, t / 0.0003f);
        h.env *= h.decay;
        ++h.n;
        h.fade -= h.fadeStep;
        if (h.fade <= 0.f || (h.env < 2e-5f && t > 0.05f)) h.on = false;
        const float gain = attack * h.vel * std::max(0.f, h.fade);
        side_ *= gain;
        return y * gain;
    }
    void process(const ProcessContext& c, Io& io) override {
        for (int p = 0; p < kPads; ++p) {
            const float l = io.param(p * kPer + 4), pan = io.param(p * kPer + 5);
            sm_.set(2 * p, l * std::min(1.f, 1.f - pan)), sm_.set(2 * p + 1, l * std::min(1.f, 1.f + pan));
        }
        sm_.ready();
        for (int p = 0; p < 2 * kPads; ++p) now_[p] = slot_[static_cast<std::size_t>(p)].poll();
        for (int o = 0; o < 9; ++o)
            for (int ch = 0; ch < 2; ++ch) std::fill_n(io.out(o).audio.ch[ch] + c.offset, c.frames, 0.f);
        EventCursor midi(io.in(0).events, c.offset);
        std::array<EventCursor, kPads> gates{EventCursor(io.in(1).events, c.offset), EventCursor(io.in(2).events, c.offset), EventCursor(io.in(3).events, c.offset), EventCursor(io.in(4).events, c.offset),
            EventCursor(io.in(5).events, c.offset), EventCursor(io.in(6).events, c.offset), EventCursor(io.in(7).events, c.offset), EventCursor(io.in(8).events, c.offset),
            EventCursor(io.in(9).events, c.offset), EventCursor(io.in(10).events, c.offset), EventCursor(io.in(11).events, c.offset), EventCursor(io.in(12).events, c.offset),
            EventCursor(io.in(13).events, c.offset), EventCursor(io.in(14).events, c.offset), EventCursor(io.in(15).events, c.offset), EventCursor(io.in(16).events, c.offset)};
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = midi.take(i))
                if (e->type == Event::NoteOn && e->number >= 36 && e->number < 36 + kPads) strike(io, e->number - 36, e->value);
            for (int p = 0; p < kPads; ++p)
                while (const auto* e = gates[static_cast<std::size_t>(p)].take(i))
                    if (e->type == Event::GateOn || e->type == Event::Tick) strike(io, p, e->type == Event::Tick ? 0.8f : e->value);
            sm_.next();
            for (int p = 0; p < kPads; ++p) {
                float y = 0.f, side = 0.f;
                for (auto& h : pads_[static_cast<std::size_t>(p)].hit) {
                    if (h.on) y += render(h), side += side_;
                    else if (h.s) h.s.set(nullptr);
                }
                if (y == 0.f && side == 0.f) continue;
                auto& o = io.out(static_cast<int>(io.param(p * kPer + 7))).audio;
                float l = y + side, q = y - side;
                const int b = kPads * kPer + p * kExtra;
                effects(pads_[static_cast<std::size_t>(p)], l, q, io.param(b + 1), io.param(b), io.param(b + 5));
                o.ch[0][i] += l * sm_[2 * p], o.ch[1][i] += q * sm_[2 * p + 1];
            }
        }
    }
    double sr_ = 48000.0;
    std::array<SampleSlot, 2 * kPads> slot_;  // main sounds, then layers
    const Sample* now_[2 * kPads] = {};
    float fastUp_ = 0.f, slowUp_ = 0.f, down_ = 0.f;
    float side_ = 0.f;
    std::array<Pad, kPads> pads_{};
    Noise noise_;
    Smooth<2 * kPads> sm_;
};

}  // namespace

std::unique_ptr<Processor> makeImpact() { return std::make_unique<Impact16>(); }

void registerInstrumentDevices(Registry& r) {
    using C = ParamDesc::Curve;
    r.add({"inst.lowline", "LOWLINE Bass",
           {{0, "Saw to pulse", 0.f, 1.f, 0.f}, {1, "Pulse width", 0.f, 1.f, 0.f}, {2, "Sub level", 0.f, 1.f, 0.4f}, {3, "Drive", 0.f, 1.f, 0.2f}, {4, "Cutoff", 30.f, 12000.f, 350.f, C::Log, "Hz"},
            {5, "Resonance", 0.f, 1.f, 0.35f}, {6, "Envelope amount", -1.f, 1.f, 0.5f}, {7, "Envelope decay", 10.f, 3000.f, 180.f, C::Log, "ms"}, {8, "Release", 5.f, 3000.f, 60.f, C::Log, "ms"},
            {9, "Glide", 0.1f, 1000.f, 30.f, C::Log, "ms"}, {10, "Output", -36.f, 12.f, 0.f, C::Linear, "dB"}, {11, "Cutoff CV", -1.f, 1.f, 0.5f}, {12, "Velocity", 0.f, 1.f, 0.6f}},
           {{0, "MIDI", Signal::Midi}, {1, "Cutoff CV", Signal::Cv}}, {{0, "Audio", Signal::Audio}}},
          [] { return std::make_unique<Lowline>(); });

    DeviceDesc d{"inst.impact16", "IMPACT-16", {}, {{0, "MIDI", Signal::Midi}}, {{0, "Main", Signal::Audio}}};
    struct Kit { float model, tune, decay, tone, level, pan, choke; };
    static constexpr Kit kKit[16] = {{0, 0, .5f, .4f, .9f, 0, 0}, {1, 0, .5f, .5f, .7f, 0, 0}, {2, 0, .5f, .5f, .6f, 0, 0}, {3, 0, .5f, .5f, .45f, .15f, 1},
        {4, 0, .5f, .5f, .4f, .15f, 1}, {5, -5, .5f, .3f, .7f, -.4f, 0}, {5, 0, .5f, .3f, .7f, 0, 0}, {5, 7, .45f, .3f, .7f, .4f, 0}, {6, 0, .5f, .3f, .5f, -.2f, 0}, {7, 0, .5f, .4f, .45f, .25f, 0},
        {8, 0, .5f, .5f, .4f, -.2f, 0}, {9, 0, .5f, .5f, .5f, 0, 0}, {0, -2, .9f, .15f, .9f, 0, 0}, {1, 4, .35f, .9f, .6f, 0, 0}, {3, 5, .3f, .9f, .4f, -.3f, 0}, {9, 7, .8f, .2f, .45f, .3f, 0}};
    for (int p = 0; p < 16; ++p) {
        const auto& k = kKit[p];
        const std::string n = "Pad " + std::to_string(p + 1) + " ";
        const int id = 100 + p * 10;
        d.params.push_back({id, n + "model", 0.f, 10.f, k.model, C::Stepped});
        d.params.push_back({id + 1, n + "tune", -24.f, 24.f, k.tune, C::Linear, "st"});
        d.params.push_back({id + 2, n + "decay", 0.f, 1.f, k.decay});
        d.params.push_back({id + 3, n + "tone", 0.f, 1.f, k.tone});
        d.params.push_back({id + 4, n + "level", 0.f, 1.f, k.level});
        d.params.push_back({id + 5, n + "pan", -1.f, 1.f, k.pan});
        d.params.push_back({id + 6, n + "choke group", 0.f, 4.f, k.choke, C::Stepped});
        d.params.push_back({id + 7, n + "output", 0.f, 8.f, 0.f, C::Stepped});
        d.inputs.push_back({1 + p, n + "gate", Signal::Gate});
    }
    for (int o = 1; o <= 8; ++o) d.outputs.push_back({o, "Direct " + std::to_string(o), Signal::Audio});
    for (int p = 0; p < 16; ++p) {
        const std::string n = "Pad " + std::to_string(p + 1) + " ";
        const int id = 300 + p * 10;
        for (auto& x : std::vector<ParamDesc>{{id, n + "drive", 0.f, 1.f, 0.f}, {id + 1, n + "punch", -1.f, 1.f, 0.f}, {id + 2, n + "layer", 0.f, 11.f, 0.f, C::Stepped}, {id + 3, n + "layer level", 0.f, 1.f, 0.6f}, {id + 4, n + "layer tune", -24.f, 24.f, 0.f, C::Linear, "st"}, {id + 5, n + "crush", 0.f, 1.f, 0.f}}) d.params.push_back(x);
    }
    d.sampleSlots = 32;
    r.add(d, [] { return std::make_unique<Impact16>(); });
}

}  // namespace vektur
