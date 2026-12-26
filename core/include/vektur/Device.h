// Vektur Core: the device contract. A device is a static descriptor plus a Processor.
#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <atomic>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "vektur/Types.h"
#include "vektur/Sample.h"

namespace vektur {

struct ParamDesc {
    int id;                    // permanent: never renumber or reuse once shipped
    std::string name;
    float min, max, def;
    enum Curve { Linear, Log, Stepped } curve = Linear;
    std::string unit = "";

    float fromPosition(float x) const {  // 0..1 along the control
        x = x < 0.f ? 0.f : x > 1.f ? 1.f : x;
        return curve == Log ? min * std::pow(max / min, x) : min + x * (max - min);
    }
    float toPosition(float v) const { return curve == Log ? std::log(v / min) / std::log(max / min) : (v - min) / (max - min); }
};

struct PortDesc {
    int id;                    // permanent
    std::string name;
    Signal signal;
    int section = 0;
};

struct DeviceDesc {
    std::string typeId;        // permanent, e.g. "mod.lfo"
    std::string name;
    std::vector<ParamDesc> params;
    std::vector<PortDesc> inputs;
    std::vector<PortDesc> outputs;
    bool singleton = false;    // at most one per rack
    bool sink = false;         // writes to the host output
    int sampleSlots = 0;       // audio files the device can hold
    int dataSize = 0;          // extra values for patterns and curves, saved with the project
    int sections = 1;          // independent signal paths, scheduled separately (split and merge halves)
};

struct Transport {
    bool playing = false;
    double bpm = 120.0;
    double anchorPpq = 0.0;    // musical position at anchorPos
    std::int64_t anchorPos = 0;
};

class SongPlayer;

struct ProcessContext {
    int section = 0;           // which signal path to run
    int offset = 0;            // first sample of this chunk within the grid block
    int frames = 0;
    double sampleRate = 48000.0;
    std::int64_t position = 0; // absolute sample position of the first sample
    Transport transport;
    const float* const* hostIn = nullptr;   // null when there is no input
    float* const* hostOut = nullptr;
    int hostOffset = 0;        // first sample of this chunk within the host buffer
    const EventBuf* hostEvents = nullptr;   // offsets are grid-relative
    std::uint32_t directTarget = 0;         // a device played by hand, whatever is patched to it
    const EventBuf* directEvents = nullptr;
    const SongPlayer* song = nullptr;       // notes the song plays in this chunk

    int end() const { return offset + frames; }
    double ppqAt(std::int64_t pos) const {  // pure function of position: no drift
        return transport.anchorPpq +
               static_cast<double>(pos - transport.anchorPos) * transport.bpm / (60.0 * sampleRate);
    }
};

struct InputView {
    const AudioBuf* audio = nullptr;
    const CvBuf* cv = nullptr;
    const EventBuf* events = nullptr;
    bool connected = false;
    bool eventsReset = false;  // the event source changed: release everything held
};

struct OutputPort {
    Signal signal = Signal::Audio;
    AudioBuf audio;
    CvBuf cv;
    EventBuf events;
};

class Io {
public:
    Io(const std::vector<InputView>& in, std::vector<OutputPort>& out, const std::atomic<float>* p, const std::atomic<float>* d = nullptr)
        : in_(in), out_(out), p_(p), d_(d) {}
    const InputView& in(int i) const { return in_[static_cast<std::size_t>(i)]; }
    OutputPort& out(int i) { return out_[static_cast<std::size_t>(i)]; }
    float param(int i) const { return p_[i].load(std::memory_order_relaxed); }
    float data(int i) const { return d_[i].load(std::memory_order_relaxed); }

private:
    const std::vector<InputView>& in_;
    std::vector<OutputPort>& out_;
    const std::atomic<float>* p_;
    const std::atomic<float>* d_;
};

class Processor {
public:
    virtual ~Processor() = default;
    virtual void prepare(double sampleRate) = 0;  // control thread; may allocate
    virtual void reset() = 0;                     // audio thread safe
    virtual void process(const ProcessContext&, Io&) = 0;  // audio thread: no allocation, locks or I/O
    virtual void setSample(int, std::shared_ptr<const Sample>) {}  // control thread
    virtual const std::atomic<float>* readouts() const { return nullptr; }  // values for displays; any thread
    virtual int readoutCount() const { return 0; }
    virtual const float* recording(int /*channel*/, int* /*frames*/, double* /*rate*/) const { return nullptr; }  // a finished take, or null
    virtual void releaseRecording() {}
    virtual int latency() const { return 0; }     // samples, constant after prepare
};

// Walks the events of one chunk in time order. Call take(frame) for each frame.
class EventCursor {
public:
    EventCursor(const EventBuf* b, int from) : b_(b) {
        while (b_ && i_ < b_->size() && (*b_)[i_].offset < from) ++i_;
    }
    const Event* take(int frame) {
        if (!b_ || i_ >= b_->size() || (*b_)[i_].offset > frame) return nullptr;
        return &(*b_)[i_++];
    }

private:
    const EventBuf* b_;
    int i_ = 0;
};

// One-pole smoother. Advance once per sample.
class Smoothed {
public:
    void prepare(double sr, double ms) { k_ = static_cast<float>(1.0 - std::exp(-1.0 / (sr * ms * 0.001))); }
    void snap(float v) { y_ = t_ = v; }
    void target(float v) { t_ = v; }
    float next() {
        y_ += k_ * (t_ - y_);
        if (std::fabs(t_ - y_) < 1e-7f) y_ = t_;
        return y_;
    }
    float value() const { return y_; }

private:
    float y_ = 0.f, t_ = 0.f, k_ = 1.f;
};

// A placed device: processor, output buffers and live parameter values.
class Instance {
public:
    Instance(DeviceId id, const DeviceDesc& d, std::unique_ptr<Processor> p);
    void prepare(double sampleRate);

    const DeviceId id;
    const DeviceDesc& desc;
    std::unique_ptr<Processor> processor;
    std::vector<OutputPort> outputs;
    std::unique_ptr<std::atomic<float>[]> params;
    std::unique_ptr<std::atomic<float>[]> data;
    std::vector<std::shared_ptr<const Sample>> samples;  // control thread only
    std::string label;                                   // user's name; control thread only

    int group = 0;                                       // container it sits in; control thread only

    // Switching a device off fades between its output and its input, or silence for a source.
    std::atomic<bool> on{true};
    bool canSwitch() const { return !desc.outputs.empty() && desc.typeId.rfind("io.", 0) != 0 && hasAudioOut_; }
    void applyPower(int section, int offset, int frames, const std::vector<InputView>& in);  // audio thread

    int paramIndex(int paramId) const;
    void setParam(int index, float v);  // clamps; safe from any thread

private:
    bool hasAudioOut_ = false, passes_ = false;
    float power_ = 1.f, powerStep_ = 0.01f;
    std::vector<float> dry_[2];  // delays the bypassed signal by the device's latency
    std::size_t dryPos_ = 0;
};

}  // namespace vektur
