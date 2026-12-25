// Compiled, immutable-structure render graph. Built on the control thread, run on the audio thread.
#pragma once
#include <memory>
#include <vector>

#include "vektur/Rack.h"

namespace vektur {

// Run-time state of one cable.
struct Edge {
    Cable cable{};
    Signal from{}, to{};
    std::shared_ptr<Instance> source;
    bool feedback = false;       // closes a loop: delayed by exactly kGrid samples
    int compensation = 0;        // audio delay compensation in samples

    OutputPort delayed;          // feedback only: the previous grid block
    std::vector<float> ring[2];  // compensation only
    int ringPos = 0;
    AudioBuf compensated;
    EventBuf converted;          // Cv -> Gate only
    bool gateHigh = false;

    void latchFeedback();        // at grid start, before any device runs
    void pull(const ProcessContext&, InputView&);
};

struct InputBinding {
    Edge* current = nullptr;
    Edge* previous = nullptr;    // faded out after a graph change
    bool changed = false;
    int hold = 0;                // wait for a new compensation line to fill before fading
    std::unique_ptr<AudioBuf> mixAudio;
    std::unique_ptr<CvBuf> mixCv;
};

struct Node {
    std::shared_ptr<Instance> instance;
    int section = 0;
    std::vector<InputBinding> inputs;
    std::vector<InputView> views;
};

struct MacroLink {  // a macro output driving a parameter, applied once per grid block
    std::shared_ptr<Instance> source, target;
    int output = 0, param = 0;
    float low = 0.f, high = 1.f;
    std::shared_ptr<MacroState> state;
    void apply();
};

struct RenderGraph {
    std::vector<MacroLink> macros;
    std::vector<Node> nodes;                    // render order
    std::vector<std::shared_ptr<Edge>> edges;   // current edges
    std::vector<std::shared_ptr<Edge>> retiring;
    std::vector<Edge*> feedback;
    std::vector<std::pair<DeviceId, Instance*>> byId;  // sorted
    std::uint64_t serial = 0;
    std::int64_t age = 0;                       // samples since this graph went live
    int fadeLength = 0;
    int transition = 0;                         // samples until every fade is complete
    bool needsCleanup = false;                  // holds deleted devices or old cables
    int latency = 0;
    EventBuf merged;                            // patched events plus notes played directly

    void process(const ProcessContext&);
    Instance* find(DeviceId) const;
};

struct CompileOptions { int fadeLength = 0; };

// previous may be null. Devices and cables that disappeared stay alive in the result
// until their fades finish, after which the caller compiles again to drop them.
std::unique_ptr<RenderGraph> compile(const Rack&, const RenderGraph* previous, const CompileOptions&);

}  // namespace vektur
