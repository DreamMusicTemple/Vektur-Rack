// The song: note clips on tracks, knob automation and a loop. Positions are in quarter notes.
// Song and its editing functions belong to the control thread. SongPlayer runs on the audio thread.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "vektur/Device.h"

namespace vektur {

inline constexpr double kBar = 4.0;

struct SongNote {
    double at = 0.0, length = 0.25;  // from the start of the clip's content
    int note = 60;
    float velocity = 0.8f;
};

struct SongClip {
    int id = 0;
    double at = 0.0, length = kBar;  // place on the timeline
    double repeat = 0.0;             // content length; shorter than the clip means it repeats. 0: plays once
    std::string name;
    std::vector<SongNote> notes;
};

struct SongTrack {
    int id = 0;
    DeviceId device = 0;             // plays straight into this device's MIDI input, no cable needed
    std::string name;
    bool mute = false, solo = false;
    std::vector<SongClip> clips;
};

struct SongPoint { double at = 0.0; float value = 0.f; };  // value: position along the control, 0..1

struct SongLane {                    // automation for one control
    DeviceId device = 0;
    int param = 0;                   // permanent id
    bool on = true;
    std::vector<SongPoint> points;
};

struct Song {
    std::vector<SongTrack> tracks;
    std::vector<SongLane> lanes;
    bool loop = false;
    double loopStart = 0.0, loopEnd = 2 * kBar;

    bool empty() const { return tracks.empty() && lanes.empty() && !loop; }
    double length() const;           // end of the last clip or point
    SongTrack* track(int id);
    SongClip* clip(int id, SongTrack** owner = nullptr);
    SongLane* lane(DeviceId, int param);
    int newId() const;               // free for a track or a clip
};

inline constexpr int kMaxSongNotes = 100000;
void normalise(Song&);               // sorts, clamps and drops anything unusable

// ---- Editing -------------------------------------------------------------------------------
std::vector<SongNote> flatten(const SongClip&);  // what the clip plays, at timeline positions
int addPerformance(Song&, int track, std::vector<SongNote> played, double from, double to);  // whole bars; joins clips it overlaps
int splitClip(Song&, int clip, double at);       // id of the right-hand part, 0 when nothing was split
void quantise(SongClip&, double grid, float strength);
void transpose(SongClip&, int semitones);
void writeAutomation(Song&, DeviceId, int param, std::vector<SongPoint> moved);  // replaces what lies under it
void thin(std::vector<SongPoint>&, float tolerance);
float valueAt(const std::vector<SongPoint>&, double at, bool stepped);

// Notes as they were played, turned into a performance
struct Captured { double at = 0.0; int note = 0; float velocity = 0.f; };  // velocity 0: released
class Take {
public:
    void begin(const Song&);
    void add(const Captured&);
    int finish(Song&, int track, double now);    // clip id, 0 when nothing was played

private:
    void end(std::size_t k, double at);
    struct Held { int note; std::size_t index; };
    std::vector<SongNote> notes_;
    std::vector<Held> held_;
    double from_ = 0.0, to_ = 0.0, last_ = 0.0, loopStart_ = 0.0, loopEnd_ = 0.0;
};

std::string songText(const Song&);               // the "song" part of a project
bool readSong(const std::string& json, Song&);

// ---- Playback ------------------------------------------------------------------------------
struct CompiledSong {                            // immutable once published
    struct Note { double at, end; std::uint8_t note; float velocity; };
    struct Track { int id; DeviceId device; std::vector<Note> notes; };
    struct Lane { DeviceId device; int index; bool stepped; const ParamDesc* desc; std::vector<SongPoint> points; };
    std::vector<Track> tracks;
    std::vector<Lane> lanes;
    bool loop = false;
    double loopStart = 0.0, loopEnd = 0.0;
};

struct SongEvent { DeviceId device; Event event; };

struct RenderGraph;
class SongPlayer {
public:
    void adopt(const CompiledSong*);
    const CompiledSong* song() const { return song_; }
    static std::int64_t sampleOf(const Transport&, double sampleRate, double ppq);
    void advance(const ProcessContext&, const RenderGraph&);  // collects this chunk's events, sorted by time
    const SongEvent* events() const { return events_; }
    int count() const { return count_; }
    bool playsInto(DeviceId d) const {
        for (int i = 0; i < count_; ++i) if (events_[i].device == d) return true;
        return false;
    }
    void reset() { held_ = count_ = 0, was_ = {}; }

private:
    struct Held { int track; DeviceId device; std::uint8_t note; double end; std::int64_t from, cut; };
    static constexpr int kHeld = 512, kPerDevice = 40;
    void release(int k, int offset);
    void releaseAll(int offset);
    const CompiledSong* song_ = nullptr;
    Transport was_;
    double floor_ = 0.0;             // everything up to here has been played
    Held heldNotes_[kHeld];
    int held_ = 0, count_ = 0;
    bool swapped_ = false;
    SongEvent events_[2 * kHeld];
};

}  // namespace vektur
