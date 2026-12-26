#include <algorithm>

#include "vektur/Bounce.h"
#include "vektur/Engine.h"
#include "vektur/Factory.h"
#include "vektur/Project.h"
#include "vektur/vektur.h"

using namespace vektur;

struct vk_engine {
    Registry registry;
    std::vector<std::string> types;
    std::unique_ptr<Engine> engine;
    std::string text, notes;
    Take take;
    std::unique_ptr<Bounce> bounce;
    std::vector<RackState> undo, redo;
    std::vector<std::pair<std::string, std::shared_ptr<const Sample>>> library;
    void remember(const std::shared_ptr<const Sample>& s) {
        for (const auto& l : library) if (l.second == s) return;
        const auto file = sampleFileName(*s);
        for (const auto& l : library) if (l.first == file) return;
        library.push_back({file, s});
    }
    bool parse(const char* json, RackState& s, std::string& error) {
        gather(), notes.clear();
        std::vector<std::string> said;
        const auto find = [this](const std::string& f) -> std::shared_ptr<const Sample> { for (const auto& l : library) if (l.first == f) return l.second; return nullptr; };
        const bool ok = readProject(json ? json : "", find, s, said, error);
        for (const auto& n : said) notes += n + "\n";
        return ok;
    }
    void gather() { for (const auto& d : engine->rack().devices()) for (const auto& s : d->samples) if (s) remember(s); }
    RackState state() const { auto s = engine->rack().snapshot(); s.tempo = engine->tempo(); return s; }
    const char* say(std::string s) { text = std::move(s); return text.c_str(); }
    void open(const RackState& s) {
        notes.clear();
        for (const auto& n : engine->rack().restore(s)) notes += n + "\n";
        engine->setTempo(s.tempo), engine->commit();
    }
    vk_engine() {
        registerAllDevices(registry);
        types = registry.types();
        engine = std::make_unique<Engine>(registry);
    }
};

namespace {
template <typename V>
bool within(const V& v, int32_t i) { return i >= 0 && static_cast<std::size_t>(i) < v.size(); }
const Instance* device(const vk_engine* e, uint32_t id) { return e->engine->rack().find(id); }
const Preset* presetAt(const vk_engine* e, uint32_t d, int32_t i) {
    const auto* x = device(e, d);
    for (const auto& p : presets()) if (x && i >= 0 && x->desc.typeId == p.type && i-- == 0) return &p;
    return nullptr;
}
const char* message(ConnectResult r) { return r == ConnectResult::Ok ? nullptr : describe(r); }
}  // namespace

extern "C" {

vk_engine* vk_create(void) { return new vk_engine; }
void vk_destroy(vk_engine* e) { delete e; }
void vk_prepare(vk_engine* e, double sr) { e->engine->prepare(sr); }
void vk_start(vk_engine* e) { e->engine->start(); }
void vk_stop(vk_engine* e) { e->engine->stop(); }
void vk_commit(vk_engine* e) { e->engine->commit(); }
bool vk_pump(vk_engine* e) { return e->engine->pump(); }

int32_t vk_type_count(const vk_engine* e) { return static_cast<int32_t>(e->types.size()); }
const char* vk_type_id(const vk_engine* e, int32_t i) { return within(e->types, i) ? e->types[static_cast<std::size_t>(i)].c_str() : nullptr; }

uint32_t vk_add(vk_engine* e, const char* t) { return t ? e->engine->rack().add(t) : 0; }
bool vk_remove(vk_engine* e, uint32_t d) { return e->engine->rack().remove(d); }
int32_t vk_device_count(const vk_engine* e) { return static_cast<int32_t>(e->engine->rack().devices().size()); }
uint32_t vk_device_at(const vk_engine* e, int32_t i) {
    const auto& d = e->engine->rack().devices();
    return within(d, i) ? d[static_cast<std::size_t>(i)]->id : 0;
}
const char* vk_device_type(const vk_engine* e, uint32_t d) { auto* x = device(e, d); return x ? x->desc.typeId.c_str() : nullptr; }
const char* vk_device_name(const vk_engine* e, uint32_t d) { auto* x = device(e, d); return x ? x->desc.name.c_str() : nullptr; }
int32_t vk_param_count(const vk_engine* e, uint32_t d) { auto* x = device(e, d); return x ? static_cast<int32_t>(x->desc.params.size()) : 0; }
bool vk_param_at(const vk_engine* e, uint32_t d, int32_t i, vk_param_info* o) {
    auto* x = device(e, d);
    if (!x || !o || !within(x->desc.params, i)) return false;
    const auto& p = x->desc.params[static_cast<std::size_t>(i)];
    *o = {p.id, p.name.c_str(), p.unit.c_str(), p.min, p.max, p.def, static_cast<vk_curve>(p.curve)};
    return true;
}
int32_t vk_port_count(const vk_engine* e, uint32_t d, bool out) {
    auto* x = device(e, d);
    return x ? static_cast<int32_t>((out ? x->desc.outputs : x->desc.inputs).size()) : 0;
}
bool vk_port_at(const vk_engine* e, uint32_t d, bool out, int32_t i, vk_port_info* o) {
    auto* x = device(e, d);
    if (!x || !o) return false;
    const auto& ports = out ? x->desc.outputs : x->desc.inputs;
    if (!within(ports, i)) return false;
    const auto& p = ports[static_cast<std::size_t>(i)];
    *o = {p.name.c_str(), static_cast<vk_signal>(p.signal)};
    return true;
}

const char* vk_connect(vk_engine* e, uint32_t a, int32_t o, uint32_t b, int32_t i, uint32_t* id) {
    return message(e->engine->rack().connect(a, o, b, i, id));
}
const char* vk_check(const vk_engine* e, uint32_t a, int32_t o, uint32_t b, int32_t i) {
    return message(e->engine->rack().check(a, o, b, i));
}
bool vk_disconnect(vk_engine* e, uint32_t c) { return e->engine->rack().disconnect(c); }
int32_t vk_cable_count(const vk_engine* e) { return static_cast<int32_t>(e->engine->rack().cables().size()); }
bool vk_cable_at(const vk_engine* e, int32_t i, vk_cable_info* o) {
    const auto& c = e->engine->rack().cables();
    if (!o || !within(c, i)) return false;
    const auto& x = c[static_cast<std::size_t>(i)];
    const auto fb = e->engine->feedbackCables();
    *o = {x.id, x.from, x.to, x.outPort, x.inPort, std::find(fb.begin(), fb.end(), x.id) != fb.end()};
    return true;
}

bool vk_set_param(vk_engine* e, uint32_t d, int32_t p, float v) { return e->engine->rack().setParam(d, p, v); }
float vk_get_param(const vk_engine* e, uint32_t d, int32_t p) { return e->engine->rack().param(d, p); }
void vk_set_playing(vk_engine* e, bool p) { e->engine->setPlaying(p); }
void vk_set_tempo(vk_engine* e, double b) { e->engine->setTempo(b); }
void vk_locate(vk_engine* e, double p) { e->engine->locate(p); }
bool vk_send_midi(vk_engine* e, uint8_t s, uint8_t a, uint8_t b) { return e->engine->sendMidi({s, a, b}); }
bool vk_play(vk_engine* e, uint32_t d, uint8_t s, uint8_t a, uint8_t b) { return e->engine->play(d, {s, a, b}); }
int32_t vk_latency(const vk_engine* e) { return e->engine->latency(); }
void vk_take_meter(vk_engine* e, float* l, float* r) {
    const auto m = e->engine->takeMeter();
    if (l) *l = m.peak[0];
    if (r) *r = m.peak[1];
}

double vk_song_position(const vk_engine* e) { return e->engine->songPosition(); }
double vk_tempo(const vk_engine* e) { return e->engine->tempo(); }
const char* vk_choice_name(vk_engine* e, uint32_t d, int32_t i, int32_t v) {
    auto* x = device(e, d);
    return x && within(x->desc.params, i) ? e->say(choiceName(x->desc.typeId, x->desc.params[static_cast<std::size_t>(i)], v)) : "";
}
const char* vk_type_name(vk_engine* e, int32_t i) { return within(e->types, i) ? e->registry.find(e->types[static_cast<std::size_t>(i)])->name.c_str() : ""; }
bool vk_set_label(vk_engine* e, uint32_t d, const char* s) { auto* x = e->engine->rack().find(d); if (x && s) x->label = s; return x && s; }
const char* vk_label(vk_engine* e, uint32_t d) { auto* x = device(e, d); return x ? x->label.c_str() : ""; }
bool vk_move(vk_engine* e, uint32_t d, int32_t i) { return e->engine->rack().move(d, i); }
int32_t vk_data_size(const vk_engine* e, uint32_t d) { auto* x = device(e, d); return x ? x->desc.dataSize : 0; }
bool vk_set_data(vk_engine* e, uint32_t d, int32_t i, float v) { return e->engine->rack().setData(d, i, v); }
float vk_get_data(const vk_engine* e, uint32_t d, int32_t i) { auto* x = device(e, d); return x && i >= 0 && i < x->desc.dataSize ? x->data[static_cast<std::size_t>(i)].load() : 0.f; }
int32_t vk_sample_slots(const vk_engine* e, uint32_t d) { auto* x = device(e, d); return x ? x->desc.sampleSlots : 0; }
const char* vk_sample_name(vk_engine* e, uint32_t d, int32_t i) { auto* x = device(e, d); return x && within(x->samples, i) && x->samples[static_cast<std::size_t>(i)] ? x->samples[static_cast<std::size_t>(i)]->name.c_str() : ""; }
int32_t vk_sample_slices(const vk_engine* e, uint32_t d, int32_t i) { auto* x = device(e, d); return x && within(x->samples, i) && x->samples[static_cast<std::size_t>(i)] ? static_cast<int32_t>(x->samples[static_cast<std::size_t>(i)]->slices.size()) : 0; }
bool vk_set_sample(vk_engine* e, uint32_t d, int32_t i, const char* n, double rate, const float* l, const float* r, int32_t frames) {
    if (!l || frames < 1) return false;
    auto s = Sample::create(n ? n : "Sample", rate, std::vector<float>(l, l + frames), r ? std::vector<float>(r, r + frames) : std::vector<float>());
    return s && e->engine->rack().setSample(d, i, std::move(s));
}
const char* vk_load_wav(vk_engine* e, uint32_t d, int32_t i, const char* path) {
    std::string error;
    auto s = Sample::readWav(path ? path : "", &error);
    if (!s) return e->say(error);
    return e->engine->rack().setSample(d, i, std::move(s)) ? nullptr : "This device has no such sample slot";
}
bool vk_clear_sample(vk_engine* e, uint32_t d, int32_t i) { return e->engine->rack().setSample(d, i, nullptr); }
const char* vk_song_text(vk_engine* e) { return e->say(songText(e->engine->rack().song())); }
bool vk_set_song_text(vk_engine* e, const char* j) {
    Song s;
    if (!j || !readSong(j, s)) return false;
    e->engine->rack().setSong(std::move(s)), e->engine->pump();
    return true;
}
double vk_song_length(const vk_engine* e) { return e->engine->rack().song().length(); }
int32_t vk_split_clip(vk_engine* e, int32_t c, double at) {
    auto s = e->engine->rack().song();
    const int id = splitClip(s, c, at);
    if (id) e->engine->rack().setSong(std::move(s)), e->engine->pump();
    return id;
}
bool vk_quantise_clip(vk_engine* e, int32_t c, double grid, float strength) {
    auto s = e->engine->rack().song();
    auto* x = s.clip(c);
    if (x) quantise(*x, grid, strength), e->engine->rack().setSong(std::move(s)), e->engine->pump();
    return x != nullptr;
}
bool vk_transpose_clip(vk_engine* e, int32_t c, int32_t n) {
    auto s = e->engine->rack().song();
    auto* x = s.clip(c);
    if (x) transpose(*x, n), e->engine->rack().setSong(std::move(s)), e->engine->pump();
    return x != nullptr;
}
void vk_set_count_in(vk_engine* e, int32_t b) { e->engine->setCountIn(b); }
void vk_set_click(vk_engine* e, bool on) { e->engine->setClick(on); }
void vk_set_recording(vk_engine* e, bool on) { e->engine->setRecording(on); }
int32_t vk_captured(vk_engine* e, double* o, int32_t max) {
    int32_t n = 0;
    for (Captured c; n < max && e->engine->captured(c); ++n) o[3 * n] = c.at, o[3 * n + 1] = c.note, o[3 * n + 2] = static_cast<double>(c.velocity);
    return n;
}
void vk_take_begin(vk_engine* e) { e->take.begin(e->engine->rack().song()); }
void vk_take_note(vk_engine* e, double at, int32_t note, float v) { e->take.add({at, note, v}); }
int32_t vk_take_finish(vk_engine* e, int32_t track, double now) {
    auto s = e->engine->rack().song();
    const int id = e->take.finish(s, track, now);
    if (id) e->engine->rack().setSong(std::move(s)), e->engine->pump();
    return id;
}
void vk_write_automation(vk_engine* e, uint32_t d, int32_t p, const double* v, int32_t n) {
    auto s = e->engine->rack().song();
    std::vector<SongPoint> points;
    for (int32_t k = 0; v && k < n; ++k) points.push_back({v[2 * k], static_cast<float>(v[2 * k + 1])});
    writeAutomation(s, d, p, std::move(points)), e->engine->rack().setSong(std::move(s)), e->engine->pump();
}
float vk_position_of(const vk_engine* e, uint32_t d, int32_t p, float v) {
    auto* x = device(e, d);
    const int k = x ? x->paramIndex(p) : -1;
    return k < 0 ? 0.f : x->desc.params[static_cast<std::size_t>(k)].toPosition(v);
}
float vk_value_at(const vk_engine* e, uint32_t d, int32_t p, float v) {
    auto* x = device(e, d);
    const int k = x ? x->paramIndex(p) : -1;
    return k < 0 ? 0.f : x->desc.params[static_cast<std::size_t>(k)].fromPosition(v);
}
int64_t vk_bounce_begin(vk_engine* e, double sr, double from, double to, double tail) {
    e->bounce = std::make_unique<Bounce>(e->registry, e->state(), sr, from, to, tail);
    return e->bounce->frames();
}
int32_t vk_bounce_next(vk_engine* e, float* l, float* r, int32_t max) { return e->bounce ? e->bounce->next(l, r, max) : 0; }
void vk_bounce_end(vk_engine* e) { e->bounce.reset(); }

bool vk_can_switch(const vk_engine* e, uint32_t d) { auto* x = device(e, d); return x && x->canSwitch(); }
bool vk_set_on(vk_engine* e, uint32_t d, bool on) { auto* x = e->engine->rack().find(d); if (!x || !x->canSwitch()) return false; x->on.store(on); return true; }
bool vk_is_on(const vk_engine* e, uint32_t d) { auto* x = device(e, d); return x && x->on.load(); }
int32_t vk_add_group(vk_engine* e, const char* n) { return e->engine->rack().addGroup(n ? n : ""); }
bool vk_set_group(vk_engine* e, uint32_t d, int32_t g) { return e->engine->rack().setGroup(d, g); }
int32_t vk_group_of(const vk_engine* e, uint32_t d) { auto* x = device(e, d); return x ? x->group : 0; }
const char* vk_group_name(vk_engine* e, int32_t g) { auto* x = e->engine->rack().group(g); return x ? x->name.c_str() : ""; }
bool vk_rename_group(vk_engine* e, int32_t g, const char* n) { auto* x = e->engine->rack().group(g); if (x && n) x->name = n; return x && n; }
bool vk_group_open(vk_engine* e, int32_t g) { auto* x = e->engine->rack().group(g); return x && x->open; }
bool vk_set_group_open(vk_engine* e, int32_t g, bool o) { auto* x = e->engine->rack().group(g); if (x) x->open = o; return x != nullptr; }
const char* vk_group_text(vk_engine* e, int32_t g) { return e->say(writeProject(e->engine->rack().extract(g)).json); }
const char* vk_insert_text(vk_engine* e, const char* json) {
    RackState s;
    std::string error;
    if (!e->parse(json, s, error)) return e->say(error);
    for (const auto& n : e->engine->rack().merge(s)) e->notes += n + "\n";
    e->engine->commit();
    return nullptr;
}
int32_t vk_combo_count(void) { return static_cast<int32_t>(combos().size()); }
const char* vk_combo_name(int32_t i) { return within(combos(), i) ? combos()[static_cast<std::size_t>(i)].name : ""; }
const char* vk_combo_note(int32_t i) { return within(combos(), i) ? combos()[static_cast<std::size_t>(i)].note : ""; }
void vk_insert_combo(vk_engine* e, int32_t i) { e->engine->rack().merge(buildCombo(e->registry, i)), e->engine->commit(); }
int32_t vk_preset_count(const vk_engine* e, uint32_t d) { int32_t n = 0; while (presetAt(e, d, n)) ++n; return n; }
const char* vk_preset_name(const vk_engine* e, uint32_t d, int32_t i) { auto* p = presetAt(e, d, i); return p ? p->name : ""; }
const char* vk_preset_kind(const vk_engine* e, uint32_t d, int32_t i) { auto* p = presetAt(e, d, i); return p ? p->kind : ""; }
bool vk_apply_preset(vk_engine* e, uint32_t d, int32_t i) { auto* p = presetAt(e, d, i); return p && applyFactory(e->engine->rack(), d, *p); }
const char* vk_device_text(vk_engine* e, uint32_t d) {
    auto s = e->state();
    RackState one;
    for (auto& x : s.devices) if (x.id == d) x.group = 0, x.on = true, one.devices.push_back(x);
    return e->say(writeProject(one).json);
}
const char* vk_apply_device_text(vk_engine* e, uint32_t d, const char* json) {
    RackState s;
    std::string error;
    if (!e->parse(json, s, error)) return e->say(error);
    return s.devices.size() == 1 && e->engine->rack().applyPreset(d, s.devices[0]) ? nullptr : "That preset is for a different device";
}
int32_t vk_readouts(const vk_engine* e, uint32_t d, float* o, int32_t max) {
    auto* x = device(e, d);
    const int n = x ? x->processor->readoutCount() : 0;
    for (int k = 0; o && k < std::min(n, static_cast<int>(max)); ++k) o[k] = x->processor->readouts()[k].load(std::memory_order_relaxed);
    return n;
}
const float* vk_recording(const vk_engine* e, uint32_t d, int32_t ch, int32_t* frames, double* rate) {
    auto* x = device(e, d);
    int n = 0;
    double r = 0;
    const auto* p = x ? x->processor->recording(ch ? 1 : 0, &n, &r) : nullptr;
    if (frames) *frames = n;
    if (rate) *rate = r;
    return p;
}
void vk_release_recording(vk_engine* e, uint32_t d) { if (auto* x = e->engine->rack().find(d)) x->processor->releaseRecording(); }
bool vk_keep_recording(vk_engine* e, uint32_t d) {
    int32_t n = 0;
    double rate = 0;
    const auto *l = vk_recording(e, d, 0, &n, &rate), *r = vk_recording(e, d, 1, &n, &rate);
    if (!l) return false;
    const bool ok = vk_set_sample(e, d, 0, "Take", rate, l, r, n);
    vk_release_recording(e, d);
    return ok;
}
uint32_t vk_add_macro(vk_engine* e, uint32_t s, int32_t o, uint32_t t, int32_t p, float a, float b) { return e->engine->rack().addMacro(s, o, t, p, a, b); }
bool vk_remove_macro(vk_engine* e, uint32_t m) { return e->engine->rack().removeMacro(m); }
int32_t vk_macro_count(const vk_engine* e) { return static_cast<int32_t>(e->engine->rack().macros().size()); }
bool vk_macro_at(const vk_engine* e, int32_t i, vk_macro_info* o) {
    const auto& m = e->engine->rack().macros();
    if (!o || !within(m, i)) return false;
    const auto& x = m[static_cast<std::size_t>(i)];
    *o = {x.id, x.source, x.target, x.output, x.param, x.low, x.high};
    return true;
}
int32_t vk_library_count(vk_engine* e) { e->gather(); return static_cast<int32_t>(e->library.size()); }
const char* vk_library_file(vk_engine* e, int32_t i) { return within(e->library, i) ? e->library[static_cast<std::size_t>(i)].first.c_str() : ""; }
const char* vk_library_name(const vk_engine* e, int32_t i) { return within(e->library, i) ? e->library[static_cast<std::size_t>(i)].second->name.c_str() : ""; }
const float* vk_library_audio(const vk_engine* e, int32_t i, int32_t ch, int32_t* frames, double* rate) {
    if (!within(e->library, i)) return nullptr;
    const auto& s = *e->library[static_cast<std::size_t>(i)].second;
    if (frames) *frames = s.frames;
    if (rate) *rate = s.rate;
    return s.level[0][ch ? 1 : 0].data();
}
bool vk_library_add(vk_engine* e, const char* n, double rate, const float* l, const float* r, int32_t frames) {
    if (!l || frames < 1) return false;
    auto s = Sample::create(n ? n : "Sample", rate, std::vector<float>(l, l + frames), r ? std::vector<float>(r, r + frames) : std::vector<float>());
    if (s) e->remember(s);
    return s != nullptr;
}
void vk_library_add_factory(vk_engine* e) { for (int k = 0; k < 3; ++k) e->remember(factoryLoop(e->registry, k)); }
void vk_checkpoint(vk_engine* e) {
    e->undo.push_back(e->state()), e->redo.clear();
    if (e->undo.size() > 100) e->undo.erase(e->undo.begin());
}
bool vk_undo(vk_engine* e) {
    if (e->undo.empty()) return false;
    e->redo.push_back(e->state());
    const auto s = std::move(e->undo.back());
    e->undo.pop_back(), e->open(s);
    return true;
}
bool vk_redo(vk_engine* e) {
    if (e->redo.empty()) return false;
    e->undo.push_back(e->state());
    const auto s = std::move(e->redo.back());
    e->redo.pop_back(), e->open(s);
    return true;
}
const char* vk_project_text(vk_engine* e) { return e->say(writeProject(e->state()).json); }
const char* vk_open_project_text(vk_engine* e, const char* json) {
    RackState s;
    std::vector<std::string> notes;
    std::string error;
    e->gather();
    const auto find = [e](const std::string& f) -> std::shared_ptr<const Sample> { for (const auto& l : e->library) if (l.first == f) return l.second; return nullptr; };
    if (!readProject(json ? json : "", find, s, notes, error)) return e->say(error);
    e->open(s);
    for (const auto& n : notes) e->notes += n + "\n";
    return nullptr;
}
const char* vk_save_project(vk_engine* e, const char* folder) { std::string error; return saveProject(folder ? folder : "", e->state(), error) ? nullptr : e->say(error); }
const char* vk_open_project(vk_engine* e, const char* folder) {
    RackState s;
    std::vector<std::string> notes;
    std::string error;
    if (!loadProject(folder ? folder : "", s, notes, error)) return e->say(error);
    e->open(s);
    for (const auto& n : notes) e->notes += n + "\n";
    return nullptr;
}
const char* vk_notes(vk_engine* e) { return e->notes.c_str(); }
int32_t vk_template_count(void) { return static_cast<int32_t>(templates().size()); }
const char* vk_template_name(int32_t i) { return within(templates(), i) ? templates()[static_cast<std::size_t>(i)].name : ""; }
const char* vk_template_note(int32_t i) { return within(templates(), i) ? templates()[static_cast<std::size_t>(i)].note : ""; }
void vk_open_template(vk_engine* e, int32_t i) { e->open(buildTemplate(e->registry, i)); }

void vk_host_transport(vk_engine* e, bool p, double b, double q) { e->engine->hostTransport(p, b, q); }
void vk_host_midi(vk_engine* e, uint8_t s, uint8_t a, uint8_t b, int32_t f) { e->engine->hostMidi({s, a, b}, f); }
void vk_host_param(vk_engine* e, uint32_t d, int32_t i, float v, int32_t f) { e->engine->hostParam(d, i, v, f); }
void vk_render(vk_engine* e, const float* const* in, float* const* out, int32_t n) { e->engine->render(in, out, n); }

}  // extern "C"
