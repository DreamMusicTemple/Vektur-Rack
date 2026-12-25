// STUDIO-64 console, MODULATION HUB, SPECTRAL ANALYSER and AUDIO RECORDER.
#include "Devices.h"
#include "Dsp.h"
#include "Voice.h"
#include "Wavetable.h"

namespace vektur {
namespace {
using namespace dsp;

// ---- STUDIO-64 ----------------------------------------------------------------------
// Section 0 runs the channels, section 1 the buses and master, so sends and bus inserts are not loops.
class Studio64 : public Processor {
public:
    static constexpr int kCh = 64, kPer = 12, kBuses = 4, kTail = kCh * kPer;
private:
    struct Channel { Smooth<11> s; Svf cut[2], low[2], mid[2], high[2]; float gc = 0.01f, a[3] = {1.f, 1.f, 1.f}, gl = 0.f, gh = 0.f, km = 1.f, cutMix = 0.f; bool live = false; };
    void prepare(double sr) override {
        sr_ = sr, tail_.prepare(sr), gm_ = Svf::warp(1100.f, sr), decay_ = std::exp(-1.f / static_cast<float>(0.25 * sr));
        for (auto& c : ch_) c.s.prepare(sr);
    }
    void reset() override { for (auto& c : ch_) wipe(c); tail_.reset(), gr_ = 0.f; for (auto& r : read_) r.store(0.f); std::fill_n(peak_, kCh + 2, 0.f); }
    static void wipe(Channel& c) { c.s.reset(), c.live = false, c.cutMix = 0.f; for (auto* f : {c.cut, c.low, c.mid, c.high}) f[0].reset(), f[1].reset(); }
    const std::atomic<float>* readouts() const override { return read_; }
    int readoutCount() const override { return kCh + 3; }
    void process(const ProcessContext& c, Io& io) override { c.section == 0 ? channels(c, io) : master(c, io); }
    void channels(const ProcessContext& c, Io& io) {
        bool solo = false;
        for (int k = 0; k < kCh; ++k) solo = solo || (io.in(k).connected && io.param(k * kPer + 3) > 0.5f);
        for (auto& b : bus_) for (auto& x : b) std::fill_n(x + c.offset, c.frames, 0.f);
        for (int o = 1; o < 3; ++o) for (auto& x : io.out(o).audio.ch) std::fill_n(x + c.offset, c.frames, 0.f);
        for (int k = 0; k < kCh; ++k) {
            auto& h = ch_[k];
            if (!io.in(k).connected) { if (h.live) wipe(h); continue; }
            h.live = true;
            const auto p = [&](int n) { return io.param(k * kPer + n); };
            const float g = p(2) < 0.5f && (!solo || p(3) > 0.5f) ? p(0) * p(0) * 2.f : 0.f;
            h.s.set(0, g * std::min(1.f, 1.f - p(1))), h.s.set(1, g * std::min(1.f, 1.f + p(1))), h.s.set(2, p(4) * p(4)), h.s.set(3, p(5) * p(5));
            for (int n = 0; n < 5; ++n) h.s.set(4 + n, n == 1 ? std::log2(p(8)) : p(n == 0 ? 7 : 7 + n));
            h.s.ready();
            const int bus = static_cast<int>(p(6));
            const float cutOn = p(8) > 20.5f ? 1.f : 0.f;
            for (int i = c.offset; i < c.end(); ++i) {
                h.s.next();
                if (isTick(i) || h.gl == 0.f) {
                    h.gc = Svf::warp(std::exp2(h.s[5]), sr_);
                    for (int n = 0; n < 3; ++n) h.a[n] = std::pow(10.f, h.s[6 + n] / 40.f);
                    h.gl = Svf::warp(130.f, sr_) / std::sqrt(h.a[0]), h.gh = Svf::warp(7500.f, sr_) * std::sqrt(h.a[2]), h.km = 1.f / (0.7f * h.a[1]);
                }
                h.cutMix += 0.002f * (cutOn - h.cutMix);
                float x[2];
                for (int s = 0; s < 2; ++s) {
                    float y = io.in(k).audio->ch[s][i];
                    h.cut[s].tick(y, h.gc, 1.414f), y += h.cutMix * (h.cut[s].hp - y);
                    h.low[s].tick(y, h.gl, 1.414f), y += 1.414f * (h.a[0] - 1.f) * h.low[s].bp + (h.a[0] * h.a[0] - 1.f) * h.low[s].lp;
                    h.mid[s].tick(y, gm_, h.km), y += h.km * (h.a[1] * h.a[1] - 1.f) * h.mid[s].bp;
                    h.high[s].tick(y, h.gh, 1.414f), y = h.a[2] * h.a[2] * h.high[s].hp + 1.414f * h.a[2] * h.high[s].bp + h.high[s].lp;
                    x[s] = y;
                }
                const float m = 0.5f * (x[0] + x[1]), d = 0.5f * (x[0] - x[1]) * h.s[4], y[2] = {(m + d) * h.s[0], (m - d) * h.s[1]};
                peak_[k] = std::max(peak_[k] * decay_, std::max(std::fabs(y[0]), std::fabs(y[1])));
                for (int s = 0; s < 2; ++s) bus_[bus][s][i] += y[s], io.out(1).audio.ch[s][i] += y[s] * h.s[2], io.out(2).audio.ch[s][i] += y[s] * h.s[3];
            }
            read_[k].store(peak_[k], std::memory_order_relaxed);
        }
        for (int b = 0; b < kBuses; ++b) for (int s = 0; s < 2; ++s) std::copy_n(bus_[b + 1][s] + c.offset, c.frames, io.out(3 + b).audio.ch[s] + c.offset);
    }
    void master(const ProcessContext& c, Io& io) {
        const auto p = [&](int n) { return io.param(kTail + n); };
        for (int b = 0; b < kBuses; ++b) tail_.set(b, p(b * 2 + 1) > 0.5f ? 0.f : p(b * 2) * p(b * 2) * 2.f);
        for (int k = 0; k < 2; ++k) tail_.set(4 + k, p(8 + k));
        tail_.set(6, p(10) * p(10) * 2.f), tail_.set(7, p(11)), tail_.ready();
        const float up = onePole(12.0, sr_), down = onePole(180.0, sr_);
        for (int i = c.offset; i < c.end(); ++i) {
            tail_.next();
            float y[2];
            for (int s = 0; s < 2; ++s) {
                y[s] = bus_[0][s][i] + tail_[4] * io.in(kCh).audio->ch[s][i] + tail_[5] * io.in(kCh + 1).audio->ch[s][i] + io.in(kCh + 6).audio->ch[s][i];
                for (int b = 0; b < kBuses; ++b) y[s] += tail_[b] * (io.in(kCh + 2 + b).connected ? io.in(kCh + 2 + b).audio->ch[s][i] : bus_[b + 1][s][i]);
            }
            // Glue: a gentle 2:1 compressor across the mix, with matching make-up
            const float over = gainToDb(std::max(std::fabs(y[0]), std::fabs(y[1]))) + 6.f + 18.f * tail_[7], want = over > 0.f ? 0.5f * over * tail_[7] : 0.f;
            gr_ += (want > gr_ ? up : down) * (want - gr_);
            const float g = dbToGain(4.f * tail_[7] - gr_) * tail_[6];
            for (int s = 0; s < 2; ++s) io.out(0).audio.ch[s][i] = y[s] * g, peak_[kCh + s] = std::max(peak_[kCh + s] * decay_, std::fabs(y[s] * g));
        }
        read_[kCh].store(peak_[kCh], std::memory_order_relaxed), read_[kCh + 1].store(peak_[kCh + 1], std::memory_order_relaxed), read_[kCh + 2].store(gr_, std::memory_order_relaxed);
    }
    double sr_ = 48000.0;
    float gm_ = 0.1f, decay_ = 0.999f, gr_ = 0.f, peak_[kCh + 2] = {}, bus_[kBuses + 1][2][kGrid] = {};
    std::array<Channel, kCh> ch_;
    Smooth<8> tail_;
    std::atomic<float> read_[kCh + 3] = {};
};

// ---- MODULATION HUB --------------------------------------------------------------------
class Hub : public Processor {
    static constexpr int kLfo = 4, kOut = 6;
    enum { Off, L1, L2, L3, L4, E1, E2, Hold, Walk, Velocity, Key, Wheel, Pressure, CvA, CvB, kSources };
    void prepare(double sr) override { sr_ = sr; }
    void reset() override {
        for (int k = 0; k < kLfo; ++k) ph_[k] = 0.0, cyc_[k] = 0;
        env_[0] = env_[1] = {}, held_ = 0, gate_ = false, hold_ = 0.f, vel_ = key_ = wheel_ = press_ = 0.f, clock_ = 0.0, step_ = 0, sample_ = false;
    }
    void trigger() { for (auto& e : env_) e.on(); }
    void process(const ProcessContext& c, Io& io) override {
        if (io.in(0).eventsReset) held_ = 0;
        if (io.in(1).eventsReset) gate_ = false;
        const AdsrRates r[2] = {{io.param(16), io.param(17), io.param(18), io.param(19), sr_}, {io.param(20), io.param(21), io.param(22), io.param(23), sr_}};
        EventCursor midi(io.in(0).events, c.offset), gate(io.in(1).events, c.offset), clock(io.in(2).events, c.offset);
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = midi.take(i)) {
                if (e->type == Event::NoteOn) ++held_, vel_ = e->value, key_ = std::clamp(static_cast<float>(e->number - 60) / 60.f, -1.f, 1.f), trigger();
                else if (e->type == Event::NoteOff) held_ = std::max(0, held_ - 1);
                else if (e->type == Event::AllOff) held_ = 0;
                else if (e->type == Event::Pressure) press_ = e->value;
                else if (e->type == Event::Control && e->number == 1) wheel_ = e->value;
            }
            while (const auto* e = gate.take(i)) if (e->type == Event::GateOn) gate_ = true, trigger(); else if (e->type == Event::GateOff) gate_ = false;
            while (const auto* e = clock.take(i)) sample_ = sample_ || e->type != Event::GateOff;
            for (int k = 0; k < 2; ++k) env_[k].tick(gate_ || held_ > 0, r[k].a, r[k].d, r[k].s, r[k].r);
            if (!isTick(i)) continue;
            const int slot = i / kCvStep;
            float s[kSources] = {};
            for (int k = 0; k < kLfo; ++k) {
                const auto p = [&](int n) { return io.param(k * 4 + n); };
                double x = ph_[k];
                std::int64_t n = cyc_[k];
                if (p(1) > 0.5f) {
                    const double at = c.ppqAt(c.position + i - c.offset) / division(p(2)) + 1e-9;
                    n = static_cast<std::int64_t>(std::floor(at)), x = at - std::floor(at);
                } else if ((ph_[k] += static_cast<double>(p(0)) * kCvStep / sr_) >= 1.0) ph_[k] -= 1.0, ++cyc_[k];
                s[L1 + k] = lfoWave(static_cast<int>(p(3)), x, n, 0xA11u + static_cast<std::uint32_t>(k));
            }
            s[E1] = env_[0].v, s[E2] = env_[1].v, s[Velocity] = vel_, s[Key] = key_, s[Wheel] = wheel_, s[Pressure] = press_, s[CvA] = io.in(3).cv->v[slot], s[CvB] = io.in(4).cv->v[slot];
            // Sample and hold: its own clock, or the clock socket when patched
            clock_ += static_cast<double>(io.param(24)) * kCvStep / sr_;
            if (clock_ >= 1.0) clock_ -= 1.0, ++step_, sample_ = sample_ || !io.in(2).connected;
            const int from = static_cast<int>(io.param(25));
            if (sample_) hold_ = from == 0 ? hashed(++draw_, 0x5A4Du) : s[from], sample_ = false;
            s[Hold] = hold_;
            const float a = hashed(step_, 0x3A1Cu), b = hashed(step_ + 1, 0x3A1Cu), f = static_cast<float>(clock_);
            s[Walk] = a + f * f * (3.f - 2.f * f) * (b - a);
            for (int o = 0; o < kOut; ++o) {
                const auto p = [&](int n) { return io.param(26 + o * 5 + n); };
                io.out(o).cv.v[slot] = std::clamp(p(1) * s[static_cast<int>(p(0))] + p(3) * s[static_cast<int>(p(2))] + p(4), -1.f, 1.f);
            }
        }
    }
    double sr_ = 48000.0, ph_[kLfo] = {}, clock_ = 0.0;
    std::int64_t cyc_[kLfo] = {}, step_ = 0, draw_ = 0;
    Adsr env_[2];
    int held_ = 0;
    bool gate_ = false, sample_ = false;
    float hold_ = 0.f, vel_ = 0.f, key_ = 0.f, wheel_ = 0.f, press_ = 0.f;
};

// ---- SPECTRAL ANALYSER -------------------------------------------------------------------
class Analyser : public Processor {
public:
    static constexpr int kBands = 48, kSize = 2048;
private:
    void prepare(double sr) override {
        sr_ = sr;
        for (int i = 0; i < kSize; ++i) window_[i] = 0.5f - 0.5f * std::cos(2.f * kPi * static_cast<float>(i) / kSize);
        for (int b = 0; b <= kBands; ++b) edge_[b] = 25.f * std::pow(18000.f / 25.f, static_cast<float>(b) / kBands);
    }
    void reset() override {
        std::fill_n(ring_, kSize, 0.f), at_ = fill_ = 0, level_ = bright_ = 0.f, ll_ = rr_ = lr_ = 1e-9f, picked_ = 0.f, svf_[0].reset(), svf_[1].reset();
        for (int b = 0; b < kBands; ++b) band_[b] = -90.f;
        for (auto& r : read_) r.store(-90.f);
    }
    const std::atomic<float>* readouts() const override { return read_; }
    int readoutCount() const override { return kBands + 4; }
    void process(const ProcessContext& c, Io& io) override {
        const float slow = onePole(io.param(0), sr_), fast = onePole(2.0, sr_), g = Svf::warp(io.param(1), sr_), k = 1.f / io.param(2), average = onePole(80.0, sr_);
        const auto& in = *io.in(0).audio;
        for (int i = c.offset; i < c.end(); ++i) {
            const float l = in.ch[0][i], r = in.ch[1][i], m = 0.5f * (l + r);
            io.out(0).audio.ch[0][i] = l, io.out(0).audio.ch[1][i] = r;
            const float peak = std::max(std::fabs(l), std::fabs(r));
            level_ += (peak > level_ ? fast : slow) * (peak - level_);
            svf_[0].tick(m, g, k), svf_[1].tick(svf_[0].bp * k, g, k);
            const float b = std::fabs(svf_[1].bp * k);
            picked_ += (b > picked_ ? fast : slow) * (b - picked_);
            ll_ += average * (l * l - ll_), rr_ += average * (r * r - rr_), lr_ += average * (l * r - lr_);
            if (isTick(i)) {
                const float match = ll_ + rr_ < 1e-8f ? 0.f : std::clamp(lr_ / std::sqrt(ll_ * rr_ + 1e-12f), -1.f, 1.f);
                const int s = i / kCvStep;
                io.out(1).cv.v[s] = std::min(1.f, level_), io.out(2).cv.v[s] = std::min(1.f, 2.f * picked_), io.out(3).cv.v[s] = bright_, io.out(4).cv.v[s] = match;
                read_[kBands].store(gainToDb(level_), std::memory_order_relaxed), read_[kBands + 1].store(match, std::memory_order_relaxed), read_[kBands + 2].store(gainToDb(std::sqrt(0.5f * (ll_ + rr_))), std::memory_order_relaxed), read_[kBands + 3].store(bright_, std::memory_order_relaxed);
            }
            ring_[at_] = m, at_ = (at_ + 1) & (kSize - 1);
            if (++fill_ == kSize / 2) fill_ = 0, transform(io.param(0));
        }
    }
    void transform(float ms) {
        for (int i = 0; i < kSize; ++i) re_[i] = ring_[(at_ + i) & (kSize - 1)] * window_[i], im_[i] = 0.f;
        fft(re_, im_, kSize, false);
        const float hz = static_cast<float>(sr_ / kSize), fall = 60.f * static_cast<float>(kSize / 2 / sr_) / (ms * 0.003f + 0.03f);
        float total = 0.f, weighted = 0.f;
        for (int b = 0; b < kBands; ++b) {
            // Narrow low bands share a bin; interpolate so they do not read as steps
            const int from = std::max(1, static_cast<int>(edge_[b] / hz)), to = std::min(kSize / 2 - 1, std::max(from, static_cast<int>(edge_[b + 1] / hz)));
            float top = 0.f;
            for (int n = from; n <= to; ++n) top = std::max(top, re_[n] * re_[n] + im_[n] * im_[n]);
            const float a = 4.f * std::sqrt(top) / kSize, db = std::max(-90.f, gainToDb(a));
            band_[b] = std::max(db, band_[b] - fall);
            total += a, weighted += a * static_cast<float>(b);
            read_[b].store(band_[b], std::memory_order_relaxed);
        }
        bright_ = total > 1e-4f ? weighted / total / kBands : 0.f;
    }
    double sr_ = 48000.0;
    float window_[kSize] = {}, ring_[kSize] = {}, re_[kSize] = {}, im_[kSize] = {}, edge_[kBands + 1] = {}, band_[kBands] = {};
    float level_ = 0.f, picked_ = 0.f, bright_ = 0.f, ll_ = 0.f, rr_ = 0.f, lr_ = 0.f;
    int at_ = 0, fill_ = 0;
    Svf svf_[2];
    std::atomic<float> read_[kBands + 4] = {};
};

// ---- AUDIO RECORDER ------------------------------------------------------------------------
// Records up to a minute into memory set aside beforehand. The control thread copies a finished
// take out and hands it back as the sample in slot 0, which is what Play plays.
class Recorder : public Processor {
    static constexpr int kSeconds = 60;
public:
    void setSample(int, std::shared_ptr<const Sample> s) override { slot_.set(std::move(s)); }
    const float* recording(int ch, int* frames, double* rate) const override {
        const int n = ready_.load(std::memory_order_acquire);
        if (n <= 0) return nullptr;
        *frames = n, *rate = sr_;
        return tape_[ch].data();
    }
    void releaseRecording() override { ready_.store(0, std::memory_order_release); }
    const std::atomic<float>* readouts() const override { return read_; }
    int readoutCount() const override { return 3; }  // state (0 idle, 1 waiting, 2 recording, 3 playing), seconds, input peak
private:
    void prepare(double sr) override {
        sr_ = sr, level_.prepare(sr, 8.0), monitor_.prepare(sr, 8.0);
        for (auto& t : tape_) t.assign(static_cast<std::size_t>(sr * kSeconds), 0.f);
    }
    void reset() override { state_ = 0, n_ = 0, was_ = gate_ = playing_ = playWas_ = false, pos_ = 0.0, fade_ = 0.f, take_.set(nullptr), ready_.store(0), first_ = true, bar_ = INT64_MIN, peak_ = 0.f; }
    void process(const ProcessContext& c, Io& io) override {
        const Sample* now = slot_.poll();
        level_.target(io.param(6)), monitor_.target(io.param(3));
        if (first_) level_.snap(io.param(6)), monitor_.snap(io.param(3)), first_ = false;
        if (io.in(1).eventsReset) gate_ = false;
        EventCursor ev(io.in(1).events, c.offset);
        const bool wait = io.param(1) > 0.5f && c.transport.playing;
        static constexpr double kBars[5] = {0, 1, 2, 4, 8};
        const double beats = kBars[std::clamp(static_cast<int>(io.param(2)), 0, 4)] * 4.0;
        const int limit = beats > 0 ? std::min(static_cast<int>(tape_[0].size()), static_cast<int>(std::lround(beats * 60.0 / c.transport.bpm * sr_))) : static_cast<int>(tape_[0].size());
        const float step = static_cast<float>(1.0 / (0.004 * sr_));
        for (int i = c.offset; i < c.end(); ++i) {
            while (const auto* e = ev.take(i)) gate_ = e->type == Event::GateOn ? true : e->type == Event::GateOff ? false : gate_;
            const auto bar = static_cast<std::int64_t>(std::floor(c.ppqAt(c.position + i - c.offset) / 4.0 + 1e-7));
            const bool downbeat = bar != bar_, arm = io.param(0) > 0.5f || gate_;
            bar_ = bar;
            if (arm && !was_ && ready_.load(std::memory_order_relaxed) == 0) state_ = 1, n_ = 0;
            if (!arm && was_) { if (state_ == 2) finish(); state_ = 0; }
            was_ = arm;
            if (state_ == 1 && (!wait || downbeat)) state_ = 2;
            const float in[2] = {io.in(0).audio->ch[0][i], io.in(0).audio->ch[1][i]};
            peak_ = std::max(peak_ * 0.9998f, std::max(std::fabs(in[0]), std::fabs(in[1])));
            if (state_ == 2) {
                for (int ch = 0; ch < 2; ++ch) tape_[ch][static_cast<std::size_t>(n_)] = in[ch];
                if (++n_ >= limit) finish(), state_ = 0;
            }
            const bool play = io.param(4) > 0.5f;
            if (play && !playWas_) pendingPlay_ = true;
            if (!play) pendingPlay_ = playing_ = false;
            playWas_ = play;
            if (pendingPlay_ && now && (!wait || downbeat)) take_.set(now), pos_ = 0.0, playing_ = true, pendingPlay_ = false;
            float y[2] = {};
            fade_ = std::clamp(fade_ + (playing_ ? step : -step), 0.f, 1.f);
            if (take_ && fade_ > 0.f) {
                const double rate = take_->rate / sr_, end = take_->frames;
                const float tail = static_cast<float>(std::clamp((end - pos_) / (0.003 * take_->rate), 0.0, 1.0)), head = static_cast<float>(std::clamp(pos_ / (0.001 * take_->rate), 0.0, 1.0));
                for (int ch = 0; ch < 2; ++ch) y[ch] = take_->read(ch, pos_, rate) * fade_ * tail * head;
                pos_ += rate;
                if (pos_ >= end) { if (io.param(5) > 0.5f) pos_ -= end; else playing_ = false, fade_ = 0.f; }
            }
            const float g = level_.next(), m = monitor_.next();
            for (int ch = 0; ch < 2; ++ch) io.out(0).audio.ch[ch][i] = g * y[ch] + m * in[ch];
        }
        read_[0].store(state_ ? static_cast<float>(state_) : playing_ ? 3.f : 0.f, std::memory_order_relaxed);
        read_[1].store(static_cast<float>(state_ == 2 ? n_ / sr_ : playing_ && take_ ? pos_ / take_->rate : 0.0), std::memory_order_relaxed), read_[2].store(peak_, std::memory_order_relaxed);
    }
    void finish() { if (n_ > 0) ready_.store(n_, std::memory_order_release); }
    double sr_ = 48000.0, pos_ = 0.0;
    std::vector<float> tape_[2];
    std::atomic<int> ready_{0};
    int state_ = 0, n_ = 0;
    std::int64_t bar_ = INT64_MIN;
    bool was_ = false, gate_ = false, playing_ = false, playWas_ = false, pendingPlay_ = false, first_ = true;
    float fade_ = 0.f, peak_ = 0.f;
    SampleSlot slot_;
    SampleRef take_;
    Smoothed level_, monitor_;
    std::atomic<float> read_[3] = {};
};

}  // namespace

void registerConsoleDevices(Registry& r) {
    using C = ParamDesc::Curve;
    const PortDesc in{0, "Audio", Signal::Audio}, out{0, "Audio", Signal::Audio};
    DeviceDesc m{"mix.studio64", "STUDIO-64", {}, {}, {{0, "Main", Signal::Audio, 1}, {1, "Send A", Signal::Audio}, {2, "Send B", Signal::Audio}}};
    for (int k = 0; k < Studio64::kCh; ++k) {
        const std::string n = "Ch " + std::to_string(k + 1) + " ";
        const int id = k * 20;
        m.inputs.push_back({k, n + "in", Signal::Audio});
        for (auto& p : std::vector<ParamDesc>{{id, n + "level", 0.f, 1.f, 0.70710678f}, {id + 1, n + "pan", -1.f, 1.f, 0.f}, {id + 2, n + "mute", 0.f, 1.f, 0.f, C::Stepped}, {id + 3, n + "solo", 0.f, 1.f, 0.f, C::Stepped}, {id + 4, n + "send A", 0.f, 1.f, 0.f}, {id + 5, n + "send B", 0.f, 1.f, 0.f},
                 {id + 6, n + "bus", 0.f, 4.f, 0.f, C::Stepped}, {id + 7, n + "width", 0.f, 2.f, 1.f}, {id + 8, n + "low cut", 20.f, 1000.f, 20.f, C::Log, "Hz"}, {id + 9, n + "low", -15.f, 15.f, 0.f, C::Linear, "dB"}, {id + 10, n + "mid", -15.f, 15.f, 0.f, C::Linear, "dB"}, {id + 11, n + "high", -15.f, 15.f, 0.f, C::Linear, "dB"}}) m.params.push_back(p);
    }
    for (int b = 0; b < 4; ++b) {
        const std::string n = "Bus " + std::to_string(b + 1);
        m.params.push_back({2000 + b * 10, n + " level", 0.f, 1.f, 0.70710678f}), m.params.push_back({2001 + b * 10, n + " mute", 0.f, 1.f, 0.f, C::Stepped});
        m.outputs.push_back({3 + b, n + " send", Signal::Audio});
    }
    for (auto& p : std::vector<ParamDesc>{{2100, "Return A", 0.f, 1.f, 1.f}, {2101, "Return B", 0.f, 1.f, 1.f}, {2102, "Master", 0.f, 1.f, 0.70710678f}, {2103, "Glue", 0.f, 1.f, 0.f}}) m.params.push_back(p);
    m.inputs.push_back({100, "Return A", Signal::Audio, 1}), m.inputs.push_back({101, "Return B", Signal::Audio, 1});
    for (int b = 0; b < 4; ++b) m.inputs.push_back({102 + b, "Bus " + std::to_string(b + 1) + " return", Signal::Audio, 1});
    m.inputs.push_back({106, "Chain in", Signal::Audio, 1});
    m.sections = 2;
    r.add(m, [] { return std::make_unique<Studio64>(); });

    DeviceDesc h{"mod.hub", "MODULATION HUB", {}, {{0, "MIDI", Signal::Midi}, {1, "Envelope gate", Signal::Gate}, {2, "Hold clock", Signal::Gate}, {3, "CV A", Signal::Cv}, {4, "CV B", Signal::Cv}}, {}};
    for (int k = 0; k < 4; ++k) {
        const std::string n = "LFO " + std::to_string(k + 1) + " ";
        static constexpr float kRate[4] = {0.3f, 1.f, 3.f, 0.07f};
        for (auto& p : std::vector<ParamDesc>{{k * 10, n + "rate", 0.01f, 50.f, kRate[k], C::Log, "Hz"}, {k * 10 + 1, n + "sync", 0.f, 1.f, 0.f, C::Stepped}, {k * 10 + 2, n + "division", 0.f, 13.f, 5.f, C::Stepped}, {k * 10 + 3, n + "shape", 0.f, 6.f, 0.f, C::Stepped}}) h.params.push_back(p);
    }
    for (int k = 0; k < 2; ++k) {
        const std::string n = "Env " + std::to_string(k + 1) + " ";
        const int id = 50 + k * 10;
        for (auto& p : std::vector<ParamDesc>{{id, n + "attack", 0.5f, 10000.f, k ? 400.f : 3.f, C::Log, "ms"}, {id + 1, n + "decay", 5.f, 20000.f, 400.f, C::Log, "ms"}, {id + 2, n + "sustain", 0.f, 1.f, k ? 1.f : 0.f}, {id + 3, n + "release", 5.f, 20000.f, 300.f, C::Log, "ms"}}) h.params.push_back(p);
    }
    h.params.push_back({80, "Hold rate", 0.05f, 50.f, 4.f, C::Log, "Hz"}), h.params.push_back({81, "Hold samples", 0.f, 4.f, 0.f, C::Stepped});
    static constexpr float kSource[6] = {1, 2, 5, 6, 7, 8};
    for (int o = 0; o < 6; ++o) {
        const std::string n = "Out " + std::to_string(o + 1) + " ";
        const int id = 100 + o * 10;
        for (auto& p : std::vector<ParamDesc>{{id, n + "source", 0.f, 14.f, kSource[o], C::Stepped}, {id + 1, n + "amount", -1.f, 1.f, 1.f}, {id + 2, n + "second source", 0.f, 14.f, 0.f, C::Stepped}, {id + 3, n + "second amount", -1.f, 1.f, 0.f}, {id + 4, n + "offset", -1.f, 1.f, 0.f}}) h.params.push_back(p);
        h.outputs.push_back({o, "CV " + std::to_string(o + 1), Signal::Cv});
    }
    r.add(h, [] { return std::make_unique<Hub>(); });

    r.add({"util.analyser", "SPECTRAL ANALYSER", {{0, "Fall time", 20.f, 3000.f, 300.f, C::Log, "ms"}, {1, "Band frequency", 40.f, 12000.f, 1000.f, C::Log, "Hz"}, {2, "Band focus", 0.5f, 12.f, 2.f, C::Log}}, {in},
           {out, {1, "Level CV", Signal::Cv}, {2, "Band CV", Signal::Cv}, {3, "Brightness CV", Signal::Cv}, {4, "Stereo match CV", Signal::Cv}}},
          [] { return std::make_unique<Analyser>(); });
    DeviceDesc t{"util.recorder", "AUDIO RECORDER",
                 {{0, "Record", 0.f, 1.f, 0.f, C::Stepped}, {1, "Start on bar", 0.f, 1.f, 1.f, C::Stepped}, {2, "Length", 0.f, 4.f, 0.f, C::Stepped}, {3, "Monitor", 0.f, 1.f, 1.f, C::Stepped}, {4, "Play take", 0.f, 1.f, 0.f, C::Stepped}, {5, "Loop", 0.f, 1.f, 1.f, C::Stepped}, {6, "Take level", 0.f, 1.f, 1.f}},
                 {in, {1, "Record gate", Signal::Gate}}, {out}};
    t.sampleSlots = 1;
    r.add(t, [] { return std::make_unique<Recorder>(); });
}

}  // namespace vektur
