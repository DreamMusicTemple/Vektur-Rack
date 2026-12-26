// Vektur engine. Methods are marked by the thread that may call them.
#pragma once
#include <atomic>
#include <memory>

#include "vektur/Graph.h"
#include "vektur/SpscQueue.h"

namespace vektur {

struct MidiMessage { std::uint8_t status = 0, data1 = 0, data2 = 0; };
struct MeterValue { float peak[2] = {0.f, 0.f}; };

class Engine {
public:
    explicit Engine(const Registry&);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // --- Control thread -----------------------------------------------------
    Rack& rack() { return rack_; }
    const Rack& rack() const { return rack_; }
    void prepare(double sampleRate);  // only while stopped
    void start();                     // call before the audio callback starts
    void stop();                      // call after the audio callback has stopped
    void commit();                    // publish rack edits; never blocks
    bool pump();                      // call regularly (e.g. every display frame); true when idle
    void setPlaying(bool);
    void setTempo(double bpm);
    void locate(double ppq);
    bool sendMidi(const MidiMessage&);  // live input from one non-audio thread
    bool play(DeviceId, const MidiMessage&);  // straight into one device, from the control thread
    int latency() const { return latency_; }
    std::vector<CableId> feedbackCables() const;
    MeterValue takeMeter();
    double songPosition() const { return ppq_.load(std::memory_order_relaxed); }  // in quarter notes
    double tempo() const { return bpm_.load(); }
    void setCountIn(int beats) { countIn_.store(beats); }        // before the next start
    void setClick(bool on) { click_.store(on); }                 // metronome while playing
    void setRecording(bool on) { recording_.store(on); }         // capture live notes with their song position
    bool captured(Captured& c) { return captured_.pop(c); }
    void setFadeMilliseconds(double ms) { fadeMs_ = ms; }

    // --- Audio thread -------------------------------------------------------
    void hostTransport(bool playing, double bpm, double ppq);   // overrides the internal transport
    void hostMidi(const MidiMessage&, int frame);               // frames must not decrease
    void hostParam(DeviceId, int paramIndex, float value, int frame);
    void render(const float* const* in, float* const* out, int frames);  // out: 2 channels

private:
    struct HostMidi { MidiMessage m; int frame; };
    struct HostParam { DeviceId id; int index; float value; int frame; };
    static constexpr int kMaxHostEvents = 512;

    void publish(std::unique_ptr<RenderGraph>);
    void collect();
    bool publishSong();
    void capture(const Event&, int offset);
    void clicks(float* const* out, int done, int frames);
    void updateTransport();

    Rack rack_;
    double sampleRate_ = 48000.0;
    double fadeMs_ = 8.0;
    int latency_ = 0;

    // control side
    bool running_ = false, dirty_ = false;
    std::uint64_t serial_ = 0;
    RenderGraph* latest_ = nullptr;    // owned by the audio side once published

    // shared
    SpscQueue<RenderGraph*, 8> incoming_, retired_;
    SpscQueue<MidiMessage, 256> liveMidi_;
    struct Direct { DeviceId id = 0; MidiMessage m; };
    SpscQueue<Direct, 256> direct_;
    std::atomic<std::uint64_t> settled_{0};
    std::atomic<bool> playing_{false};
    std::atomic<double> bpm_{120.0}, locatePpq_{0.0};
    std::atomic<std::uint32_t> locateCount_{0};
    std::atomic<float> meter_[2]{};
    std::atomic<double> ppq_{0.0};

    std::shared_ptr<const CompiledSong> songs_[8];  // keeps each published song until the audio side lets go
    std::uint64_t songVersion_ = 0;
    SpscQueue<const CompiledSong*, 8> incomingSong_, retiredSong_;
    std::atomic<int> countIn_{0};
    std::atomic<bool> click_{false}, recording_{false};
    SpscQueue<Captured, 1024> captured_;

    // audio side
    SongPlayer player_;
    std::int64_t countLeft_ = 0, countTotal_ = 0;
    float clickPhase_ = 0.f, clickLevel_ = 0.f, clickPitch_ = 0.f;
    RenderGraph* active_ = nullptr;
    std::int64_t position_ = 0;
    Transport transport_;
    bool hostDriven_ = false;
    std::uint32_t seenLocate_ = 0;
    HostMidi hostMidi_[kMaxHostEvents];
    HostParam hostParam_[kMaxHostEvents];
    int hostMidiCount_ = 0, hostParamCount_ = 0;
    EventBuf gridEvents_, directEvents_;
    Direct waiting_;
};

}  // namespace vektur
