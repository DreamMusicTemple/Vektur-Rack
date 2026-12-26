#include "vektur/Song.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "vektur/Graph.h"

namespace vektur {
namespace {
constexpr double kShortest = 1.0 / 64.0, kLongest = 100000.0;
bool good(double x) { return std::isfinite(x); }
double tidy(double x) { return std::round(x * 1e6) / 1e6; }
}  // namespace

// ---- Song ----------------------------------------------------------------------------------
double Song::length() const {
    double e = 0.0;
    for (const auto& t : tracks) for (const auto& c : t.clips) e = std::max(e, c.at + c.length);
    for (const auto& l : lanes) if (!l.points.empty()) e = std::max(e, l.points.back().at);
    return e;
}
SongTrack* Song::track(int id) {
    for (auto& t : tracks) if (t.id == id) return &t;
    return nullptr;
}
SongClip* Song::clip(int id, SongTrack** owner) {
    for (auto& t : tracks) for (auto& c : t.clips) if (c.id == id) { if (owner) *owner = &t; return &c; }
    return nullptr;
}
SongLane* Song::lane(DeviceId d, int p) {
    for (auto& l : lanes) if (l.device == d && l.param == p) return &l;
    return nullptr;
}
int Song::newId() const {
    int n = 0;
    for (const auto& t : tracks) { n = std::max(n, t.id); for (const auto& c : t.clips) n = std::max(n, c.id); }
    return n + 1;
}

void normalise(Song& s) {
    const auto place = [](double x) { return good(x) ? std::clamp(tidy(x), 0.0, kLongest) : 0.0; };
    const auto size = [](double x, double fallback) { return good(x) ? std::clamp(tidy(x), kShortest, kLongest) : fallback; };
    std::set<int> ids;
    int next = s.newId(), room = kMaxSongNotes;
    const auto unique = [&](int& id) { if (id < 1 || !ids.insert(id).second) id = next++, ids.insert(id); };
    for (auto& t : s.tracks) {
        unique(t.id);
        for (auto& c : t.clips) {
            unique(c.id), c.at = place(c.at), c.length = size(c.length, kBar);
            c.repeat = good(c.repeat) && c.repeat > 0.0 ? std::max(0.25, tidy(std::min(c.repeat, kLongest))) : 0.0;
            auto& n = c.notes;
            n.erase(std::remove_if(n.begin(), n.end(), [](const SongNote& x) { return !good(x.at) || !good(x.length) || x.at < 0.0 || x.at > kLongest || x.note < 0 || x.note > 127 || !std::isfinite(x.velocity); }), n.end());
            if (static_cast<int>(n.size()) > room) n.resize(static_cast<std::size_t>(room));
            room -= static_cast<int>(n.size());
            for (auto& x : n) x.at = tidy(x.at), x.length = size(x.length, 0.25), x.velocity = std::clamp(x.velocity, 1.f / 127.f, 1.f);
            std::stable_sort(n.begin(), n.end(), [](const auto& a, const auto& b) { return a.at != b.at ? a.at < b.at : a.note < b.note; });
        }
        std::stable_sort(t.clips.begin(), t.clips.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
    }
    std::set<std::pair<DeviceId, int>> seen;
    s.lanes.erase(std::remove_if(s.lanes.begin(), s.lanes.end(), [&](const SongLane& l) { return !l.device || !seen.insert({l.device, l.param}).second; }), s.lanes.end());
    for (auto& l : s.lanes) {
        auto& p = l.points;
        p.erase(std::remove_if(p.begin(), p.end(), [](const SongPoint& x) { return !good(x.at) || !std::isfinite(x.value); }), p.end());
        for (auto& x : p) x.at = place(x.at), x.value = std::clamp(x.value, 0.f, 1.f);
        std::stable_sort(p.begin(), p.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
    }
    s.loopStart = place(s.loopStart), s.loopEnd = place(s.loopEnd);
    if (s.loopEnd < s.loopStart + 0.25) s.loopEnd = s.loopStart + kBar;
}

// ---- Editing -------------------------------------------------------------------------------
std::vector<SongNote> flatten(const SongClip& c) {
    std::vector<SongNote> out;
    const double turn = c.repeat > 0.0 ? c.repeat : c.length;
    for (double start = 0.0; start < c.length - 1e-9; start += turn) {
        for (const auto& n : c.notes) {
            if (n.at >= turn - 1e-9 || start + n.at >= c.length - 1e-9) continue;
            auto x = n;
            x.length = std::min(n.length, c.length - start - n.at), x.at = c.at + start + n.at;
            out.push_back(x);
            if (static_cast<int>(out.size()) >= kMaxSongNotes) return out;
        }
    }
    return out;
}

int addPerformance(Song& s, int track, std::vector<SongNote> played, double from, double to) {
    auto* t = s.track(track);
    if (!t || played.empty()) return 0;
    for (const auto& n : played) from = std::min(from, n.at), to = std::max(to, n.at + kShortest);
    from = std::max(0.0, std::floor(from / kBar + 1e-6) * kBar), to = std::max(from + kBar, std::ceil(to / kBar - 1e-6) * kBar);
    const int id = s.newId();
    SongClip made;
    made.id = id;
    for (bool grew = true; grew;) {  // joining one clip can make the range reach another
        grew = false;
        for (auto it = t->clips.begin(); it != t->clips.end(); ++it) {
            if (it->at >= to - 1e-9 || it->at + it->length <= from + 1e-9) continue;
            const auto old = flatten(*it);
            played.insert(played.end(), old.begin(), old.end());
            from = std::min(from, it->at), to = std::max(to, it->at + it->length);
            made.id = it->id, made.name = it->name;
            t->clips.erase(it), grew = true;
            break;
        }
    }
    made.at = from, made.length = to - from;
    for (auto& n : played) n.at -= from, n.length = std::min(n.length, made.length - n.at);
    made.notes = std::move(played);
    t->clips.push_back(std::move(made));
    const int result = t->clips.back().id;
    normalise(s);
    return result;
}

int splitClip(Song& s, int id, double at) {
    SongTrack* t = nullptr;
    auto* c = s.clip(id, &t);
    if (!c || at <= c->at + kShortest || at >= c->at + c->length - kShortest) return 0;
    const auto all = flatten(*c);
    SongClip right;
    right.id = s.newId(), right.name = c->name, right.at = at, right.length = c->at + c->length - at;
    std::vector<SongNote> left;
    for (auto n : all) {
        if (n.at >= at - 1e-9) n.at = std::max(0.0, n.at - at), right.notes.push_back(n);
        else n.length = std::min(n.length, at - n.at), n.at -= c->at, left.push_back(n);
    }
    c->length = at - c->at, c->repeat = 0.0, c->notes = std::move(left);
    const int made = right.id;
    t->clips.push_back(std::move(right));
    normalise(s);
    return made;
}

void quantise(SongClip& c, double grid, float strength) {
    if (!(grid > 0.0)) return;
    const double end = c.repeat > 0.0 ? c.repeat : c.length;
    for (auto& n : c.notes) {
        double to = std::round(n.at / grid) * grid;
        if (to > end - 1e-9) to = 0.0;  // a note played just before the end belongs to the next first beat
        if (n.at > end - grid && to == 0.0 && c.repeat <= 0.0) to = std::floor((end - 1e-9) / grid) * grid;  // unless it plays only once
        n.at += static_cast<double>(std::clamp(strength, 0.f, 1.f)) * (to - n.at);
    }
    std::stable_sort(c.notes.begin(), c.notes.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
}

void transpose(SongClip& c, int semitones) {
    for (const auto& n : c.notes) if (n.note + semitones < 0 || n.note + semitones > 127) return;  // all or nothing: keep the intervals
    for (auto& n : c.notes) n.note += semitones;
}

void thin(std::vector<SongPoint>& p, float tolerance) {
    if (p.size() < 3) return;
    std::vector<bool> keep(p.size(), false);
    keep.front() = keep.back() = true;
    std::vector<std::pair<std::size_t, std::size_t>> todo{{0, p.size() - 1}};
    while (!todo.empty()) {
        const auto [a, b] = todo.back();
        todo.pop_back();
        float worst = tolerance;
        std::size_t at = 0;
        for (auto k = a + 1; k < b; ++k) {
            const double w = p[b].at > p[a].at ? (p[k].at - p[a].at) / (p[b].at - p[a].at) : 0.0;
            const float off = std::fabs(p[k].value - (p[a].value + static_cast<float>(w) * (p[b].value - p[a].value)));
            if (off > worst) worst = off, at = k;
        }
        if (at) keep[at] = true, todo.push_back({a, at}), todo.push_back({at, b});
    }
    std::size_t n = 0;
    for (std::size_t k = 0; k < p.size(); ++k) if (keep[k]) p[n++] = p[k];
    p.resize(n);
}

void writeAutomation(Song& s, DeviceId d, int param, std::vector<SongPoint> moved) {
    if (!d || moved.empty()) return;
    std::stable_sort(moved.begin(), moved.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
    thin(moved, 0.004f);
    auto* l = s.lane(d, param);
    if (!l) s.lanes.push_back({d, param, true, {}}), l = &s.lanes.back();
    const double from = moved.front().at, to = moved.back().at;
    auto& p = l->points;
    if (!p.empty()) {  // hold the old curve right up to both edges
        const float before = valueAt(p, from, false), after = valueAt(p, to, false);
        if (from >= 0.01) moved.insert(moved.begin(), {from - 0.01, before});
        if (p.back().at > to) moved.push_back({to + 0.01, after});
    }
    p.erase(std::remove_if(p.begin(), p.end(), [&](const SongPoint& x) { return x.at >= from - 0.01 && x.at <= to + 0.01; }), p.end());
    p.insert(p.end(), moved.begin(), moved.end());
    l->on = true;
    normalise(s);
}

float valueAt(const std::vector<SongPoint>& p, double at, bool stepped) {
    if (p.empty()) return 0.f;
    const auto it = std::upper_bound(p.begin(), p.end(), at, [](double x, const SongPoint& q) { return x < q.at; });
    if (it == p.begin()) return p.front().value;
    const auto& a = *(it - 1);
    if (it == p.end() || stepped || it->at <= a.at) return a.value;
    return a.value + static_cast<float>((at - a.at) / (it->at - a.at)) * (it->value - a.value);
}

// ---- Take ----------------------------------------------------------------------------------
void Take::begin(const Song& s) {
    notes_.clear(), held_.clear();
    from_ = kLongest, to_ = 0.0, last_ = 0.0;
    loopStart_ = s.loop ? s.loopStart : 0.0, loopEnd_ = s.loop ? s.loopEnd : 0.0;
}
void Take::end(std::size_t k, double at) {
    auto& n = notes_[held_[k].index];
    n.length = std::max(kShortest, at - n.at);
    held_.erase(held_.begin() + static_cast<std::ptrdiff_t>(k));
}
void Take::add(const Captured& c) {
    if (c.at < last_ - 0.01 && loopEnd_ > 0.0) {  // went round the loop: what was held ends there
        while (!held_.empty()) end(held_.size() - 1, loopEnd_);
        from_ = std::min(from_, loopStart_), to_ = std::max(to_, loopEnd_);
    }
    last_ = c.at, from_ = std::min(from_, c.at), to_ = std::max(to_, c.at);
    for (std::size_t k = 0; k < held_.size(); ++k) if (held_[k].note == c.note) { end(k, c.at); break; }
    if (c.velocity > 0.f) held_.push_back({c.note, notes_.size()}), notes_.push_back({c.at, 0.25, c.note, c.velocity});
}
int Take::finish(Song& s, int track, double now) {
    while (!held_.empty()) end(held_.size() - 1, now >= notes_[held_.back().index].at ? now : loopEnd_);
    if (notes_.empty()) return 0;
    return addPerformance(s, track, std::move(notes_), from_, to_);
}

// ---- SongPlayer: audio thread. No allocation, locks or system calls. ------------------------
std::int64_t SongPlayer::sampleOf(const Transport& t, double sr, double ppq) {
    return t.anchorPos + static_cast<std::int64_t>(std::ceil((ppq - t.anchorPpq) * 60.0 * sr / t.bpm - 1e-4));
}

void SongPlayer::adopt(const CompiledSong* s) { song_ = s, swapped_ = true; }

void SongPlayer::release(int k, int offset) {
    auto& h = heldNotes_[k];
    Event e;
    e.type = Event::NoteOff, e.number = h.note, e.offset = static_cast<std::uint8_t>(offset);
    if (count_ < 2 * kHeld) events_[count_++] = {h.device, e};
    h = heldNotes_[--held_];
}
void SongPlayer::releaseAll(int offset) { while (held_) release(held_ - 1, offset); }

void SongPlayer::advance(const ProcessContext& c, const RenderGraph& graph) {
    count_ = 0;
    const auto& t = c.transport;
    if (swapped_) {
        swapped_ = false;
        for (int k = held_ - 1; k >= 0; --k) {  // muted or deleted while sounding
            bool there = false;
            if (song_) for (const auto& x : song_->tracks) there = there || (x.id == heldNotes_[k].track && x.device == heldNotes_[k].device);
            if (!there) release(k, c.offset);
        }
    }
    if (!t.playing) {
        if (was_.playing) releaseAll(c.offset);
        was_ = t;
        return;
    }
    const double tiny = t.bpm / (60.0 * c.sampleRate) * 1e-4;
    if (!was_.playing || was_.anchorPos != t.anchorPos || was_.anchorPpq != t.anchorPpq || was_.bpm != t.bpm) {
        ProcessContext old = c;
        old.transport = was_;
        if (was_.playing && std::fabs(old.ppqAt(c.position) - c.ppqAt(c.position)) < 0.01) floor_ = old.ppqAt(c.position - 1) + 2 * tiny;  // tempo change: carry on
        else releaseAll(c.offset), floor_ = c.ppqAt(c.position) - tiny;                                                                  // start, jump or loop
        was_ = t;
    }
    if (!song_) return;

    if (c.offset == 0) {
        const double now = c.ppqAt(c.position);
        for (const auto& l : song_->lanes)
            if (auto* d = graph.find(l.device)) d->setParam(l.index, l.desc->fromPosition(valueAt(l.points, now, l.stepped)));
    }

    const std::int64_t end = c.position + c.frames;
    const std::int64_t turn = song_->loop && t.anchorPpq < song_->loopEnd ? sampleOf(t, c.sampleRate, song_->loopEnd) : INT64_MAX;
    const auto when = [&](double ppq) { return std::max(t.anchorPos, std::min(sampleOf(t, c.sampleRate, ppq), ppq < song_->loopEnd ? turn - 1 : INT64_MAX)); };
    const auto stops = [&](const Held& h) { return std::max({std::min(when(h.end), h.cut), h.from + 1, c.position}); };
    const auto at = [&](std::int64_t s) { return c.offset + static_cast<int>(s - c.position); };

    const double last = c.ppqAt(end) + 2 * tiny;
    const double first = std::max(floor_, c.ppqAt(c.position - 2));
    for (const auto& x : song_->tracks) {
        if (!graph.find(x.device)) continue;
        auto n = std::lower_bound(x.notes.begin(), x.notes.end(), first, [](const CompiledSong::Note& a, double v) { return a.at < v; });
        for (; n != x.notes.end() && n->at <= last; ++n) {
            const auto s = when(n->at);
            if (s < c.position || s >= end) continue;
            int sounding = 0;
            bool doubled = false;
            std::int64_t cut = INT64_MAX;
            for (int k = held_ - 1; k >= 0; --k) {  // one key can only be down once: the later note takes over
                auto& h = heldNotes_[k];
                if (h.device != x.device) continue;
                if (h.note != n->note) { ++sounding; continue; }
                if (h.from == s) h.end = std::max(h.end, n->end), doubled = true;
                else if (h.from > s) cut = std::min(cut, h.from);
                else release(k, at(std::min(stops(h), s)));
            }
            if (doubled || held_ >= kHeld || sounding >= kPerDevice || count_ >= kHeld) continue;
            Event e;
            e.type = Event::NoteOn, e.number = n->note, e.value = n->velocity, e.offset = static_cast<std::uint8_t>(at(s));
            events_[count_++] = {x.device, e};
            heldNotes_[held_++] = {x.id, x.device, n->note, n->end, s, cut};
        }
    }
    for (int k = held_ - 1; k >= 0; --k)
        if (const auto s = stops(heldNotes_[k]); s < end) release(k, at(s));
    for (int i = 1; i < count_; ++i) {  // few and nearly sorted; releases first at the same moment
        const auto e = events_[i];
        const auto key = [](const SongEvent& a) { return a.event.offset * 2 + (a.event.type == Event::NoteOn); };
        int k = i;
        for (; k && key(events_[k - 1]) > key(e); --k) events_[k] = events_[k - 1];
        events_[k] = e;
    }
}

}  // namespace vektur
