#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "vektur/Engine.h"

struct Harness {
    vektur::Registry registry;
    std::unique_ptr<vektur::Engine> engine;
    explicit Harness(double sr = 48000.0) {
        vektur::registerAllDevices(registry);
        engine = std::make_unique<vektur::Engine>(registry);
        engine->prepare(sr);
    }
    vektur::Rack& rack() { return engine->rack(); }
    // Renders n frames in blocks, appending to L/R; pumps like a UI would.
    std::vector<float> L, R;
    void render(int n, int block = 128) {
        while (n > 0) {
            const int f = std::min(n, block);
            const auto at = L.size();
            L.resize(at + static_cast<std::size_t>(f)), R.resize(at + static_cast<std::size_t>(f));
            float* out[2] = {L.data() + at, R.data() + at};
            engine->render(nullptr, out, f);
            engine->pump();
            n -= f;
        }
    }
    void clear() { L.clear(), R.clear(); }
};

// Bends sharply only at a discontinuity: |x[n-1] - 2x[n] + x[n+1]|
inline float roughness(const std::vector<float>& x) {
    float m = 0.f;
    for (std::size_t i = 1; i + 1 < x.size(); ++i) m = std::max(m, std::fabs(x[i - 1] - 2.f * x[i] + x[i + 1]));
    return m;
}

struct RandomEditor {  // the edits a user could make, as fast as possible
    Harness& h;
    std::mt19937 rng;
    std::vector<vektur::DeviceId> protect;
    vektur::RackState saved;
    long accepted = 0, loops = 0;
    int maxDevices = 24;
    bool songs = false;       // also edits and plays the song
    bool everything = false;  // any device, any parameter value
    int pick(int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); }
    void sing() {  // change the song under a playing engine
        auto& r = h.rack();
        if (r.devices().empty()) return;
        auto s = r.song();
        const auto any = [&] { return r.devices()[static_cast<std::size_t>(pick(static_cast<int>(r.devices().size())))]; };
        if (s.tracks.size() < 6) {
            vektur::SongTrack t;
            t.device = any()->id;
            vektur::SongClip c;
            c.at = pick(8), c.length = 1 + pick(8), c.repeat = pick(3);
            for (int k = 0; k < 12; ++k) c.notes.push_back({pick(32) / 8.0, 0.1 + pick(20) / 10.0, 30 + pick(60), 0.8f});
            t.clips.push_back(c), s.tracks.push_back(t);
        } else s.tracks.erase(s.tracks.begin() + pick(6));
        if (const auto x = any(); everything && !x->desc.params.empty())
            vektur::writeAutomation(s, x->id, x->desc.params[static_cast<std::size_t>(pick(static_cast<int>(x->desc.params.size())))].id, {{pick(4) * 1.0, 0.1f}, {4.0 + pick(4), 0.9f}});
        if (s.lanes.size() > 8) s.lanes.erase(s.lanes.begin());
        s.loop = pick(2), s.loopStart = pick(4), s.loopEnd = s.loopStart + 1 + pick(4);
        r.setSong(s);
        h.engine->setPlaying(pick(8) != 0), h.engine->setClick(pick(2)), h.engine->setCountIn(pick(2)), h.engine->setRecording(pick(2));
        for (vektur::Captured c; h.engine->captured(c);) {}
    }
    void step() {
        if (songs && pick(12) == 0) sing();
        auto& r = h.rack();
        const auto& d = r.devices();
        const int what = pick(100);
        if (what < 45 && d.size() > 1) {
            const auto &a = d[static_cast<std::size_t>(pick(static_cast<int>(d.size())))], &b = d[static_cast<std::size_t>(pick(static_cast<int>(d.size())))];
            if (a->desc.outputs.empty() || b->desc.inputs.empty()) return;
            const int o = pick(static_cast<int>(a->desc.outputs.size())), i = pick(static_cast<int>(b->desc.inputs.size()));
            for (const auto& c : r.cables())
                if (c.to == b->id && c.inPort == i) { r.disconnect(c.id); break; }
            accepted += r.connect(a->id, o, b->id, i) == vektur::ConnectResult::Ok;
        } else if (what < 60 && !r.cables().empty()) {
            r.disconnect(r.cables()[static_cast<std::size_t>(pick(static_cast<int>(r.cables().size())))].id);
            ++accepted;
        } else if (what < 72) {
            static const char* kTypes[] = {"test.sine", "util.gain", "util.mixer4", "util.split", "fx.delay", "mod.lfo", "test.lookahead"};
            if (static_cast<int>(d.size()) >= maxDevices) return;
            const auto all = h.registry.types();
            const std::string t = everything ? all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))] : kTypes[pick(7)];
            const auto id = r.add(t);
            if (!id) return;
            if (!everything) tame(id, t);
            ++accepted;
        } else if (what < 80 && !d.empty()) {
            const auto id = d[static_cast<std::size_t>(pick(static_cast<int>(d.size())))]->id;
            for (auto p : protect) if (p == id) return;
            r.remove(id);
            ++accepted;
        } else if (!d.empty()) {
            const auto& x = d[static_cast<std::size_t>(pick(static_cast<int>(d.size())))];
            if (everything && !x->desc.params.empty()) {
                const auto& p = x->desc.params[static_cast<std::size_t>(pick(static_cast<int>(x->desc.params.size())))];
                r.setParam(x->id, p.id, p.min + (p.max - p.min) * static_cast<float>(pick(101)) / 100.f);
            } else if (x->desc.typeId == "util.gain") r.setParam(x->id, 0, static_cast<float>(pick(100)) / 100.f);
            if (!everything && x->desc.typeId == "test.sine") r.setParam(x->id, 1, 0.05f + static_cast<float>(pick(20)) / 100.f);
        }
        if (everything && what >= 95) {
            static const auto tone = [] { std::vector<float> x(9000); for (std::size_t i = 0; i < x.size(); ++i) x[i] = 0.4f * std::sin(static_cast<float>(i) * 0.05f); return x; }();
            const auto& x = d[static_cast<std::size_t>(pick(static_cast<int>(d.size())))];
            if (x->desc.sampleSlots) r.setSample(x->id, pick(x->desc.sampleSlots), pick(4) ? vektur::Sample::create("s", 48000, tone, tone) : nullptr);
            if (x->desc.dataSize) for (int k = 0; k < 8; ++k) r.setData(x->id, pick(x->desc.dataSize), static_cast<float>(pick(80)));
            const auto& y = d[static_cast<std::size_t>(pick(static_cast<int>(d.size())))];
            if (!y->desc.params.empty() && !x->desc.outputs.empty() && r.macros().size() < 12) r.addMacro(x->id, pick(static_cast<int>(x->desc.outputs.size())), y->id, y->desc.params[0].id, 0.f, 1.f);
            if (y->canSwitch()) y->on = pick(3) != 0;
            if (r.groups().size() < 5) r.addGroup("g");
            r.setGroup(y->id, r.groups()[static_cast<std::size_t>(pick(static_cast<int>(r.groups().size())))].id);
            if (pick(6) == 0) saved = r.snapshot();
            if (pick(6) == 0 && !saved.devices.empty()) r.restore(saved);
        }
        h.engine->commit();
        loops += !h.engine->feedbackCables().empty();
    }
    void tame(vektur::DeviceId id, const std::string& t) {  // keep loop gain below one
        auto& r = h.rack();
        if (t == "test.sine") r.setParam(id, 0, 60.f + static_cast<float>(pick(200))), r.setParam(id, 1, 0.2f);
        if (t == "util.mixer4") for (int k = 0; k < 4; ++k) r.setParam(id, k, 0.22f);
        if (t == "fx.delay") r.setParam(id, 0, 5.f + static_cast<float>(pick(300))), r.setParam(id, 1, 0.1f);
        if (t == "util.gain") r.setParam(id, 0, 0.8f), r.setParam(id, 2, 0.1f);
        if (t == "mod.lfo") r.setParam(id, 0, 0.5f + static_cast<float>(pick(3)));
    }
};

// Sequencer -> synth (LFO on cutoff) -> delay -> output
struct DemoPatch { vektur::DeviceId seq, synth, lfo, delay, out; };
inline DemoPatch buildDemo(vektur::Rack& r) {
    DemoPatch p{r.add("seq.step16"), r.add("test.synth"), r.add("mod.lfo"), r.add("fx.delay"), r.add("io.audio-out")};
    r.connect(p.seq, 0, p.synth, 0), r.connect(p.lfo, 0, p.synth, 1);
    r.connect(p.synth, 0, p.delay, 0), r.connect(p.delay, 0, p.out, 0);
    const int notes[16] = {45, 57, 45, 60, 45, 64, 57, 45, 43, 55, 43, 59, 43, 62, 55, 43};
    for (int s = 0; s < 16; ++s) r.setParam(p.seq, 100 + s, static_cast<float>(notes[s])), r.setParam(p.seq, 200 + s, s % 4 ? 0.6f : 1.f);
    r.setParam(p.lfo, 0, 0.3f);
    return p;
}
