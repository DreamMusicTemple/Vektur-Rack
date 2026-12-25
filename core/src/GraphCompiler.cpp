// Turns the rack into a render order. Control thread; may allocate.
#include <algorithm>
#include <map>
#include <set>

#include "vektur/Graph.h"

namespace vektur {
namespace {

// A device with several sections is several units: its halves are ordered independently.
using Unit = std::pair<DeviceId, int>;
using Adjacency = std::map<Unit, std::vector<Unit>>;

bool reaches(const Adjacency& adj, Unit from, Unit target) {
    std::vector<Unit> stack{from};
    std::set<Unit> seen;
    while (!stack.empty()) {
        const auto n = stack.back();
        stack.pop_back();
        if (n == target) return true;
        if (!seen.insert(n).second) continue;
        const auto it = adj.find(n);
        if (it != adj.end()) stack.insert(stack.end(), it->second.begin(), it->second.end());
    }
    return false;
}

bool sameCable(const Cable& a, const Cable& b) { return a.id == b.id; }

}  // namespace

std::unique_ptr<RenderGraph> compile(const Rack& rack, const RenderGraph* prev, const CompileOptions& opt) {
    auto g = std::make_unique<RenderGraph>();
    g->fadeLength = opt.fadeLength;
    const bool fading = prev && opt.fadeLength > 0;

    // 1. Devices: everything in the rack, plus deleted devices that must fade out first.
    std::vector<std::shared_ptr<Instance>> devices = rack.devices();
    std::set<DeviceId> live, known;
    for (const auto& d : devices) live.insert(d->id), known.insert(d->id);
    if (fading) {
        // A deleted device is only worth keeping if it still feeds something audible or is a sink.
        for (const auto& n : prev->nodes) {
            const auto id = n.instance->id;
            const bool wasCurrent = std::any_of(prev->edges.begin(), prev->edges.end(),
                                                [&](const auto& e) { return e->cable.from == id || e->cable.to == id; });
            if (!known.count(id) && wasCurrent) devices.push_back(n.instance), known.insert(id);
        }
    }
    std::map<DeviceId, std::shared_ptr<Instance>> byId;
    for (const auto& d : devices) byId[d->id] = d;
    const auto source = [&](const Cable& c) { return Unit{c.from, byId[c.from]->desc.outputs[static_cast<std::size_t>(c.outPort)].section}; };
    const auto target = [&](const Cable& c) { return Unit{c.to, byId[c.to]->desc.inputs[static_cast<std::size_t>(c.inPort)].section}; };

    // 2. Old edges, by destination input.
    std::map<std::pair<DeviceId, int>, std::shared_ptr<Edge>> oldAt;
    if (prev)
        for (const auto& e : prev->edges) oldAt[{e->cable.to, e->cable.inPort}] = e;

    // 3. Direct edges that already exist form an acyclic set, so they claim the order first.
    Adjacency adj;
    for (const auto& entry : oldAt) {
        const auto& e = entry.second;
        if (!e->feedback && known.count(e->cable.from) && known.count(e->cable.to) &&
            (fading || std::any_of(rack.cables().begin(), rack.cables().end(),
                                   [&](const Cable& c) { return sameCable(c, e->cable); })))
            adj[source(e->cable)].push_back(target(e->cable));
    }

    // 4. Remaining cables join in creation order. The one that closes a loop becomes feedback.
    struct Planned { Cable c; bool feedback; int comp = 0; std::shared_ptr<Edge> old; };
    std::vector<Planned> plan;
    auto cables = rack.cables();
    std::sort(cables.begin(), cables.end(), [](const Cable& a, const Cable& b) { return a.id < b.id; });
    for (const auto& c : cables) {
        const auto it = oldAt.find({c.to, c.inPort});
        auto old = it == oldAt.end() ? nullptr : it->second;
        if (old && !old->feedback && sameCable(old->cable, c)) {
            plan.push_back({c, false, 0, old});
            continue;
        }
        const bool loop = reaches(adj, target(c), source(c));
        if (!loop) adj[source(c)].push_back(target(c));
        plan.push_back({c, loop, 0, old});
    }

    // 5. Topological order. Rack position breaks ties, so the order is stable.
    std::map<Unit, int> pending;
    for (const auto& a : adj)
        for (const auto& t : a.second) ++pending[t];
    std::vector<Unit> units, order;
    for (const auto& d : devices)
        for (int s = 0; s < d->desc.sections; ++s) units.push_back({d->id, s});
    std::vector<bool> done(units.size(), false);
    while (order.size() < units.size()) {
        bool progress = false;
        for (std::size_t i = 0; i < units.size(); ++i) {
            if (done[i] || pending[units[i]] > 0) continue;
            done[i] = progress = true;
            order.push_back(units[i]);
            for (const auto& t : adj[units[i]]) --pending[t];
            break;
        }
        if (!progress) return nullptr;  // unreachable: adj is acyclic by construction
    }

    // 6. Audio delay compensation over the current cables.
    std::map<Unit, int> arrive, leave;
    for (const auto& u : order) {
        const auto& d = byId[u.first];
        int latest = 0;
        for (const auto& p : plan)
            if (target(p.c) == u && !p.feedback &&
                byId[p.c.from]->desc.outputs[static_cast<std::size_t>(p.c.outPort)].signal == Signal::Audio)
                latest = std::max(latest, leave[source(p.c)]);
        arrive[u] = latest;
        leave[u] = latest + d->processor->latency();
        if (d->desc.sink && live.count(d->id)) g->latency = std::max(g->latency, latest);
    }
    for (auto& p : plan)
        if (!p.feedback && byId[p.c.from]->desc.outputs[static_cast<std::size_t>(p.c.outPort)].signal == Signal::Audio)
            p.comp = arrive[target(p.c)] - leave[source(p.c)];

    // 7. Edges: reuse unchanged ones with their state, create the rest.
    std::map<std::pair<DeviceId, int>, std::shared_ptr<Edge>> newAt;
    for (const auto& p : plan) {
        std::shared_ptr<Edge> e;
        if (p.old && sameCable(p.old->cable, p.c) && p.old->feedback == p.feedback &&
            p.old->compensation == p.comp) {
            e = p.old;
        } else {
            e = std::make_shared<Edge>();
            e->cable = p.c;
            e->source = byId[p.c.from];
            e->from = e->source->desc.outputs[static_cast<std::size_t>(p.c.outPort)].signal;
            e->to = byId[p.c.to]->desc.inputs[static_cast<std::size_t>(p.c.inPort)].signal;
            e->feedback = p.feedback;
            e->compensation = p.comp;
            if (p.comp > 0)
                for (auto& r : e->ring) r.assign(static_cast<std::size_t>(p.comp), 0.f);
        }
        newAt[{p.c.to, p.c.inPort}] = e;
        g->edges.push_back(e);
        if (e->feedback) g->feedback.push_back(e.get());
    }

    // 8. Nodes and input bindings.
    int transition = 0;
    for (const auto& u : order) {
        const auto& d = byId[u.first];
        Node n;
        n.instance = d;
        n.section = u.second;
        const bool deleted = !live.count(d->id);
        for (int i = 0; i < static_cast<int>(d->desc.inputs.size()); ++i) {
            InputBinding b;
            if (d->desc.inputs[static_cast<std::size_t>(i)].section != u.second) {
                n.inputs.push_back(std::move(b));  // belongs to another section: reads as silence here
                continue;
            }
            const auto key = std::make_pair(d->id, i);
            const auto o = oldAt.count(key) ? oldAt[key] : nullptr;
            const auto c = newAt.count(key) ? newAt[key] : nullptr;
            const auto sig = d->desc.inputs[static_cast<std::size_t>(i)].signal;
            if (deleted && !d->desc.sink) {
                b.current = o.get();  // keep a fading device fed exactly as before
                if (o) g->retiring.push_back(o);
                if (o && o->feedback) g->feedback.push_back(o.get());
            } else {
                b.current = c.get();
                b.changed = prev && o != c;
                if (b.changed && fading && !isEventSignal(sig)) {
                    b.previous = o.get();
                    if (o) {
                        g->retiring.push_back(o);
                        if (o->feedback) g->feedback.push_back(o.get());
                    }
                    b.hold = c ? c->compensation : 0;
                    if (sig == Signal::Audio) b.mixAudio = std::make_unique<AudioBuf>();
                    else b.mixCv = std::make_unique<CvBuf>();
                    transition = std::max(transition, b.hold + opt.fadeLength);
                }
            }
            n.inputs.push_back(std::move(b));
        }
        n.views.resize(n.inputs.size());
        if (deleted) transition = std::max(transition, opt.fadeLength);
        g->nodes.push_back(std::move(n));
    }
    for (const auto& m : rack.macros()) {
        const auto a = byId.find(m.source), b = byId.find(m.target);
        if (a == byId.end() || b == byId.end()) continue;
        const int k = b->second->paramIndex(m.param);
        if (k >= 0) g->macros.push_back({a->second, b->second, m.output, k, m.low, m.high, m.state});
    }
    g->transition = transition;
    g->needsCleanup = transition > 0;
    for (const auto& n : g->nodes)
        if (n.section == 0) g->byId.push_back({n.instance->id, n.instance.get()});
    std::sort(g->byId.begin(), g->byId.end());
    return g;
}

}  // namespace vektur
