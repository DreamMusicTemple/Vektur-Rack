// Every device, at every supported sample rate, with random and extreme settings, full-scale noise on
// each audio input and a storm of notes. Output must stay finite and bounded, and must settle afterwards.
#include <cmath>
#include <cstdio>
#include <random>
#include <string>

#include "Harness.h"

using namespace vektur;

namespace {
int failures = 0;
float limit = 200.f;

struct Noise : Processor {
    std::uint32_t s = 1;
    void prepare(double) override {}
    void reset() override { s = 1; }
    void process(const ProcessContext& c, Io& io) override {
        for (int i = c.offset; i < c.end(); ++i)
            for (int ch = 0; ch < 2; ++ch) s = s * 1664525u + 1013904223u, io.out(0).audio.ch[ch][i] = io.param(0) * (static_cast<float>(s >> 8) / 8388608.f - 1.f);
    }
};

std::shared_ptr<const Sample> burst(double rate) {
    std::vector<float> l(static_cast<std::size_t>(rate / 2)), r(l.size());
    for (std::size_t i = 0; i < l.size(); ++i) l[i] = 0.9f * std::sin(static_cast<float>(i) * 0.05f), r[i] = -l[i];
    return Sample::create("Burst", rate, l, r);
}

void stress(const std::string& type, double rate, unsigned seed) {
    Harness h(rate);
    h.registry.add({"t.noise", "Noise", {{0, "Level", 0.f, 1.f, 1.f}}, {}, {{0, "A", Signal::Audio}}}, [] { return std::make_unique<Noise>(); });
    std::mt19937 rng(seed);
    const auto chance = [&] { return std::uniform_real_distribution<float>(0.f, 1.f)(rng); };
    auto& r = h.rack();
    const auto id = r.add(type), out = r.add("io.audio-out");
    if (!id) return;
    const auto& d = *r.find(id);
    std::vector<DeviceId> noises;
    int main = -1;
    for (int k = 0; k < static_cast<int>(d.desc.inputs.size()) && noises.size() < 4; ++k)
        if (d.desc.inputs[static_cast<std::size_t>(k)].signal == Signal::Audio) { const auto n = r.add("t.noise"); noises.push_back(n), r.connect(n, 0, id, k); }
    int lfo = 0;
    for (int k = 0; k < static_cast<int>(d.desc.inputs.size()) && lfo < 4; ++k)
        if (d.desc.inputs[static_cast<std::size_t>(k)].signal == Signal::Cv) { const auto n = r.add("mod.lfo"); r.setParam(n, 0, 3.f + 7.f * chance()), r.connect(n, 0, id, k), ++lfo; }
    for (int k = 0; k < static_cast<int>(d.desc.outputs.size()) && main < 0; ++k)
        if (d.desc.outputs[static_cast<std::size_t>(k)].signal == Signal::Audio) main = k;
    if (main >= 0 && type != "io.audio-out") r.connect(id, main, out, 0);
    for (int k = 0; k < d.desc.sampleSlots; ++k) r.setSample(id, k, burst(44100.0));
    h.engine->setPlaying(true), h.engine->start();
    float peak = 0.f;
    bool finite = true;
    const auto look = [&] {
        for (std::size_t k = 0; k < d.outputs.size(); ++k) {
            const auto& b = d.outputs[k];
            for (int i = 0; i < kGrid; ++i) {
                if (b.signal == Signal::Audio) for (int c = 0; c < 2; ++c) finite = finite && std::isfinite(b.audio.ch[c][i]), peak = std::max(peak, std::fabs(b.audio.ch[c][i]));
                if (b.signal == Signal::Cv && i < 4) finite = finite && std::isfinite(b.cv.v[i]) && std::fabs(b.cv.v[i]) < 100.f;
            }
        }
    };
    for (int round = 0; round < 24 && finite; ++round) {
        for (const auto& p : d.desc.params) {
            const float t = chance();
            const float x = t < 0.2f ? p.min : t > 0.8f ? p.max : p.min + chance() * (p.max - p.min);
            if (chance() < 0.5f) r.setParam(id, p.id, x);
        }
        for (int n = 0; n < 6; ++n) h.engine->play(id, {static_cast<std::uint8_t>(chance() < 0.7f ? 0x90 : 0x80), static_cast<std::uint8_t>(128.f * chance()), static_cast<std::uint8_t>(127.f * chance())});
        h.engine->play(id, {0xE0, static_cast<std::uint8_t>(127.f * chance()), static_cast<std::uint8_t>(127.f * chance())});
        for (int b = 0; b < 40; ++b) h.render(kGrid), look();
    }
    if (!finite || peak > limit) std::printf("    %s at %.0f Hz, seed %u: %s, peak %.1f\n", type.c_str(), rate, seed, finite ? "too loud" : "NOT FINITE", static_cast<double>(peak)), ++failures;
    // Back to defaults with silence in: it must recover
    for (const auto& p : d.desc.params) r.setParam(id, p.id, p.def);
    for (const auto n : noises) r.setParam(n, 0, 0.f);
    for (int n = 0; n < 128; ++n) h.engine->play(id, {0x80, static_cast<std::uint8_t>(n), 0});
    h.engine->setPlaying(false), h.render(static_cast<int>(rate * 12)), h.clear(), h.render(4800);
    float rest = 0.f;
    for (const float x : h.L) rest = std::max(rest, std::isfinite(x) ? std::fabs(x) : 99.f);
    if (rest > 0.01f && type != "test.sine") std::printf("    %s at %.0f Hz, seed %u: still sounding at %.3f after 12 s of silence\n", type.c_str(), rate, seed, static_cast<double>(rest)), ++failures;
}
}  // namespace

int main(int argc, char** argv) {
    Harness names;
    int runs = 0;
    for (const auto& t : names.registry.types()) {
        if (argc > 1 && std::string(argv[1]) != "all" && t != argv[1]) continue;
        unsigned seed = argc > 2 ? static_cast<unsigned>(std::stoi(argv[2])) : 1;  // stress_test <type or all> <seed> <peak limit>
        if (argc > 3) limit = std::stof(argv[3]);
        for (const double rate : {44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0}) stress(t, rate, seed++), ++runs;
    }
    std::printf("%d runs. %s\n", runs, failures ? "SOME TESTS FAILED" : "All tests passed");
    return failures != 0;
}
