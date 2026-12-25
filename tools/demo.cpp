// Renders a short piece while re-patching the rack live, to show edits do not interrupt sound.
#include <cstdint>
#include <cstring>

#include "../tests/Harness.h"
using namespace vektur;

int main(int argc, char** argv) {
    if (argc < 2) return std::puts("usage: demo out.wav"), 1;
    Harness h;
    auto& r = h.rack();
    const auto bassSeq = r.add("seq.step16"), bass = r.add("test.synth"), arpSeq = r.add("seq.step16"), arp = r.add("test.synth");
    const auto lfo = r.add("mod.lfo"), delay = r.add("fx.delay"), mix = r.add("util.mixer4"), out = r.add("io.audio-out");
    const int b[16] = {33, 33, 45, 33, 33, 36, 45, 33, 29, 29, 41, 29, 31, 31, 43, 35};
    const int bv[16] = {10, 0, 7, 6, 0, 8, 7, 0, 10, 0, 7, 6, 10, 0, 8, 7};
    const int a[16] = {69, 72, 76, 72, 69, 72, 79, 76, 65, 69, 72, 77, 67, 71, 74, 79};
    for (int s = 0; s < 16; ++s) {
        r.setParam(bassSeq, 100 + s, static_cast<float>(b[s])), r.setParam(bassSeq, 200 + s, static_cast<float>(bv[s]) / 10.f);
        r.setParam(arpSeq, 100 + s, static_cast<float>(a[s])), r.setParam(arpSeq, 200 + s, s % 3 ? 0.5f : 0.8f);
    }
    r.setParam(bass, 0, 300.f), r.setParam(bass, 1, 0.55f), r.setParam(bass, 4, 120.f), r.setParam(bass, 2, 0.4f);
    r.setParam(arp, 0, 1800.f), r.setParam(arp, 4, 350.f), r.setParam(arp, 5, 0.9f), r.setParam(arpSeq, 1, 0.3f);
    r.setParam(lfo, 0, 0.23f), r.setParam(delay, 0, 375.f), r.setParam(delay, 1, 0.5f), r.setParam(delay, 2, 0.45f), r.setParam(delay, 3, 1.f);
    r.connect(bassSeq, 0, bass, 0), r.connect(bass, 0, mix, 0), r.connect(arpSeq, 0, arp, 0);
    r.connect(mix, 0, out, 0);
    h.engine->setTempo(120), h.engine->setPlaying(true), h.engine->start();
    const int bar = 96000;
    h.render(2 * bar);
    CableId dry = 0;
    r.connect(arp, 0, mix, 1, &dry), h.engine->commit();                       // arpeggio in
    h.render(2 * bar);
    r.disconnect(dry), r.connect(arp, 0, delay, 0), r.connect(delay, 0, mix, 1), h.engine->commit();  // delay in
    h.render(2 * bar);
    r.connect(lfo, 0, bass, 1), h.engine->commit();                             // LFO onto the bass filter
    h.render(4 * bar);
    r.remove(bassSeq), h.engine->commit();                                      // delete the bass sequencer
    h.render(2 * bar);
    h.engine->setPlaying(false);
    h.render(2 * bar);

    float peak = 0.f;
    for (auto* v : {&h.L, &h.R}) for (float x : *v) peak = std::max(peak, std::fabs(x));
    const float g = 0.85f / peak;
    std::vector<std::int16_t> pcm;
    for (std::size_t i = 0; i < h.L.size(); ++i)
        for (float x : {h.L[i], h.R[i]}) pcm.push_back(static_cast<std::int16_t>(std::lround(x * g * 32767.f)));
    const auto bytes = static_cast<std::uint32_t>(pcm.size() * 2);
    std::uint8_t head[44];
    const auto u32 = [&](int at, std::uint32_t v) { std::memcpy(head + at, &v, 4); };
    std::memcpy(head, "RIFF", 4), u32(4, 36 + bytes), std::memcpy(head + 8, "WAVEfmt ", 8), u32(16, 16);
    u32(20, 1 | 2u << 16), u32(24, 48000), u32(28, 192000), u32(32, 4 | 16u << 16), std::memcpy(head + 36, "data", 4), u32(40, bytes);
    std::FILE* f = std::fopen(argv[1], "wb");
    if (!f) return std::puts("cannot write"), 1;
    std::fwrite(head, 1, 44, f), std::fwrite(pcm.data(), 2, pcm.size(), f), std::fclose(f);
    std::printf("%zu s, peak %.2f before normalising\n", h.L.size() / 48000, peak);
}
