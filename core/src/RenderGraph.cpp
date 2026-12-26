// Audio thread: no allocation, no locks, no system calls.
#include <algorithm>
#include <cmath>

#include "vektur/Graph.h"

namespace vektur {
namespace {

const AudioBuf kSilence{};
const CvBuf kZeroCv{};
const EventBuf kNoEvents{};

// Keeps patched feedback loops bounded. Linear up to full scale, then saturates below 2.
inline float bound(float x) {
    if (!std::isfinite(x)) return 0.f;
    const float a = std::fabs(x);
    if (a <= 1.f) return x;
    const float y = 1.f + (a - 1.f) / a;
    return x < 0.f ? -y : y;
}

inline float fadeGain(std::int64_t age, int hold, int length) {
    const float t = std::clamp(static_cast<float>(age - hold) / static_cast<float>(length), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

}  // namespace

void MacroLink::apply() {
    const float v = source->outputs[static_cast<std::size_t>(output)].cv.v[kCvSlots - 1];
    if (v == state->last) return;
    state->last = v;
    target->setParam(param, target->desc.params[static_cast<std::size_t>(param)].fromPosition(low + (high - low) * v));
}

void Edge::latchFeedback() {
    const auto& src = source->outputs[static_cast<std::size_t>(cable.outPort)];
    switch (from) {
        case Signal::Audio:
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < kGrid; ++i) delayed.audio.ch[c][i] = bound(src.audio.ch[c][i]);
            break;
        case Signal::Cv:
            for (int i = 0; i < kCvSlots; ++i) delayed.cv.v[i] = bound(src.cv.v[i]);
            break;
        default: delayed.events = src.events;
    }
}

void Edge::pull(const ProcessContext& ctx, InputView& view) {
    const auto& src = feedback ? delayed : source->outputs[static_cast<std::size_t>(cable.outPort)];
    view.connected = true;
    if (to == Signal::Audio) {
        view.audio = &src.audio;
        if (compensation > 0) {
            for (int i = ctx.offset; i < ctx.end(); ++i) {
                const auto p = static_cast<std::size_t>(ringPos);
                for (int c = 0; c < 2; ++c) {
                    compensated.ch[c][i] = ring[c][p];
                    ring[c][p] = src.audio.ch[c][i];
                }
                if (++ringPos == compensation) ringPos = 0;
            }
            view.audio = &compensated;
        }
    } else if (to == Signal::Cv) {
        view.cv = &src.cv;
    } else if (from == Signal::Cv) {
        if (ctx.offset == 0) converted.clear();
        for (int i = ctx.offset; i < ctx.end(); ++i) {
            if (i % kCvStep) continue;
            const float v = src.cv.v[i / kCvStep];
            const bool high = gateHigh ? v > 0.4f : v > 0.5f;
            if (high == gateHigh) continue;
            gateHigh = high;
            Event e;
            e.type = high ? Event::GateOn : Event::GateOff;
            e.offset = static_cast<std::uint8_t>(i);
            e.value = high ? std::min(v, 1.f) : 0.f;
            converted.push(e);
        }
        view.events = &converted;
    } else {
        view.events = &src.events;
    }
}

Instance* RenderGraph::find(DeviceId id) const {
    const auto it = std::lower_bound(byId.begin(), byId.end(), id,
                                     [](const auto& p, DeviceId v) { return p.first < v; });
    return it != byId.end() && it->first == id ? it->second : nullptr;
}

void RenderGraph::process(const ProcessContext& ctx) {
    if (ctx.offset == 0) {
        for (auto* e : feedback) e->latchFeedback();
        for (auto& n : nodes)
            for (auto& o : n.instance->outputs) o.events.clear();
    }
    if (ctx.offset == 0)
        for (auto& m : macros) m.apply();
    for (auto& n : nodes) {
        for (std::size_t k = 0; k < n.inputs.size(); ++k) {
            auto& b = n.inputs[k];
            InputView v;
            v.audio = &kSilence;
            v.cv = &kZeroCv;
            v.events = &kNoEvents;
            v.eventsReset = b.changed && age == 0;
            if (b.current) b.current->pull(ctx, v);
            if (b.mixAudio || b.mixCv) {
                InputView old;
                old.audio = &kSilence;
                old.cv = &kZeroCv;
                if (b.previous) b.previous->pull(ctx, old);
                v.connected = v.connected || (b.previous && age < transition);
                if (b.mixAudio) {
                    for (int i = ctx.offset; i < ctx.end(); ++i) {
                        const float w = fadeGain(age + i - ctx.offset, b.hold, fadeLength);
                        for (int c = 0; c < 2; ++c)
                            b.mixAudio->ch[c][i] = old.audio->ch[c][i] + w * (v.audio->ch[c][i] - old.audio->ch[c][i]);
                    }
                    v.audio = b.mixAudio.get();
                } else {
                    for (int i = ctx.offset; i < ctx.end(); ++i) {
                        if (i % kCvStep) continue;
                        const int s = i / kCvStep;
                        const float w = fadeGain(age + i - ctx.offset, b.hold, fadeLength);
                        b.mixCv->v[s] = old.cv->v[s] + w * (v.cv->v[s] - old.cv->v[s]);
                    }
                    v.cv = b.mixCv.get();
                }
            }
            n.views[k] = v;
        }
        const bool direct = ctx.directTarget == n.instance->id;
        const bool sung = ctx.song && ctx.song->count() && ctx.song->playsInto(n.instance->id);
        if ((direct || sung) && n.section == 0)
            for (std::size_t k = 0; k < n.views.size(); ++k) {
                if (n.instance->desc.inputs[k].signal != Signal::Midi) continue;
                merged.clear();
                if (direct) for (int e = 0; e < ctx.directEvents->size(); ++e) merged.push((*ctx.directEvents)[e]);
                EventCursor patched(n.views[k].events, ctx.offset);
                if (sung)
                    for (int s = 0; s < ctx.song->count(); ++s) {  // both are in time order: keep it so
                        const auto& x = ctx.song->events()[s];
                        if (x.device != n.instance->id) continue;
                        while (const auto* e = patched.take(static_cast<int>(x.event.offset) - 1)) merged.push(*e);
                        merged.push(x.event);
                    }
                while (const auto* e = patched.take(ctx.end() - 1)) merged.push(*e);
                n.views[k].events = &merged;
                break;
            }
        Io io(n.views, n.instance->outputs, n.instance->params.get(), n.instance->data.get());
        ProcessContext local = ctx;
        local.section = n.section;
        n.instance->processor->process(local, io);
        n.instance->applyPower(n.section, ctx.offset, ctx.frames, n.views);
    }
    age += ctx.frames;
}

}  // namespace vektur
