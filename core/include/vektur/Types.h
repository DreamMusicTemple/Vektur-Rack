// Vektur Core: signal types and fixed-size buffers shared by every device.
#pragma once
#include <array>
#include <cstdint>

namespace vektur {

// The engine renders on an absolute grid of kGrid samples. Host buffers are split so
// that no chunk crosses a grid line. Every buffer below covers exactly one grid block
// and is indexed by position within the grid, so results never depend on host size.
inline constexpr int kGrid = 64;
inline constexpr int kCvStep = 16;
inline constexpr int kCvSlots = kGrid / kCvStep;

using DeviceId = std::uint32_t;
using CableId = std::uint32_t;

enum class Signal : std::uint8_t { Audio, Cv, Gate, Clock, Midi };

inline bool isEventSignal(Signal s) { return s == Signal::Gate || s == Signal::Clock || s == Signal::Midi; }

// Which output may feed which input. Cv -> Gate converts at a threshold.
inline bool compatible(Signal out, Signal in) {
    if (out == in) return true;
    if (out == Signal::Cv && in == Signal::Gate) return true;
    if (out == Signal::Clock && in == Signal::Gate) return true;
    return false;
}

struct AudioBuf {              // one stereo cable
    float ch[2][kGrid] = {};
};

struct CvBuf {                 // one value per kCvStep samples, nominal range -1..1
    float v[kCvSlots] = {};
};

struct Event {
    enum Type : std::uint8_t { NoteOn, NoteOff, Control, PitchBend, Pressure, AllOff, GateOn, GateOff, Tick };
    Type type = NoteOn;
    std::uint8_t channel = 0;
    std::uint8_t number = 0;   // note or controller number
    std::uint8_t offset = 0;   // sample position within the grid block
    float value = 0.f;         // velocity, controller value or gate level
};

class EventBuf {
public:
    static constexpr int kCapacity = 128;
    static constexpr int kReservedForOffs = 48;  // a full buffer must still accept note-offs

    void clear() { count_ = 0; }
    bool push(const Event& e) {
        const bool release = e.type == Event::NoteOff || e.type == Event::GateOff || e.type == Event::AllOff;
        if (count_ >= (release ? kCapacity : kCapacity - kReservedForOffs)) return false;
        ev_[static_cast<std::size_t>(count_++)] = e;
        return true;
    }
    int size() const { return count_; }
    const Event& operator[](int i) const { return ev_[static_cast<std::size_t>(i)]; }

private:
    std::array<Event, kCapacity> ev_{};
    int count_ = 0;
};

}  // namespace vektur
