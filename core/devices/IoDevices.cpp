// Host audio and MIDI sockets.
#include "Devices.h"

namespace vektur {
namespace {

class AudioIn : public Processor {
    void prepare(double) override {}
    void reset() override {}
    void process(const ProcessContext& c, Io& io) override {
        auto& o = io.out(0).audio;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < c.frames; ++i)
                o.ch[ch][c.offset + i] = c.hostIn && c.hostIn[ch] ? c.hostIn[ch][c.hostOffset + i] : 0.f;
    }
};

class AudioOut : public Processor {
    void prepare(double sr) override { level_.prepare(sr, 5.0); }
    void reset() override { first_ = true; }
    void process(const ProcessContext& c, Io& io) override {
        level_.target(io.param(0));
        if (first_) level_.snap(io.param(0)), first_ = false;
        const auto& in = *io.in(0).audio;
        for (int i = 0; i < c.frames; ++i) {
            const float g = level_.next();
            for (int ch = 0; ch < 2; ++ch) c.hostOut[ch][c.hostOffset + i] += g * in.ch[ch][c.offset + i];
        }
    }
    Smoothed level_;
    bool first_ = true;
};

class MidiIn : public Processor {
    void prepare(double) override {}
    void reset() override {}
    void process(const ProcessContext& c, Io& io) override {
        if (!c.hostEvents) return;
        for (int i = 0; i < c.hostEvents->size(); ++i) io.out(0).events.push((*c.hostEvents)[i]);
    }
};

}  // namespace

void registerIoDevices(Registry& r) {
    DeviceDesc in{"io.audio-in", "Audio Input", {}, {}, {{0, "Audio", Signal::Audio}}};
    r.add(in, [] { return std::make_unique<AudioIn>(); });
    DeviceDesc out{"io.audio-out", "Audio Output", {{0, "Level", 0.f, 1.f, 1.f}}, {{0, "Audio", Signal::Audio}}, {}};
    out.singleton = out.sink = true;
    r.add(out, [] { return std::make_unique<AudioOut>(); });
    DeviceDesc midi{"io.midi-in", "MIDI Input", {}, {}, {{0, "MIDI", Signal::Midi}}};
    r.add(midi, [] { return std::make_unique<MidiIn>(); });
}

void registerAllDevices(Registry& r) {
    registerIoDevices(r);
    registerSourceDevices(r);
    registerUtilityDevices(r);
    registerDynamicsDevices(r);
    registerEffectDevices(r);
    registerInstrumentDevices(r);
    registerModulationDevices(r);
    registerPlayerDevices(r);
    registerSynthDevices(r);
    registerModelDevices(r);
    registerSampleDevices(r);
    registerRackDevices(r);
    registerSpaceDevices(r);
    registerConsoleDevices(r);
}

}  // namespace vektur
