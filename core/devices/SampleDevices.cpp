// SAMPLECORE multisampler and SLICEWORK sliced loop player.
#include "Devices.h"
#include "Voice.h"

namespace vektur {
namespace {
using namespace dsp;

class SampleCore : public Processor {
    static constexpr int kZones = 8, kGlobal = 29, kPer = 7;  // zone: low key, high key, low velocity, high velocity, root, tune, level
    struct Grain { double pos = 0.0; float age = 1.f; };
    struct Voice : VoiceBase {
        SampleRef s;
        int zone = 0;
        double pos = 0.0, anchor = 0.0;
        bool back = false, fresh = false;
        Grain g[2];
        int cur = 0;
        Adsr env[2];
        Svf f[2][2];
        float cut = 0.f, cutTo = 0.f, gc = 0.1f;
        double step = 1.0;
        void start(bool legato) {
            for (auto& e : env) e.on();
            if (legato) return;
            for (auto& e : env) e.v = 0.f;
            for (auto& a : f) for (auto& b : a) b.reset();
            fresh = true;
        }
    };

public:
    static DeviceDesc describe() {
        using C = ParamDesc::Curve;
        DeviceDesc d{"inst.samplecore", "SAMPLECORE",
            {{0, "Start", 0.f, 1.f, 0.f}, {1, "End", 0.f, 1.f, 1.f}, {2, "Loop mode", 0.f, 2.f, 0.f, C::Stepped}, {3, "Loop start", 0.f, 1.f, 0.f}, {4, "Loop crossfade", 0.f, 1.f, 0.1f}, {5, "Reverse", 0.f, 1.f, 0.f, C::Stepped},
             {6, "Stretch", 0.f, 1.f, 0.f, C::Stepped}, {7, "Speed", 0.f, 4.f, 1.f}, {8, "Grain size", 10.f, 250.f, 70.f, C::Log, "ms"}, {9, "Slice mode", 0.f, 1.f, 0.f, C::Stepped}, {10, "Transpose", -48.f, 48.f, 0.f, C::Stepped, "st"}, {11, "Fine", -100.f, 100.f, 0.f, C::Linear, "ct"},
             {12, "Filter mode", 0.f, 3.f, 0.f, C::Stepped}, {13, "Cutoff", 30.f, 20000.f, 20000.f, C::Log, "Hz"}, {14, "Resonance", 0.f, 1.f, 0.1f}, {15, "Filter envelope", -1.f, 1.f, 0.f},
             {16, "Attack", 0.5f, 10000.f, 0.5f, C::Log, "ms"}, {17, "Decay", 5.f, 20000.f, 1000.f, C::Log, "ms"}, {18, "Sustain", 0.f, 1.f, 1.f}, {19, "Release", 5.f, 20000.f, 80.f, C::Log, "ms"},
             {20, "Filter attack", 0.5f, 10000.f, 1.f, C::Log, "ms"}, {21, "Filter decay", 5.f, 20000.f, 500.f, C::Log, "ms"}, {22, "Filter sustain", 0.f, 1.f, 0.3f}, {23, "Filter release", 5.f, 20000.f, 300.f, C::Log, "ms"},
             {24, "Velocity to level", 0.f, 1.f, 0.6f}, {25, "Play mode", 0.f, 2.f, 0.f, C::Stepped}, {26, "Glide", 0.1f, 2000.f, 0.1f, C::Log, "ms"}, {27, "Volume", -48.f, 12.f, -3.f, C::Linear, "dB"}, {28, "CV to start", 0.f, 1.f, 0.f}},
            {{0, "MIDI", Signal::Midi}, {1, "Position CV", Signal::Cv}, {2, "Cutoff CV", Signal::Cv}}, {{0, "Audio", Signal::Audio}}};
        for (int z = 0; z < kZones; ++z) {
            const std::string n = "Zone " + std::to_string(z + 1) + " ";
            const int id = 100 + 10 * z;
            for (auto& p : std::vector<ParamDesc>{{id, n + "low key", 0.f, 127.f, 0.f, C::Stepped}, {id + 1, n + "high key", 0.f, 127.f, 127.f, C::Stepped}, {id + 2, n + "low velocity", 0.f, 127.f, 0.f, C::Stepped}, {id + 3, n + "high velocity", 0.f, 127.f, 127.f, C::Stepped},
                     {id + 4, n + "root key", 0.f, 127.f, 60.f, C::Stepped}, {id + 5, n + "tune", -100.f, 100.f, 0.f, C::Linear, "ct"}, {id + 6, n + "level", 0.f, 1.f, 1.f}}) d.params.push_back(p);
        }
        d.sampleSlots = kZones;
        return d;
    }
    void setSample(int slot, std::shared_ptr<const Sample> s) override { slot_[static_cast<std::size_t>(slot)].set(std::move(s)); }

private:
    void prepare(double sr) override { sr_ = sr, notes_.prepare(sr), out_.prepare(sr, 8.0); }
    void reset() override { notes_.reset(), first_ = true; for (auto& v : notes_.voices) v.s.set(nullptr); }
    // Later zones win where ranges overlap, so a new sample is heard at once.
    int zoneFor(const Voice& v, const float* p) const {
        const float vel = v.velocity * 127.f;
        for (int z = kZones - 1; z >= 0; --z) {
            const float* q = p + kGlobal + z * kPer;
            if (now_[z] && static_cast<float>(v.note) >= q[0] && static_cast<float>(v.note) <= q[1] && vel >= q[2] - 0.5f && vel <= q[3] + 0.5f) return z;
        }
        return -1;
    }
    struct Range { double from, to; };
    Range range(const Voice& v, const float* p) const {
        const double n = v.s->frames;
        if (p[9] > 0.5f && !v.s->slices.empty()) {
            const auto& s = v.s->slices;
            const auto k = static_cast<std::size_t>(((v.note - 36) % static_cast<int>(s.size()) + static_cast<int>(s.size())) % static_cast<int>(s.size()));
            return {static_cast<double>(s[k]), k + 1 < s.size() ? static_cast<double>(s[k + 1]) : n};
        }
        const double a = std::min<double>(static_cast<double>(p[0]), static_cast<double>(p[1])), b = std::max<double>(static_cast<double>(p[0]), static_cast<double>(p[1]));
        return {a * (n - 32.0), std::max(a * (n - 32.0) + 32.0, b * n)};
    }
    // Finds where a new grain lines up with the one already sounding, so stretching keeps its pitch.
    double align(const Voice& v, double want, double playing, double limit) const {
        const auto& d = v.s->level[0][0];
        const auto n = static_cast<std::ptrdiff_t>(d.size());
        const auto at = [&](double x) { const auto i = static_cast<std::ptrdiff_t>(x); return i >= 0 && i < n ? d[static_cast<std::size_t>(i)] : 0.f; };
        float best = -1e9f;
        double found = want;
        const double reach = std::min(0.011 * v.s->rate, limit), hop = std::max(1.0, reach / 90.0), stride = v.s->rate / 48000.0 * 11.0;
        for (double o = -reach; o <= reach; o += hop) {
            float dot = 0.f, power = 1e-6f;
            for (int k = 0; k < 48; ++k) { const float a = at(playing + k * stride), b = at(want + o + k * stride); dot += a * b, power += b * b; }
            const float score = dot / std::sqrt(power);
            if (score > best) best = score, found = want + o;
        }
        return found;
    }
    void process(const ProcessContext& c, Io& io) override {
        float p[kGlobal + kZones * kPer];
        for (int k = 0; k < kGlobal + kZones * kPer; ++k) p[k] = io.param(k);
        for (int z = 0; z < kZones; ++z) now_[z] = slot_[static_cast<std::size_t>(z)].poll();
        notes_.configure(12, static_cast<int>(p[25]));
        out_.target(dbToGain(p[27]));
        if (first_) out_.snap(dbToGain(p[27])), first_ = false;
        const AdsrRates a(p[16], p[17], p[18], p[19], sr_), f(p[20], p[21], p[22], p[23], sr_);
        const float glide = onePole(p[26] * 0.4, sr_), smooth = onePole(1.0, sr_), k = 2.f - 1.9f * p[14];
        const int loop = static_cast<int>(p[2]), mode = static_cast<int>(p[12]);
        const bool stretch = p[6] > 0.5f, reverse = p[5] > 0.5f;
        if (io.in(0).eventsReset) notes_.releaseAll();
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* x = ev.take(i)) notes_.handle(*x);
            float sum[2] = {};
            for (auto& v : notes_.voices) {
                if (!v.on) { if (v.s) v.s.set(nullptr); continue; }
                const float kill = notes_.advance(v, glide);
                if (v.fresh) {
                    v.zone = zoneFor(v, p);
                    if (v.zone < 0) { v.on = v.fresh = false; continue; }
                    v.s.set(now_[v.zone]);
                    const auto r = range(v, p);
                    const double shift = static_cast<double>(p[28] * std::clamp(io.in(1).cv->v[i / kCvStep], 0.f, 1.f)) * (r.to - r.from);
                    v.pos = reverse ? r.to - 1.0 - shift : r.from + shift, v.back = reverse, v.anchor = v.pos;
                    v.g[0] = {v.pos, 0.5f}, v.g[1] = {v.pos, 1.f}, v.cur = 0;
                }
                const float* q = p + kGlobal + v.zone * kPer;
                if (isTick(i) || v.fresh) {
                    const double pitch = p[9] > 0.5f ? 0.0 : v.pitch - static_cast<double>(q[4]);
                    v.step = v.s->rate / sr_ * std::exp2((pitch + static_cast<double>(p[10] + 0.01f * (p[11] + q[5]) + 2.f * notes_.bend)) / 12.0);
                    v.cutTo = std::log2(p[13]) + 7.f * p[15] * v.env[1].v + 5.f * io.in(2).cv->v[i / kCvStep];
                    if (v.fresh) v.cut = v.cutTo;
                    v.gc = Svf::warp(std::exp2(std::clamp(v.cut, 4.f, 14.5f)), sr_);
                    v.fresh = false;
                }
                const auto r = range(v, p);
                const double from = r.from + static_cast<double>(p[3]) * (r.to - r.from - 16.0), length = r.to - from;
                float x[2] = {};
                bool ended = false;
                if (!stretch) {
                    for (int ch = 0; ch < 2; ++ch) x[ch] = v.s->read(ch, v.pos, v.step);
                    if (loop == 1) {  // crossfade into the loop start
                        const double fade = std::min(static_cast<double>(p[4]) * 0.5 * length, from - (reverse ? 0.0 : r.from) > 0 ? 1e18 : 0.45 * length);
                        const double left = v.back ? v.pos - from : r.to - v.pos;
                        if (fade > 1.0 && left < fade) {
                            const float w = static_cast<float>(1.0 - left / fade);
                            const double other = v.back ? v.pos + length : v.pos - length;
                            for (int ch = 0; ch < 2; ++ch) x[ch] = x[ch] * (1.f - w) + w * v.s->read(ch, other, v.step);
                        }
                    }
                    v.pos += v.back ? -v.step : v.step;
                    if (v.back ? v.pos <= (loop ? from : r.from) : v.pos >= r.to) {
                        if (loop == 0) ended = true;
                        else if (loop == 1) v.pos += v.back ? length : -length;
                        else v.back = !v.back, v.pos = std::clamp(v.pos, from, r.to - 1.0);
                    }
                    v.anchor = v.pos;
                } else {  // overlapping grains: pitch from the read rate, time from the anchor
                    const double grain = std::max(64.0, static_cast<double>(p[8]) * 0.001 * sr_);
                    const double move = v.s->rate / sr_ * static_cast<double>(p[7]);
                    v.anchor += v.back ? -move : move;
                    if (v.back ? v.anchor <= (loop ? from : r.from) : v.anchor >= r.to) {
                        if (loop == 0) ended = true;
                        else if (loop == 1) v.anchor += v.back ? length : -length;
                        else v.back = !v.back, v.anchor = std::clamp(v.anchor, from, r.to - 1.0);
                    }
                    for (auto& g : v.g) {
                        if (g.age >= 1.f) continue;
                        const float w = 0.5f - 0.5f * std::cos(2.f * kPi * g.age);
                        for (int ch = 0; ch < 2; ++ch) x[ch] += w * v.s->read(ch, g.pos, v.step);
                        g.pos += v.step, g.age += static_cast<float>(1.0 / grain);
                    }
                    if (v.g[v.cur].age >= 0.5f && v.g[v.cur ^ 1].age >= 1.f) {
                        v.cur ^= 1;
                        v.g[v.cur] = {align(v, v.anchor, v.g[v.cur ^ 1].pos, 0.45 * length), 0.f};
                    }
                }
                if (ended && !v.dying) v.dying = true;
                v.cut += smooth * (v.cutTo - v.cut);
                const float amp = v.env[0].tick(v.held, a.a, a.d, a.s, a.r) * kill * q[6] * (1.f - p[24] * (1.f - v.velocity));
                v.env[1].tick(v.held, f.a, f.d, f.s, f.r);
                for (int ch = 0; ch < 2; ++ch) {
                    if (mode || p[13] < 19999.f || p[15] != 0.f || io.in(2).connected) {
                        auto &s1 = v.f[0][ch], &s2 = v.f[1][ch];
                        s1.tick(x[ch], v.gc, k);
                        if (mode == 0) s2.tick(s1.lp, v.gc, 1.6f), x[ch] = s2.lp;
                        else x[ch] = mode == 1 ? s1.lp : mode == 2 ? s1.bp * k : s1.hp;
                    }
                    sum[ch] += x[ch] * amp;
                }
                if (!v.held && v.env[0].v < 2e-5f) v.on = false;
            }
            const float g = 0.7f * out_.next();
            for (int ch = 0; ch < 2; ++ch) io.out(0).audio.ch[ch][i] = g * sum[ch];
        }
    }
    double sr_ = 48000.0;
    bool first_ = true;
    std::array<SampleSlot, kZones> slot_;
    const Sample* now_[kZones] = {};
    Notes<Voice, 12> notes_;
    Smoothed out_;
};

// Eight loops, played slice by slice against the transport, or from the keyboard.
class SliceWork : public Processor {
    static constexpr int kSlots = 8, kSlices = 16, kGlobal = 15, kPer = 5;  // slice: pitch, level, pan, reverse, output
    struct Hit { SampleRef s; double pos = 0, from = 0, to = 0, step = 1; float env = 0, fade = 0, gl = 0, gr = 0, level = 1; int out = 0; bool on = false, back = false, dying = false, key = false; int note = -1; Svf f[2]; };

public:
    static DeviceDesc describe() {
        using C = ParamDesc::Curve;
        DeviceDesc d{"inst.slicework", "SLICEWORK",
            {{0, "Loop", 1.f, 8.f, 1.f, C::Stepped}, {1, "Switch on", 0.f, 2.f, 0.f, C::Stepped}, {2, "Beats", 1.f, 32.f, 8.f, C::Stepped}, {3, "Run", 0.f, 1.f, 1.f, C::Stepped}, {4, "Transpose", -24.f, 24.f, 0.f, C::Linear, "st"}, {5, "Slice decay", 0.f, 1.f, 1.f},
             {6, "Filter mode", 0.f, 3.f, 0.f, C::Stepped}, {7, "Cutoff", 30.f, 20000.f, 20000.f, C::Log, "Hz"}, {8, "Resonance", 0.f, 1.f, 0.1f}, {9, "Shuffle order", 0.f, 1.f, 0.f}, {10, "Repeat chance", 0.f, 1.f, 0.f}, {11, "Reverse chance", 0.f, 1.f, 0.f},
             {12, "Swing", 0.f, 1.f, 0.f}, {13, "Level", 0.f, 1.f, 0.8f}, {14, "Half speed", 0.f, 1.f, 0.f, C::Stepped}},
            {{0, "MIDI", Signal::Midi}, {1, "Cutoff CV", Signal::Cv}}, {{0, "Main", Signal::Audio}, {1, "Slice gate", Signal::Gate}, {2, "Direct 1", Signal::Audio}, {3, "Direct 2", Signal::Audio}, {4, "Direct 3", Signal::Audio}}};
        for (int s = 0; s < kSlices; ++s) {
            const std::string n = "Slice " + std::to_string(s + 1) + " ";
            const int id = 100 + 10 * s;
            for (auto& p : std::vector<ParamDesc>{{id, n + "pitch", -24.f, 24.f, 0.f, C::Linear, "st"}, {id + 1, n + "level", 0.f, 1.f, 1.f}, {id + 2, n + "pan", -1.f, 1.f, 0.f}, {id + 3, n + "reverse", 0.f, 1.f, 0.f, C::Stepped}, {id + 4, n + "output", 0.f, 3.f, 0.f, C::Stepped}}) d.params.push_back(p);
        }
        d.sampleSlots = kSlots;
        return d;
    }
    void setSample(int slot, std::shared_ptr<const Sample> s) override { slot_[static_cast<std::size_t>(slot)].set(std::move(s)); }

private:
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr); }
    void reset() override { for (auto& h : hit_) h.s.set(nullptr), h.on = false; loop_ = -1, last_ = -1, lastBar_ = INT64_MIN, gate_ = false, sm_.reset(); }
    void strike(Io& io, int frame, const Sample* s, int slice, float vel, int note, bool flip) {
        const auto& cuts = s->slices;
        const auto k = static_cast<std::size_t>(slice);
        const float* q = p_ + kGlobal + (slice % kSlices) * kPer;
        Hit* h = nullptr;
        for (auto& x : hit_) {
            if (x.on && !x.dying && x.key == (note >= 0) && (note < 0 || x.note == note)) x.dying = true;  // one loop slice at a time
            if (!x.on && !h) h = &x;
        }
        if (!h) h = &*std::min_element(hit_, hit_ + 10, [](const Hit& a, const Hit& b) { return a.fade < b.fade; });
        h->s.set(s), h->on = true, h->dying = false, h->env = 1.f, h->fade = 1.f, h->key = note >= 0, h->note = note, h->level = vel;
        for (auto& f : h->f) f.reset();
        h->from = cuts[k], h->to = k + 1 < cuts.size() ? cuts[k + 1] : s->frames;
        h->back = (q[3] > 0.5f) != flip, h->pos = h->back ? h->to - 1.0 : h->from;
        h->step = s->rate / sr_ * std::exp2(static_cast<double>(p_[4] + q[0]) / 12.0);
        h->gl = q[1] * std::min(1.f, 1.f - q[2]), h->gr = q[1] * std::min(1.f, 1.f + q[2]), h->out = static_cast<int>(q[4]);
        if (gate_) send(io.out(1), Event::GateOff, frame, 0, 0.f);
        send(io.out(1), Event::GateOn, frame, 0, vel), gate_ = true;
    }
    void process(const ProcessContext& c, Io& io) override {
        for (int k = 0; k < kGlobal + kSlices * kPer; ++k) p_[k] = io.param(k);
        const Sample* now[kSlots];
        for (int k = 0; k < kSlots; ++k) now[k] = slot_[static_cast<std::size_t>(k)].poll();
        for (int m = 0; m < 4; ++m) sm_.set(m, m == static_cast<int>(p_[6]) ? 1.f : 0.f);
        sm_.set(4, std::log2(p_[7])), sm_.set(5, p_[8]), sm_.set(6, p_[13]), sm_.ready();
        const float kill = static_cast<float>(1.0 / (0.004 * sr_)), dec = p_[5] >= 0.999f ? 0.f : onePole(15.0 * std::exp2(6.0 * static_cast<double>(p_[5])), sr_);
        for (int o = 0; o < 5; ++o) if (o != 1) for (auto& ch : io.out(o).audio.ch) std::fill_n(ch + c.offset, c.frames, 0.f);
        if (io.in(0).eventsReset) for (auto& h : hit_) if (h.key) h.dying = true;
        EventCursor ev(io.in(0).events, c.offset);
        const double beats = static_cast<double>(p_[2]) * (p_[14] > 0.5f ? 2.0 : 1.0);
        for (int i = c.offset; i < c.end(); ++i) {
            const double ppq = c.ppqAt(c.position + i - c.offset) + 1e-7;
            const int want = static_cast<int>(p_[0]) - 1;
            if (loop_ < 0) loop_ = want;
            const double unit = p_[1] < 0.5f ? 4.0 : p_[1] < 1.5f ? 1.0 : 0.25;
            const auto bar = static_cast<std::int64_t>(std::floor(ppq / unit));
            if (bar != lastBar_ || !c.transport.playing) loop_ = want;
            lastBar_ = bar;
            const auto* s = now[loop_];
            while (const auto* e = ev.take(i)) {
                if (e->type == Event::NoteOn && s) strike(io, i, s, ((e->number - 36) % static_cast<int>(s->slices.size()) + static_cast<int>(s->slices.size())) % static_cast<int>(s->slices.size()), e->value, e->number, false);
                if (e->type == Event::NoteOff || e->type == Event::AllOff) for (auto& h : hit_) if (h.key && (e->type == Event::AllOff || h.note == e->number)) h.dying = true;
            }
            if (c.transport.playing && p_[3] > 0.5f && s) {
                double t = std::fmod(ppq, beats);
                if (t < 0) t += beats;
                const auto pass = static_cast<std::int64_t>(std::floor(ppq / beats));
                const double eighth = std::floor(t * 2.0) * 0.5, in = t - eighth, split = 0.25 + 0.125 * static_cast<double>(p_[12]);  // swing moves the off-sixteenths
                const double warped = eighth + (in < split ? in * 0.25 / split : 0.25 + (in - split) * 0.25 / (0.5 - split));
                const double frame = warped / beats * s->frames;
                const auto& cuts = s->slices;
                const int k = static_cast<int>(std::upper_bound(cuts.begin(), cuts.end(), static_cast<int>(frame + 1.0)) - cuts.begin()) - 1;
                const auto id = pass * 64 + k;
                if (id != last_) {
                    last_ = id;
                    const int n = static_cast<int>(cuts.size());
                    int play = k;
                    const auto roll = [&](int salt) { return 0.5f + 0.5f * hashed(id * 5 + salt, 0x51CEu); };
                    if (roll(0) < p_[9]) play = std::min(n - 1, static_cast<int>(roll(1) * static_cast<float>(n)));
                    if (roll(2) < p_[10] && played_ >= 0) play = std::min(played_, n - 1);
                    played_ = play;
                    strike(io, i, s, play, 1.f, -1, roll(3) < p_[11]);
                }
            } else {
                if (last_ != -1) for (auto& h : hit_) if (!h.key) h.dying = true;
                last_ = -1;
            }
            sm_.next();
            const float g = Svf::warp(std::exp2(std::clamp(sm_[4] + 5.f * io.in(1).cv->v[i / kCvStep], 4.f, 14.5f)), sr_), q = 2.f - 1.9f * sm_[5];
            const bool open = p_[7] >= 19999.f && sm_[0] > 0.999f && !io.in(1).connected;
            bool any = false;
            for (auto& h : hit_) {
                if (!h.on) continue;
                any = true;
                h.env -= dec * h.env;
                const double left = h.back ? h.pos - h.from : h.to - h.pos;
                const float tail = static_cast<float>(std::clamp(left / (h.step * 0.002 * sr_), 0.0, 1.0)), head = h.fade >= 1.f ? 1.f : h.fade;
                if (h.dying) h.fade -= kill;
                float x[2] = {h.s->read(0, h.pos, h.step), h.s->read(1, h.pos, h.step)};
                for (int ch = 0; ch < 2; ++ch) {
                    if (!open) h.f[ch].tick(x[ch], g, q), x[ch] = sm_[0] * h.f[ch].lp + sm_[1] * h.f[ch].bp * q + sm_[2] * h.f[ch].hp + sm_[3] * (h.f[ch].lp + h.f[ch].hp);
                    io.out(h.out ? h.out + 1 : 0).audio.ch[ch][i] += x[ch] * h.env * tail * std::max(0.f, head) * h.level * (ch ? h.gr : h.gl) * sm_[6];
                }
                h.pos += h.back ? -h.step : h.step;
                if (left <= h.step || h.fade <= 0.f) h.on = false, h.s.set(nullptr);
            }
            if (gate_ && !any) send(io.out(1), Event::GateOff, i, 0, 0.f), gate_ = false;
        }
    }
    double sr_ = 48000.0;
    std::array<SampleSlot, kSlots> slot_;
    Hit hit_[10];
    float p_[kGlobal + kSlices * kPer] = {};
    int loop_ = -1, played_ = -1;
    std::int64_t last_ = -1, lastBar_ = INT64_MIN;
    bool gate_ = false;
    Smooth<7> sm_;
};

}  // namespace

void registerSampleDevices(Registry& r) {
    r.add(SampleCore::describe(), [] { return std::make_unique<SampleCore>(); });
    r.add(SliceWork::describe(), [] { return std::make_unique<SliceWork>(); });
}

}  // namespace vektur
