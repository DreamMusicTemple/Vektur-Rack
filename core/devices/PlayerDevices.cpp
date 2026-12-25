// MIDI players: SCALE CHORDS, NOTE ECHO, ARP-ENGINE (two lanes), DRIFT beat generator.
// Rule for all of them: every note-on sent is followed by exactly one note-off.
#include "Devices.h"
#include "Dsp.h"

namespace vektur {
namespace {
using namespace dsp;

class ScaleChords : public Processor {
    static constexpr int kMaxNotes = 6;
    static constexpr std::uint16_t kScales[10] = {  // bit n = semitone n above the root
        0xFFF, 0xAB5, 0x5AD, 0x6AD, 0x5AB, 0x6B5, 0x9AD, 0x295, 0x4A9, 0x555};  // chromatic, major, minor, dorian, phrygian, mixolydian, harmonic minor, major pent, minor pent, whole tone
    void prepare(double) override {}
    void reset() override { for (auto& h : held_) h.n = 0; users_.fill(0); }
    static bool inScale(int note, int root, std::uint16_t s) { return s >> ((note - root + 120) % 12) & 1; }
    static int step(int note, int root, std::uint16_t s, int dir) {
        do note += dir; while (!inScale(note, root, s));
        return note;
    }
    void off(Io& io, int frame, int key) {
        auto& h = held_[static_cast<std::size_t>(key)];
        for (int k = 0; k < h.n; ++k) {
            const auto n = h.note[k];
            if (--users_[n] == 0) send(io.out(0), Event::NoteOff, frame, n, 0.f);
        }
        h.n = 0;
    }
    void process(const ProcessContext& c, Io& io) override {
        if (io.in(0).eventsReset) for (int k = 0; k < 128; ++k) off(io, c.offset, k);
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i)
            while (const auto* e = ev.take(i)) {
                if (e->type == Event::NoteOff) off(io, i, e->number);
                else if (e->type == Event::AllOff) for (int k = 0; k < 128; ++k) off(io, i, k);
                else if (e->type != Event::NoteOn) io.out(0).events.push(*e);
                else {
                    off(io, i, e->number);
                    const int root = static_cast<int>(io.param(0)), size = static_cast<int>(io.param(2)), open = static_cast<int>(io.param(3)), inv = static_cast<int>(io.param(4));
                    const auto scale = kScales[std::clamp(static_cast<int>(io.param(1)), 0, 9)];
                    int n = e->number;
                    if (!inScale(n, root, scale)) {
                        if (io.param(5) > 0.5f) continue;  // Filter: wrong keys stay silent
                        n = step(n, root, scale, -1);
                    }
                    auto& h = held_[e->number];
                    for (int k = 0; k < size; ++k) {
                        int out = n + (k < inv ? 12 : 0) + (open && k % 2 ? 12 : 0);
                        // stacked thirds; chromatic stacks major thirds
                        n = scale == 0xFFF ? n + (k % 2 ? 3 : 4) : step(step(n, root, scale, 1), root, scale, 1);
                        if (out < 0 || out > 127) continue;
                        bool twice = false;
                        for (int q = 0; q < h.n; ++q) twice = twice || h.note[q] == out;
                        if (twice) continue;
                        h.note[h.n++] = static_cast<std::uint8_t>(out);
                        if (users_[static_cast<std::size_t>(out)]++ == 0) send(io.out(0), Event::NoteOn, i, out, e->value);
                    }
                }
            }
    }
    struct Held { std::uint8_t note[kMaxNotes]; int n = 0; };
    std::array<Held, 128> held_{};
    std::array<int, 128> users_{};
};

class NoteEcho : public Processor {
    static constexpr int kMax = 512;
    struct Pending { std::int64_t at; std::uint32_t order; std::uint8_t note; bool on; float vel; };
    struct Sent { int repeats = 0; float gap = 0.f, shift = 0.f; };
    void prepare(double) override {}
    void reset() override { n_ = 0, users_.fill(0), sent_.fill({}), down_.fill(false); }
    void fire(Io& io, int frame, const Pending& p) {
        auto& u = users_[p.note];
        if (p.on) {
            if (u++ > 0) send(io.out(0), Event::NoteOff, frame, p.note, 0.f);  // retrigger cleanly
            send(io.out(0), Event::NoteOn, frame, p.note, p.vel);
        } else if (u > 0 && --u == 0) send(io.out(0), Event::NoteOff, frame, p.note, 0.f);
    }
    void note(Io& io, int frame, std::int64_t now, int key, bool on, float vel, const Sent& s) {
        for (int k = 0; k <= s.repeats; ++k) {
            const int out = key + static_cast<int>(std::lround(s.shift * static_cast<float>(k)));
            if (out < 0 || out > 127) break;
            const Pending p{now + static_cast<std::int64_t>(std::llround(static_cast<double>(s.gap) * k)), order_++, static_cast<std::uint8_t>(out), on, vel};
            vel *= decay_;
            if (k == 0) fire(io, frame, p);
            else q_[n_++] = p;
        }
    }
    void allOff(Io& io, int frame) {
        for (int k = 0; k < 128; ++k)
            if (users_[static_cast<std::size_t>(k)]) send(io.out(0), Event::NoteOff, frame, k, 0.f);
        users_.fill(0), down_.fill(false), n_ = 0;
    }
    void process(const ProcessContext& c, Io& io) override {
        if (io.in(0).eventsReset) allOff(io, c.offset);
        decay_ = io.param(3);
        EventCursor ev(io.in(0).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            const auto now = c.position + i - c.offset;
            for (;;) {  // due events, oldest first
                int best = -1;
                for (int k = 0; k < n_; ++k)
                    if (q_[k].at <= now && (best < 0 || q_[k].at < q_[best].at || (q_[k].at == q_[best].at && q_[k].order < q_[best].order))) best = k;
                if (best < 0) break;
                fire(io, i, q_[best]);
                q_[best] = q_[--n_];
            }
            while (const auto* e = ev.take(i)) {
                const auto key = static_cast<std::size_t>(e->number);
                if (e->type == Event::AllOff) allOff(io, i);
                else if (e->type == Event::NoteOff) {
                    if (down_[key]) note(io, i, now, e->number, false, 0.f, sent_[key]), down_[key] = false;
                } else if (e->type == Event::NoteOn) {
                    if (down_[key]) note(io, i, now, e->number, false, 0.f, sent_[key]);
                    auto& s = sent_[key];
                    s.repeats = static_cast<int>(io.param(0));
                    // Every queued note-on needs room for its note-off, plus the offs of keys still held.
                    int owed = 0;
                    for (std::size_t k = 0; k < 128; ++k) if (down_[k] && k != key) owed += sent_[k].repeats;
                    if (n_ + owed + 2 * s.repeats > kMax) s.repeats = 0;
                    s.gap = static_cast<float>(division(io.param(1)) * 60.0 / c.transport.bpm * c.sampleRate);
                    s.shift = io.param(2);
                    down_[key] = true;
                    note(io, i, now, e->number, true, e->value, s);
                } else io.out(0).events.push(*e);
            }
        }
    }
    Pending q_[kMax + 1];
    int n_ = 0;
    std::uint32_t order_ = 0;
    float decay_ = 0.7f;
    std::array<int, 128> users_{};
    std::array<Sent, 128> sent_{};
    std::array<bool, 128> down_{};
};

class DualArp : public Processor {
    static constexpr int kKeys = 32;
    struct Lane { std::int64_t last = INT64_MIN; int count = 0, step = 0, n = 0; int note[kKeys] = {}; };
    void prepare(double) override {}
    void reset() override { n_ = 0, lane_[0] = lane_[1] = {}; }
    void stop(Io& io, int frame, int l) {
        auto& a = lane_[l];
        for (int k = 0; k < a.n; ++k) send(io.out(l + 1), Event::NoteOff, frame, a.note[k], 0.f), send(io.out(0), Event::NoteOff, frame, a.note[k], 0.f);
        a.n = 0;
    }
    void remove(int note) {
        int w = 0;
        for (int k = 0; k < n_; ++k) if (key_[k].note != note) key_[w++] = key_[k];
        n_ = w;
    }
    void play(Io& io, int frame, int l) {
        auto& a = lane_[l];
        const int b = 1 + l * 23;
        const int steps = static_cast<int>(io.param(b + 5));
        const bool on = io.param(b + 7 + a.step % steps) > 0.5f;
        a.step = (a.step + 1) % steps;
        if (!on || io.param(b) < 0.5f) return;
        struct K { int note; float vel; } sorted[kKeys];
        for (int k = 0; k < n_; ++k) sorted[k] = {key_[k].note, key_[k].vel};
        const int mode = static_cast<int>(io.param(b + 1)), oct = static_cast<int>(io.param(b + 2)), total = n_ * oct;
        if (mode != 4) std::sort(sorted, sorted + n_, [](const K& x, const K& y) { return x.note < y.note; });
        int at = 0;
        switch (mode) {
            case 0: case 4: at = a.count % total; break;                                   // up, as played
            case 1: at = total - 1 - a.count % total; break;                               // down
            case 2: { const int span = std::max(1, 2 * total - 2), p = a.count % span; at = p < total ? p : span - p; break; }
            case 3: at = static_cast<int>((hashed(a.count, 77u + static_cast<std::uint32_t>(l)) * 0.4999f + 0.5f) * static_cast<float>(total)) % total; break;
            default: break;
        }
        a.count = (a.count + 1) % 55440;  // divisible by every common pattern length
        const int shift = static_cast<int>(io.param(b + 6));
        const auto strike = [&](const K& k, int octave) {
            const int note = k.note + 12 * octave + shift;
            if (note < 0 || note > 127 || a.n == kKeys) return;
            a.note[a.n++] = note;
            send(io.out(l + 1), Event::NoteOn, frame, note, k.vel), send(io.out(0), Event::NoteOn, frame, note, k.vel);
        };
        if (mode == 5) for (int k = 0; k < std::min(n_, 10); ++k) strike(sorted[k], 0);    // chord
        else strike(sorted[at % n_], at / n_);
    }
    void process(const ProcessContext& c, Io& io) override {
        if (io.in(0).eventsReset) n_ = 0;
        EventCursor ev(io.in(0).events, c.offset);
        const bool latch = io.param(0) > 0.5f;
        if (!latch && latched_) { int w = 0; for (int k = 0; k < n_; ++k) if (key_[k].down) key_[w++] = key_[k]; n_ = w; }
        latched_ = latch;
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = ev.take(i)) {
                if (e->type == Event::NoteOn) {
                    bool any = false;
                    for (int k = 0; k < n_; ++k) any = any || key_[k].down;
                    if (!any) {  // a fresh phrase restarts both lanes
                        n_ = 0;
                        for (auto& a : lane_) a.count = a.step = 0, a.last = INT64_MIN;
                    }
                    remove(e->number);
                    if (n_ < kKeys) key_[n_++] = {e->number, e->value, true};
                } else if (e->type == Event::NoteOff) {
                    if (latch) { for (int k = 0; k < n_; ++k) if (key_[k].note == e->number) key_[k].down = false; }
                    else remove(e->number);
                } else if (e->type == Event::AllOff) n_ = 0;
            }
            for (int l = 0; l < 2; ++l) {
                auto& a = lane_[l];
                const int b = 1 + l * 23;
                double at = c.ppqAt(c.position + i - c.offset) / division(io.param(b + 3)) + 1e-7;
                const auto idx = static_cast<std::int64_t>(std::floor(at));
                const bool fresh = idx != a.last;
                if (a.n && (fresh || n_ == 0 || at - std::floor(at) >= io.param(b + 4))) stop(io, i, l);
                if (!fresh) continue;
                a.last = idx;
                if (n_ > 0) play(io, i, l);  // a fresh phrase plays at once, then follows the grid
            }
        }
    }
    struct Key { int note; float vel; bool down; };
    Key key_[kKeys];
    int n_ = 0;
    bool latched_ = false;
    Lane lane_[2];
};

// Four drum voices whose patterns morph between four styles on an X/Y pad.
class Drift : public Processor {
    static constexpr int kSteps = 16;
    // Weight of each step; higher weights survive at lower density. Order: X0Y0, X1Y0, X0Y1, X1Y1.
    static constexpr std::uint8_t kMap[4][4][kSteps] = {
        {{99, 5, 12, 20, 90, 5, 15, 25, 95, 8, 18, 22, 90, 5, 30, 35}, {0, 5, 8, 12, 95, 6, 10, 20, 4, 14, 10, 8, 97, 8, 22, 40}, {40, 25, 95, 30, 42, 25, 92, 34, 40, 25, 95, 30, 44, 28, 93, 48}, {5, 30, 10, 45, 8, 20, 50, 15, 5, 38, 12, 40, 10, 25, 42, 30}},
        {{99, 10, 20, 70, 6, 12, 40, 30, 25, 14, 88, 22, 10, 45, 24, 16}, {2, 12, 6, 24, 96, 10, 18, 42, 8, 38, 12, 14, 95, 16, 28, 34}, {92, 45, 80, 40, 90, 48, 82, 55, 91, 42, 80, 44, 89, 50, 84, 60}, {12, 8, 40, 18, 22, 46, 10, 52, 14, 32, 48, 12, 24, 36, 16, 44}},
        {{99, 8, 14, 60, 16, 10, 75, 12, 20, 65, 18, 30, 80, 12, 34, 22}, {6, 14, 48, 10, 60, 12, 22, 85, 10, 18, 52, 14, 92, 20, 36, 26}, {85, 20, 60, 78, 55, 24, 86, 40, 72, 26, 58, 80, 50, 30, 84, 46}, {70, 10, 22, 74, 14, 26, 72, 18, 30, 68, 20, 34, 76, 16, 66, 28}},
        {{99, 25, 6, 18, 14, 55, 10, 72, 8, 30, 82, 12, 40, 16, 60, 20}, {4, 20, 32, 8, 94, 24, 12, 50, 28, 62, 10, 36, 90, 14, 54, 44}, {90, 70, 82, 66, 88, 72, 80, 68, 91, 69, 84, 74, 87, 71, 83, 76}, {18, 48, 26, 12, 56, 20, 38, 60, 14, 44, 30, 58, 22, 50, 16, 64}}};
    static constexpr int kNotes[4] = {36, 37, 39, 44};  // IMPACT-16 kick, snare, closed hat, rim
    void prepare(double) override {}
    void reset() override { last_ = INT64_MIN, on_ = 0; }
    void stop(Io& io, int frame) {
        for (int v = 0; v < 4; ++v)
            if (on_ >> v & 1) send(io.out(0), Event::NoteOff, frame, kNotes[v], 0.f), send(io.out(1 + v), Event::GateOff, frame, 0, 0.f);
        on_ = 0;
    }
    void process(const ProcessContext& c, Io& io) override {
        for (int i = c.offset; i < c.end(); ++i) {
            const double at = c.ppqAt(c.position + i - c.offset) * 4.0;
            // Swing delays every second sixteenth.
            const double pair = std::floor(at / 2.0 + 1e-7), in = at - 2.0 * pair, split = 1.0 + 0.5 * io.param(2);
            const auto idx = static_cast<std::int64_t>(pair) * 2 + (in + 1e-7 >= split ? 1 : 0);
            const double into = in >= split - 1e-7 ? in - split : in;
            if (on_ && (!c.transport.playing || idx != last_ || into > 0.4)) stop(io, i);
            if (!c.transport.playing) { last_ = INT64_MIN; continue; }
            if (idx == last_) continue;
            last_ = idx;
            const auto s = static_cast<std::size_t>(((idx % kSteps) + kSteps) % kSteps);
            const float x = io.param(0), y = io.param(1);
            for (int v = 0; v < 4; ++v) {
                const float w = ((1.f - x) * (1.f - y) * kMap[0][v][s] + x * (1.f - y) * kMap[1][v][s] + (1.f - x) * y * kMap[2][v][s] + x * y * kMap[3][v][s]) / 100.f
                                + 0.25f * io.param(3) * hashed(idx * 4 + v, 0xD21F7u);
                const float over = w - (1.f - io.param(4 + v));
                if (io.param(4 + v) <= 0.f || over <= 0.f) continue;
                const float vel = std::clamp(0.45f + 0.55f * w, 0.1f, 1.f);
                send(io.out(0), Event::NoteOn, i, kNotes[v], vel), send(io.out(1 + v), Event::GateOn, i, 0, vel);
                on_ |= 1 << v;
            }
        }
    }
    std::int64_t last_ = INT64_MIN;
    int on_ = 0;
};

}  // namespace

void registerPlayerDevices(Registry& r) {
    using C = ParamDesc::Curve;
    const PortDesc midiIn{0, "MIDI", Signal::Midi}, midiOut{0, "MIDI", Signal::Midi};
    r.add({"play.scale-chords", "SCALE CHORDS",
           {{0, "Key", 0.f, 11.f, 0.f, C::Stepped}, {1, "Scale", 0.f, 9.f, 1.f, C::Stepped}, {2, "Notes", 1.f, 6.f, 3.f, C::Stepped}, {3, "Open voicing", 0.f, 1.f, 0.f, C::Stepped}, {4, "Inversion", 0.f, 3.f, 0.f, C::Stepped}, {5, "Filter wrong keys", 0.f, 1.f, 0.f, C::Stepped}},
           {midiIn}, {midiOut}},
          [] { return std::make_unique<ScaleChords>(); });
    r.add({"play.note-echo", "NOTE ECHO",
           {{0, "Repeats", 0.f, 16.f, 4.f, C::Stepped}, {1, "Division", 0.f, 13.f, 9.f, C::Stepped}, {2, "Pitch per repeat", -24.f, 24.f, 0.f, C::Linear, "st"}, {3, "Velocity per repeat", 0.f, 1.f, 0.7f}},
           {midiIn}, {midiOut}},
          [] { return std::make_unique<NoteEcho>(); });
    DeviceDesc a{"play.arp-engine", "ARP-ENGINE", {{0, "Latch", 0.f, 1.f, 0.f, C::Stepped}}, {midiIn},
                 {{0, "Both lanes", Signal::Midi}, {1, "Lane A", Signal::Midi}, {2, "Lane B", Signal::Midi}}};
    for (int l = 0; l < 2; ++l) {
        const std::string n = l ? "B " : "A ";
        const int id = 100 * (l + 1);
        a.params.push_back({id, n + "on", 0.f, 1.f, l ? 0.f : 1.f, C::Stepped});
        a.params.push_back({id + 1, n + "mode", 0.f, 5.f, 0.f, C::Stepped});
        a.params.push_back({id + 2, n + "octaves", 1.f, 4.f, 1.f, C::Stepped});
        a.params.push_back({id + 3, n + "division", 0.f, 13.f, l ? 9.f : 11.f, C::Stepped});
        a.params.push_back({id + 4, n + "gate", 0.05f, 1.f, 0.5f});
        a.params.push_back({id + 5, n + "steps", 1.f, 16.f, 16.f, C::Stepped});
        a.params.push_back({id + 6, n + "transpose", -24.f, 24.f, 0.f, C::Stepped, "st"});
        for (int s = 0; s < 16; ++s) a.params.push_back({id + 10 + s, n + "step " + std::to_string(s + 1), 0.f, 1.f, 1.f, C::Stepped});
    }
    r.add(a, [] { return std::make_unique<DualArp>(); });
    r.add({"play.drift", "DRIFT Beat Generator",
           {{0, "X", 0.f, 1.f, 0.f}, {1, "Y", 0.f, 1.f, 0.f}, {2, "Swing", 0.f, 1.f, 0.f}, {3, "Variation", 0.f, 1.f, 0.f}, {4, "Kick density", 0.f, 1.f, 0.3f}, {5, "Snare density", 0.f, 1.f, 0.2f}, {6, "Hat density", 0.f, 1.f, 0.6f}, {7, "Percussion density", 0.f, 1.f, 0.f}},
           {}, {midiOut, {1, "Kick gate", Signal::Gate}, {2, "Snare gate", Signal::Gate}, {3, "Hat gate", Signal::Gate}, {4, "Percussion gate", Signal::Gate}}},
          [] { return std::make_unique<Drift>(); });
}

}  // namespace vektur
