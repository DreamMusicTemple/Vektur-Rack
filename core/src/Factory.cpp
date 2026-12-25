#include "vektur/Factory.h"

#include <algorithm>
#include <array>

#include "../devices/Devices.h"
#include "../devices/Wavetable.h"
#include "vektur/Engine.h"

namespace vektur {
namespace {

using Names = std::vector<const char*>;

bool ends(const std::string& s, const char* e) {
    const std::string t(e);
    return s.size() >= t.size() && !s.compare(s.size() - t.size(), std::string::npos, t);
}

struct Builder {  // short helpers for writing racks by hand
    Rack rack;
    explicit Builder(const Registry& r) : rack(r) {}
    DeviceId add(const char* type, std::initializer_list<std::pair<int, float>> set = {}) {
        const auto id = rack.add(type);
        for (const auto& s : set) rack.setParam(id, s.first, s.second);
        return id;
    }
    void wire(DeviceId a, int o, DeviceId b, int i) { rack.connect(a, o, b, i); }
    // pattern text: note numbers, 0 for a rest, negative for a tie into the next step
    void pattern(DeviceId id, int bank, std::initializer_list<int> notes, float accent = 1.f, float normal = 0.7f) {
        int s = 0;
        for (const int n : notes) {
            const int at = (bank * 32 + s) * 4;
            rack.setData(id, at, static_cast<float>(std::abs(n))), rack.setData(id, at + 1, n ? (s % 4 ? normal : accent) : 0.f), rack.setData(id, at + 2, n < 0 ? 1.f : 0.f);
            rack.setData(id, at + 3, static_cast<float>(s % 8) / 4.f - 1.f);
            ++s;
        }
    }
};

RackState nightDrive(const Registry& reg) {
    Builder b(reg);
    const auto seq = b.add("seq.pulse-matrix", {{0, 1}, {1, 11}, {2, 16}, {3, .6f}, {6, 4}});
    b.pattern(seq, 0, {33, 0, 33, 45, 0, 33, 36, 0, 33, 0, 33, 45, 0, 43, 40, 36}), b.pattern(seq, 1, {29, 0, 29, 41, 0, 29, 33, 0, 31, 0, 31, 43, 0, 35, 38, 43});
    for (int k = 0; k < 4; ++k) b.rack.setData(seq, 4096 + k, static_cast<float>(k / 3));
    const auto bass = b.add("inst.lowline", {{0, .2f}, {2, .5f}, {3, .3f}, {4, 280}, {5, .45f}, {6, .45f}, {7, 170}, {11, .3f}});
    const auto beat = b.add("play.drift", {{0, 0}, {1, 0}, {2, .12f}, {4, .12f}, {5, .08f}, {6, .62f}, {7, .3f}});
    const auto kit = b.add("inst.impact16", {{104, .8f}, {114, .8f}, {134, .7f}, {184, .35f}, {107, 1}});
    const auto split = b.add("util.audio-bay");
    const auto comp = b.add("dyn.clamp", {{0, -26}, {1, 6}, {2, 1}, {3, 150}});
    const auto chords = b.add("seq.pulse-matrix", {{0, 1}, {1, 5}, {2, 16}, {3, .95f}});
    b.pattern(chords, 0, {57, 0, 0, 0, 57, 0, 0, 0, 53, 0, 0, 0, 55, 0, 0, 0});
    const auto harmony = b.add("play.scale-chords", {{0, 0}, {1, 1}, {2, 4}, {4, 1}});
    const auto arp = b.add("play.arp-engine", {{0, 1}, {101, 2}, {102, 2}, {104, .4f}, {105, 7}, {113, 0}});
    const auto lead = b.add("inst.spectra", {{0, 6}, {1, .3f}, {5, 3}, {8, 2}, {16, .3f}, {101, 2600}, {107, 3}, {108, 260}, {109, .2f}, {110, 280}, {119, .12f}, {134, 1}, {135, 3}, {136, .4f}, {133, -9}});
    const auto pad = b.add("inst.vortex", {{0, 0}, {4, 5}, {5, .3f}, {101, 900}, {104, .1f}, {107, 700}, {109, .9f}, {110, 1800}, {133, -14}});
    const auto zones = b.add("macro.key-zones");
    const auto echo = b.add("fx.delay-matrix", {{2, 6}, {3, .45f}, {10, 1}, {11, .4f}, {12, .35f}});
    const auto verb = b.add("fx.space-verb", {{2, 3.2f}, {10, 1}});
    const auto mixer = b.add("mix.studio8", {{0, .5f}, {10, .62f}, {20, .66f}, {30, .55f}, {40, .6f}, {34, .4f}, {44, .6f}, {14, .1f}});
    const auto limit = b.add("dyn.peakguard", {{0, 3}, {1, -1}});
    const auto out = b.add("io.audio-out");
    const auto macro = b.add("macro.nexus", {{0, .35f}, {1, .35f}, {2, 0}});
    const auto midi = b.add("io.midi-in");
    const auto play = b.add("inst.sketchpad", {{0, 0}});
    b.wire(seq, 0, bass, 0), b.wire(beat, 0, kit, 0), b.wire(kit, 1, split, 4), b.wire(split, 1, mixer, 0), b.wire(split, 2, comp, 1), b.wire(bass, 0, comp, 0), b.wire(comp, 0, mixer, 1), b.wire(kit, 0, mixer, 2);
    b.wire(chords, 0, harmony, 0), b.wire(harmony, 0, zones, 0), b.wire(zones, 0, arp, 0), b.wire(zones, 1, pad, 0), b.wire(arp, 0, lead, 0), b.wire(lead, 0, echo, 0), b.wire(echo, 0, mixer, 3), b.wire(pad, 0, mixer, 4);
    b.wire(midi, 0, play, 0), b.wire(play, 0, mixer, 5), b.wire(mixer, 1, verb, 0), b.wire(verb, 0, mixer, 8), b.wire(mixer, 0, limit, 0), b.wire(limit, 0, out, 0);
    b.rack.addMacro(macro, 0, bass, 4, .2f, .85f), b.rack.addMacro(macro, 0, lead, 101, .4f, 1.f), b.rack.addMacro(macro, 1, beat, 0, 0.f, 1.f), b.rack.addMacro(macro, 1, beat, 4, .08f, .45f), b.rack.addMacro(macro, 2, echo, 3, .4f, .9f);
    for (const auto& n : std::initializer_list<std::pair<DeviceId, const char*>>{{seq, "Bass line"}, {chords, "Chord roots"}, {macro, "Filter, Beat, Echo"}, {play, "Play me"}}) b.rack.find(n.first)->label = n.second;
    auto s = b.rack.snapshot();
    s.tempo = 112;
    return s;
}

RackState brokenLoops(const Registry& reg) {
    Builder b(reg);
    const auto loop = b.add("inst.slicework", {{0, 1}, {1, 1}, {2, 8}, {9, .12f}, {10, .15f}, {11, .1f}});
    for (int k = 0; k < 3; ++k) b.rack.setSample(loop, k, factoryLoop(reg, k));
    const auto lfo = b.add("mod.orbit", {{1, 1}, {2, 2}, {3, 1}, {11, 1}, {12, 7}, {13, 5}, {14, .5f}});
    const auto filter = b.add("fx.filter-bank", {{0, 0}, {1, 3500}, {2, .4f}, {4, .5f}});
    const auto dirt = b.add("fx.distortion", {{0, 2}, {1, 14}, {2, .4f}, {4, -9}, {5, .6f}});
    const auto seq = b.add("seq.pulse-matrix", {{1, 8}, {2, 8}, {3, .8f}});
    b.pattern(seq, 0, {36, 0, -36, 39, 0, 36, 34, 0});
    const auto bass = b.add("inst.hexafm", {{200, 4}, {1, 1}, {20, .5f}, {21, 1}, {26, 300}, {27, .1f}, {40, .3f}, {41, 2}, {46, 200}, {47, 0}, {60, .2f}, {61, 3}, {66, 90}, {67, 0}, {209, 2}, {208, 40}, {211, -4}});
    const auto glass = b.add("inst.tessera", {{0, 3}, {2, .4f}, {3, 5}, {7, 6}, {14, .5f}, {101, 5000}, {107, 400}, {109, .8f}, {110, 2600}, {133, -10}});
    const auto midi = b.add("io.midi-in");
    const auto space = b.add("fx.nebula", {{2, 6}, {30, .55f}, {31, .7f}, {34, .15f}, {35, .4f}, {38, .5f}});
    const auto mix = b.add("mix.studio8", {{0, .68f}, {10, .62f}, {20, .6f}});
    const auto limit = b.add("dyn.peakguard", {{0, 3}, {1, -1}});
    const auto out = b.add("io.audio-out");
    b.wire(loop, 0, filter, 0), b.wire(lfo, 0, filter, 1), b.wire(filter, 0, dirt, 0), b.wire(dirt, 0, mix, 0), b.wire(seq, 0, bass, 0), b.wire(bass, 0, mix, 1);
    b.wire(midi, 0, glass, 0), b.wire(glass, 0, space, 0), b.wire(space, 0, mix, 2), b.wire(mix, 0, limit, 0), b.wire(limit, 0, out, 0);
    b.rack.find(glass)->label = "Play me";
    auto s = b.rack.snapshot();
    s.tempo = 94;
    return s;
}

RackState stringsAndBars(const Registry& reg) {
    Builder b(reg);
    const auto midi = b.add("io.midi-in");
    const auto seq = b.add("seq.step-forge", {{0, 7}, {1, 11}, {2, .4f}, {10, 5}, {11, 8}, {13, 12}, {20, 3}, {21, 5}, {23, -12}});
    static constexpr int kNotes[3][7] = {{62, 65, 69, 72, 69, 65, 60}, {62, 67, 65, 69, 60, 0, 0}, {50, 53, 48, 0, 0, 0, 0}};
    static constexpr int kSteps[3] = {7, 5, 3};
    for (int l = 0; l < 3; ++l)
        for (int s = 0; s < kSteps[l]; ++s) {
            const int at = (l * 32 + s) * 5;
            b.rack.setData(seq, at, static_cast<float>(kNotes[l][s])), b.rack.setData(seq, at + 1, .5f + .08f * static_cast<float>((s * 3) % 5)), b.rack.setData(seq, at + 2, l ? 0.f : -.2f), b.rack.setData(seq, at + 3, l == 0 && s == 4 ? 1.f : 0.f), b.rack.setData(seq, at + 4, static_cast<float>(s % 3) * .3f);
        }
    const auto bars = b.add("inst.resonator", {{0, 2}, {1, 1}, {2, .5f}, {4, 2.2f}, {5, .4f}, {6, 1.8f}, {16, -4}});
    const auto strings = b.add("inst.resonator", {{0, 0}, {1, 0}, {2, .6f}, {3, .2f}, {4, 6}, {5, .25f}, {6, .5f}, {9, .5f}, {16, -4}});
    const auto echo = b.add("play.note-echo", {{0, 2}, {1, 9}, {2, 0}, {3, .5f}});
    const auto room = b.add("fx.chamber", {{0, 2}, {4, .4f}});
    const auto wide = b.add("fx.imager", {{2, 1.3f}});
    const auto mix = b.add("util.mixer4", {{0, .8f}, {1, .8f}});
    const auto out = b.add("io.audio-out");
    b.wire(seq, 0, bars, 0), b.wire(midi, 0, echo, 0), b.wire(echo, 0, strings, 0), b.wire(bars, 0, mix, 0), b.wire(strings, 0, mix, 1), b.wire(mix, 0, wide, 0), b.wire(wide, 0, room, 0), b.wire(room, 0, out, 0);
    b.rack.find(strings)->label = "Play me";
    auto s = b.rack.snapshot();
    s.tempo = 84;
    return s;
}

RackState emptyRack(const Registry& reg) {
    Builder b(reg);
    const auto midi = b.add("io.midi-in"), synth = b.add("inst.vortex"), out = b.add("io.audio-out");
    b.wire(midi, 0, synth, 0), b.wire(synth, 0, out, 0);
    return b.rack.snapshot();
}

// The first device takes the notes and the last one gives the sound, so a container can be wired in one go.
RackState finish(Builder& b, const char* name) {
    const int g = b.rack.addGroup(name);
    for (const auto& d : b.rack.devices()) d->group = g;
    return b.rack.snapshot();
}

RackState layeredKeys(const Registry& reg) {
    Builder b(reg);
    const auto z = b.add("macro.key-zones", {{14, 12}}), n = b.add("macro.nexus", {{0, .7f}, {1, .5f}, {2, .3f}}), a = b.add("inst.sketchpad", {{0, 0}}), s = b.add("inst.vortex", {{4, 5}, {5, .25f}, {101, 2200}, {104, .1f}, {107, 250}, {109, .9f}, {110, 1200}, {133, -9}}), m = b.add("mix.studio8", {{0, .65f}, {10, .45f}}), v = b.add("fx.space-verb", {{2, 2.6f}, {10, .25f}});
    b.wire(z, 0, a, 0), b.wire(z, 1, s, 0), b.wire(a, 0, m, 0), b.wire(s, 0, m, 1), b.wire(m, 0, v, 0);
    b.rack.addMacro(n, 0, a, 1, .3f, 1.f), b.rack.addMacro(n, 1, m, 10, 0.f, .8f), b.rack.addMacro(n, 2, v, 10, 0.f, .6f), b.rack.addMacro(n, 3, s, 107, .3f, .9f), b.rack.find(n)->label = "Tone, Strings, Space, Swell";
    return finish(b, "Layered keys");
}
RackState splitStage(const Registry& reg) {
    Builder b(reg);
    const auto z = b.add("macro.key-zones", {{1, 54}, {10, 55}, {20, 127}, {30, 127}}), n = b.add("macro.nexus", {{0, .4f}, {1, .5f}, {2, .3f}}), l = b.add("inst.lowline", {{3, .35f}, {4, 260}, {6, .5f}}), h = b.add("inst.spectra", {{0, 0}, {1, .6f}, {5, 3}, {16, .2f}, {101, 5000}, {128, 2}, {127, 50}, {133, -10}}), e = b.add("fx.delay-matrix", {{2, 6}, {10, 1}, {11, .4f}, {12, .3f}}), m = b.add("util.mixer4", {{0, .85f}, {1, .7f}});
    b.wire(z, 0, l, 0), b.wire(z, 1, h, 0), b.wire(h, 0, e, 0), b.wire(l, 0, m, 0), b.wire(e, 0, m, 1);
    b.rack.addMacro(n, 0, l, 4, .2f, .9f), b.rack.addMacro(n, 1, h, 1, 0.f, 1.f), b.rack.addMacro(n, 2, e, 12, 0.f, .6f), b.rack.find(n)->label = "Bass tone, Lead shape, Echo";
    return finish(b, "Split stage: bass and lead");
}
RackState pluckMachine(const Registry& reg) {
    Builder b(reg);
    const auto c = b.add("play.scale-chords", {{2, 4}}), n = b.add("macro.nexus", {{0, .4f}, {1, .5f}, {2, .4f}}), a = b.add("play.arp-engine", {{101, 2}, {102, 2}, {105, 7}, {115, 0}}), s = b.add("inst.resonator", {{2, .6f}, {4, 4}, {5, .25f}, {6, .8f}, {9, .4f}, {13, .8f}}), e = b.add("fx.nebula", {{30, .5f}, {31, .4f}, {38, .35f}});
    b.wire(c, 0, a, 0), b.wire(a, 0, s, 0), b.wire(s, 0, e, 0);
    b.rack.addMacro(n, 0, s, 5, 0.f, .8f), b.rack.addMacro(n, 0, s, 2, 1.f, .3f), b.rack.addMacro(n, 1, s, 4, .3f, .9f), b.rack.addMacro(n, 2, e, 38, 0.f, .7f), b.rack.find(n)->label = "Material, Ring, Space";
    return finish(b, "Pluck machine");
}
RackState wideDrift(const Registry& reg) {
    Builder b(reg);
    const auto z = b.add("macro.key-zones"), n = b.add("macro.nexus", {{0, .4f}, {1, .2f}, {2, .5f}}), h = b.add("mod.hub", {{0, .07f}, {10, .11f}, {110, 2}}), t = b.add("inst.tessera", {{0, 2}, {2, .06f}, {5, .3f}, {6, 1}, {101, 3000}, {107, 900}, {110, 3500}, {133, -4}}), s = b.add("inst.spectra", {{0, 6}, {5, 5}, {6, .4f}, {16, .3f}, {101, 2500}, {107, 1400}, {110, 3500}, {134, 9}, {135, 3}, {136, .5f}, {133, -12}}), m = b.add("util.mixer4", {{0, .8f}, {1, .8f}}), i = b.add("fx.imager", {{2, 1.5f}}), v = b.add("fx.chamber", {{0, 2}, {4, .4f}});
    b.wire(z, 0, t, 0), b.wire(z, 1, s, 0), b.wire(h, 0, t, 1), b.wire(h, 1, s, 1), b.wire(t, 0, m, 0), b.wire(s, 0, m, 1), b.wire(m, 0, i, 0), b.wire(i, 0, v, 0);
    b.rack.addMacro(n, 0, t, 101, .3f, 1.f), b.rack.addMacro(n, 0, s, 101, .3f, 1.f), b.rack.addMacro(n, 1, t, 5, 0.f, 1.f), b.rack.addMacro(n, 2, v, 4, 0.f, .8f), b.rack.find(n)->label = "Brightness, Scatter, Hall";
    return finish(b, "Wide drift");
}
RackState beatBox(const Registry& reg) {
    Builder b(reg);
    const auto d = b.add("play.drift", {{2, .15f}, {4, .2f}, {5, .12f}, {6, .6f}, {7, .3f}}), n = b.add("macro.nexus", {{0, .2f}, {1, .3f}, {2, .5f}, {3, .1f}}), k = b.add("inst.impact16", {{301, .4f}, {312, 3}, {313, .35f}}), x = b.add("fx.distortion", {{0, 2}, {1, 8}, {4, -4}, {5, .3f}}), c = b.add("dyn.clamp", {{0, -16}, {1, 3}, {2, 12}, {3, 120}, {5, 3}});
    b.wire(d, 0, k, 0), b.wire(k, 0, x, 0), b.wire(x, 0, c, 0);
    b.rack.addMacro(n, 0, d, 0, 0.f, 1.f), b.rack.addMacro(n, 0, d, 1, 0.f, .8f), b.rack.addMacro(n, 1, d, 4, .05f, .5f), b.rack.addMacro(n, 2, d, 6, 0.f, 1.f), b.rack.addMacro(n, 3, x, 5, 0.f, 1.f), b.rack.find(n)->label = "Style, Kick, Hats, Dirt";
    return finish(b, "Beat box");
}

}  // namespace

const std::vector<Combo>& combos() {
    static const std::vector<Combo> c = {{"Layered keys", "Electric piano and strings"}, {"Split stage", "Bass on the left hand, lead on the right"}, {"Pluck machine", "One key plays an arpeggiated chord on strings"}, {"Wide drift", "Two moving pads in a hall"}, {"Beat box", "A drum machine that plays itself"}};
    return c;
}
RackState buildCombo(const Registry& r, int i) {
    switch (i) { case 0: return layeredKeys(r); case 1: return splitStage(r); case 2: return pluckMachine(r); case 3: return wideDrift(r); default: return beatBox(r); }
}

RackState::Device presetState(const Preset& p) {
    RackState::Device d;
    d.type = p.type;
    for (const auto& v : p.values) d.params[v.first] = v.second;
    for (std::size_t lane = 0; lane < p.lanes.size(); ++lane)
        for (std::size_t k = 0; k < p.lanes[lane].size(); ++k) {
            const int n = p.lanes[lane][k], s = static_cast<int>(k), l = static_cast<int>(lane);
            const float note = static_cast<float>(std::abs(n)), vel = n ? (s % 4 ? 0.65f : 0.95f) : 0.f;
            if (d.type == "seq.step16") { d.params[100 + s] = n ? note : 60.f, d.params[200 + s] = vel; continue; }
            const bool forge = d.type == "seq.step-forge";
            const int at = forge ? (l * 32 + s) * 5 : s * 4;
            d.data[at] = note, d.data[at + 1] = vel;
            if (n < 0) d.data[at + (forge ? 3 : 2)] = 1.f;
        }
    return d;
}

bool applyFactory(Rack& rack, DeviceId id, const Preset& p) {
    auto x = presetState(p);
    const auto* d = rack.find(id);
    if (d && x.type == "seq.pulse-matrix" && x.type == d->desc.typeId) {
        const float pattern = d->params[0].load(), chain = d->params[6].load();
        const int bank = (static_cast<int>(pattern) - 1) * 32 * 4;
        std::map<int, float> all;
        for (int k = 0; k < d->desc.dataSize; ++k)
            if (const float v = d->data[static_cast<std::size_t>(k)].load(); v != 0.f && (k < bank || k >= bank + 128)) all[k] = v;
        for (const auto& v : x.data) all[bank + v.first] = v.second;
        x.data = std::move(all), x.params[0] = pattern, x.params[6] = chain;
    }
    return rack.applyPreset(id, x);
}

std::string choiceName(const std::string& type, const ParamDesc& p, int v) {
    static const Names division = {"4 bars", "2 bars", "1 bar", "1/2", "1/4 dot", "1/4", "1/8 dot", "1/4 trip", "1/8", "1/16 dot", "1/8 trip", "1/16", "1/16 trip", "1/32"};
    static const Names lfo = {"Sine", "Triangle", "Fall", "Rise", "Square", "Random", "Drift"};
    static const Names onOff = {"Off", "On"};
    static const Names drums = {"Kick", "Snare", "Clap", "Closed hat", "Open hat", "Tom", "Rim", "Bell", "Cymbal", "Zap", "Sample"};
    static const Names vaWave = {"Saw", "Pulse", "Triangle", "Sine", "Digital"};
    static const Names warp = {"None", "Sync", "Bend", "Mirror", "Squeeze", "Steps", "Phase"};
    static const Names filter = {"Low 24", "Low 12", "Band", "High", "Notch", "Comb +", "Comb -", "Vowel"};
    static const Names simple = {"Low 24", "Low 12", "Band", "High"};
    static const Names shaper = {"Off", "Sine", "Saturate", "Clip", "Quantise", "Noise"};
    static const Names play = {"Poly", "Mono", "Legato"};
    static const Names source = {"Off", "LFO 1", "LFO 2", "Filter env", "Mod env", "Velocity", "Key", "Mod wheel", "Pressure", "CV A", "CV B", "Random"};
    static const Names target = {"Off", "Pitch", "Pitch B", "Shape A", "Shape B", "Mix", "FM", "Cutoff", "Resonance", "Level", "Pan", "LFO 1 rate"};
    static const Names keys = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static const std::map<std::pair<std::string, int>, Names> exact = {
        {{"fx.distortion", 0}, {"Warm", "Tube", "Tape", "Overdrive", "Fuzz", "Clip", "Fold", "Rectify", "Bits", "Rate"}},
        {{"fx.patina", 0}, {"Reel", "Groove", "Cassette", "Wireless", "Handset", "Haze", "Damaged", "Arcade", "Newsreel", "Dictaphone", "Next door", "Megaphone", "Seasick", "Shellac", "Sampler", "Console"}},
        {{"fx.filter-bank", 0}, {"Low 24", "Low 12", "Band", "High", "Notch"}},
        {{"fx.chamber", 0}, {"Booth", "Room", "Hall", "Plate", "Spring", "Cloud", "My sample"}},
        {{"fx.delay-matrix", 14}, {"Rolls", "Opens input"}}, {{"util.recorder", 2}, {"Free", "1 bar", "2 bars", "4 bars", "8 bars"}}, {{"mod.hub", 81}, {"Random", "LFO 1", "LFO 2", "LFO 3", "LFO 4"}},
        {{"fx.voxmesh", 0}, {"8", "16", "24"}},
        {{"play.scale-chords", 1}, {"Chromatic", "Major", "Minor", "Dorian", "Phrygian", "Mixolydian", "Harmonic minor", "Major pentatonic", "Minor pentatonic", "Whole tone"}},
        {{"inst.resonator", 0}, {"String", "Pipe", "Bar", "Bell", "Plate", "Skin"}}, {{"inst.resonator", 1}, {"Pluck", "Mallet", "Breath", "Audio in"}},
        {{"inst.samplecore", 2}, {"Off", "Forward", "Back and forth"}}, {{"inst.slicework", 1}, {"Bar", "Beat", "1/16"}},
        {{"inst.slicework", 6}, {"Low", "Band", "High", "Notch"}}, {{"seq.step16", 0}, {"1/4", "1/8", "1/8 trip", "1/16", "1/16 trip", "1/32"}}, {{"mod.lfo", 1}, {"Sine", "Triangle", "Fall", "Square", "Random"}}};
    if (p.curve != ParamDesc::Stepped) return "";
    const auto pick = [&](const Names& n) { return v >= 0 && static_cast<std::size_t>(v) < n.size() ? std::string(n[static_cast<std::size_t>(v)]) : std::string(); };
    if (const auto it = exact.find({type, p.id}); it != exact.end()) return pick(it->second);
    if (type == "inst.sketchpad" && p.id == 0) return sketchName(v);
    const auto& n = p.name;
    const bool matrix = type == "inst.vortex" || type == "inst.spectra" || type == "inst.tessera";
    if (ends(n, "ivision") || (type == "mod.curve" && (p.id == 0 || ends(n, " length")))) return pick(division);
    if (ends(n, "able") && (matrix)) return dsp::Wavetables::name(v);
    if (ends(n, "LFO shape") || (n.rfind("LFO", 0) == 0 && ends(n, "shape"))) return pick(lfo);
    if (matrix) {
        if (ends(n, " wave")) return pick(vaWave);
        if (ends(n, "warp mode")) return pick(warp);
        if (n == "Filter mode") return pick(filter);
        if (n == "Shaper") return pick(shaper);
        if (ends(n, " source")) return pick(source);
        if (ends(n, " target")) return pick(target);
    }
    if (type == "inst.samplecore" && n == "Filter mode") return pick(simple);
    if (n == "Play mode") return pick(play);
    if (type == "inst.impact16" && ends(n, "model")) return pick(drums);
    if (type == "inst.impact16" && ends(n, " layer")) return v ? drums[static_cast<std::size_t>(std::min(v, 11) - 1)] : "Off";
    if (type == "mix.studio64" && ends(n, " bus")) return v ? "Bus " + std::to_string(v) : "Main";
    if (type == "mod.curve" && ends(n, " curve")) return pick({"A", "B", "C"});
    if (type == "mod.hub" && ends(n, "source")) return pick({"Off", "LFO 1", "LFO 2", "LFO 3", "LFO 4", "Env 1", "Env 2", "Hold", "Wander", "Velocity", "Key", "Mod wheel", "Pressure", "CV A", "CV B"});
    if (type == "inst.impact16" && ends(n, "output")) return v ? "Direct " + std::to_string(v) : "Main";
    if (type == "inst.slicework" && ends(n, "output")) return v ? "Direct " + std::to_string(v) : "Main";
    if (type == "play.arp-engine" && ends(n, "mode")) return pick({"Up", "Down", "Up and down", "Random", "As played", "Chord"});
    if (type == "play.scale-chords" && p.id == 0) return pick(keys);
    if (ends(n, "root key") || ends(n, "low key") || ends(n, "high key") || (type == "seq.step16" && n.rfind("Note", 0) == 0)) return pick(keys).empty() ? std::string(keys[static_cast<std::size_t>(((v % 12) + 12) % 12)]) + std::to_string(v / 12 - 1) : std::string(keys[static_cast<std::size_t>(v % 12)]) + std::to_string(v / 12 - 1);
    if (p.min == 0.f && p.max == 1.f) return pick(onOff);
    return "";
}

std::shared_ptr<const Sample> factoryLoop(const Registry& reg, int index) {
    static std::array<std::shared_ptr<const Sample>, 3> made;  // control thread only
    index = std::clamp(index, 0, 2);
    auto& slot = made[static_cast<std::size_t>(index)];
    if (slot) return slot;
    struct L { float x, y, kick, snare, hat, perc, swing, bpm; };
    static constexpr L kL[3] = {{.15f, .3f, .3f, .22f, .7f, .35f, .2f, 94}, {.75f, .8f, .45f, .25f, .62f, .5f, .35f, 94}, {.4f, 1.f, .38f, .3f, .85f, .62f, .1f, 94}};
    static constexpr const char* kNames[3] = {"Dust 94", "Shuffle 94", "Rattle 94"};
    const auto& l = kL[index];
    Engine e(reg);
    e.prepare(48000);
    auto& r = e.rack();
    const auto beat = r.add("play.drift"), kit = r.add("inst.impact16"), dirt = r.add("fx.patina"), out = r.add("io.audio-out");
    for (const auto& s : std::initializer_list<std::pair<int, float>>{{0, l.x}, {1, l.y}, {2, l.swing}, {4, l.kick}, {5, l.snare}, {6, l.hat}, {7, l.perc}, {3, .3f}}) r.setParam(beat, s.first, s.second);
    r.setParam(kit, 101, static_cast<float>(-2 + 2 * index)), r.setParam(kit, 111, static_cast<float>(index)), r.setParam(kit, 134, .8f), r.setParam(kit, 184, .4f), r.setParam(dirt, 0, static_cast<float>(index)), r.setParam(dirt, 1, .5f);
    r.connect(beat, 0, kit, 0), r.connect(kit, 0, dirt, 0), r.connect(dirt, 0, out, 0);
    e.setTempo(static_cast<double>(l.bpm)), e.setPlaying(true), e.start();
    const int late = e.latency(), n = static_cast<int>(48000 * 60.0 / static_cast<double>(l.bpm) * 8);
    std::vector<float> a(static_cast<std::size_t>(n + late)), c(a);
    float* o[2] = {a.data(), c.data()};
    e.render(nullptr, o, n + late);
    e.stop();
    a.erase(a.begin(), a.begin() + late), c.erase(c.begin(), c.begin() + late);
    return slot = Sample::create(kNames[index], 48000, std::move(a), std::move(c));
}

const std::vector<Template>& templates() {
    static const std::vector<Template> t = {{"Night drive", "Bass, beat, arpeggio and pad, with three macro knobs"}, {"Broken loops", "Sliced drum loops, FM bass and a grain synth to play"}, {"Strings and bars", "Modelled marimba in three metres, and a plucked string to play"}, {"Fresh rack", "One synthesizer, ready to patch"}};
    return t;
}

RackState buildTemplate(const Registry& r, int index) {
    switch (index) {
        case 0: return nightDrive(r);
        case 1: return brokenLoops(r);
        case 2: return stringsAndBars(r);
        default: return emptyRack(r);
    }
}

}  // namespace vektur
