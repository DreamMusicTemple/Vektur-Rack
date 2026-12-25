// A short piece built from the device batch. All five back-of-rack techniques are in the patch.
#include <cstring>

#include "../tests/Harness.h"
using namespace vektur;

int main(int argc, char** argv) {
    if (argc < 2) return std::puts("usage: demo2 out.wav"), 1;
    Harness h;
    auto& r = h.rack();
    const auto must = [&](DeviceId a, int o, DeviceId b, int i) {
        const auto res = r.connect(a, o, b, i);
        if (res != ConnectResult::Ok) std::printf("patch error %u:%d -> %u:%d %s\n", a, o, b, i, describe(res)), std::exit(1);
    };
    // Drums: DRIFT plays IMPACT-16; a 5-step gate pattern plays the bell (trick 5)
    const auto beat = r.add("play.drift"), drums = r.add("inst.impact16"), five = r.add("seq.step16");
    must(beat, 0, drums, 0), must(five, 1, drums, 10);
    r.setParam(beat, 2, 0.15f), r.setParam(beat, 4, 0.12f), r.setParam(beat, 5, 0.f), r.setParam(beat, 6, 0.f);
    r.setParam(drums, 134, 0.95f), r.setParam(drums, 114, 0.95f);
    r.setParam(five, 2, 5.f), r.setParam(five, 1, 0.3f), r.setParam(drums, 194, 0.28f), r.setParam(drums, 191, 5.f), r.setParam(drums, 107, 1.f), r.setParam(drums, 102, 0.4f), r.setParam(drums, 197, 2.f);
    // Kick: split to the mix and to the compressor's sidechain (trick 1)
    const auto kickSplit = r.add("util.audio-bay");
    must(drums, 1, kickSplit, 4);
    // Bass: sequencer -> LOWLINE, cutoff moved by ORBIT (trick 2)
    const auto bassSeq = r.add("seq.step16"), bass = r.add("inst.lowline"), orbit = r.add("mod.orbit"), duck = r.add("dyn.clamp");
    const int bn[16] = {33, 33, 45, 33, 33, 33, 43, 45, 29, 29, 41, 29, 31, 31, 43, 35};
    const int bv[16] = {9, 0, 6, 8, 0, 7, 6, 5, 9, 0, 6, 8, 9, 0, 6, 7};
    for (int s = 0; s < 16; ++s) r.setParam(bassSeq, 100 + s, static_cast<float>(bn[s])), r.setParam(bassSeq, 200 + s, static_cast<float>(bv[s]) / 10.f);
    r.setParam(bassSeq, 0, 1.f), r.setParam(bassSeq, 1, 0.7f);
    r.setParam(orbit, 1, 1.f), r.setParam(orbit, 2, 1.f), r.setParam(bass, 11, 0.35f), r.setParam(bass, 4, 260.f), r.setParam(bass, 5, 0.5f), r.setParam(bass, 3, 0.4f);
    r.setParam(duck, 0, -28.f), r.setParam(duck, 1, 8.f), r.setParam(duck, 2, 1.f), r.setParam(duck, 3, 140.f);
    must(bassSeq, 0, bass, 0), must(orbit, 0, bass, 1), must(kickSplit, 2, duck, 1);
    // Bass in parallel: dry plus distortion, split and merged on one unit (trick 3)
    const auto par = r.add("util.audio-bay"), dist = r.add("fx.distortion");
    r.setParam(dist, 0, 6.f), r.setParam(dist, 1, 20.f), r.setParam(dist, 3, 3500.f), r.setParam(dist, 4, -17.f);
    must(bass, 0, par, 4), must(par, 1, par, 0), must(par, 2, dist, 0), must(dist, 0, par, 1), must(par, 0, duck, 0);
    // Chords: one note per bar -> SCALE CHORDS -> two arpeggio lanes -> NOTE ECHO -> synth
    const auto chordSeq = r.add("seq.step16"), chords = r.add("play.scale-chords"), arp = r.add("play.arp-engine"), nEcho = r.add("play.note-echo"), lead = r.add("test.synth"), pad = r.add("test.synth");
    const int cn[4] = {69, 65, 72, 67};
    for (int s = 0; s < 4; ++s) for (int q = 0; q < 4; ++q) r.setParam(chordSeq, 100 + 4 * s + q, static_cast<float>(cn[s])), r.setParam(chordSeq, 200 + 4 * s + q, q ? 0.f : 0.8f);
    r.setParam(chordSeq, 0, 0.f), r.setParam(chordSeq, 1, 1.f), r.setParam(chords, 2, 4.f), r.setParam(arp, 0, 1.f), r.setParam(arp, 101, 2.f), r.setParam(arp, 102, 2.f), r.setParam(arp, 105, 7.f), r.setParam(arp, 112, 0.f), r.setParam(arp, 115, 0.f);
    r.setParam(arp, 200, 1.f), r.setParam(arp, 201, 5.f), r.setParam(arp, 203, 4.f), r.setParam(arp, 206, -12.f), r.setParam(arp, 204, 0.6f);
    r.setParam(nEcho, 0, 2.f), r.setParam(nEcho, 1, 9.f), r.setParam(nEcho, 2, 12.f), r.setParam(nEcho, 3, 0.45f);
    r.setParam(lead, 0, 2600.f), r.setParam(lead, 4, 240.f), r.setParam(lead, 5, 0.55f), r.setParam(pad, 0, 500.f), r.setParam(pad, 3, 60.f), r.setParam(pad, 4, 900.f), r.setParam(pad, 5, 0.6f), r.setParam(pad, 2, 0.7f);
    must(chordSeq, 0, chords, 0), must(chords, 0, arp, 0), must(arp, 1, nEcho, 0), must(nEcho, 0, lead, 0), must(arp, 2, pad, 0);
    // The kit's envelope opens the pad's filter (trick 4)
    const auto drumBus = r.add("util.audio-bay"), tracer = r.add("mod.tracer");
    must(drums, 0, drumBus, 4), must(drumBus, 2, tracer, 0), must(tracer, 0, pad, 1);
    const auto echo = r.add("fx.delay-matrix"), haze = r.add("fx.patina"), space = r.add("fx.space-verb"), wide = r.add("fx.imager");
    r.setParam(echo, 10, 1.f), r.setParam(echo, 3, 0.5f), r.setParam(echo, 11, 0.5f), r.setParam(echo, 12, 0.35f), r.setParam(haze, 0, 5.f), r.setParam(haze, 1, 0.6f), r.setParam(space, 2, 3.5f), r.setParam(space, 10, 0.3f), r.setParam(wide, 2, 1.4f);
    const auto m1 = r.add("util.mixer4"), m2 = r.add("util.mixer4"), eq = r.add("fx.eq"), lim = r.add("dyn.peakguard"), out = r.add("io.audio-out");
    must(lead, 0, echo, 0), must(pad, 0, haze, 0), must(echo, 0, m1, 0), must(haze, 0, m1, 1), must(drums, 2, m1, 2), must(m1, 0, space, 0), must(space, 0, wide, 0);
    must(kickSplit, 1, m2, 0), must(drumBus, 1, m2, 1), must(duck, 0, m2, 2), must(wide, 0, m2, 3);
    r.setParam(m1, 0, 0.5f), r.setParam(m1, 1, 0.55f), r.setParam(m1, 2, 0.35f), r.setParam(m2, 0, 0.42f), r.setParam(m2, 1, 0.75f), r.setParam(m2, 2, 1.f), r.setParam(m2, 3, 0.62f);
    must(m2, 0, eq, 0), must(eq, 0, lim, 0), must(lim, 0, out, 0);
    r.setParam(eq, 0, 28.f), r.setParam(eq, 10, 1.5f), r.setParam(lim, 0, 3.f), r.setParam(lim, 1, -1.f), r.setParam(lim, 2, 120.f);

    h.engine->setTempo(116), h.engine->setPlaying(true);
    r.setParam(bass, 10, -36.f), r.setParam(drums, 104, 0.f);
    h.engine->start();
    const int bar = static_cast<int>(48000 * 60.0 / 116 * 4);
    h.render(4 * bar);                                             // arpeggio, pad, bell
    r.setParam(beat, 4, 0.12f), r.setParam(drums, 104, 0.9f), r.setParam(beat, 6, 0.25f);
    h.render(4 * bar);                                             // kick and hats
    r.setParam(bass, 10, 4.f), r.setParam(beat, 5, 0.12f), r.setParam(beat, 6, 0.6f);
    h.render(8 * bar);                                             // bass and snare
    for (int k = 0; k < 64; ++k) {                                 // morph the beat across the X/Y pad
        r.setParam(beat, 0, static_cast<float>(k) / 63.f), r.setParam(beat, 4, 0.12f + 0.18f * static_cast<float>(k) / 63.f), r.setParam(bass, 4, 260.f + 6.f * static_cast<float>(k));
        h.render(8 * bar / 64);
    }
    h.engine->setPlaying(false), r.setParam(arp, 0, 0.f);
    h.render(3 * bar);
    std::printf("%zu devices, %zu cables, %zu loops, latency %d samples, %.0f s\n", r.devices().size(), r.cables().size(), h.engine->feedbackCables().size(), h.engine->latency(), static_cast<double>(h.L.size()) / 48000);

    std::FILE* f = std::fopen(argv[1], "wb");
    if (!f) return 1;
    const auto bytes = static_cast<std::uint32_t>(h.L.size() * 8);
    std::uint8_t head[44];
    const auto u32 = [&](int at, std::uint32_t v) { std::memcpy(head + at, &v, 4); };
    std::memcpy(head, "RIFF", 4), u32(4, 36 + bytes), std::memcpy(head + 8, "WAVEfmt ", 8), u32(16, 16), u32(20, 3 | 2u << 16), u32(24, 48000), u32(28, 384000), u32(32, 8 | 32u << 16), std::memcpy(head + 36, "data", 4), u32(40, bytes);
    std::fwrite(head, 1, 44, f);
    for (std::size_t i = 0; i < h.L.size(); ++i) std::fwrite(&h.L[i], 4, 1, f), std::fwrite(&h.R[i], 4, 1, f);
    std::fclose(f);
}
