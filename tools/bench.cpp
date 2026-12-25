// CPU cost of a large rack and of an edit. Numbers are for this machine only.
#include <chrono>
#include <ctime>

#include "../tests/Harness.h"
using namespace vektur;
using Clock = std::chrono::steady_clock;

static double cpuSeconds() {  // this thread only, so other programs do not count
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec);
}

int main() {
    Harness h;
    auto& r = h.rack();
    // 12 chains of sequencer -> synth(+LFO) -> delay -> gain, mixed down: 65 devices
    std::vector<DeviceId> tails;
    for (int k = 0; k < 12; ++k) {
        const auto q = r.add("seq.step16"), s = r.add("test.synth"), l = r.add("mod.lfo"), d = r.add("fx.delay"), g = r.add("util.gain");
        r.connect(q, 0, s, 0), r.connect(l, 0, s, 1), r.connect(s, 0, d, 0), r.connect(d, 0, g, 0);
        for (int i = 0; i < 16; ++i) r.setParam(q, 100 + i, static_cast<float>(36 + 3 * k + i)), r.setParam(q, 200 + i, 0.7f);
        r.setParam(s, 4, 3000.f), r.setParam(g, 0, 0.3f);
        tails.push_back(g);
    }
    while (tails.size() > 1) {
        const auto m = r.add("util.mixer4");
        std::vector<DeviceId> next;
        for (std::size_t i = 0; i < tails.size(); ++i) i < 4 ? void(r.connect(tails[i], 0, m, static_cast<int>(i))) : next.push_back(tails[i]);
        next.push_back(m);
        tails = next;
    }
    r.connect(tails[0], 0, r.add("io.audio-out"), 0);
    h.engine->setPlaying(true);
    h.engine->start();
    float l[128], rr[128];
    float* o[2] = {l, rr};
    const int blocks = 48000 * 20 / 128;
    double worst = 0;
    h.engine->render(nullptr, o, 128);
    const auto t0 = Clock::now();
    for (int i = 0; i < blocks; ++i) {
        const double a = cpuSeconds();
        h.engine->render(nullptr, o, 128);
        worst = std::max(worst, cpuSeconds() - a);
    }
    const double s = std::chrono::duration<double>(Clock::now() - t0).count();
    std::printf("%zu devices, %zu cables: %.1f%% of one core, worst block %.2f of %.2f ms\n", r.devices().size(), r.cables().size(), s / 20 * 100, worst * 1e3, 128 / 48.0);
    const auto c0 = Clock::now();
    for (int i = 0; i < 200; ++i) (void)compile(r, nullptr, {0});
    std::printf("Graph compile: %.2f ms (control thread)\n", std::chrono::duration<double>(Clock::now() - c0).count() * 1e3 / 200);

    std::printf("\nCost per device, percent of one core:\n");
    Harness names;
    for (const auto& type : names.registry.types()) {
        Harness k;
        auto& q = k.rack();
        const auto id = q.add(type);
        const auto& d = q.find(id)->desc;
        for (int i = 0; i < static_cast<int>(d.inputs.size()); ++i) {
            const auto sig = d.inputs[static_cast<std::size_t>(i)].signal;
            const auto src = q.add(sig == Signal::Audio ? "test.sine" : sig == Signal::Cv ? "mod.lfo" : "seq.step16");
            q.connect(src, sig == Signal::Gate ? 1 : 0, id, i);
            if (isEventSignal(sig)) for (int n = 0; n < 16; ++n) q.setParam(src, 200 + n, 0.8f);
        }
        k.engine->setPlaying(true);
        k.engine->start();
        const auto cost = [&] {
            const double a = cpuSeconds();
            for (int i = 0; i < 48000 * 4 / 128; ++i) k.engine->render(nullptr, o, 128);
            return (cpuSeconds() - a) / 4 * 100;
        };
        const double with = cost();
        q.remove(id);
        k.engine->commit();
        for (int i = 0; i < 20; ++i) k.engine->render(nullptr, o, 128), k.engine->pump();
        std::printf("  %-20s %.2f\n", type.c_str(), std::max(0.0, with - cost()));
    }
}
