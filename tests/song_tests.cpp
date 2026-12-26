// The song: timing, looping, recording, editing, automation, saving and rendering.
#include <cmath>
#include <cstdio>
#include <map>

#include "Harness.h"
#include "vektur/Bounce.h"
#include "vektur/Project.h"

using namespace vektur;

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) std::printf("    FAIL line %d: %s\n", __LINE__, #x), ++failures; } while (0)

double level(const std::vector<float>& x, std::size_t from, std::size_t n) {
    double e = 0.0;
    for (std::size_t i = from; i < from + n; ++i) e += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    return std::sqrt(e / static_cast<double>(n));
}

struct Heard { std::int64_t at; int note; bool on; float velocity; bool operator==(const Heard& o) const { return at == o.at && note == o.note && on == o.on && velocity == o.velocity; } };
std::vector<Heard>* ears = nullptr;
struct Ear : Processor {  // writes down exactly what an instrument would receive, and when
    void prepare(double) override {}
    void reset() override {}
    void process(const ProcessContext& c, Io& io) override {
        EventCursor e(io.in(0).events, c.offset);
        int last = c.offset;
        while (const auto* x = e.take(c.end() - 1)) {
            if (x->offset < last) std::printf("    FAIL events out of order\n"), ++failures;
            last = x->offset;
            if (x->type == Event::NoteOn || x->type == Event::NoteOff) ears->push_back({c.position + x->offset - c.offset, x->number, x->type == Event::NoteOn, x->value});
        }
        for (int i = c.offset; i < c.end(); ++i) io.out(0).audio.ch[0][i] = io.param(0);
    }
};

struct Rig {
    Harness h;
    std::vector<Heard> heard;
    DeviceId ear, out;
    explicit Rig(double rate = 48000.0) : h(rate) {
        ears = &heard;
        h.registry.add({"t.ear", "Ear", {{0, "Level", 0.f, 1.f, 0.f}, {1, "Steps", 0.f, 4.f, 0.f, ParamDesc::Stepped}, {2, "Cutoff", 20.f, 20000.f, 1000.f, ParamDesc::Log}}, {{0, "MIDI", Signal::Midi}}, {{0, "A", Signal::Audio}}}, [] { return std::make_unique<Ear>(); });
        ear = h.rack().add("t.ear"), out = h.rack().add("io.audio-out");
        h.rack().connect(ear, 0, out, 0);
    }
    void song(std::vector<SongNote> notes, double length = 4.0, double repeat = 0.0, double clip = 4.0) {
        Song s;
        s.tracks.push_back({1, ear, "Track", false, false, {{2, 0.0, length, repeat, "Clip", std::move(notes)}}});
        s.loopEnd = clip;
        h.rack().setSong(s);
    }
    std::vector<Heard> ons() const { std::vector<Heard> r; for (const auto& x : heard) if (x.on) r.push_back(x); return r; }
    void nothingStuck() {
        std::map<int, int> n;
        for (const auto& x : heard) { n[x.note] += x.on ? 1 : -1; if (n[x.note] < 0) std::printf("    FAIL note %d released twice\n", x.note), ++failures; }
        for (const auto& x : n) if (x.second) std::printf("    FAIL note %d left sounding\n", x.first), ++failures;
    }
};

void timing() {
    for (const double rate : {44100.0, 48000.0, 96000.0}) {
        std::vector<Heard> first;
        for (const int block : {64, 1, 17, 480, 1024, 4096}) {
            Rig r(rate);
            std::vector<SongNote> notes;
            for (int k = 0; k < 16; ++k) notes.push_back({k * 0.25, 0.25, 60 + k, 0.5f});
            for (int k = 0; k < 12; ++k) notes.push_back({k / 3.0, 0.1, 40 + k, 1.f});
            r.song(notes, 8.0, 4.0);
            r.h.engine->setTempo(133.0), r.h.engine->setPlaying(true), r.h.engine->start();
            r.h.render(static_cast<int>(rate * 4), block);
            CHECK(r.ons().size() == 56);
            r.nothingStuck();
            for (const auto& x : r.ons())
                if (x.note >= 60) {
                    const double beat = (x.note - 60) * 0.25, spb = rate * 60.0 / 133.0;
                    const double early = static_cast<double>(x.at) - beat * spb, late = static_cast<double>(x.at) - (beat + 4.0) * spb;
                    CHECK((early >= -0.01 && early < 1.01) || (late >= -0.01 && late < 1.01));
                }
            if (first.empty()) first = r.heard; else CHECK(first == r.heard);
        }
    }
}

void looping() {
    std::vector<Heard> first;
    for (const int block : {64, 7, 512, 3000}) {
        Rig r;
        r.song({{0.0, 0.5, 60, 1.f}, {3.99999, 1.0, 61, 1.f}, {2.0, 9.0, 62, 1.f}, {5.0, 1.0, 63, 1.f}}, 8.0);
        auto s = r.h.rack().song();
        s.loop = true, s.loopEnd = 4.0;
        r.h.rack().setSong(s), r.h.engine->setTempo(120.0), r.h.engine->setPlaying(true), r.h.engine->start();
        r.h.render(96000 * 5, block);
        const auto on = r.ons();
        CHECK(on.size() == 15);
        for (std::size_t k = 0; k < on.size(); k += 3) CHECK(on[k].at == static_cast<std::int64_t>(k / 3) * 96000 && on[k].note == 60);  // no drift, first beat never lost
        r.h.engine->setPlaying(false), r.h.render(64);
        r.nothingStuck();
        if (first.empty()) first = r.heard; else CHECK(first == r.heard);
        CHECK(r.h.engine->songPosition() >= 0.0 && r.h.engine->songPosition() <= 4.0);
    }
}

void changesWhilePlaying() {
    Rig r;
    std::vector<SongNote> notes;
    for (int k = 0; k < 256; ++k) notes.push_back({k * 0.125, 0.2, 36 + k % 48, 0.7f});
    r.song(notes, 32.0);
    r.h.engine->setPlaying(true), r.h.engine->start();
    std::mt19937 rng(5);
    double tempo = 120.0;
    while (r.h.engine->songPosition() < 32.5) {  // a tempo ride must not drop or repeat a note
        tempo = 60.0 + static_cast<double>(rng() % 200);
        r.h.engine->setTempo(tempo), r.h.render(100 + static_cast<int>(rng() % 900), 1 + static_cast<int>(rng() % 700)), r.h.clear();
    }
    CHECK(r.ons().size() == 256);
    for (std::size_t k = 0; k < r.ons().size(); ++k) if (r.ons()[k].note != 36 + static_cast<int>(k) % 48) { CHECK(false); break; }
    r.nothingStuck();
    // Edits, mutes, deletes and jumps while notes sound
    for (int k = 0; k < 600; ++k) {
        auto s = r.h.rack().song();
        const int what = static_cast<int>(rng() % 7);
        if (what == 0 && !s.tracks.empty()) s.tracks[0].mute = !s.tracks[0].mute;
        if (what == 1) s.tracks.push_back({0, r.ear, "More", false, false, {{0, 0.0, 32.0, 0.0, "", {{static_cast<double>(rng() % 32), 3.0, 100, 1.f}}}}});
        if (what == 2 && s.tracks.size() > 1) s.tracks.pop_back();
        if (what == 3) r.h.engine->locate(static_cast<double>(rng() % 30));
        if (what == 4) s.loop = !s.loop, s.loopStart = rng() % 20, s.loopEnd = s.loopStart + 1;
        if (what == 5) r.h.engine->setPlaying(rng() % 4 != 0);
        if (what == 6 && !s.tracks.empty() && !s.tracks[0].clips.empty()) transpose(s.tracks[0].clips[0], rng() % 2 ? 1 : -1);
        r.h.rack().setSong(s), r.h.render(1 + static_cast<int>(rng() % 3000), 1 + static_cast<int>(rng() % 600)), r.h.clear();
    }
    r.h.engine->setPlaying(false), r.h.render(256);
    r.nothingStuck();
}

void withCables() {  // a sequencer patched to the same instrument carries on; both arrive in order
    Rig r;
    const auto seq = r.h.rack().add("seq.step16");
    for (int k = 0; k < 16; ++k) r.h.rack().setParam(seq, 200 + k, 0.8f);
    r.h.rack().connect(seq, 0, r.ear, 0);
    r.song({{0.1, 0.5, 90, 1.f}, {1.3, 0.5, 91, 1.f}});
    r.h.engine->setPlaying(true), r.h.engine->start(), r.h.render(96000);
    int sung = 0, stepped = 0;
    for (const auto& x : r.ons()) (x.note >= 90 ? sung : stepped)++;
    std::printf("    %d from the song, %d from the sequencer\n", sung, stepped);
    CHECK(sung == 2 && stepped > 2);
    r.h.rack().remove(r.ear), r.h.engine->commit(), r.h.render(9600);  // the track outlives its instrument
    CHECK(r.h.rack().song().tracks.size() == 1 && r.h.rack().song().tracks[0].device == 0);
}

void recording() {
    Rig r;
    r.song({}, 4.0);
    auto s = r.h.rack().song();
    s.tracks[0].clips.clear(), s.loop = true, s.loopEnd = 4.0, r.h.rack().setSong(s);
    auto& e = *r.h.engine;
    e.setTempo(120.0), e.setCountIn(4), e.setRecording(true), e.start(), e.setPlaying(true);
    Take t;
    t.begin(r.h.rack().song());
    const auto run = [&](int n) { r.h.render(n, 64); for (Captured c; e.captured(c);) t.add(c); };
    run(48000);
    CHECK(e.songPosition() == 0.0 && level(r.h.L, 0, 48000) > 0.001);  // the count is heard, the song waits
    run(95000 - 48000 + 64 - 95000 % 64);
    e.play(r.ear, {0x90, 60, 127}), run(1024);                         // a hair early: lands on beat one
    run(24000 - 1024), e.play(r.ear, {0x80, 60, 0}), run(24000);
    e.play(r.ear, {0x90, 64, 64}), run(72000), e.play(r.ear, {0x80, 64, 0}), run(6400);  // held across the loop
    e.play(r.ear, {0x90, 67, 100}), run(9600);
    const int id = t.finish(s, 1, e.songPosition());
    CHECK(id && s.tracks[0].clips.size() == 1);
    if (!id) return;
    const auto& c = *s.clip(id);
    CHECK(c.at == 0.0 && c.length == 4.0 && c.notes.size() == 3);
    const auto at = [&](int note) { for (const auto& n : c.notes) if (n.note == note) return n; return SongNote{}; };
    CHECK(at(60).at == 0.0 && std::fabs(at(60).length - 1.0) < 0.1);
    CHECK(std::fabs(at(64).at - 2.0) < 0.1 && std::fabs(at(64).at + at(64).length - 4.0) < 1e-3);
    CHECK(at(67).at > 0.2 && at(67).at < 1.8 && std::fabs(at(67).length - 0.4) < 0.1);
    CHECK(std::fabs(at(64).velocity - 64.f / 127.f) < 1e-4f);
    // A second take over the first joins it, keeps its id and loses nothing
    CHECK(addPerformance(s, 1, {{5.0, 0.5, 72, 1.f}, {3.0, 0.5, 71, 1.f}}, 3.0, 5.5) == id);
    CHECK(s.tracks[0].clips.size() == 1 && s.clip(id)->length == 8.0 && s.clip(id)->notes.size() == 5);
}

void editing() {
    Song s;
    s.tracks.push_back({1, 1, "A", false, false, {{2, 4.0, 6.0, 2.0, "Riff", {{0.0, 1.0, 60, 1.f}, {1.5, 1.0, 62, 1.f}}}}});
    normalise(s);
    CHECK(flatten(*s.clip(2)).size() == 6 && flatten(*s.clip(2)).back().at == 9.5 && flatten(*s.clip(2)).back().length == 0.5);
    const auto before = flatten(*s.clip(2));
    const int right = splitClip(s, 2, 7.0);
    CHECK(right && s.clip(2)->length == 3.0 && s.clip(right)->at == 7.0 && s.clip(right)->length == 3.0);
    CHECK(flatten(*s.clip(2)).size() + flatten(*s.clip(right)).size() == before.size());
    CHECK(!splitClip(s, 2, 4.0) && !splitClip(s, 2, 99.0));
    SongClip c;
    c.repeat = 4.0, c.notes = {{0.27, 0.2, 60, 1.f}, {3.95, 0.2, 61, 1.f}, {1.0, 0.2, 62, 1.f}};
    quantise(c, 0.25, 1.f);
    CHECK(c.notes[0].at == 0.0 && c.notes[0].note == 61 && c.notes[1].at == 0.25 && c.notes[2].at == 1.0);
    c.notes = {{0.3, 0.2, 60, 1.f}}, quantise(c, 0.25, 0.5f);
    CHECK(std::fabs(c.notes[0].at - 0.275) < 1e-9);
    c.notes = {{0.0, 1.0, 120, 1.f}}, transpose(c, 12);
    CHECK(c.notes[0].note == 120);
    transpose(c, -12);
    CHECK(c.notes[0].note == 108);
}

void automation() {
    Song s;
    std::vector<SongPoint> ramp;
    for (int k = 0; k <= 400; ++k) ramp.push_back({k * 0.01, static_cast<float>(k) / 400.f});
    writeAutomation(s, 1, 0, ramp);
    CHECK(s.lanes.size() == 1 && s.lanes[0].points.size() == 2);  // a straight move needs two points
    writeAutomation(s, 1, 0, {{1.0, 0.9f}, {2.0, 0.9f}});
    const auto& p = s.lanes[0].points;
    CHECK(std::fabs(valueAt(p, 0.5, false) - 0.125f) < 0.01f && valueAt(p, 1.5, false) == 0.9f && std::fabs(valueAt(p, 3.0, false) - 0.75f) < 0.01f);
    CHECK(valueAt({{0.0, 0.2f}, {1.0, 0.8f}}, 0.99, true) == 0.2f);
    std::vector<float> first;
    for (const int block : {64, 33, 1000}) {
        Rig r;
        Song x;
        x.lanes = {{r.ear, 0, true, {{0.0, 0.f}, {4.0, 1.f}}}, {r.ear, 1, true, {{0.0, 0.f}, {2.0, 1.f}}}, {r.ear, 2, true, {{0.0, 0.f}, {2.0, 1.f}}}, {99, 0, true, {{0.0, 1.f}}}};
        r.h.rack().setSong(x), r.h.engine->setPlaying(true), r.h.engine->start(), r.h.render(24000, block);
        CHECK(std::fabs(r.h.rack().param(r.ear, 0) - 0.25f) < 0.001f && r.h.rack().param(r.ear, 1) == 0.f && std::fabs(r.h.rack().param(r.ear, 2) - 632.5f) < 8.f);
        r.h.render(25000, block);
        CHECK(r.h.rack().param(r.ear, 1) == 4.f);
        if (first.empty()) first = r.h.L; else CHECK(first == r.h.L);
    }
}

void saving() {
    Rig r;
    r.song({{0.123456, 0.333333, 60, 0.7f}, {1.0, 1.0, 64, 1.f}}, 8.0, 4.0);
    auto s = r.h.rack().song();
    s.tracks[0].name = "Bass \"one\"", s.tracks[0].solo = true, s.loop = true, s.loopStart = 1.0, s.loopEnd = 5.0;
    s.lanes.push_back({r.ear, 2, false, {{0.0, 0.25f}, {2.0, 0.5f}}});
    r.h.rack().setSong(s);
    const auto text = songText(r.h.rack().song());
    RackState back;
    std::vector<std::string> notes;
    std::string error;
    CHECK(readProject(writeProject(r.h.rack().snapshot()).json, nullptr, back, notes, error) && songText(back.song) == text);
    Song only;
    CHECK(readSong(text, only) && songText(only) == text && !readSong("[1,2", only));
    r.h.rack().setSong({}), r.h.rack().restore(back);  // undo
    CHECK(songText(r.h.rack().song()) == text);
    // Damage must never get through
    CHECK(readSong(R"({"loop":[1,9,2],"tracks":[{"id":1,"device":-4,"clips":[{"id":1,"at":-5,"length":1e99,"repeat":1e-9,"notes":[[-1,1,60,1],[0,1,999,1],[0,-3,60,9],["x"]]}]},{"id":1}],"lanes":[{"device":1,"param":0,"points":[[2,5],[1,-1]]},{"device":1,"param":0}]})", only));
    CHECK(only.tracks[0].id != only.tracks[1].id && only.tracks[0].clips[0].at == 0.0 && only.tracks[0].clips[0].notes.size() == 1 && only.tracks[0].clips[0].notes[0].velocity == 1.f);
    CHECK(only.loopEnd > only.loopStart && only.lanes.size() == 1 && only.lanes[0].points[0].at == 1.0 && only.lanes[0].points[1].value == 1.f);
}

void rendering() {
    Harness h;
    auto& r = h.rack();
    const auto v = r.add("inst.vortex"), l = r.add("dyn.peakguard"), out = r.add("io.audio-out");
    r.connect(v, 0, l, 0), r.connect(l, 0, out, 0);
    Song s;
    s.tracks.push_back({1, v, "", false, false, {{2, 0.0, 4.0, 0.0, "", {{0.0, 0.5, 60, 1.f}, {3.0, 1.0, 67, 1.f}}}}});
    s.loop = true, s.loopEnd = 1.0;  // a loop is for working, not for the finished file
    r.setSong(s);
    auto state = r.snapshot();
    state.tempo = 120.0;
    std::vector<float> whole, L(1000), R(1000);
    Bounce b(h.registry, state, 48000.0, 0.0, 4.0, 1.0);
    CHECK(b.frames() == 144000);
    while (const int n = b.next(L.data(), R.data(), 1000)) whole.insert(whole.end(), L.begin(), L.begin() + n);
    CHECK(whole.size() == 144000);
    CHECK(level(whole, 0, 9600) > 0.02 && level(whole, 60000, 9600) < 0.001 && level(whole, 73000, 9600) > 0.02 && level(whole, 140000, 4000) < 0.001);
    std::vector<float> again;
    Bounce c(h.registry, state, 48000.0, 0.0, 4.0, 1.0);
    while (const int n = c.next(L.data(), R.data(), 333)) again.insert(again.end(), L.begin(), L.begin() + n);
    CHECK(whole == again);
}
}  // namespace

int main() {
    const std::pair<const char*, void (*)()> all[] = {{"Notes land on the right sample at any buffer size", timing}, {"Loops never drift, lose or hang a note", looping}, {"Tempo rides, edits, mutes and jumps", changesWhilePlaying}, {"Songs and patched sequencers together", withCables}, {"Count-in, recording and overdubs", recording}, {"Splitting, quantising, transposing", editing}, {"Automation", automation}, {"Saving, undo and damaged files", saving}, {"Rendering to audio", rendering}};
    for (const auto& t : all) std::printf("%s\n", t.first), t.second();
    std::printf("%s\n", failures ? "SOME TESTS FAILED" : "All tests passed");
    return failures != 0;
}
