#include "vektur/Engine.h"

#include <algorithm>
#include <cmath>
#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

namespace vektur {
namespace {

// Flush denormals to zero for the duration of a render call.
class DenormalGuard {
public:
#if defined(__aarch64__)
    DenormalGuard() {
        __asm__ __volatile__("mrs %0, fpcr" : "=r"(saved_));
        const std::uint64_t v = saved_ | (1ull << 24);
        __asm__ __volatile__("msr fpcr, %0" : : "r"(v));
    }
    ~DenormalGuard() { __asm__ __volatile__("msr fpcr, %0" : : "r"(saved_)); }
private:
    std::uint64_t saved_ = 0;
#elif defined(__SSE__) || defined(_M_X64)
    DenormalGuard() : saved_(_mm_getcsr()) { _mm_setcsr(saved_ | 0x8040); }
    ~DenormalGuard() { _mm_setcsr(saved_); }
private:
    unsigned saved_;
#endif
};

bool decode(const MidiMessage& m, Event& e) {
    e.channel = m.status & 0x0f;
    e.number = m.data1 & 0x7f;
    const float v = static_cast<float>(m.data2 & 0x7f) / 127.f;
    e.value = v;
    switch (m.status & 0xf0) {
        case 0x80: e.type = Event::NoteOff; return true;
        case 0x90: e.type = m.data2 ? Event::NoteOn : Event::NoteOff; return true;
        case 0xb0:
            e.type = (m.data1 == 120 || m.data1 == 123) ? Event::AllOff : Event::Control;
            return true;
        case 0xd0: e.type = Event::Pressure; e.value = static_cast<float>(m.data1 & 0x7f) / 127.f; return true;
        case 0xe0:
            e.type = Event::PitchBend;
            e.value = static_cast<float>(((m.data2 & 0x7f) << 7 | (m.data1 & 0x7f)) - 8192) / 8192.f;
            return true;
        default: return false;
    }
}

}  // namespace

Engine::Engine(const Registry& r) : rack_(r) {}

Engine::~Engine() {
    collect();
    RenderGraph* g = nullptr;
    while (incoming_.pop(g)) delete g;
    delete active_;
}

// ---- Control thread ---------------------------------------------------------
void Engine::prepare(double sr) {
    if (running_) return;
    sampleRate_ = sr;
    RenderGraph* g = nullptr;
    while (incoming_.pop(g)) delete g;
    collect();
    delete active_;
    active_ = latest_ = nullptr;
    position_ = 0;
    transport_ = {};
    hostDriven_ = false;
    seenLocate_ = locateCount_.load() - 1;  // apply the current locate point on the next render
    rack_.setSampleRate(sr);
    player_.reset(), countLeft_ = 0, clickLevel_ = 0.f;
    dirty_ = true;
}

void Engine::start() {
    if (running_) return;
    dirty_ = true;
    pump();        // publishes without fades: nothing is sounding
    running_ = true;
}

void Engine::stop() {
    running_ = false;
    RenderGraph* g = nullptr;
    while (incoming_.pop(g)) {  // never picked up: adopt it directly
        delete active_;
        active_ = g;
    }
    const CompiledSong* s = nullptr;
    while (incomingSong_.pop(s)) {
        if (player_.song()) retiredSong_.push(player_.song());
        player_.adopt(s);
    }
    collect();
}

void Engine::collect() {
    RenderGraph* g = nullptr;
    while (retired_.pop(g)) delete g;
    const CompiledSong* s = nullptr;
    while (retiredSong_.pop(s)) for (auto& k : songs_) if (k.get() == s) k.reset();
}

// Songs travel separately from the graph, so editing notes never rebuilds or fades anything.
bool Engine::publishSong() {
    if (songVersion_ == rack_.songVersion()) return true;
    for (auto& k : songs_) {
        if (k) continue;
        k = rack_.compileSong();
        if (!running_) {
            const CompiledSong* s = nullptr;
            while (incomingSong_.pop(s)) for (auto& o : songs_) if (o.get() == s) o.reset();
            const auto* old = player_.song();
            player_.adopt(k.get());
            for (auto& o : songs_) if (old && o.get() == old) o.reset();
        } else incomingSong_.push(k.get());
        songVersion_ = rack_.songVersion();
        return true;
    }
    return false;  // all in flight: pump() tries again
}

void Engine::publish(std::unique_ptr<RenderGraph> g) {
    g->serial = ++serial_;
    latency_ = g->latency;
    latest_ = g.release();
    if (running_) {
        incoming_.push(latest_);  // cannot fail: only one graph is ever in flight
    } else {
        delete active_;
        active_ = latest_;
    }
}

void Engine::commit() {
    dirty_ = true;
    pump();
}

bool Engine::pump() {
    collect();
    const bool sent = publishSong();
    if (!running_) {
        if (dirty_ || (latest_ && latest_->needsCleanup)) {
            if (auto g = compile(rack_, latest_, {0})) publish(std::move(g));
            dirty_ = false;
        }
        return true;
    }
    if (latest_ && settled_.load(std::memory_order_acquire) != latest_->serial) return false;  // still fading
    if (!dirty_ && !(latest_ && latest_->needsCleanup)) return sent;
    const int fade = static_cast<int>(fadeMs_ * 0.001 * sampleRate_);
    if (auto g = compile(rack_, latest_, {fade})) publish(std::move(g));
    dirty_ = false;
    return false;
}

void Engine::setPlaying(bool p) { playing_.store(p); }
void Engine::setTempo(double bpm) { if (std::isfinite(bpm)) bpm_.store(std::clamp(bpm, 1.0, 999.0)); }
void Engine::locate(double ppq) {
    locatePpq_.store(ppq);
    locateCount_.fetch_add(1);
}
bool Engine::sendMidi(const MidiMessage& m) { return liveMidi_.push(m); }
bool Engine::play(DeviceId id, const MidiMessage& m) { return direct_.push({id, m}); }

std::vector<CableId> Engine::feedbackCables() const {
    std::vector<CableId> r;
    if (latest_)
        for (const auto& e : latest_->edges)
            if (e->feedback) r.push_back(e->cable.id);
    return r;
}

MeterValue Engine::takeMeter() {
    return {{meter_[0].exchange(0.f, std::memory_order_relaxed), meter_[1].exchange(0.f, std::memory_order_relaxed)}};
}

// ---- Audio thread -----------------------------------------------------------
void Engine::hostTransport(bool playing, double bpm, double ppq) {
    hostDriven_ = true;
    transport_.playing = playing;
    transport_.bpm = bpm > 0.0 ? bpm : 120.0;
    transport_.anchorPpq = ppq;
    transport_.anchorPos = position_;
}

void Engine::hostMidi(const MidiMessage& m, int frame) {
    if (hostMidiCount_ < kMaxHostEvents) hostMidi_[hostMidiCount_++] = {m, frame};
}

void Engine::hostParam(DeviceId id, int index, float v, int frame) {
    if (hostParamCount_ < kMaxHostEvents) hostParam_[hostParamCount_++] = {id, index, v, frame};
}

void Engine::capture(const Event& e, int offset) {
    if (e.type != Event::NoteOn && e.type != Event::NoteOff) return;
    ProcessContext now;
    now.sampleRate = sampleRate_, now.transport = transport_;
    if (!transport_.playing) {  // just ahead of the first beat counts as on it
        if (countLeft_ <= 0 || static_cast<double>(countLeft_) > 15.0 * sampleRate_ / bpm_.load()) return;
        captured_.push({transport_.anchorPpq, e.number, e.type == Event::NoteOn ? std::max(e.value, 0.008f) : 0.f});
        return;
    }
    captured_.push({now.ppqAt(position_ + e.offset - offset), e.number, e.type == Event::NoteOn ? std::max(e.value, 0.008f) : 0.f});
}

// The metronome is added after the rack, so it never reaches an effect or an export.
void Engine::clicks(float* const* out, int done, int frames) {
    const double beat = 60.0 * sampleRate_ / transport_.bpm;
    const bool counting = countLeft_ > 0;
    if (!counting && !(transport_.playing && click_.load(std::memory_order_relaxed)) && clickLevel_ < 1e-4f) return;
    const float fall = std::exp(-1.f / static_cast<float>(0.012 * sampleRate_));
    ProcessContext c;
    c.sampleRate = sampleRate_, c.transport = transport_;
    for (int i = 0; i < frames; ++i) {
        double now = 0.0, before = -1.0;
        if (counting) now = static_cast<double>(countTotal_ - countLeft_ + i) / beat, before = now - 1.0 / beat;
        else if (transport_.playing && click_.load(std::memory_order_relaxed)) now = c.ppqAt(position_ + i) + 1e-7, before = position_ + i == transport_.anchorPos ? now - 1e-6 : c.ppqAt(position_ + i - 1) + 1e-7;
        else now = before = 0.5;
        if (std::floor(now) != std::floor(before)) {
            clickLevel_ = 0.3f, clickPhase_ = 0.f;
            clickPitch_ = static_cast<float>((static_cast<std::int64_t>(std::floor(now)) % 4 == 0 ? 1760.0 : 1174.7) / sampleRate_);
        }
        const float y = clickLevel_ * std::sin(6.2831853f * clickPhase_);
        clickPhase_ += clickPitch_, clickPhase_ -= std::floor(clickPhase_), clickLevel_ *= fall;
        out[0][done + i] += y, out[1][done + i] += y;
    }
}

void Engine::updateTransport() {
    if (hostDriven_) return;
    bool play = playing_.load(std::memory_order_relaxed);
    if (!play) countLeft_ = 0;
    else if (!transport_.playing && !countLeft_ && countIn_.load() > 0) countTotal_ = countLeft_ = static_cast<std::int64_t>(std::lround(countIn_.load() * 60.0 * sampleRate_ / bpm_.load()));
    if (countLeft_ > 0) play = false;  // render() starts the song on the exact sample
    const double bpm = bpm_.load(std::memory_order_relaxed);
    const auto loc = locateCount_.load(std::memory_order_acquire);
    if (play == transport_.playing && bpm == transport_.bpm && loc == seenLocate_) return;
    ProcessContext now;
    now.sampleRate = sampleRate_;
    now.transport = transport_;
    double ppq = transport_.playing ? now.ppqAt(position_) : transport_.anchorPpq;
    if (loc != seenLocate_) ppq = locatePpq_.load();
    seenLocate_ = loc;
    transport_ = {play, bpm, ppq, position_};
}

void Engine::render(const float* const* in, float* const* out, int frames) {
    [[maybe_unused]] DenormalGuard guard;
    for (int c = 0; c < 2; ++c) std::fill_n(out[c], frames, 0.f);
    updateTransport();

    const CompiledSong* s = nullptr;
    while (incomingSong_.pop(s)) {
        if (player_.song()) retiredSong_.push(player_.song());
        player_.adopt(s);
    }

    int done = 0, nextMidi = 0, nextParam = 0;
    bool live = true;
    while (done < frames) {
        const int offset = static_cast<int>(position_ % kGrid);
        if (offset == 0) {
            RenderGraph* g = nullptr;
            if (incoming_.pop(g)) {
                if (active_) retired_.push(active_);
                active_ = g;
            }
        }
        // Apply due parameter changes, then stop this chunk where the next one falls.
        while (nextParam < hostParamCount_ && hostParam_[nextParam].frame <= done) {
            const auto& p = hostParam_[nextParam++];
            if (active_)
                if (auto* d = active_->find(p.id)) d->setParam(p.index, p.value);
        }
        int n = std::min(kGrid - offset, frames - done);
        if (nextParam < hostParamCount_) n = std::min(n, hostParam_[nextParam].frame - done);
        if (countLeft_ > 0) n = static_cast<int>(std::min<std::int64_t>(n, countLeft_));
        const auto* song = player_.song();
        if (song && song->loop && !hostDriven_ && transport_.playing && transport_.anchorPpq < song->loopEnd) {
            auto turn = SongPlayer::sampleOf(transport_, sampleRate_, song->loopEnd);
            if (position_ >= turn) {
                transport_.anchorPpq = song->loopStart, transport_.anchorPos = position_;
                turn = SongPlayer::sampleOf(transport_, sampleRate_, song->loopEnd);
            }
            n = static_cast<int>(std::min<std::int64_t>(n, turn - position_));
        }

        gridEvents_.clear();
        Event e;
        if (live) {
            MidiMessage m;
            while (liveMidi_.pop(m))
                if (decode(m, e)) {
                    e.offset = static_cast<std::uint8_t>(offset);
                    gridEvents_.push(e);
                }
            live = false;
        }
        while (nextMidi < hostMidiCount_ && hostMidi_[nextMidi].frame < done + n) {
            const auto& h = hostMidi_[nextMidi++];
            if (decode(h.m, e)) {
                e.offset = static_cast<std::uint8_t>(offset + std::max(0, h.frame - done));
                gridEvents_.push(e);
            }
        }

        DeviceId target = 0;  // one device per chunk; notes for another wait for the next
        directEvents_.clear();
        while (waiting_.id || direct_.pop(waiting_)) {
            if (target && waiting_.id != target) break;
            target = waiting_.id;
            if (decode(waiting_.m, e)) e.offset = static_cast<std::uint8_t>(offset), directEvents_.push(e);
            waiting_.id = 0;
        }
        if (recording_.load(std::memory_order_relaxed)) {
            for (int k = 0; k < gridEvents_.size(); ++k) capture(gridEvents_[k], offset);
            for (int k = 0; k < directEvents_.size(); ++k) capture(directEvents_[k], offset);
        }

        if (active_) {
            ProcessContext ctx;
            ctx.directTarget = target;
            ctx.directEvents = &directEvents_;
            ctx.offset = offset;
            ctx.frames = n;
            ctx.sampleRate = sampleRate_;
            ctx.position = position_;
            ctx.transport = transport_;
            ctx.hostIn = in;
            ctx.hostOut = out;
            ctx.hostOffset = done;
            ctx.hostEvents = &gridEvents_;
            player_.advance(ctx, *active_);
            ctx.song = &player_;
            active_->process(ctx);
            if (active_->age >= active_->transition)
                settled_.store(active_->serial, std::memory_order_release);
        }
        clicks(out, done, n);
        position_ += n;
        done += n;
        if (countLeft_ > 0 && (countLeft_ -= n) == 0) transport_.playing = true, transport_.anchorPos = position_;
    }
    hostMidiCount_ = hostParamCount_ = 0;
    ppq_.store(transport_.playing ? transport_.anchorPpq + static_cast<double>(position_ - transport_.anchorPos) * transport_.bpm / (60.0 * sampleRate_) : transport_.anchorPpq, std::memory_order_relaxed);

    for (int c = 0; c < 2; ++c) {
        float peak = 0.f;
        for (int i = 0; i < frames; ++i) {
            if (!std::isfinite(out[c][i])) out[c][i] = 0.f;
            peak = std::max(peak, std::fabs(out[c][i]));
        }
        if (peak > meter_[c].load(std::memory_order_relaxed)) meter_[c].store(peak, std::memory_order_relaxed);
    }
}

}  // namespace vektur
