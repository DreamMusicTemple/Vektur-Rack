// Sweeps every registered device, then checks what each one claims to do.
#include <cstring>
#include <ctime>
#include <map>

#include "../core/devices/Wavetable.h"
#include "vektur/Factory.h"
#include "vektur/Project.h"
#include "Harness.h"

using namespace vektur;
static int failures = 0;
static std::string only;  // run the sweeps for one device: device_tests inst.vortex
#define CHECK(c) do { if (!(c)) { ++failures; std::printf("    FAILED line %d  %s\n", __LINE__, #c); } } while (0)

// ---- Test signals -------------------------------------------------------------
struct NoiseSource : Processor {
    dsp::Noise n;
    void prepare(double) override {}
    void reset() override { n = {}; }
    void process(const ProcessContext& c, Io& io) override {
        for (int i = c.offset; i < c.end(); ++i) {
            const float on = (c.position + i - c.offset) / 6000 % 3 != 2 ? io.param(0) : 0.f;  // with gaps
            io.out(0).audio.ch[0][i] = on * n.next(), io.out(0).audio.ch[1][i] = on * n.next();
        }
    }
};
struct Keys : Processor {  // random overlapping notes and gates until told to stop
    dsp::Noise n;
    bool down[128] = {};
    void prepare(double) override {}
    void reset() override { n = {}; std::fill_n(down, 128, false); }
    void process(const ProcessContext& c, Io& io) override {
        const bool run = io.param(0) > 0.5f;
        for (int i = c.offset; i < c.end(); ++i) {
            if ((c.position + i - c.offset) % 997) continue;
            if (!run) {
                for (int k = 0; k < 128; ++k) if (down[k]) dsp::send(io.out(0), Event::NoteOff, i, k, 0.f), down[k] = false;
                continue;
            }
            const int k = 64 + static_cast<int>(n.next() * 24.f);
            down[k] = !down[k];
            dsp::send(io.out(0), down[k] ? Event::NoteOn : Event::NoteOff, i, k, 0.8f);
            dsp::send(io.out(1), down[k] ? Event::GateOn : Event::GateOff, i, 0, 0.8f);
            if (k % 5 == 0) {
                Event e;
                e.type = k % 2 ? Event::Control : Event::PitchBend, e.number = 1, e.value = 0.5f + 0.5f * n.next(), e.offset = static_cast<std::uint8_t>(i);
                io.out(0).events.push(e);
            }
        }
    }
};
static void addSources(Registry& r) {
    r.add({"t.noise", "Noise", {{0, "Level", 0.f, 1.f, 0.7f}}, {}, {{0, "A", Signal::Audio}}}, [] { return std::make_unique<NoiseSource>(); });
    r.add({"t.keys", "Keys", {{0, "Run", 0.f, 1.f, 1.f}}, {}, {{0, "M", Signal::Midi}, {1, "G", Signal::Gate}}}, [] { return std::make_unique<Keys>(); });
}

static std::shared_ptr<const Sample> testLoop(double rate = 44100.0) {  // sixteen decaying hits, two seconds
    static std::map<double, std::shared_ptr<const Sample>> made;
    auto& m = made[rate];
    if (m) return m;
    const int n = static_cast<int>(2 * rate);
    std::vector<float> l(static_cast<std::size_t>(n)), r(l);
    dsp::Noise z;
    for (int i = 0; i < n; ++i) {
        const int k = i * 16 / n;
        const double t = (i - k * n / 16) / rate;
        const float e = static_cast<float>(std::exp(-t * 36)), v = static_cast<float>(std::sin(2 * M_PI * (110 + 40 * k) * t));
        l[static_cast<std::size_t>(i)] = e * (0.6f * v + 0.2f * z.next()), r[static_cast<std::size_t>(i)] = e * (0.6f * v + 0.2f * z.next());
    }
    return m = Sample::create("Test loop", rate, l, r);
}

struct Rig {  // one device with something plugged into every input
    Harness h;
    DeviceId id = 0;
    std::vector<DeviceId> keys;
    explicit Rig(const std::string& type, double sr = 48000.0) : h(sr) {
        addSources(h.registry);
        auto& r = h.rack();
        id = r.add(type);
        const auto& d = r.find(id)->desc;
        for (int k = 0; k < d.sampleSlots; ++k) r.setSample(id, k, testLoop(k % 2 ? 48000.0 : 44100.0));
        dsp::Noise z;
        for (int k = 0; k < d.dataSize; ++k) {
            const float x = 0.5f + 0.5f * z.next();
            const int kind = type == "seq.step-forge" ? k % 5 : k % 4;
            r.setData(id, k, type == "seq.step-forge" ? (kind == 0 ? 36.f + 48.f * x : kind == 1 ? x : kind == 2 ? -0.5f * x : kind == 3 ? std::floor(3.f * x) : 2.f * x - 1.f)
                                                      : k >= 4096 ? std::floor(4.f * x) : kind == 0 ? 36.f + 48.f * x : kind == 1 ? (x > 0.3f ? x : 0.f) : kind == 2 ? (x > 0.7f ? 1.f : 0.f) : 2.f * x - 1.f);
        }
        for (int i = 0; i < static_cast<int>(d.inputs.size()); ++i) {
            const auto s = d.inputs[static_cast<std::size_t>(i)].signal;
            const auto src = r.add(s == Signal::Audio ? "t.noise" : s == Signal::Cv ? "mod.orbit" : "t.keys");
            r.connect(src, s == Signal::Gate ? 1 : 0, id, i);
            if (isEventSignal(s)) keys.push_back(src);
        }
        h.engine->setPlaying(true);
    }
    Instance& device() { return *h.rack().find(id); }
};

static void sweep() {
    Harness names;
    const auto started = std::clock();
    const std::vector<std::vector<int>> splits = {{64}, {17, 47}, {1, 15, 16, 31, 1}};
    for (const auto& type : names.registry.types()) {
        if (!only.empty() && type != only) continue;
        for (int variant = 0; variant < 12; ++variant) {
            std::vector<unsigned char> reference;
            for (std::size_t s = 0; s < splits.size(); ++s) {
                Rig rig(type, variant % 4 == 3 ? 44100.0 : 48000.0);
                std::mt19937 rng(static_cast<unsigned>(variant) * 77 + 5);
                for (const auto& p : rig.device().desc.params) {
                    const float u = static_cast<float>(rng() % 1000) / 999.f;
                    if (variant) rig.h.rack().setParam(rig.id, p.id, variant == 1 ? p.min : variant == 2 ? p.max : p.min + u * (p.max - p.min));
                }
                rig.h.engine->start();
                std::vector<unsigned char> got;
                bool ok = true;
                float l[64], r[64];
                float* o[2] = {l, r};
                int balance[128] = {};
                bool negative = false;
                const auto grid = [&](bool keep, std::size_t split) {
                    for (int n : splits[split]) {
                        rig.h.engine->render(nullptr, o, n);
                        if (rig.device().desc.sink && keep) got.insert(got.end(), reinterpret_cast<unsigned char*>(l), reinterpret_cast<unsigned char*>(l + n));
                    }
                    for (auto& out : rig.device().outputs) {
                        if (out.signal == Signal::Audio) {
                            for (auto& ch : out.audio.ch) for (float v : ch) ok = ok && std::isfinite(v) && std::fabs(v) < 100.f;
                            if (keep) got.insert(got.end(), reinterpret_cast<unsigned char*>(&out.audio), reinterpret_cast<unsigned char*>(&out.audio + 1));
                        } else if (out.signal == Signal::Cv) {
                            for (float v : out.cv.v) ok = ok && std::isfinite(v) && std::fabs(v) <= 1.0001f;
                            if (keep) got.insert(got.end(), reinterpret_cast<unsigned char*>(&out.cv), reinterpret_cast<unsigned char*>(&out.cv + 1));
                        } else {
                            int before = 0;
                            for (int e = 0; e < out.events.size(); ++e) {
                                const auto& ev = out.events[e];
                                ok = ok && ev.offset >= before && ev.offset < 64;
                                before = ev.offset;
                                if (&out == &rig.device().outputs[0]) {
                                    if (ev.type == Event::NoteOn) ++balance[ev.number];
                                    if (ev.type == Event::NoteOff) negative = negative || --balance[ev.number] < 0;
                                }
                                if (keep) for (float v : {static_cast<float>(ev.type), static_cast<float>(ev.number), static_cast<float>(ev.offset), ev.value})
                                    got.insert(got.end(), reinterpret_cast<unsigned char*>(&v), reinterpret_cast<unsigned char*>(&v + 1));
                            }
                        }
                    }
                };
                for (int b = 0; b < 900; ++b) grid(true, s);
                if (!ok) std::printf("    %s variant %d: bad output\n", type.c_str(), variant), ++failures;
                if (s == 0) reference = got;
                else if (got != reference) std::printf("    %s variant %d: depends on buffer size\n", type.c_str(), variant), ++failures;
                if (s == 0 && (type.rfind("play.", 0) == 0 || type.rfind("seq.", 0) == 0 || type == "macro.key-zones")) {  // no stuck notes, ever
                    for (auto k : rig.keys) rig.h.rack().setParam(k, 0, 0.f);
                    if (type == "play.arp-engine") rig.h.rack().setParam(rig.id, 0, 0.f);
                    rig.h.engine->setPlaying(false);
                    for (int b = 0; b < 48000 * 135 / 64; ++b) grid(false, 0);
                    for (int k = 0; k < 128; ++k) if (balance[k] != 0 || negative) { std::printf("    %s variant %d: note %d left at %d\n", type.c_str(), variant, k, balance[k]); ++failures; break; }
                }
            }
        }
    }
    std::printf("    %zu devices, %.0f s\n", names.registry.types().size(), static_cast<double>(std::clock() - started) / CLOCKS_PER_SEC);
}

// The brief bans decorative controls: moving any control must change what comes out.
static void everyControlWorks() {
    Harness names;
    int controls = 0;
    for (const auto& type : names.registry.types()) {
        if (!only.empty() && type != only) continue;
        const auto count = names.registry.find(type)->params.size();
        for (std::size_t p = 0; p < count; ++p, ++controls) {
            if (type == "mix.studio64" && p >= 12 && p < 63 * 12) continue;
            bool matters = false;
            for (int attempt = 0; attempt < 30 && !matters; ++attempt) {  // some controls only act in certain modes
                Rig a(type), b(type);
                Rig* rigs[2] = {&a, &b};
                const auto& d = a.device().desc;
                for (int side = 0; side < 2; ++side) {
                    auto& rig = *rigs[side];
                    auto& r = rig.h.rack();
                    std::mt19937 rng(static_cast<unsigned>(attempt) * 131 + static_cast<unsigned>(p));
                    const auto ends = [](const std::string& n, const char* e) { const auto k = std::strlen(e); return n.size() > k && !n.compare(n.size() - k, std::string::npos, e); };
                    for (const auto& q : d.params) {
                        const float u = static_cast<float>(rng() % 1000) / 999.f;
                        if (attempt % 3) r.setParam(rig.id, q.id, q.min + u * (q.max - q.min));
                        if (attempt >= 12) for (const char* e : {"teps", " on", "ivision", "esolution"}) if (ends(q.name, e)) r.setParam(rig.id, q.id, q.max);  // reach late steps
                        if (attempt >= 20 && ends(q.name, "Mod 1 source")) r.setParam(rig.id, q.id, 1.f + static_cast<float>(attempt % 4));  // LFOs and envelopes need a target
                        if (attempt >= 20 && ends(q.name, "Mod 1 target")) r.setParam(rig.id, q.id, 1.f);
                        if (attempt >= 20 && ends(q.name, "Mod 1 amount")) r.setParam(rig.id, q.id, 1.f);
                        if (attempt >= 20 && ends(q.name, "sync")) r.setParam(rig.id, q.id, static_cast<float>(attempt / 4 % 2));
                        if (attempt >= 20 && (ends(q.name, "mute") || ends(q.name, "solo"))) r.setParam(rig.id, q.id, 0.f);
                    }
                    if (attempt >= 12 && !d.params[p].name.compare(0, 5, "Zone ") && d.sampleSlots == 8)  // hear this zone alone
                        for (int z = 0; z < 8; ++z) if (z != d.params[p].name[5] - '1') r.setSample(rig.id, z, nullptr);
                    r.setParam(rig.id, d.params[p].id, side ? d.params[p].max : d.params[p].min);
                    rig.h.engine->start();
                }
                const int blocks = attempt < 12 ? 700 + 400 * (attempt % 5) : 8000;
                for (int k = 0; k < blocks && !matters; ++k) {
                    float l[2][64], q[2][64];
                    for (int side = 0; side < 2; ++side) {
                        auto& rig = *rigs[side];
                        if (k == blocks / 2) for (auto key : rig.keys) rig.h.rack().setParam(key, 0, 0.f);  // let go
                        if (type == "inst.slicework" && k == 300 && p != 0) rig.h.rack().setParam(rig.id, 0, 6.f);  // change loops while playing
                        float* o[2] = {l[side], q[side]};
                        rig.h.engine->render(nullptr, o, 64);
                    }
                    matters = d.sink && std::memcmp(l[0], l[1], sizeof l[0]);
                    for (std::size_t o = 0; o < d.outputs.size() && !matters; ++o) {
                        const auto &x = a.device().outputs[o], &y = b.device().outputs[o];
                        if (x.signal == Signal::Audio) matters = std::memcmp(&x.audio, &y.audio, sizeof x.audio) != 0;
                        else if (x.signal == Signal::Cv) matters = std::memcmp(&x.cv, &y.cv, sizeof x.cv) != 0;
                        else {
                            matters = x.events.size() != y.events.size();
                            for (int e = 0; e < x.events.size() && !matters; ++e) {
                                const auto &u = x.events[e], &v = y.events[e];
                                matters = u.type != v.type || u.number != v.number || u.offset != v.offset || u.value != v.value;
                            }
                        }
                    }
                }
            }
            if (type == "util.recorder" && p < 3) continue;  // these change the take, not the sound: checked in consoleRacks
            if (!matters) std::printf("    %s: \"%s\" does nothing\n", type.c_str(), names.registry.find(type)->params[p].name.c_str()), ++failures;
        }
    }
    std::printf("    %d controls checked\n", controls);
}

// ---- Helpers -------------------------------------------------------------------
static double level(const std::vector<float>& x, std::size_t from, std::size_t to) {
    double s = 0;
    for (auto i = from; i < to; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(to - from));
}
static double toneLevel(const std::vector<float>& x, std::size_t from, std::size_t n, double hz) {  // amplitude at one frequency
    double a = 0, b = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * M_PI * static_cast<double>(i) / static_cast<double>(n)), p = 2 * M_PI * hz * static_cast<double>(i) / 48000.0;
        a += w * x[from + i] * std::cos(p), b += w * x[from + i] * std::sin(p);
    }
    return 4.0 * std::hypot(a, b) / static_cast<double>(n);
}
static double db(double r) { return 20.0 * std::log10(r); }

struct Chain {  // sine -> device -> output
    Harness h;
    DeviceId sine, fx, out;
    Chain(const char* type, float hz, float amp) {
        auto& r = h.rack();
        sine = r.add("test.sine"), fx = r.add(type), out = r.add("io.audio-out");
        r.setParam(sine, 0, hz), r.setParam(sine, 1, amp);
        r.connect(sine, 0, fx, 0), r.connect(fx, 0, out, 0);
    }
    void set(int id, float v) { h.rack().setParam(fx, id, v); }
    std::vector<float>& run(int n) { h.engine->start(); h.render(n); return h.L; }
};

static void compressorCurve() {
    for (float in : {-30.f, -18.f, -6.f, 0.f}) {
        Chain c("dyn.clamp", 1000.f, dsp::dbToGain(in));
        c.set(0, -20.f), c.set(1, 4.f), c.set(4, 0.1f), c.set(2, 0.1f), c.set(3, 500.f);
        const auto& x = c.run(96000);
        const double out = db(toneLevel(x, 48000, 48000, 1000.0)), want = in > -20.f ? -20.0 + (in + 20.0) / 4.0 : in;
        CHECK(std::fabs(out - want) < 0.3);
    }
}

static void limiterCeiling() {
    Harness h;
    addSources(h.registry);
    auto& r = h.rack();
    const auto n = r.add("t.noise"), lim = r.add("dyn.peakguard"), out = r.add("io.audio-out");
    r.connect(n, 0, lim, 0), r.connect(lim, 0, out, 0);
    r.setParam(lim, 0, 18.f), r.setParam(lim, 1, -1.f);
    h.engine->start();
    h.render(192000);
    float peak = 0.f;
    for (float v : h.L) peak = std::max(peak, std::fabs(v));
    CHECK(peak <= dsp::dbToGain(-1.f) + 1e-6f && peak > 0.7f);
    CHECK(h.engine->latency() == 198);
    Chain quiet("dyn.peakguard", 500.f, 0.25f);  // below the ceiling: untouched, only delayed
    const auto x = quiet.run(48000);
    CHECK(std::fabs(db(toneLevel(x, 24000, 24000, 500.0) / 0.25)) < 0.01);
}

static void neutralSettingsAreTransparent() {
    struct Case { const char* type; std::vector<std::pair<int, float>> set; int delay; };
    for (const auto& k : std::vector<Case>{{"fx.eq", {}, 0}, {"fx.imager", {}, 0}, {"fx.distortion", {{5, 0.f}}, 16}, {"fx.patina", {{1, 0.f}}, 384}, {"fx.space-verb", {{10, 0.f}}, 0},
                                           {"fx.delay-matrix", {{12, 0.f}}, 0}, {"dyn.clamp", {{0, 0.f}, {4, 0.1f}}, 0}, {"mod.curve", {{2, 0.f}}, 0}, {"util.analyser", {}, 0}, {"util.recorder", {}, 0}, {"mix.studio64", {}, 0}}) {
        Harness h;
        addSources(h.registry);
        auto& r = h.rack();
        const auto n = r.add("t.noise"), fx = r.add(k.type), out = r.add("io.audio-out");
        for (auto& p : k.set) r.setParam(fx, p.first, p.second);
        r.connect(n, 0, fx, 0), r.connect(fx, 0, out, 0);
        Harness p;
        addSources(p.registry);
        const auto n2 = p.rack().add("t.noise"), o2 = p.rack().add("io.audio-out");
        p.rack().connect(n2, 0, o2, 0);
        h.engine->start(), p.engine->start(), h.render(24000), p.render(24000);
        float d = 0.f;
        for (std::size_t i = static_cast<std::size_t>(k.delay); i < 24000; ++i) d = std::max(d, std::fabs(h.R[i] - p.R[i - static_cast<std::size_t>(k.delay)]));
        if (d > 2e-5f) std::printf("    %s differs by %g\n", k.type, static_cast<double>(d));
        CHECK(d <= 2e-5f && h.engine->latency() == k.delay);
    }
}

static void equaliserGains() {
    const auto gain = [](float hz, int param, float g, int fparam, float f) {
        Chain c("fx.eq", hz, 0.1f);
        c.set(param, g), c.set(fparam, f);
        return db(toneLevel(c.run(96000), 48000, 48000, static_cast<double>(hz)) / 0.1);
    };
    CHECK(std::fabs(gain(400.f, 4, 9.f, 3, 400.f) - 9.0) < 0.2);
    CHECK(std::fabs(gain(2500.f, 7, -12.f, 6, 2500.f) + 12.0) < 0.2);
    CHECK(std::fabs(gain(30.f, 2, 6.f, 1, 300.f) - 6.0) < 0.3);
    CHECK(std::fabs(gain(15000.f, 10, 6.f, 9, 2000.f) - 6.0) < 0.3);
    CHECK(gain(50.f, 0, 400.f, 0, 400.f) < -30.0);
}

static void distortionAlgorithms() {
    // Every algorithm sounds different; the smooth ones keep aliasing low.
    std::vector<std::vector<float>> all;
    for (int a = 0; a < 10; ++a) {
        Chain c("fx.distortion", 220.f, 0.5f);
        c.set(0, static_cast<float>(a)), c.set(1, 6.f), c.set(2, 0.5f);
        all.push_back(c.run(24000));
        CHECK(level(all.back(), 12000, 24000) > 0.05);
    }
    for (std::size_t a = 0; a < 10; ++a)
        for (std::size_t b = 0; b < a; ++b) {
            double d = 0;
            for (std::size_t i = 12000; i < 24000; ++i) d = std::max<double>(d, std::fabs(all[a][i] - all[b][i]));
            if (d <= 0.02) std::printf("    algorithms %zu and %zu differ by only %.3f\n", b, a, d);
            CHECK(d > 0.02);
        }
    Chain c("fx.distortion", 5000.f, 0.5f);  // harmonics at 15k; 25k, 35k... would fold to 23k, 13k
    c.set(0, 0.f), c.set(1, 12.f), c.set(3, 18000.f), c.set(4, 0.f);
    const auto x = c.run(96000);
    const double alias = db(toneLevel(x, 48000, 48000, 13000.0) / toneLevel(x, 48000, 48000, 5000.0));
    std::printf("    aliasing from a 5 kHz tone, 12 dB drive: %.0f dB\n", alias);
    CHECK(alias < -60.0);
}

static void reverbDecayTime() {
    for (float want : {1.f, 3.f}) {
        Harness h;
        auto& r = h.rack();
        const auto in = r.add("io.audio-in"), v = r.add("fx.space-verb"), out = r.add("io.audio-out");
        r.connect(in, 0, v, 0), r.connect(v, 0, out, 0);
        r.setParam(v, 2, want), r.setParam(v, 3, 0.f), r.setParam(v, 5, 0.f), r.setParam(v, 10, 1.f);
        h.engine->start();
        const int n = static_cast<int>(48000 * want);
        std::vector<float> x(static_cast<std::size_t>(n), 0.f), l(x), rr(x);
        dsp::Noise noise;
        dsp::Svf band;
        for (int i = 0; i < 480; ++i) band.tick(noise.next(), dsp::Svf::warp(800.f, 48000.0), 1.f), x[static_cast<std::size_t>(i)] = band.bp;
        const float* i2[2] = {x.data(), x.data()};
        float* o[2] = {l.data(), rr.data()};
        h.engine->render(i2, o, n);
        const auto a = static_cast<std::size_t>(0.2 * n), b = static_cast<std::size_t>(0.7 * n), w = static_cast<std::size_t>(0.1 * n);
        const double slope = db(level(l, b, b + w) / level(l, a, a + w)) / 0.5;  // dB over the set decay time
        std::printf("    decay set to %.0f s: measured %.2f s\n", static_cast<double>(want), static_cast<double>(want) * -60.0 / slope);
        CHECK(std::fabs(-60.0 / slope - 1.0) < 0.12);
    }
}

static void echoTiming() {
    Harness h;
    auto& r = h.rack();
    const auto in = r.add("io.audio-in"), e = r.add("fx.delay-matrix"), out = r.add("io.audio-out");
    r.connect(in, 0, e, 0), r.connect(e, 0, out, 0);
    r.setParam(e, 2, 8.f), r.setParam(e, 7, 0.f), r.setParam(e, 12, 1.f), r.setParam(e, 3, 0.5f), r.setParam(e, 4, 20.f), r.setParam(e, 5, 18000.f), r.setParam(e, 6, 0.f);
    h.engine->start();  // an eighth at 120 BPM = 12000 samples
    std::vector<float> x(48000, 0.f), l(x), rr(x);
    x[0] = 0.5f;
    const float* i2[2] = {x.data(), x.data()};
    float* o[2] = {l.data(), rr.data()};
    h.engine->render(i2, o, 48000);
    for (int k = 1; k <= 3; ++k) {
        const auto from = l.begin() + 12000 * k - 200;
        const auto at = std::max_element(from, from + 400, [](float a, float b) { return std::fabs(a) < std::fabs(b); }) - l.begin();
        CHECK(std::labs(at - 12000 * k) <= 2 * k);
    }
}

static void bassTuning() {
    Harness h;
    auto& r = h.rack();
    const auto m = r.add("io.midi-in"), b = r.add("inst.lowline"), out = r.add("io.audio-out");
    r.connect(m, 0, b, 0), r.connect(b, 0, out, 0);
    r.setParam(b, 2, 0.f), r.setParam(b, 5, 0.f), r.setParam(b, 4, 120.f), r.setParam(b, 6, 0.f);
    h.engine->start();
    h.engine->sendMidi({0x90, 45, 100});
    h.render(24000), h.clear(), h.render(480000);
    double first = -1, last = 0;
    int n = -1;
    for (std::size_t i = 1; i < h.L.size(); ++i)
        if (h.L[i - 1] < 0.f && h.L[i] >= 0.f) {
            last = static_cast<double>(i - 1) + h.L[i - 1] / (h.L[i - 1] - h.L[i]);
            if (first < 0) first = last;
            ++n;
        }
    CHECK(std::fabs(1200.0 * std::log2(n * 48000.0 / (last - first) / 110.0)) < 0.2);
}

static void drumModelsAndChoke() {
    std::vector<std::vector<float>> all;
    for (int model = 0; model < 10; ++model) {
        Harness h;
        auto& r = h.rack();
        const auto m = r.add("io.midi-in"), d = r.add("inst.impact16"), out = r.add("io.audio-out");
        r.connect(m, 0, d, 0), r.connect(d, 0, out, 0);
        r.setParam(d, 100, static_cast<float>(model));
        h.engine->start();
        h.engine->sendMidi({0x99, 36, 127});
        h.render(340000);
        CHECK(level(h.L, 0, 4800) > 0.005);
        CHECK(h.L.back() == 0.f);  // voices end
        for (const auto& o : all) CHECK(!std::equal(h.L.begin(), h.L.begin() + 4800, o.begin()));
        all.push_back(h.L);
    }
    Harness h;
    auto& r = h.rack();
    const auto m = r.add("io.midi-in"), d = r.add("inst.impact16"), out = r.add("io.audio-out");
    r.connect(m, 0, d, 0), r.connect(d, 0, out, 0);
    r.setParam(d, 142, 1.f), r.setParam(d, 134, 0.f);  // long open hat; silent closed hat in the same group
    h.engine->start();
    h.engine->sendMidi({0x99, 40, 127}), h.render(9600);
    const double ringing = level(h.L, 4800, 9600);
    h.engine->sendMidi({0x99, 39, 127}), h.clear(), h.render(9600);
    CHECK(ringing > 0.01 && level(h.L, 4800, 9600) < 1e-5);
}

struct Heard { std::int64_t at; Event e; };
static std::vector<Heard> listen(Harness& h, DeviceId id, int out, int grids) {
    std::vector<Heard> v;
    float l[64], r[64];
    float* o[2] = {l, r};
    static std::int64_t zero = 0;
    for (int g = 0; g < grids; ++g) {
        h.engine->render(nullptr, o, 64);
        const auto& ev = h.rack().find(id)->outputs[static_cast<std::size_t>(out)].events;
        for (int k = 0; k < ev.size(); ++k) v.push_back({zero + g * 64 + ev[k].offset, ev[k]});
    }
    return v;
}
static std::vector<int> notesOn(const std::vector<Heard>& v) {
    std::vector<int> n;
    for (const auto& x : v) if (x.e.type == Event::NoteOn) n.push_back(x.e.number);
    return n;
}

static void players() {
    {
        Harness h;
        const auto m = h.rack().add("io.midi-in"), p = h.rack().add("play.scale-chords");
        h.rack().connect(m, 0, p, 0), h.engine->start();
        h.engine->sendMidi({0x90, 62, 100});
        CHECK((notesOn(listen(h, p, 0, 1)) == std::vector<int>{62, 65, 69}));          // D in C major: D minor
        h.engine->sendMidi({0x80, 62, 0}), listen(h, p, 0, 1);
        h.engine->sendMidi({0x90, 61, 100});
        CHECK((notesOn(listen(h, p, 0, 1)) == std::vector<int>{60, 64, 67}));          // C sharp snaps to C
        h.engine->sendMidi({0x80, 61, 0}), listen(h, p, 0, 1);
        h.rack().setParam(p, 5, 1.f), h.engine->sendMidi({0x90, 61, 100});
        CHECK(notesOn(listen(h, p, 0, 1)).empty());
    }
    {
        Harness h;
        const auto m = h.rack().add("io.midi-in"), p = h.rack().add("play.note-echo");
        h.rack().connect(m, 0, p, 0), h.rack().setParam(p, 0, 3.f), h.rack().setParam(p, 1, 11.f), h.rack().setParam(p, 2, 12.f), h.rack().setParam(p, 3, 0.5f), h.engine->start();
        h.engine->sendMidi({0x90, 48, 127});
        const auto v = listen(h, p, 0, 400);
        CHECK((notesOn(v) == std::vector<int>{48, 60, 72, 84}));
        CHECK(v.size() == 4 && v[1].at == 6000 && v[3].at == 18000 && std::fabs(v[2].e.value - 0.25f) < 1e-6f);
    }
    {
        Harness h;
        const auto m = h.rack().add("io.midi-in"), p = h.rack().add("play.arp-engine");
        h.rack().connect(m, 0, p, 0), h.rack().setParam(p, 200, 1.f), h.rack().setParam(p, 201, 1.f), h.rack().setParam(p, 203, 10.f), h.engine->start();
        for (int n : {60, 64, 67}) h.engine->sendMidi({0x90, static_cast<std::uint8_t>(n), 100});
        const auto a = listen(h, p, 1, 750);  // one second: 8 sixteenths against 6 triplet eighths
        CHECK((notesOn(a) == std::vector<int>{60, 64, 67, 60, 64, 67, 60, 64}));
        Harness g;
        const auto m2 = g.rack().add("io.midi-in"), q = g.rack().add("play.arp-engine");
        g.rack().connect(m2, 0, q, 0), g.rack().setParam(q, 200, 1.f), g.rack().setParam(q, 201, 1.f), g.rack().setParam(q, 203, 10.f), g.engine->start();
        for (int n : {60, 64, 67}) g.engine->sendMidi({0x90, static_cast<std::uint8_t>(n), 100});
        CHECK((notesOn(listen(g, q, 2, 750)) == std::vector<int>{67, 64, 60, 67, 64, 60}));
    }
    std::size_t before = 0;
    for (float d : {0.1f, 0.4f, 0.7f, 1.f}) {
        Harness h;
        const auto p = h.rack().add("play.drift");
        for (int k = 4; k < 8; ++k) h.rack().setParam(p, k, d);
        h.engine->setPlaying(true), h.engine->start();
        const auto n = notesOn(listen(h, p, 0, 1500)).size();
        CHECK(n > before);  // density adds hits
        before = n;
    }
}

// ---- Synthesizers ----------------------------------------------------------------
static double exactPitch(const std::vector<float>& x, std::size_t from, double guess) {  // from the phase advance between two windows
    const std::size_t n = 24000, hop = 4800;
    const auto phase = [&](std::size_t at) {
        double a = 0, b = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const double w = 0.5 - 0.5 * std::cos(2 * M_PI * static_cast<double>(i) / static_cast<double>(n)), p = 2 * M_PI * guess * static_cast<double>(at + i) / 48000.0;
            a += w * x[at + i] * std::cos(p), b -= w * x[at + i] * std::sin(p);
        }
        return std::atan2(b, a);
    };
    double d = phase(from + hop) - phase(from);
    d -= 2 * M_PI * std::round(d / (2 * M_PI));
    return guess + d / (2 * M_PI) * 48000.0 / static_cast<double>(hop);
}

struct Played {  // one device played from the keyboard
    Harness h;
    DeviceId midi, id, out;
    explicit Played(const char* type) {
        auto& r = h.rack();
        midi = r.add("io.midi-in"), id = r.add(type), out = r.add("io.audio-out");
        r.connect(midi, 0, id, 0), r.connect(id, 0, out, 0);
    }
    void set(int k, float v) { h.rack().setParam(id, k, v); }
    std::vector<float>& note(int n, int frames) { h.engine->start(), h.engine->sendMidi({0x90, static_cast<std::uint8_t>(n), 100}), h.render(frames); return h.L; }
};

static void synthTuning() {
    struct Case { const char* name; const char* type; std::vector<std::pair<int, float>> set; double cents; };
    const std::vector<Case> cases = {{"VORTEX-VA", "inst.vortex", {{12, 0.f}, {104, 0.f}}, 0.5}, {"SPECTRA", "inst.spectra", {{0, 0.f}, {1, 0.7f}, {5, 1.f}, {16, 0.f}, {104, 0.f}}, 0.5}, {"TESSERA", "inst.tessera", {{0, 0.f}, {2, 0.f}, {6, 0.f}, {14, 0.f}, {104, 0.f}}, 0.5},
        {"HEXAFM", "inst.hexafm", {{0, 1.f}, {20, 0.2f}}, 0.5}, {"RESONATOR string", "inst.resonator", {{4, 12.f}, {5, 0.2f}, {9, 0.f}}, 1.5}, {"RESONATOR stiff string", "inst.resonator", {{4, 12.f}, {5, 0.1f}, {7, 0.5f}, {9, 0.f}}, 3.0},
        {"RESONATOR pipe", "inst.resonator", {{0, 1.f}, {1, 1.f}, {4, 12.f}, {5, 0.2f}, {9, 0.f}}, 1.5}, {"RESONATOR bar", "inst.resonator", {{0, 2.f}, {1, 1.f}, {4, 12.f}, {9, 0.f}}, 0.5}};
    for (const auto& k : cases)
        for (int note : {45, 57, 69, 81}) {
            Played v(k.type);
            for (auto& s : k.set) v.set(s.first, s.second);
            const double want = 440.0 * std::exp2((note - 69) / 12.0), off = 1200.0 * std::log2(exactPitch(v.note(note, 60000), 20000, want) / want);
            if (std::fabs(off) > k.cents) std::printf("    %s note %d is %.2f cents out\n", k.name, note, off);
            CHECK(std::fabs(off) <= k.cents);
        }
}

static void synthAliasing() {
    // Energy that is not on a harmonic of a high note, relative to the whole.
    const auto measure = [](Played& v, int note) {
        const auto& x = v.note(note, 24000 + 65536);
        std::vector<float> re(65536), im(65536, 0.f);
        for (std::size_t i = 0; i < re.size(); ++i) { const double t = 2 * M_PI * static_cast<double>(i) / 65536; re[i] = x[20000 + i] * static_cast<float>(0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2 * t) - 0.01168 * std::cos(3 * t)); }
        dsp::fft(re.data(), im.data(), 65536, false);
        const double f0 = 440.0 * std::exp2((note - 69) / 12.0) / 48000.0 * 65536;
        double on = 0, off = 0;
        for (int b = 40; b < 32768; ++b) {
            const double e = static_cast<double>(re[static_cast<std::size_t>(b)]) * re[static_cast<std::size_t>(b)] + static_cast<double>(im[static_cast<std::size_t>(b)]) * im[static_cast<std::size_t>(b)], h = b / f0;
            (std::fabs(h - std::round(h)) * f0 < 8 && h > 0.5 ? on : off) += e;
        }
        return 10 * std::log10(off / on);
    };
    struct Case { const char* name; const char* type; std::vector<std::pair<int, float>> set; double limit; };
    for (const auto& k : std::vector<Case>{{"VORTEX-VA saw", "inst.vortex", {{12, 0.f}, {101, 18000.f}, {104, 0.f}}, -35}, {"VORTEX-VA pulse", "inst.vortex", {{0, 1.f}, {12, 0.f}, {101, 18000.f}, {104, 0.f}}, -35},
             {"VORTEX-VA sync", "inst.vortex", {{12, 0.f}, {15, 1.f}, {11, 0.f}, {3, 7.f}, {101, 18000.f}, {104, 0.f}}, -30}, {"SPECTRA", "inst.spectra", {{0, 0.f}, {1, 0.66f}, {5, 1.f}, {16, 0.f}, {101, 18000.f}, {104, 0.f}}, -60}}) {
        Played v(k.type);
        for (auto& s : k.set) v.set(s.first, s.second);
        const double a = measure(v, 93);
        std::printf("    %s at 1760 Hz: aliasing %.0f dB\n", k.name, a);
        CHECK(a < k.limit);
    }
}

static void voiceStealingIsClean() {
    for (const char* type : {"inst.vortex", "inst.spectra", "inst.hexafm"}) {
        Played v(type);
        if (!std::strcmp(type, "inst.hexafm")) v.set(20, 0.f), v.set(5, 20.f); else v.set(101, 300.f), v.set(104, 0.f), v.set(107, 20.f), v.set(0, 3.f), v.set(16, 0.f), v.set(12, 0.f);
        v.h.engine->start();
        for (int k = 0; k < 60; ++k) v.h.engine->sendMidi({0x90, static_cast<std::uint8_t>(40 + k * 7 % 30), 100}), v.h.render(1500);
        CHECK(roughness(v.h.L) < 0.02f && level(v.h.L, 20000, 80000) > 0.02);
    }
}

static void sketchpadSounds() {
    for (int s = 0; s < 16; ++s) {
        Played v("inst.sketchpad");
        v.set(0, static_cast<float>(s));
        const auto& x = v.note(s == 15 ? 36 : 57, 96000);
        const double loud = level(x, 2000, 24000);
        float peak = 0.f;
        for (float q : x) peak = std::max(peak, std::fabs(q));
        std::printf("    sound %2d: level %.0f dB, peak %.2f\n", s + 1, db(loud), static_cast<double>(peak));
        CHECK(loud > 0.015 && peak < 1.5f);
    }
}

// ---- Samples ------------------------------------------------------------------------
static std::shared_ptr<const Sample> toneSample(double hz, double seconds, double rate) {
    std::vector<float> x(static_cast<std::size_t>(seconds * rate));
    for (std::size_t i = 0; i < x.size(); ++i) x[i] = 0.5f * static_cast<float>(std::sin(2 * M_PI * hz * static_cast<double>(i) / rate));
    return Sample::create("Tone", rate, x, x);
}

static void samples() {
    CHECK(testLoop()->slices.size() == 16);
    bool placed = testLoop()->slices.size() == 16;
    for (std::size_t k = 0; placed && k < 16; ++k) placed = std::abs(testLoop()->slices[k] - static_cast<int>(k) * 88200 / 16) < 200;
    CHECK(placed);
    const auto wav = testLoop()->toWav();
    const auto back = Sample::parseWav(wav.data(), wav.size(), "x");
    CHECK(back && back->frames == testLoop()->frames && back->level[0][1] == testLoop()->level[0][1]);
    for (std::size_t cut : {0u, 11u, 30u, 44u, 60u}) (void)Sample::parseWav(wav.data(), cut, "x");  // damaged files must not crash
    std::mt19937 rng(4);
    for (int k = 0; k < 3000; ++k) { auto bad = std::vector<std::uint8_t>(wav.begin(), wav.begin() + 200); for (int j = 0; j < 6; ++j) bad[rng() % 60] = static_cast<std::uint8_t>(rng()); (void)Sample::parseWav(bad.data(), bad.size(), "x"); }

    for (int note : {48, 60, 72, 84}) {
        Played v("inst.samplecore");
        v.h.rack().setSample(v.id, 0, toneSample(220.0, 6, 44100.0));
        const double want = 220.0 * std::exp2((note - 60) / 12.0);
        CHECK(std::fabs(1200 * std::log2(exactPitch(v.note(note, 48000), 8000, want) / want)) < 0.5);
    }
    for (float speed : {0.5f, 1.f, 2.f}) {  // stretched: same pitch, different length
        Played v("inst.samplecore");
        v.h.rack().setSample(v.id, 0, toneSample(220.0, 2, 48000.0));
        v.set(6, 1.f), v.set(7, speed);
        auto& x = v.note(60, 240000);
        std::size_t end = 0;
        for (std::size_t i = 0; i < x.size(); ++i) if (std::fabs(x[i]) > 0.02f) end = i;
        CHECK(std::fabs(static_cast<double>(end) / 48000.0 - 2.0 / static_cast<double>(speed)) < 0.12);
        const double p = exactPitch(x, 6000, 220.0);
        if (std::fabs(1200 * std::log2(p / 220.0)) > 8) std::printf("    stretch %.1f: %.1f cents\n", static_cast<double>(speed), 1200 * std::log2(p / 220.0));
        CHECK(std::fabs(1200 * std::log2(p / 220.0)) <= 8);
        CHECK(level(x, 6000, 40000) > 0.7 * 0.5 / std::sqrt(2.0) * 0.4);
    }
    {  // swapping samples hundreds of times while playing frees the old ones
        Played v("inst.samplecore");
        std::vector<std::weak_ptr<const Sample>> all;
        v.h.engine->start();
        for (int k = 0; k < 300; ++k) {
            auto s = toneSample(200.0 + k, 0.2, 48000.0);
            all.push_back(s);
            v.h.rack().setSample(v.id, 0, s), v.h.engine->sendMidi({0x90, static_cast<std::uint8_t>(50 + k % 20), 100}), v.h.render(480);
        }
        std::size_t alive = 0;
        for (auto& w : all) alive += !w.expired();
        std::printf("    300 live sample changes: %zu still in memory\n", alive);
        CHECK(alive < 40);
    }
}

static void loopFollowsTempo() {
    for (double bpm : {90.0, 120.0, 171.0}) {
        Harness h;
        auto& r = h.rack();
        const auto s = r.add("inst.slicework");
        r.setSample(s, 0, testLoop()), r.setParam(s, 2, 4.f);  // 16 slices over 4 beats
        h.engine->setTempo(bpm), h.engine->setPlaying(true), h.engine->start();
        const auto v = listen(h, s, 1, 3000);
        std::vector<std::int64_t> on;
        for (auto& x : v) if (x.e.type == Event::GateOn) on.push_back(x.at);
        bool ok = on.size() > 10;
        const double step = 48000 * 60 / bpm / 4;
        for (std::size_t k = 0; k < on.size(); ++k) ok = ok && std::fabs(static_cast<double>(on[k]) - static_cast<double>(k) * step) < 0.012 * step + 20;  // detection sits a hair early
        CHECK(ok);
    }
}

// ---- Rack level -----------------------------------------------------------------------
static void sequencers() {
    Harness h;
    auto& r = h.rack();
    const auto s = r.add("seq.pulse-matrix");
    const auto put = [&](int pattern, int step, float note, float vel, float tie = 0.f) { const int at = (pattern * 32 + step) * 4; r.setData(s, at, note), r.setData(s, at + 1, vel), r.setData(s, at + 2, tie); };
    r.setParam(s, 2, 4.f);
    put(0, 0, 60, 1.f), put(0, 1, 62, 1.f, 1.f), put(0, 2, 62, 1.f), put(0, 3, 0, 0.f), put(1, 0, 72, 1.f);
    r.setData(s, 4096, 0.f), r.setData(s, 4097, 1.f), r.setParam(s, 6, 2.f);  // chain patterns 1 and 2
    h.engine->setPlaying(true), h.engine->start();
    const auto v = listen(h, s, 0, 750);  // eight sixteenths
    CHECK((notesOn(v) == std::vector<int>{60, 62, 72}));
    bool tied = false;
    for (std::size_t k = 1; k < v.size(); ++k) if (v[k].e.type == Event::NoteOff && v[k].e.number == 62) tied = std::llabs(v[k].at - (6000 + 6000 + 3000)) <= 1;
    CHECK(tied);
    Harness g;
    const auto f = g.rack().add("seq.step-forge");
    g.rack().setParam(f, 0, 4.f), g.rack().setData(f, 0, 50.f), g.rack().setData(f, 1, 1.f), g.rack().setData(f, 3, 2.f);      // a triple ratchet
    g.rack().setData(f, 5, 52.f), g.rack().setData(f, 6, 1.f), g.rack().setData(f, 7, -1.f);                                    // never plays
    g.engine->setPlaying(true), g.engine->start();
    const auto w = listen(g, f, 0, 370);
    CHECK((notesOn(w) == std::vector<int>{50, 50, 50}));
    CHECK(w.size() == 6 && w[2].at == 2000 && w[4].at == 4000);
}

static void macros() {
    Harness h;
    auto& r = h.rack();
    const auto n = r.add("macro.nexus"), s = r.add("test.sine"), out = r.add("io.audio-out"), eq = r.add("fx.eq");
    r.connect(s, 0, out, 0);
    CHECK(r.addMacro(n, 0, s, 1, 1.f, 0.f) && r.addMacro(n, 0, eq, 1, 0.f, 1.f));  // one knob, two targets, one of them inverted
    CHECK(!r.addMacro(n, 0, n, 1, 0.f, 1.f) && !r.addMacro(n, 0, s, 99, 0.f, 1.f) && !r.addMacro(s, 0, eq, 1, 0.f, 1.f));
    r.setParam(n, 0, 0.25f);
    h.engine->start(), h.render(4800);
    CHECK(std::fabs(r.param(s, 1) - 0.75f) < 1e-5f && std::fabs(r.param(eq, 1) - 30.f * std::pow(500.f / 30.f, 0.25f)) < 0.01f);
    r.setParam(s, 1, 0.1f), h.render(4800);
    CHECK(std::fabs(r.param(s, 1) - 0.1f) < 1e-6f);  // a still knob does not fight the hand
    r.setParam(n, 0, 1.f), h.render(4800);
    CHECK(r.param(s, 1) == 0.f);
}

static void projects() {
    const auto build = [](Harness& h) {
        buildDemo(h.rack());
        auto& r = h.rack();
        const auto d = r.add("inst.impact16"), m = r.add("mix.studio8"), n = r.add("macro.nexus"), pm = r.add("seq.pulse-matrix");
        r.setSample(d, 3, testLoop()), r.setParam(d, 130, 10.f), r.setData(pm, 0, 39.f), r.setData(pm, 1, 0.9f);
        r.disconnect(r.cables().back().id);
        r.connect(pm, 0, d, 0), r.connect(4, 0, m, 0), r.connect(d, 0, m, 1), r.connect(m, 0, 5, 0);
        r.addMacro(n, 1, 2, 0, 0.2f, 0.9f), r.setParam(n, 1, 0.4f), r.find(d)->label = "Kit \"A\" \n\xC3\xA9";
        h.engine->setPlaying(true);
    };
    Harness a, b;
    build(a);
    const std::string dir = "/tmp/vektur-test-project";
    std::string error;
    std::vector<std::string> notes;
    CHECK(saveProject(dir, a.rack().snapshot(), error));
    RackState s;
    CHECK(loadProject(dir, s, notes, error) && notes.empty());
    CHECK(b.rack().restore(s).empty());
    b.engine->setPlaying(true);
    a.engine->start(), b.engine->start(), a.render(96000), b.render(96000);
    CHECK(level(a.L, 0, 96000) > 0.01 && a.L == b.L && a.R == b.R);  // the reloaded project sounds identical, to the bit
    CHECK(b.rack().find(6)->label == "Kit \"A\" \n\xC3\xA9" && b.rack().cables().size() == a.rack().cables().size() && b.rack().macros().size() == 1);

    RackState t;
    CHECK(!readProject("{\"format\":\"vektur-project\",\"version\":99}", nullptr, t, notes, error) && error.find("newer") != std::string::npos);
    CHECK(!readProject("not json", nullptr, t, notes, error));
    const auto text = writeProject(a.rack().snapshot()).json;
    std::mt19937 rng(9);
    for (int k = 0; k < 4000; ++k) {  // damaged files are refused or repaired, never a crash
        auto bad = text;
        for (int j = 0; j < 4; ++j) bad[rng() % bad.size()] = static_cast<char>(rng() % 128);
        if (k % 3 == 0) bad.resize(rng() % bad.size());
        RackState u;
        std::vector<std::string> m;
        if (readProject(bad, nullptr, u, m, error)) { Harness q; q.rack().restore(u); q.engine->start(); }
    }
    notes.clear();
    CHECK(readProject(text, nullptr, t, notes, error) && notes.size() == 1 && notes[0].find("Missing sample") == 0);

    // Undo while playing: devices that stay keep sounding, with no click.
    Harness h;
    auto& r = h.rack();
    const auto sine = r.add("test.sine"), g = r.add("util.gain"), out = r.add("io.audio-out");
    r.setParam(sine, 0, 110.f), r.connect(sine, 0, g, 0), r.connect(g, 0, out, 0);
    h.engine->start(), h.render(9600);
    const auto before = r.snapshot();
    r.remove(g), h.engine->commit(), h.render(4800);
    CHECK(h.L.back() == 0.f);
    r.restore(before), h.engine->commit(), h.render(9600);
    CHECK(level(h.L, h.L.size() - 4800, h.L.size()) > 0.3 && roughness(h.L) < 0.003f);
    std::vector<DeviceId> added;
    CHECK(r.merge(before, &added).size() <= 1 && added.size() == 2 && r.devices().size() == 5);  // the output is shared
}

static void spaceDevices() {
    {   // An impulse response of one click returns the input, one partition later.
        Harness h;
        addSources(h.registry);
        auto& r = h.rack();
        const auto n = r.add("t.noise"), c = r.add("fx.chamber"), out = r.add("io.audio-out");
        std::vector<float> click(64, 0.f);
        click[0] = 1.f;
        r.setSample(c, 0, Sample::create("Click", 48000.0, click, click));
        r.setParam(c, 0, 6.f), r.setParam(c, 4, 1.f), r.setParam(c, 2, 20.f), r.setParam(c, 3, 20000.f);
        r.connect(n, 0, c, 0), r.connect(c, 0, out, 0), h.engine->start(), h.render(24000);
        const double got = level(h.L, 2000, 10000), want = 0.7 * 0.7 / std::sqrt(3.0);
        CHECK(std::fabs(db(got / want)) < 1.5);
    }
    {   // Bands of TRIBAND add up flat when nothing is being reduced.
        for (float hz : {60.f, 180.f, 700.f, 3000.f, 9000.f}) {
            Chain c("dyn.triband", hz, 0.2f);
            for (int b = 0; b < 3; ++b) c.set(10 + 10 * b, 0.f);
            CHECK(std::fabs(db(toneLevel(c.run(48000), 24000, 24000, static_cast<double>(hz)) / 0.2)) < 0.1);
        }
    }
    {
        Chain quiet("dyn.sluice", 500.f, 0.005f), loud("dyn.sluice", 500.f, 0.2f);
        CHECK(level(quiet.run(24000), 12000, 24000) < 1e-6 && level(loud.run(24000), 12000, 24000) > 0.14);
    }
    {   // STUDIO-8: unity, solo, and a send that returns without becoming a loop
        Harness h;
        auto& r = h.rack();
        const auto a = r.add("test.sine"), b = r.add("test.sine"), m = r.add("mix.studio8"), d = r.add("fx.delay"), out = r.add("io.audio-out");
        r.setParam(b, 0, 1000.f), r.connect(a, 0, m, 0), r.connect(b, 0, m, 1), r.connect(m, 1, d, 0), r.connect(d, 0, m, 8), r.connect(m, 0, out, 0);
        h.engine->start(), h.render(24000);
        CHECK(h.engine->feedbackCables().empty());
        CHECK(std::fabs(db(toneLevel(h.L, 12000, 12000, 1000.0) / 0.5)) < 0.05);
        r.setParam(m, 3, 1.f), h.clear(), h.render(24000);
        CHECK(toneLevel(h.L, 12000, 12000, 1000.0) < 1e-4 && toneLevel(h.L, 12000, 12000, 440.0) > 0.45);
    }
    {   // VOXMESH: the carrier is heard only while the voice speaks
        Harness h;
        auto& r = h.rack();
        const auto seq = r.add("seq.step16"), kit = r.add("inst.impact16"), saw = r.add("test.sine"), v = r.add("fx.voxmesh"), out = r.add("io.audio-out");
        r.setParam(seq, 200, 1.f), r.setParam(kit, 100, 1.f), r.setParam(saw, 0, 330.f), r.setParam(v, 5, 0.f);
        r.connect(seq, 1, kit, 1), r.connect(kit, 0, v, 0), r.connect(saw, 0, v, 1), r.connect(v, 0, out, 0);
        h.engine->setPlaying(true), h.engine->start(), h.render(90000);
        CHECK(toneLevel(h.L, 500, 4000, 330.0) > 0.02 && toneLevel(h.L, 60000, 20000, 330.0) < 0.001);
    }
}

// ---- Console racks, switches, containers and presets ------------------------------------
static void consoleRacks() {
    {   // STUDIO-64: channel 64 through bus 2 with an insert, and solo
        Harness h;
        auto& r = h.rack();
        const auto a = r.add("test.sine"), b = r.add("test.sine"), m = r.add("mix.studio64"), g = r.add("util.gain"), out = r.add("io.audio-out");
        r.setParam(a, 0, 1000.f), r.setParam(b, 0, 300.f), r.setParam(m, 63 * 20 + 6, 2.f), r.setParam(g, 0, 0.5f);
        r.connect(a, 0, m, 63), r.connect(b, 0, m, 0), r.connect(m, 4, g, 0), r.connect(g, 0, m, 67), r.connect(m, 0, out, 0);
        h.engine->start(), h.render(24000);
        CHECK(h.engine->feedbackCables().empty());
        CHECK(std::fabs(toneLevel(h.L, 12000, 12000, 1000.0) - 0.25) < 0.003 && std::fabs(toneLevel(h.L, 12000, 12000, 300.0) - 0.5) < 0.003);
        CHECK(std::fabs(r.find(m)->processor->readouts()[63].load() - 0.5f) < 0.02f);
        r.setParam(m, 3, 1.f), h.clear(), h.render(24000);
        CHECK(toneLevel(h.L, 12000, 12000, 1000.0) < 1e-4);
        for (const auto& t : std::vector<std::pair<int, float>>{{9, 60.f}, {10, 1100.f}, {11, 14000.f}}) {
            Chain c("mix.studio64", t.second, 0.1f);
            c.set(t.first, 9.f);
            CHECK(std::fabs(db(toneLevel(c.run(48000), 24000, 24000, static_cast<double>(t.second)) / 0.1) - 9.0) < 1.6);
        }
    }
    {   // The analyser finds a tone in the right band and measures its level
        Chain c("util.analyser", 1000.f, 0.5f);
        c.run(24000);
        const auto* x = c.h.rack().find(c.fx)->processor->readouts();
        int best = 0;
        for (int b = 1; b < 48; ++b) if (x[b].load() > x[best].load()) best = b;
        const float low = 25.f * std::pow(720.f, static_cast<float>(best) / 48.f), high = 25.f * std::pow(720.f, static_cast<float>(best + 1) / 48.f);
        CHECK(low * 0.97f < 1000.f && high * 1.03f > 1000.f && std::fabs(x[best].load() + 6.f) < 1.5f && std::fabs(x[49].load() - 1.f) < 0.01f);
    }
    {   // The recorder captures exactly one bar from the downbeat, then plays it back
        Harness h;
        auto& r = h.rack();
        const auto s = r.add("test.sine"), t = r.add("util.recorder"), out = r.add("io.audio-out");
        r.connect(s, 0, t, 0), r.connect(t, 0, out, 0), r.setParam(t, 2, 1.f), r.setParam(t, 3, 0.f);
        h.engine->setPlaying(true), h.engine->start(), h.render(30000);
        r.setParam(t, 0, 1.f), h.render(180000);
        int n = 0;
        double rate = 0;
        const auto* l = r.find(t)->processor->recording(0, &n, &rate);
        CHECK(l && n == 96000 && rate == 48000.0);
        if (!l) return;
        std::vector<float> take(l, l + n);
        CHECK(std::fabs(toneLevel(take, 0, 96000, 440.0) - 0.5) < 0.001);
        r.setSample(t, 0, Sample::create("Take", rate, take, take)), r.find(t)->processor->releaseRecording();
        r.setParam(t, 0, 0.f), r.setParam(s, 1, 0.f), r.setParam(t, 4, 1.f), h.clear(), h.render(200000);
        CHECK(std::fabs(toneLevel(h.L, 100000, 48000, 440.0) - 0.5) < 0.005);
    }
    {   // The hub: an envelope from MIDI, and offsets
        Harness h;
        auto& r = h.rack();
        const auto midi = r.add("io.midi-in"), u = r.add("mod.hub");
        r.connect(midi, 0, u, 0), r.setParam(u, 104, 0.25f), r.setParam(u, 101, 0.f), h.engine->start(), h.render(640);
        CHECK(r.find(u)->outputs[0].cv.v[3] == 0.25f && r.find(u)->outputs[3].cv.v[3] == 0.f);
        h.engine->sendMidi({0x90, 60, 100}), h.render(48000);
        CHECK(r.find(u)->outputs[3].cv.v[3] > 0.95f);
    }
}

static void upgrades() {
    {   // Peaks between samples: a quarter-rate tone at 45 degrees hides 3 dB from a plain limiter
        const auto overshoot = [](float on) {
            Harness h;
            struct Hidden : Processor { int n = 0; void prepare(double) override {} void reset() override { n = 0; } void process(const ProcessContext& c, Io& io) override { for (int i = c.offset; i < c.end(); ++i, ++n) io.out(0).audio.ch[0][i] = io.out(0).audio.ch[1][i] = (n & 2) ? -0.99f : 0.99f; } };
            h.registry.add({"t.hidden", "Hidden", {}, {}, {{0, "A", Signal::Audio}}}, [] { return std::make_unique<Hidden>(); });
            auto& r = h.rack();
            const auto s = r.add("t.hidden"), l = r.add("dyn.peakguard"), out = r.add("io.audio-out");
            r.setParam(l, 1, -1.f), r.setParam(l, 3, on), r.connect(s, 0, l, 0), r.connect(l, 0, out, 0);
            h.engine->start(), h.render(48000);
            return db(toneLevel(h.L, 24000, 24000, 12000.0)) + 1.0;  // true peak above the ceiling
        };
        std::printf("    hidden peaks: %.1f dB over without true-peak, %.1f dB with\n", overshoot(0.f), overshoot(1.f));
        CHECK(overshoot(0.f) > 2.5 && overshoot(1.f) < 0.3);
    }
    {   // Roll keeps repeating, unchanged, after the input stops
        Chain c("fx.delay-matrix", 500.f, 0.3f);
        c.set(1, 0.f), c.set(0, 200.f), c.set(12, 1.f), c.set(3, 0.f);
        c.run(48000), c.set(13, 1.f), c.h.rack().setParam(c.sine, 1, 0.f), c.h.render(96000), c.h.clear(), c.h.render(96000);
        CHECK(level(c.h.L, 48000, 96000) > 0.15);
        c.set(13, 0.f), c.h.render(48000), c.h.clear(), c.h.render(24000);
        CHECK(level(c.h.L, 0, 24000) < 1e-3);
    }
    {   // Switching off: effects pass audio in time with no click, instruments fall silent
        Chain c("fx.distortion", 200.f, 0.3f);
        c.run(24000), c.h.clear();
        c.h.rack().find(c.fx)->on = false;
        c.h.render(24000);
        CHECK(roughness(c.h.L) < 0.02f && std::fabs(toneLevel(c.h.L, 12000, 12000, 200.0) - 0.3) < 1e-3);
        Played v("inst.vortex");
        v.note(60, 9600), v.h.rack().find(v.id)->on = false, v.h.render(4800), v.h.clear(), v.h.render(4800);
        CHECK(level(v.h.L, 0, 4800) == 0.0);
    }
    {   // A layer adds to the pad
        const auto hit = [](float layer) { Played v("inst.impact16"); v.set(302, layer), v.set(303, 1.f); return v.note(36, 9600); };
        CHECK(hit(0.f) != hit(4.f));
    }
}

static void containers() {
    Harness h;
    auto& r = h.rack();
    for (int k = 0; k < static_cast<int>(combos().size()); ++k) CHECK(r.merge(buildCombo(h.registry, k)).empty());
    CHECK(r.groups().size() == combos().size());
    const auto s = r.extract(r.groups()[0].id);
    CHECK(s.devices.size() == 6 && s.cables.size() == 5 && s.macros.size() == 4 && s.groups.size() == 1);
    r.group(1)->open = false, r.find(s.devices[2].id)->on = false;
    RackState back;
    std::vector<std::string> notes;
    std::string error;
    CHECK(readProject(writeProject(r.snapshot()).json, nullptr, back, notes, error) && notes.empty());
    Harness g;
    CHECK(g.rack().restore(back).empty() && g.rack().groups().size() == combos().size() && !g.rack().group(1)->open && !g.rack().find(s.devices[2].id)->on);
    CHECK(g.rack().merge(s).empty() && g.rack().groups().size() == combos().size() + 1);
}

static void factoryPresets() {
    Harness names;
    int count = 0;
    for (const auto& p : presets()) {
        ++count;
        const auto* d = names.registry.find(p.type);
        CHECK(d);
        if (!d) continue;
        for (const auto& v : p.values) {
            const ParamDesc* q = nullptr;
            for (const auto& x : d->params) if (x.id == v.first) q = &x;
            if (!q || v.second < q->min || v.second > q->max) std::printf("    %s \"%s\": value %d is not valid\n", p.type, p.name, v.first), ++failures;
        }
        const std::string type = p.type;
        if (!p.lanes.empty()) {  // patterns play their notes and leave none hanging
            Harness h;
            auto& r = h.rack();
            const auto id = r.add(p.type), voice = r.add("test.synth"), out = r.add("io.audio-out");
            CHECK(applyFactory(r, id, p));
            r.connect(id, 0, voice, 0), r.connect(voice, 0, out, 0);
            h.engine->setPlaying(true), h.engine->start(), h.render(192000);
            CHECK(level(h.L, 0, 192000) > 0.005);
            h.engine->setPlaying(false), h.render(96000), h.clear(), h.render(4800);
            CHECK(level(h.L, 0, 4800) < 1e-3);
        }
        const bool drum = type == "inst.impact16", source = type.rfind("inst.", 0) == 0, effect = type.rfind("fx.", 0) == 0 || type.rfind("dyn.", 0) == 0;
        if (!source && !effect) continue;
        Harness h;
        addSources(h.registry);
        auto& r = h.rack();
        const auto id = r.add(p.type), out = r.add("io.audio-out");
        if (d->sampleSlots && !drum) r.setSample(id, 0, testLoop());
        r.applyPreset(id, presetState(p));
        if (effect) { const auto n = r.add("t.noise"); r.setParam(n, 0, 0.5f), r.connect(n, 0, id, 0); if (type == "fx.voxmesh") { const auto c = r.add("test.sine"); r.connect(c, 0, id, 1); } }
        r.connect(id, 0, out, 0);
        h.engine->setPlaying(true), h.engine->start();
        if (source) for (int n : drum ? std::vector<int>{36, 37, 39} : std::vector<int>{48, 55, 60}) h.engine->play(id, {0x90, static_cast<std::uint8_t>(n), 100});
        h.render(96000);
        float peak = 0.f;
        for (float x : h.L) peak = std::max(peak, std::fabs(x));
        const double loud = db(level(h.L, 0, 96000) + 1e-9);
        if (peak > 1.6f || loud < -42.0) std::printf("    %s \"%s\": peak %.2f, level %.0f dB\n", p.type, p.name, static_cast<double>(peak), loud), ++failures;
    }
    {   // A pattern lands in the selected bank and the other banks survive
        Harness h;
        auto& r = h.rack();
        const auto id = r.add("seq.pulse-matrix");
        const Preset *a = nullptr, *b = nullptr;
        for (const auto& p : presets()) if (std::string(p.type) == "seq.pulse-matrix") (a ? b : a) = &p;
        applyFactory(r, id, *a), r.setParam(id, 0, 2.f), applyFactory(r, id, *b);
        const auto* d = r.find(id);
        CHECK(d->params[0].load() == 2.f && d->data[0].load() == static_cast<float>(a->lanes[0][0]) && d->data[128].load() == static_cast<float>(b->lanes[0][0]));
    }
    std::printf("    %d presets\n", count);
}

static void tuningAtEveryRate() {
    struct Case { const char* type; std::vector<std::pair<int, float>> set; };
    std::vector<Case> cases{{"inst.vortex", {{12, 0.f}, {109, 1.f}}}, {"inst.spectra", {{16, 0.f}, {5, 1.f}, {109, 1.f}}}, {"inst.tessera", {{2, 0.f}, {5, 0.f}, {14, 0.f}, {109, 1.f}}}, {"inst.hexafm", {}}, {"inst.lowline", {}}};
    for (int m = 0; m < 6; ++m) cases.push_back({"inst.resonator", {{0, static_cast<float>(m)}, {4, 8.f}}});
    for (const auto& c : cases)
        for (const double rate : {44100.0, 96000.0, 192000.0})
            for (const int note : {45, 69, 93}) {
                Harness h(rate);
                auto& r = h.rack();
                const auto id = r.add(c.type), out = r.add("io.audio-out");
                for (const auto& p : c.set) r.setParam(id, p.first, p.second);
                r.connect(id, 0, out, 0), h.engine->start(), h.engine->play(id, {0x90, static_cast<std::uint8_t>(note), 100});
                h.render(static_cast<int>(rate * 0.15)), h.clear();
                const int n = static_cast<int>(rate * 0.5);
                h.render(n);
                double best = 0.0;
                int cents = 0;
                for (int k = -30; k <= 30; k += 2) {
                    const double w = 2.0 * M_PI * 440.0 * std::pow(2.0, (note - 69) / 12.0 + k / 1200.0) / rate, g = 2.0 * std::cos(w);
                    double a = 0.0, b = 0.0;
                    for (int i = 0; i < n; ++i) { const double y = static_cast<double>(h.L[static_cast<std::size_t>(i)]) * (0.5 - 0.5 * std::cos(2.0 * M_PI * i / n)) + g * a - b; b = a, a = y; }
                    if (const double e = a * a + b * b - g * a * b; e > best) best = e, cents = k;
                }
                if (std::abs(cents) > 3) std::printf("    %s note %d at %.0f Hz is %d cents out\n", c.type, note, rate, cents), ++failures;
            }
}

// ---- The five back-of-rack techniques -------------------------------------------
static void trickSidechainPumping() {
    Harness h;
    auto& r = h.rack();
    const auto seq = r.add("seq.step16"), drums = r.add("inst.impact16"), bay = r.add("util.audio-bay"), bass = r.add("test.sine"), comp = r.add("dyn.clamp"), out = r.add("io.audio-out");
    for (int s = 0; s < 16; s += 4) r.setParam(seq, 200 + s, 1.f);
    r.setParam(bass, 0, 1500.f), r.setParam(bass, 1, 0.4f), r.setParam(drums, 102, 0.25f), r.setParam(comp, 0, -24.f), r.setParam(comp, 1, 10.f), r.setParam(comp, 2, 1.f), r.setParam(comp, 3, 100.f);
    CHECK(r.connect(seq, 1, drums, 1) == ConnectResult::Ok);   // step gate -> kick pad
    CHECK(r.connect(drums, 0, bay, 4) == ConnectResult::Ok);   // split the kick
    CHECK(r.connect(bay, 1, comp, 1) == ConnectResult::Ok);    // one copy keys the compressor
    r.connect(bass, 0, comp, 0), r.connect(comp, 0, out, 0);   // hear the ducked bass alone
    h.engine->setPlaying(true), h.engine->start();
    h.render(48000);
    const double ducked = level(h.L, 24000 + 1500, 24000 + 3500), open = level(h.L, 48000 - 3000, 48000 - 100);
    std::printf("    bass drops %.1f dB on each kick, recovers to %.1f dB\n", db(open / ducked), db(open / (0.4 / std::sqrt(2.0))));
    CHECK(db(open / ducked) > 10.0 && open > 0.22);
}

static void trickCrossModulation() {
    Harness h;
    auto& r = h.rack();
    const auto m = r.add("io.midi-in"), synth = r.add("inst.lowline"), lfo = r.add("mod.orbit"), out = r.add("io.audio-out");
    r.setParam(synth, 6, 0.f), r.setParam(synth, 11, 0.6f), r.setParam(lfo, 1, 1.f), r.setParam(lfo, 2, 3.f);  // half-note sync
    r.connect(m, 0, synth, 0), r.connect(lfo, 0, synth, 1), r.connect(synth, 0, out, 0);
    h.engine->setPlaying(true), h.engine->start();
    h.engine->sendMidi({0x90, 40, 110});
    h.render(144000);
    std::vector<float> bright;
    for (std::size_t i = 1; i < h.L.size(); ++i) bright.push_back(h.L[i] - h.L[i - 1]);
    const double high = level(bright, 96000 + 10000, 96000 + 14000), low = level(bright, 96000 + 34000, 96000 + 38000);
    CHECK(high > 4.0 * low);  // brightest at the LFO peak, darkest at the trough
    // Filter as an audio processor: noise through FILTER BANK, opened by a gate.
    Rig f("fx.filter-bank");
    f.h.engine->start();
    f.h.render(4800);
}

static void trickParallelProcessing() {
    // Dry + distorted (16-sample latency) must line up, with no comb filtering.
    Harness p;
    addSources(p.registry);
    const auto s3 = p.rack().add("t.noise"), o3 = p.rack().add("io.audio-out");
    p.rack().setParam(s3, 0, 0.3f), p.rack().connect(s3, 0, o3, 0);
    p.engine->start(), p.render(9600);
    const auto aligned = [&](const std::vector<float>& x) {
        float d = 0.f;
        for (std::size_t i = 16; i < 9600; ++i) d = std::max(d, std::fabs(x[i] - 2.f * p.L[i - 16]));
        return d < 1e-6f;
    };
    Harness h;
    addSources(h.registry);
    auto& r = h.rack();
    const auto src = r.add("t.noise"), bay = r.add("util.audio-bay"), dist = r.add("fx.distortion"), out = r.add("io.audio-out");
    r.setParam(src, 0, 0.3f), r.setParam(dist, 5, 0.f);  // dry through the distortion's delay
    r.connect(src, 0, bay, 4), r.connect(bay, 1, bay, 0);
    CHECK(r.connect(bay, 2, dist, 0) == ConnectResult::Ok);
    CHECK(r.connect(dist, 0, bay, 1) == ConnectResult::Ok);     // merge on the same unit, as on hardware
    r.connect(bay, 0, out, 0);
    h.engine->start(), h.render(9600);
    CHECK(h.engine->feedbackCables().empty() && aligned(h.L));
    // Separate units behave the same.
    Harness g;
    addSources(g.registry);
    auto& q = g.rack();
    const auto s2 = q.add("t.noise"), split = q.add("util.audio-bay"), d2 = q.add("fx.distortion"), merge = q.add("util.audio-bay"), o2 = q.add("io.audio-out");
    q.setParam(d2, 5, 0.f), q.setParam(s2, 0, 0.3f);
    q.connect(s2, 0, split, 4), q.connect(split, 1, merge, 0), q.connect(split, 2, d2, 0), q.connect(d2, 0, merge, 1), q.connect(merge, 0, o2, 0);
    g.engine->start(), g.render(9600);
    CHECK(aligned(g.L));
}

static void trickEnvelopeFollowing() {
    for (const char* type : {"mod.tracer", "fx.distortion"}) {
        Harness h;
        auto& r = h.rack();
        const auto seq = r.add("seq.step16"), drums = r.add("inst.impact16"), env = r.add(type), pad = r.add("test.sine"), gain = r.add("util.gain"), out = r.add("io.audio-out");
        r.setParam(seq, 200, 1.f), r.setParam(pad, 0, 800.f), r.setParam(gain, 0, 0.f);  // the pad is silent until a drum opens it
        r.connect(seq, 1, drums, 1), r.connect(drums, 0, env, 0), r.connect(env, std::strcmp(type, "mod.tracer") ? 1 : 0, gain, 1);
        r.connect(pad, 0, gain, 0), r.connect(gain, 0, out, 0);
        h.engine->setPlaying(true), h.engine->start(), h.render(96000);
        CHECK(level(h.L, 1000, 5000) > 0.1);
        CHECK(level(h.L, 80000, 95000) < 0.002);
    }
}

static void trickPolymetricGates() {
    Harness h;
    auto& r = h.rack();
    const auto a = r.add("seq.step16"), b = r.add("seq.step16"), drums = r.add("inst.impact16"), out = r.add("io.audio-out");
    r.setParam(a, 2, 3.f), r.setParam(b, 2, 5.f);
    r.setParam(a, 200, 1.f), r.setParam(b, 200, 1.f);
    r.setParam(drums, 107, 1.f), r.setParam(drums, 117, 2.f);
    CHECK(r.connect(a, 1, drums, 1) == ConnectResult::Ok && r.connect(b, 1, drums, 2) == ConnectResult::Ok);
    r.connect(drums, 0, out, 0);
    h.engine->setPlaying(true), h.engine->start();
    std::vector<std::int64_t> ha, hb;
    float l[64], rr[64];
    float* o[2] = {l, rr};
    for (int g = 0; g < 1500; ++g) {
        h.engine->render(nullptr, o, 64);
        for (int k = 0; k < 2; ++k) {
            const auto& ev = r.find(k ? b : a)->outputs[1].events;
            for (int e = 0; e < ev.size(); ++e) if (ev[e].type == Event::GateOn) (k ? hb : ha).push_back(g * 64 + ev[e].offset);
        }
    }
    bool ok = ha.size() == 6 && hb.size() == 4;  // 16 steps: every 3rd and every 5th
    for (std::size_t i = 0; i < ha.size(); ++i) ok = ok && ha[i] == static_cast<std::int64_t>(i) * 18000;
    for (std::size_t i = 0; i < hb.size(); ++i) ok = ok && hb[i] == static_cast<std::int64_t>(i) * 30000;
    CHECK(ok);
}

int main(int argc, char** argv) {
    const bool quick = argc > 1 && !std::strcmp(argv[1], "--quick");  // skip the two long sweeps
    if (argc > 1 && !quick) only = argv[1];
    const std::pair<const char*, void (*)()> tests[] = {
        {"Every device: 12 settings, 3 buffer splits, 2 sample rates", sweep},
        {"Every control changes the output", everyControlWorks},
        {"Compressor follows its ratio", compressorCurve}, {"Limiter never passes its ceiling", limiterCeiling},
        {"Neutral settings are transparent", neutralSettingsAreTransparent}, {"EQ gains are accurate", equaliserGains},
        {"Ten distinct distortion algorithms", distortionAlgorithms}, {"Reverb decay matches the knob", reverbDecayTime},
        {"Echo lands on tempo", echoTiming}, {"Bass synth tuning", bassTuning}, {"Ten drum models and choke groups", drumModelsAndChoke},
        {"Chords, note echo, arpeggios, beat density", players},
        {"Synth tuning", synthTuning}, {"Synth aliasing", synthAliasing}, {"Stealing voices does not click", voiceStealingIsClean}, {"SKETCHPAD sounds", sketchpadSounds},
        {"Samples: slices, files, pitch, stretch, live swaps", samples}, {"Sliced loop follows the tempo", loopFollowsTempo}, {"Pattern sequencers", sequencers},
        {"Macro links", macros}, {"Projects, undo and patches", projects}, {"Convolution, multiband, gate, mixer, vocoder", spaceDevices},
        {"Console, analyser, recorder, hub", consoleRacks}, {"True peaks, roll, switches, layers", upgrades}, {"In tune at every sample rate", tuningAtEveryRate}, {"Containers", containers}, {"Factory presets", factoryPresets},
        {"Trick 1: sidechain pumping", trickSidechainPumping}, {"Trick 2: cross-device modulation", trickCrossModulation},
        {"Trick 3: parallel processing", trickParallelProcessing}, {"Trick 4: envelope following", trickEnvelopeFollowing}, {"Trick 5: polymetric drum gates", trickPolymetricGates}};
    for (const auto& t : tests) {
        if (!only.empty() && &t - tests > 1) break;
        if (quick && &t - tests < 2) continue;
        const int before = failures;
        std::printf("%s\n", t.first), t.second();
        std::printf("  %s\n", failures == before ? "pass" : "FAIL");
    }
    std::printf("\n%s\n", failures ? "SOME TESTS FAILED" : "All tests passed");
    return failures != 0;
}
