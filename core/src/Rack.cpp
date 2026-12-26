#include "vektur/Rack.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace vektur {

// ---- Instance ---------------------------------------------------------------
Instance::Instance(DeviceId i, const DeviceDesc& d, std::unique_ptr<Processor> p)
    : id(i), desc(d), processor(std::move(p)), outputs(d.outputs.size()),
      params(new std::atomic<float>[d.params.size() + 1]), data(new std::atomic<float>[static_cast<std::size_t>(d.dataSize) + 1]),
      samples(static_cast<std::size_t>(d.sampleSlots)) {
    for (int k = 0; k <= d.dataSize; ++k) data[static_cast<std::size_t>(k)].store(0.f);
    for (const auto& o : d.outputs) hasAudioOut_ = hasAudioOut_ || o.signal == Signal::Audio;
    passes_ = !d.inputs.empty() && !d.outputs.empty() && d.inputs[0].signal == Signal::Audio && d.outputs[0].signal == Signal::Audio && d.inputs[0].section == d.outputs[0].section;
    for (std::size_t k = 0; k < d.outputs.size(); ++k) outputs[k].signal = d.outputs[k].signal;
    for (std::size_t k = 0; k < d.params.size(); ++k) params[k].store(d.params[k].def);
}

void Instance::prepare(double sr) {
    processor->prepare(sr);
    processor->reset();
    power_ = on.load() ? 1.f : 0.f, powerStep_ = static_cast<float>(1.0 / (0.008 * sr)), dryPos_ = 0;
    for (auto& c : dry_) c.assign(static_cast<std::size_t>(passes_ ? processor->latency() : 0), 0.f);
    for (std::size_t k = 0; k < outputs.size(); ++k) {
        outputs[k] = OutputPort{};
        outputs[k].signal = desc.outputs[k].signal;
    }
}

void Instance::applyPower(int section, int offset, int frames, const std::vector<InputView>& in) {
    if (!hasAudioOut_) return;
    const float want = on.load(std::memory_order_relaxed) ? 1.f : 0.f;
    const bool full = power_ == 1.f && want == 1.f;
    const auto late = dry_[0].size();
    if (full && !late) return;
    float p = power_;
    for (int i = offset; i < offset + frames; ++i) {
        p = want > p ? std::min(1.f, p + powerStep_) : std::max(want, p - powerStep_);
        for (std::size_t o = 0; o < outputs.size(); ++o) {
            if (outputs[o].signal != Signal::Audio || desc.outputs[o].section != section) continue;
            for (int c = 0; c < 2; ++c) {
                float& y = outputs[o].audio.ch[c][i];
                float dry = 0.f;
                if (o == 0 && passes_) {
                    dry = in[0].audio->ch[c][i];
                    if (late) std::swap(dry, dry_[c][dryPos_]);
                }
                if (p < 1.f) y = dry + p * (y - dry);
            }
        }
        if (late && passes_ && desc.outputs[0].section == section && ++dryPos_ == late) dryPos_ = 0;
    }
    if (section == desc.sections - 1) power_ = p;
}

int Instance::paramIndex(int paramId) const {
    for (std::size_t k = 0; k < desc.params.size(); ++k)
        if (desc.params[k].id == paramId) return static_cast<int>(k);
    return -1;
}

void Instance::setParam(int index, float v) {
    if (index < 0 || index >= static_cast<int>(desc.params.size()) || !std::isfinite(v)) return;
    const auto& d = desc.params[static_cast<std::size_t>(index)];
    v = std::clamp(v, d.min, d.max);
    if (d.curve == ParamDesc::Stepped) v = std::round(v);
    params[static_cast<std::size_t>(index)].store(v, std::memory_order_relaxed);
}

// ---- Registry ---------------------------------------------------------------
bool Registry::add(DeviceDesc d, Factory f) {
    if (d.typeId.empty() || !f || entries_.count(d.typeId)) return false;
    std::set<int> ids;
    for (const auto& p : d.params)
        if (!ids.insert(p.id).second || !(p.min < p.max) || p.def < p.min || p.def > p.max) return false;
    for (const auto* ports : {&d.inputs, &d.outputs}) {
        ids.clear();
        for (const auto& p : *ports)
            if (!ids.insert(p.id).second) return false;
    }
    auto e = std::make_unique<Entry>();
    e->make = std::move(f);
    const std::string key = d.typeId;
    e->desc = std::move(d);
    entries_.emplace(key, std::move(e));
    return true;
}

const DeviceDesc* Registry::find(const std::string& t) const {
    auto it = entries_.find(t);
    return it == entries_.end() ? nullptr : &it->second->desc;
}

std::shared_ptr<Instance> Registry::create(const std::string& t, DeviceId id) const {
    auto it = entries_.find(t);
    if (it == entries_.end()) return nullptr;
    return std::make_shared<Instance>(id, it->second->desc, it->second->make());
}

std::vector<std::string> Registry::types() const {
    std::vector<std::string> r;
    for (const auto& e : entries_) r.push_back(e.first);
    return r;
}

// ---- Rack -------------------------------------------------------------------
const char* describe(ConnectResult r) {
    switch (r) {
        case ConnectResult::Ok: return "Connected";
        case ConnectResult::NoSuchDevice: return "Device not found";
        case ConnectResult::NoSuchPort: return "Socket not found";
        case ConnectResult::Incompatible: return "These sockets carry different signals";
        case ConnectResult::OutputInUse: return "Output already patched: use a splitter";
        case ConnectResult::InputInUse: return "Input already patched: use a merger or mixer";
    }
    return "";
}

DeviceId Rack::add(const std::string& typeId) {
    const auto* d = registry_.find(typeId);
    if (!d) return 0;
    if (d->singleton)
        for (const auto& i : devices_)
            if (&i->desc == d) return 0;
    auto inst = registry_.create(typeId, nextDevice_);
    inst->prepare(sampleRate_);
    devices_.push_back(std::move(inst));
    return nextDevice_++;
}

bool Rack::remove(DeviceId id) {
    const auto it = std::find_if(devices_.begin(), devices_.end(), [&](const auto& d) { return d->id == id; });
    if (it == devices_.end()) return false;
    cables_.erase(std::remove_if(cables_.begin(), cables_.end(),
                                 [&](const Cable& c) { return c.from == id || c.to == id; }),
                  cables_.end());
    macros_.erase(std::remove_if(macros_.begin(), macros_.end(), [&](const Macro& m) { return m.source == id || m.target == id; }), macros_.end());
    devices_.erase(it);
    for (auto& t : song_.tracks) if (t.device == id) t.device = 0, ++songVersion_;  // the notes stay, ready for another instrument
    if (const auto end = std::remove_if(song_.lanes.begin(), song_.lanes.end(), [&](const SongLane& l) { return l.device == id; }); end != song_.lanes.end()) song_.lanes.erase(end, song_.lanes.end()), ++songVersion_;
    return true;
}

bool Rack::move(DeviceId id, int newIndex) {
    const auto it = std::find_if(devices_.begin(), devices_.end(), [&](const auto& d) { return d->id == id; });
    if (it == devices_.end()) return false;
    auto keep = *it;
    devices_.erase(it);
    newIndex = std::clamp(newIndex, 0, static_cast<int>(devices_.size()));
    devices_.insert(devices_.begin() + newIndex, std::move(keep));
    return true;
}

Instance* Rack::find(DeviceId id) const {
    for (const auto& d : devices_)
        if (d->id == id) return d.get();
    return nullptr;
}

ConnectResult Rack::check(DeviceId from, int o, DeviceId to, int i) const {
    const auto* a = find(from);
    const auto* b = find(to);
    if (!a || !b) return ConnectResult::NoSuchDevice;
    if (o < 0 || i < 0 || o >= static_cast<int>(a->desc.outputs.size()) ||
        i >= static_cast<int>(b->desc.inputs.size()))
        return ConnectResult::NoSuchPort;
    if (!compatible(a->desc.outputs[static_cast<std::size_t>(o)].signal,
                    b->desc.inputs[static_cast<std::size_t>(i)].signal))
        return ConnectResult::Incompatible;
    for (const auto& c : cables_) {
        if (c.from == from && c.outPort == o) return ConnectResult::OutputInUse;
        if (c.to == to && c.inPort == i) return ConnectResult::InputInUse;
    }
    return ConnectResult::Ok;
}

ConnectResult Rack::connect(DeviceId from, int o, DeviceId to, int i, CableId* id) {
    const auto r = check(from, o, to, i);
    if (r != ConnectResult::Ok) return r;
    cables_.push_back({nextCable_, from, o, to, i});
    if (id) *id = nextCable_;
    ++nextCable_;
    return r;
}

bool Rack::disconnect(CableId id) {
    const auto it = std::find_if(cables_.begin(), cables_.end(), [&](const Cable& c) { return c.id == id; });
    if (it == cables_.end()) return false;
    cables_.erase(it);
    return true;
}

bool Rack::setParam(DeviceId id, int paramId, float v) {
    auto* d = find(id);
    const int k = d ? d->paramIndex(paramId) : -1;
    if (k < 0) return false;
    d->setParam(k, v);
    return true;
}

float Rack::param(DeviceId id, int paramId) const {
    const auto* d = find(id);
    const int k = d ? d->paramIndex(paramId) : -1;
    return k < 0 ? 0.f : d->params[static_cast<std::size_t>(k)].load();
}

bool Rack::setData(DeviceId id, int index, float v) {
    auto* d = find(id);
    if (!d || index < 0 || index >= d->desc.dataSize || !std::isfinite(v)) return false;
    d->data[static_cast<std::size_t>(index)].store(v, std::memory_order_relaxed);
    return true;
}

bool Rack::setSample(DeviceId id, int slot, std::shared_ptr<const Sample> s) {
    auto* d = find(id);
    if (!d || slot < 0 || slot >= d->desc.sampleSlots) return false;
    d->samples[static_cast<std::size_t>(slot)] = s;
    d->processor->setSample(slot, std::move(s));
    return true;
}

std::uint32_t Rack::addMacro(DeviceId source, int output, DeviceId target, int paramId, float low, float high) {
    const auto *a = find(source), *b = find(target);
    if (!a || !b || a == b || output < 0 || output >= static_cast<int>(a->desc.outputs.size()) ||
        a->desc.outputs[static_cast<std::size_t>(output)].signal != Signal::Cv || b->paramIndex(paramId) < 0) return 0;
    macros_.push_back({nextMacro_, source, output, target, paramId, std::clamp(low, 0.f, 1.f), std::clamp(high, 0.f, 1.f), std::make_shared<MacroState>()});
    return nextMacro_++;
}

bool Rack::removeMacro(std::uint32_t id) {
    const auto it = std::find_if(macros_.begin(), macros_.end(), [&](const Macro& m) { return m.id == id; });
    if (it == macros_.end()) return false;
    macros_.erase(it);
    return true;
}

void Rack::setSong(Song s) {
    normalise(s);
    song_ = std::move(s), ++songVersion_;
}

std::shared_ptr<CompiledSong> Rack::compileSong() const {
    auto c = std::make_shared<CompiledSong>();
    c->loop = song_.loop, c->loopStart = song_.loopStart, c->loopEnd = song_.loopEnd;
    const bool solo = std::any_of(song_.tracks.begin(), song_.tracks.end(), [](const auto& t) { return t.solo; });
    int room = kMaxSongNotes;
    for (const auto& t : song_.tracks) {
        const auto* d = find(t.device);
        if (!d || t.mute || (solo && !t.solo)) continue;
        CompiledSong::Track x{t.id, t.device, {}};
        for (const auto& clip : t.clips)
            for (const auto& n : flatten(clip)) if (room-- > 0) x.notes.push_back({n.at, n.at + n.length, static_cast<std::uint8_t>(n.note), n.velocity});
        std::stable_sort(x.notes.begin(), x.notes.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
        c->tracks.push_back(std::move(x));
    }
    for (const auto& l : song_.lanes) {
        const auto* d = find(l.device);
        const int k = d ? d->paramIndex(l.param) : -1;
        if (k < 0 || !l.on || l.points.empty()) continue;
        const auto& p = d->desc.params[static_cast<std::size_t>(k)];
        c->lanes.push_back({l.device, k, p.curve == ParamDesc::Stepped, &p, l.points});
    }
    return c;
}

int Rack::addGroup(const std::string& name) {
    groups_.push_back({nextGroup_, name, true});
    return nextGroup_++;
}

DeviceGroup* Rack::group(int id) {
    for (auto& g : groups_) if (g.id == id) return &g;
    return nullptr;
}

bool Rack::setGroup(DeviceId id, int g) {
    auto* d = find(id);
    if (!d || (g && !group(g))) return false;
    d->group = g;
    return true;
}

RackState Rack::extract(int g) const {
    auto s = snapshot();
    s.song = {};
    std::set<DeviceId> in;
    for (const auto& d : s.devices) if (d.group == g) in.insert(d.id);
    const auto drop = [](auto& v, auto&& gone) { v.erase(std::remove_if(v.begin(), v.end(), gone), v.end()); };
    drop(s.devices, [&](const auto& d) { return !in.count(d.id); }), drop(s.groups, [&](const auto& x) { return x.id != g; });
    drop(s.cables, [&](const auto& c) { return !in.count(c.from) || !in.count(c.to); }), drop(s.macros, [&](const auto& m) { return !in.count(m.source) || !in.count(m.target); });
    return s;
}

bool Rack::applyPreset(DeviceId id, const RackState::Device& p) {
    auto* d = find(id);
    if (!d || d->desc.typeId != p.type) return false;
    auto x = p;
    x.label = d->label, x.on = d->on.load(), x.group = d->group;
    if (x.samples.empty()) for (std::size_t k = 0; k < d->samples.size(); ++k) if (d->samples[k]) x.samples[static_cast<int>(k)] = d->samples[k];  // a preset without audio keeps yours
    fill(*d, x);
    return true;
}

RackState Rack::snapshot() const {
    RackState s;
    for (const auto& d : devices_) {
        RackState::Device x;
        x.id = d->id, x.type = d->desc.typeId, x.label = d->label, x.on = d->on.load(), x.group = d->group;
        for (std::size_t k = 0; k < d->desc.params.size(); ++k) x.params[d->desc.params[k].id] = d->params[k].load();
        for (int k = 0; k < d->desc.dataSize; ++k)
            if (const float v = d->data[static_cast<std::size_t>(k)].load(); v != 0.f) x.data[k] = v;
        for (std::size_t k = 0; k < d->samples.size(); ++k)
            if (d->samples[k]) x.samples[static_cast<int>(k)] = d->samples[k];
        s.devices.push_back(std::move(x));
    }
    s.cables = cables_, s.macros = macros_, s.song = song_;
    for (const auto& g : groups_) if (std::any_of(devices_.begin(), devices_.end(), [&](const auto& d) { return d->group == g.id; })) s.groups.push_back(g);
    return s;
}

void Rack::fill(Instance& d, const RackState::Device& x) {
    d.label = x.label, d.on.store(x.on), d.group = x.group;
    for (std::size_t k = 0; k < d.desc.params.size(); ++k) {
        const auto it = x.params.find(d.desc.params[k].id);
        d.setParam(static_cast<int>(k), it == x.params.end() ? d.desc.params[k].def : it->second);  // new controls take their default
    }
    for (int k = 0; k < d.desc.dataSize; ++k) {
        const auto it = x.data.find(k);
        d.data[static_cast<std::size_t>(k)].store(it == x.data.end() ? 0.f : it->second, std::memory_order_relaxed);
    }
    for (int k = 0; k < d.desc.sampleSlots; ++k) {
        const auto it = x.samples.find(k);
        auto s = it == x.samples.end() ? nullptr : it->second;
        if (d.samples[static_cast<std::size_t>(k)] == s) continue;
        d.samples[static_cast<std::size_t>(k)] = s;
        d.processor->setSample(k, std::move(s));
    }
}

std::shared_ptr<Instance> Rack::make(const RackState::Device& x, DeviceId id, std::vector<std::string>& notes) const {
    auto d = registry_.create(x.type, id);
    if (!d) {
        notes.push_back("This version does not have the device \"" + x.type + "\"");
        return nullptr;
    }
    fill(*d, x);
    d->prepare(sampleRate_);
    return d;
}

std::vector<std::string> Rack::restore(const RackState& s) {
    std::vector<std::string> notes;
    std::vector<std::shared_ptr<Instance>> next;
    for (const auto& x : s.devices) {
        const auto it = std::find_if(devices_.begin(), devices_.end(), [&](const auto& d) { return d->id == x.id && d->desc.typeId == x.type; });
        if (it != devices_.end()) fill(**it, x), next.push_back(*it);
        else if (auto d = make(x, x.id, notes)) next.push_back(std::move(d));
        nextDevice_ = std::max(nextDevice_, x.id + 1);
    }
    devices_ = std::move(next);
    groups_ = s.groups;
    for (auto& d : devices_) if (!group(d->group)) d->group = 0;
    for (const auto& g : groups_) nextGroup_ = std::max(nextGroup_, g.id + 1);
    const auto old = std::move(cables_);
    cables_.clear();
    for (const auto& c : s.cables) {
        const bool same = std::any_of(old.begin(), old.end(), [&](const Cable& o) {
            return o.id == c.id && o.from == c.from && o.outPort == c.outPort && o.to == c.to && o.inPort == c.inPort; });
        const auto r = check(c.from, c.outPort, c.to, c.inPort);
        if (r != ConnectResult::Ok) { notes.push_back(std::string("A cable was left out: ") + describe(r)); continue; }
        cables_.push_back(c);
        if (!same) cables_.back().id = nextCable_++;
    }
    macros_.clear();
    for (const auto& m : s.macros)
        if (!addMacro(m.source, m.output, m.target, m.param, m.low, m.high)) notes.push_back("A macro link was left out");
    auto song = s.song;
    for (auto& t : song.tracks) if (!find(t.device)) t.device = 0;
    song.lanes.erase(std::remove_if(song.lanes.begin(), song.lanes.end(), [&](const SongLane& l) { return !find(l.device); }), song.lanes.end());
    setSong(std::move(song));
    return notes;
}

std::vector<std::string> Rack::merge(const RackState& s, std::vector<DeviceId>* added) {
    std::vector<std::string> notes;
    std::map<DeviceId, DeviceId> ids;
    std::map<int, int> into;
    for (const auto& g : s.groups) into[g.id] = nextGroup_, groups_.push_back({nextGroup_++, g.name, g.open});
    for (const auto& x : s.devices) {
        const auto* desc = registry_.find(x.type);
        if (desc && desc->singleton) {  // share the one that is already there
            for (const auto& d : devices_) if (&d->desc == desc) ids[x.id] = d->id;
            if (ids.count(x.id)) continue;
        }
        auto d = make(x, nextDevice_, notes);
        if (!d) continue;
        ids[x.id] = nextDevice_++;
        d->group = into.count(x.group) ? into[x.group] : 0;
        if (added) added->push_back(d->id);
        devices_.push_back(std::move(d));
    }
    for (const auto& c : s.cables) {
        if (!ids.count(c.from) || !ids.count(c.to)) continue;
        const auto r = connect(ids[c.from], c.outPort, ids[c.to], c.inPort);
        if (r != ConnectResult::Ok) notes.push_back(std::string("A cable was left out: ") + describe(r));
    }
    for (const auto& m : s.macros)
        if (ids.count(m.source) && ids.count(m.target)) addMacro(ids[m.source], m.output, ids[m.target], m.param, m.low, m.high);
    return notes;
}

void Rack::setSampleRate(double sr) {
    sampleRate_ = sr;
    for (auto& d : devices_) d->prepare(sr);
}

}  // namespace vektur
