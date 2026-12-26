#include <atomic>
#include <cstring>
#include <thread>

#include "Harness.h"

using namespace vektur;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { ++failures; std::printf("    FAILED %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static void patchRules() {
    Harness h;
    auto& r = h.rack();
    const auto lfo = r.add("mod.lfo"), sine = r.add("test.sine"), gain = r.add("util.gain"), out = r.add("io.audio-out");
    CHECK(r.add("nope") == 0);
    CHECK(r.add("io.audio-out") == 0);                                             // one per rack
    CHECK(r.check(lfo, 0, gain, 0) == ConnectResult::Incompatible);                // CV into audio
    CHECK(r.check(sine, 0, gain, 1) == ConnectResult::Incompatible);               // audio into CV
    CHECK(r.check(lfo, 0, lfo, 0) == ConnectResult::Ok);                           // CV into gate converts
    CHECK(r.check(sine, 1, gain, 0) == ConnectResult::NoSuchPort);
    CHECK(r.check(99, 0, gain, 0) == ConnectResult::NoSuchDevice);
    CHECK(r.connect(sine, 0, gain, 0) == ConnectResult::Ok);
    CHECK(r.connect(sine, 0, out, 0) == ConnectResult::OutputInUse);
    const auto sine2 = r.add("test.sine");
    CHECK(r.connect(sine2, 0, gain, 0) == ConnectResult::InputInUse);
    CHECK(r.remove(gain) && r.cables().empty());
    DeviceDesc bad{"bad", "Bad", {{1, "A", 0.f, 1.f, 0.f}, {1, "B", 0.f, 1.f, 0.f}}, {}, {}};
    CHECK(!h.registry.add(bad, [] { return std::unique_ptr<Processor>(); }));      // duplicate ids refused
}

static void levelAndPitch() {
    for (double sr : {44100.0, 48000.0, 96000.0}) {
        Harness h(sr);
        auto& r = h.rack();
        const auto sine = r.add("test.sine"), gain = r.add("util.gain"), out = r.add("io.audio-out");
        r.connect(gain, 0, out, 0), r.connect(sine, 0, gain, 0);                   // reverse creation order
        r.setParam(sine, 0, 1000.f), r.setParam(sine, 1, 0.5f), r.setParam(gain, 0, 0.5f);
        h.engine->start();
        h.render(static_cast<int>(sr));
        int up = 0;
        float peak = 0.f;
        for (std::size_t i = 1; i < h.L.size(); ++i) up += h.L[i - 1] < 0.f && h.L[i] >= 0.f, peak = std::max(peak, h.L[i]);
        CHECK(std::abs(up - 1000) <= 1);
        CHECK(std::fabs(peak - 0.25f) < 0.001f);
    }
}

static void synthTuning() {
    Harness h;
    auto& r = h.rack();
    const auto midi = r.add("io.midi-in"), synth = r.add("test.synth"), out = r.add("io.audio-out");
    r.connect(midi, 0, synth, 0), r.connect(synth, 0, out, 0);
    r.setParam(synth, 0, 600.f);
    h.engine->start();
    h.engine->sendMidi({0x90, 69, 100});
    h.render(4800);
    h.clear();
    h.render(480000);
    double first = -1, last = -1;
    int n = 0;
    for (std::size_t i = 1; i < h.L.size(); ++i)
        if (h.L[i - 1] < 0.f && h.L[i] >= 0.f) {
            const double t = static_cast<double>(i - 1) + h.L[i - 1] / (h.L[i - 1] - h.L[i]);
            if (first < 0) first = t; else ++n;
            last = t;
        }
    const double hz = n * 48000.0 / (last - first);
    CHECK(std::fabs(1200.0 * std::log2(hz / 440.0)) < 0.1);                        // cents
}

static void feedbackDelayIsExact() {
    // in -> mixer -> split -> out, split -> mixer: an impulse returns every 64 samples at level 0.5
    for (int block : {1, 37, 64, 500}) {
        Harness h;
        auto& r = h.rack();
        const auto in = r.add("io.audio-in"), mix = r.add("util.mixer4"), split = r.add("util.split"), out = r.add("io.audio-out");
        r.setParam(mix, 0, 1.f), r.setParam(mix, 1, 0.5f);
        r.connect(in, 0, mix, 0), r.connect(mix, 0, split, 0), r.connect(split, 0, out, 0);
        CableId loop = 0;
        r.connect(split, 1, mix, 1, &loop);
        h.engine->start();
        CHECK(h.engine->feedbackCables() == std::vector<CableId>{loop});           // the closing cable
        std::vector<float> x(1000, 0.f), l(1000), rr(1000);
        x[10] = 1.f;
        for (int at = 0; at < 1000; at += block) {
            const int n = std::min(block, 1000 - at);
            const float* i[2] = {x.data() + at, x.data() + at};
            float* o[2] = {l.data() + at, rr.data() + at};
            h.engine->render(i, o, n);
        }
        bool ok = true;
        for (int i = 0; i < 1000; ++i) {
            const int k = i - 10;
            const float want = k >= 0 && k % 64 == 0 ? std::pow(0.5f, static_cast<float>(k / 64)) : 0.f;
            ok = ok && std::fabs(l[static_cast<std::size_t>(i)] - want) < 1e-6f;
        }
        CHECK(ok);
    }
}

static void runawayLoopStaysBounded() {
    Harness h;
    auto& r = h.rack();
    const auto s = r.add("test.sine"), mix = r.add("util.mixer4"), g = r.add("util.gain"), split = r.add("util.split"), out = r.add("io.audio-out");
    r.setParam(mix, 0, 1.f), r.setParam(mix, 1, 1.f), r.setParam(g, 0, 2.f);
    r.connect(s, 0, mix, 0), r.connect(mix, 0, g, 0), r.connect(g, 0, split, 0), r.connect(split, 0, out, 0), r.connect(split, 1, mix, 1);
    h.engine->start();
    h.render(480000);
    float peak = 0.f;
    for (float v : h.L) peak = std::max(peak, std::fabs(v));
    CHECK(peak > 1.f && peak < 6.f);
}

static void hostBufferSizeDoesNotMatter() {
    std::vector<float> reference;
    for (int block : {512, 1, 17, 64, 100, 1024, 4096}) {
        Harness h;
        buildDemo(h.rack());
        h.engine->setPlaying(true);
        h.engine->start();
        h.render(96000, block);
        if (reference.empty()) reference = h.L;
        CHECK(h.L.size() == reference.size() && !std::memcmp(h.L.data(), reference.data(), reference.size() * 4));
    }
    float peak = 0.f;
    for (float v : reference) peak = std::max(peak, std::fabs(v));
    CHECK(peak > 0.05f);
}

static void stepsLandOnTheSample() {
    // Capture note events with a probe device.
    struct Probe : Processor {
        std::vector<std::int64_t>* on;
        std::vector<std::int64_t>* off;
        void prepare(double) override {}
        void reset() override {}
        void process(const ProcessContext& c, Io& io) override {
            EventCursor ev(io.in(0).events, c.offset);
            for (int i = c.offset; i < c.end(); ++i)
                while (const auto* e = ev.take(i)) (e->type == Event::NoteOn ? on : off)->push_back(c.position + i - c.offset);
        }
    };
    Harness h;
    std::vector<std::int64_t> on, off;
    on.reserve(4096), off.reserve(4096);
    h.registry.add({"t.probe", "Probe", {}, {{0, "MIDI", Signal::Midi}}, {}},
                   [&] { auto p = std::make_unique<Probe>(); p->on = &on; p->off = &off; return p; });
    auto& r = h.rack();
    const auto seq = r.add("seq.step16"), probe = r.add("t.probe");
    for (int s = 0; s < 16; ++s) r.setParam(seq, 200 + s, 1.f);
    r.connect(seq, 0, probe, 0);
    h.engine->setTempo(120.0);
    h.engine->setPlaying(true);
    h.engine->start();
    h.render(480000, 333);                                                         // 16ths at 120 = 6000 samples
    CHECK(on.size() == 80);
    bool exact = true;
    for (std::size_t i = 0; i < on.size(); ++i) exact = exact && on[i] == static_cast<std::int64_t>(i) * 6000;
    for (std::size_t i = 0; i < off.size(); ++i) exact = exact && std::llabs(off[i] - (static_cast<std::int64_t>(i) * 6000 + 3000)) <= 1;
    CHECK(exact);
    on.clear();
    h.engine->setTempo(90.0);                                                      // 8000-sample steps from here
    h.render(480000, 333);
    bool spaced = on.size() == 60;
    for (std::size_t i = 1; i < on.size(); ++i) spaced = spaced && std::llabs(on[i] - on[i - 1] - 8000) <= 1;
    CHECK(spaced);
    const auto offs = off.size();
    h.engine->setPlaying(false);
    h.render(4800);
    CHECK(off.size() <= offs + 1);
    on.clear();
    h.render(48000);
    CHECK(on.empty());
}

static void automationIsSampleAccurate() {
    // A probe that outputs its raw parameter shows exactly where a change lands.
    struct Raw : Processor {
        void prepare(double) override {}
        void reset() override {}
        void process(const ProcessContext& c, Io& io) override {
            for (int i = c.offset; i < c.end(); ++i) io.out(0).audio.ch[0][i] = io.out(0).audio.ch[1][i] = io.param(0);
        }
    };
    Harness h;
    h.registry.add({"t.raw", "Raw", {{0, "V", 0.f, 1.f, 0.f}}, {}, {{0, "A", Signal::Audio}}}, [] { return std::make_unique<Raw>(); });
    const auto raw = h.rack().add("t.raw"), out = h.rack().add("io.audio-out");
    h.rack().connect(raw, 0, out, 0);
    h.engine->start();
    std::vector<float> l(512), r(512);
    float* o[2] = {l.data(), r.data()};
    h.engine->hostParam(raw, 0, 0.25f, 5);
    h.engine->hostParam(raw, 0, 0.75f, 301);
    h.engine->render(nullptr, o, 512);
    CHECK(l[4] == 0.f && l[5] == 0.25f && l[300] == 0.25f && l[301] == 0.75f && l[511] == 0.75f);
}

static void parallelPathsNull() {
    // split -> lookahead -> gain(inverted by subtraction) vs split -> direct
    Harness h;
    auto& r = h.rack();
    const auto s = r.add("test.sine"), split = r.add("util.split"), la = r.add("test.lookahead"), la2 = r.add("test.lookahead"), mix = r.add("util.mixer4"), out = r.add("io.audio-out");
    r.setParam(mix, 0, 0.5f), r.setParam(mix, 1, 0.5f);
    r.connect(s, 0, split, 0), r.connect(split, 0, la, 0), r.connect(la, 0, la2, 0), r.connect(la2, 0, mix, 0), r.connect(split, 1, mix, 1), r.connect(mix, 0, out, 0);
    h.engine->start();
    CHECK(h.engine->latency() == 512);
    h.render(9600);
    // Aligned paths add to the plain sine delayed by 512 samples.
    Harness p;
    const auto s2 = p.rack().add("test.sine"), o2 = p.rack().add("io.audio-out");
    p.rack().connect(s2, 0, o2, 0);
    p.engine->start();
    p.render(9600);
    float diff = 0.f;
    for (std::size_t i = 512; i < 9600; ++i) diff = std::max(diff, std::fabs(h.L[i] - p.L[i - 512]));
    CHECK(diff < 1e-6f);
}

static float editStorm(unsigned seed, double fadeMs, int edits, bool verbose) {
    Harness h;
    h.engine->setFadeMilliseconds(fadeMs);
    auto& r = h.rack();
    RandomEditor ed{h, std::mt19937(seed), {}};
    for (const char* t : {"test.sine", "test.sine", "util.gain", "util.mixer4", "util.split", "fx.delay", "util.mixer4", "mod.lfo"}) ed.tame(r.add(t), t);
    const auto out = r.add("io.audio-out");
    ed.protect = {out};
    r.connect(1, 0, 4, 0), r.connect(2, 0, 3, 0), r.connect(3, 0, 4, 1), r.connect(4, 0, 5, 0), r.connect(5, 0, 6, 0), r.connect(6, 0, 7, 0), r.connect(5, 1, 7, 1), r.connect(7, 0, out, 0);
    h.engine->start();
    float worst = 0.f, peak = 0.f;
    for (int i = 0; i < edits; ++i) {
        ed.step();
        h.render(32 + ed.pick(700), 64 + ed.pick(200));
        if (h.L.size() > 100000) {
            worst = std::max({worst, roughness(h.L), roughness(h.R)});
            for (float v : h.L) peak = std::max(peak, std::fabs(v));
            h.L.erase(h.L.begin(), h.L.end() - 2), h.R.erase(h.R.begin(), h.R.end() - 2);
        }
        // keep something patched to the output so the test never goes quiet
        bool patched = false;
        for (const auto& c : r.cables()) patched = patched || c.to == out;
        if (!patched)
            for (const auto& d : r.devices())
                if (d->desc.typeId == "test.sine") {
                    for (const auto& c : r.cables()) if (c.from == d->id) { r.disconnect(c.id); break; }
                    r.connect(d->id, 0, out, 0), h.engine->commit();
                    break;
                }
    }
    worst = std::max({worst, roughness(h.L), roughness(h.R)});
    if (verbose) std::printf("    seed %u, %.0f ms fade: %ld edits, loops present after %ld, peak %.2f, roughness %.5f\n", seed, fadeMs, ed.accepted, ed.loops, peak, worst);
    CHECK(peak > 0.02f);
    return worst;
}

static void liveEditsDoNotClick() {
    for (unsigned seed = 1; seed <= 8; ++seed) CHECK(editStorm(seed, 8.0, 3000, seed <= 3) < 0.004f);
    CHECK(editStorm(1, 0.0, 3000, true) > 0.05f);                                  // the detector works: no fades = clicks
}

static void deletingASoundingDeviceFades() {
    Harness h;
    auto& r = h.rack();
    const auto s = r.add("test.sine"), g = r.add("util.gain"), out = r.add("io.audio-out");
    r.setParam(s, 0, 100.f);
    r.connect(s, 0, g, 0), r.connect(g, 0, out, 0);
    h.engine->start();
    h.render(5000);
    r.remove(s), r.remove(g), r.remove(out);
    h.engine->commit();
    h.render(5000);
    CHECK(roughness(h.L) < 0.002f);
    CHECK(h.L.back() == 0.f);
    CHECK(h.engine->pump());                                                       // settled and cleaned up
}

static void unpluggingMidiReleasesNotes() {
    Harness h;
    auto& r = h.rack();
    const auto midi = r.add("io.midi-in"), synth = r.add("test.synth"), out = r.add("io.audio-out");
    CableId c = 0;
    r.connect(midi, 0, synth, 0, &c), r.connect(synth, 0, out, 0);
    r.setParam(synth, 4, 20.f);
    h.engine->start();
    h.engine->sendMidi({0x90, 60, 127});
    h.render(9600);
    CHECK(std::fabs(roughness(h.L)) > 0.f);
    r.disconnect(c);
    h.engine->commit();
    h.render(9600);
    h.clear();
    h.render(4800);
    float peak = 0.f;
    for (float v : h.L) peak = std::max(peak, std::fabs(v));
    CHECK(peak < 1e-4f);
}

static void editingWhileAnotherThreadRenders() {
    Harness h;
    RandomEditor ed{h, std::mt19937(7), {}};
    const auto demo = buildDemo(h.rack());
    ed.protect = {demo.out};
    ed.everything = ed.songs = true;
    ed.maxDevices = 40;
    h.engine->setPlaying(true);
    h.engine->start();
    std::atomic<bool> quit{false};
    std::atomic<bool> finite{true};
    std::thread audio([&] {
        float l[256], rr[256];
        float* o[2] = {l, rr};
        while (!quit) {
            h.engine->render(nullptr, o, 256);
            for (float v : l) if (!std::isfinite(v)) finite = false;
        }
    });
    for (int i = 0; i < 20000; ++i) {
        ed.step();
        h.engine->pump();
        if (i % 10 == 0) h.engine->sendMidi({0x90, static_cast<std::uint8_t>(40 + i % 40), 90}), h.engine->takeMeter();
        if (i % 500 == 0) h.engine->setTempo(60.0 + i % 120), h.engine->locate(0.0);
    }
    quit = true;
    audio.join();
    h.engine->stop();
    CHECK(finite.load());
}

static void playingADeviceDirectly() {
    Harness h;
    auto& r = h.rack();
    const auto seq = r.add("seq.step16"), a = r.add("test.synth"), b = r.add("test.synth"), mix = r.add("util.mixer4"), out = r.add("io.audio-out");
    r.connect(seq, 0, a, 0), r.connect(a, 0, mix, 0), r.connect(b, 0, mix, 1), r.connect(mix, 0, out, 0);
    h.engine->start();
    const auto peak = [&] { h.clear(), h.render(9600); float p = 0.f; for (float v : h.L) p = std::max(p, std::fabs(v)); return p; };
    CHECK(peak() == 0.f);
    h.engine->play(a, {0x90, 60, 100}), h.engine->play(b, {0x90, 64, 100}), h.engine->play(a, {0x90, 67, 100});  // one patched, one not
    CHECK(peak() > 0.05f);
    h.engine->play(a, {0x80, 60, 0}), h.engine->play(b, {0x80, 64, 0}), h.engine->play(a, {0x80, 67, 0});
    h.render(48000);
    CHECK(peak() < 1e-4f);
}

static void survivesRestartAndRateChange() {
    Harness h;
    buildDemo(h.rack());
    h.engine->setPlaying(true);
    for (double sr : {48000.0, 44100.0, 96000.0, 48000.0}) {
        h.engine->prepare(sr);
        h.engine->start();
        h.clear();
        h.render(static_cast<int>(sr));
        float peak = 0.f;
        for (float v : h.L) peak = std::max(peak, std::fabs(v));
        CHECK(peak > 0.05f && peak < 2.f);
        h.engine->stop();
    }
}

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"Patch rules", patchRules},
        {"Level and pitch at three sample rates", levelAndPitch},
        {"Synth tuning within 0.1 cent", synthTuning},
        {"Feedback delay is exactly 64 samples", feedbackDelayIsExact},
        {"Runaway loop stays bounded", runawayLoopStaysBounded},
        {"Identical output at every host buffer size", hostBufferSizeDoesNotMatter},
        {"Sequencer steps land on the sample", stepsLandOnTheSample},
        {"Host automation is sample-accurate", automationIsSampleAccurate},
        {"Parallel paths align (delay compensation)", parallelPathsNull},
        {"Live edits do not click", liveEditsDoNotClick},
        {"Deleting a sounding device fades out", deletingASoundingDeviceFades},
        {"Unplugging MIDI releases held notes", unpluggingMidiReleasesNotes},
        {"Editing while another thread renders", editingWhileAnotherThreadRenders},
        {"Playing one device directly", playingADeviceDirectly},
        {"Restart and sample-rate change", survivesRestartAndRateChange},
    };
    for (const auto& t : tests) {
        const int before = failures;
        std::printf("%s\n", t.first);
        t.second();
        std::printf("  %s\n", failures == before ? "pass" : "FAIL");
    }
    std::printf("\n%s\n", failures ? "SOME TESTS FAILED" : "All tests passed");
    return failures != 0;
}
