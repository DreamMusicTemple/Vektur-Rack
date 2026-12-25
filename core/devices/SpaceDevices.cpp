// CHAMBER convolution, NEBULA multitap space delay, SLUICE gate, TRIBAND dynamics, VOXMESH vocoder.
#include "Devices.h"
#include "Dsp.h"
#include "Wavetable.h"

#include <map>

namespace vektur {
namespace {
using namespace dsp;

// ---- CHAMBER ----------------------------------------------------------------------
// Uniform partitioned convolution. The wet path starts one partition late (10.7 ms at 48 kHz),
// which counts towards the pre-delay.
constexpr int kPart = 512, kFft = 1024;

struct Impulse {  // built on the control thread, immutable afterwards
    int parts = 0;
    std::vector<float> re[2], im[2];  // parts * (kPart + 1)
    static std::shared_ptr<const Impulse> build(const std::vector<float>& l, const std::vector<float>& r) {
        auto h = std::make_shared<Impulse>();
        const std::vector<float>* ch[2] = {&l, &r};
        h->parts = static_cast<int>((l.size() + kPart - 1) / kPart);
        double power = 0;
        for (auto* c : ch) for (const float v : *c) power += static_cast<double>(v) * static_cast<double>(v);
        const float scale = static_cast<float>(1.0 / std::sqrt(0.5 * power + 1e-12)) * 0.7f;
        std::vector<float> a(kFft), b(kFft);
        for (int c = 0; c < 2; ++c) {
            h->re[c].resize(static_cast<std::size_t>(h->parts * (kPart + 1))), h->im[c].resize(h->re[c].size());
            for (int p = 0; p < h->parts; ++p) {
                std::fill(a.begin(), a.end(), 0.f), std::fill(b.begin(), b.end(), 0.f);
                for (int i = 0; i < kPart; ++i) if (const auto at = static_cast<std::size_t>(p * kPart + i); at < ch[c]->size()) a[static_cast<std::size_t>(i)] = (*ch[c])[at] * scale;
                fft(a.data(), b.data(), kFft, false);
                std::copy_n(a.begin(), kPart + 1, h->re[c].begin() + p * (kPart + 1)), std::copy_n(b.begin(), kPart + 1, h->im[c].begin() + p * (kPart + 1));
            }
        }
        return h;
    }
};

class Chamber : public Processor {
    static constexpr int kSpaces = 6, kMaxSeconds = 6;
public:
    void setSample(int, std::shared_ptr<const Sample> s) override { user_ = std::move(s); if (sr_ > 0) load(); }
private:
    void prepare(double sr) override {
        const bool same = sr == sr_;
        sr_ = sr;
        if (!same || !rooms_[0]) {
            static std::map<double, std::array<std::shared_ptr<const Impulse>, kSpaces>> cache;  // control thread only
            auto& set = cache[sr];
            for (int k = 0; k < kSpaces; ++k) {
                if (!set[static_cast<std::size_t>(k)]) set[static_cast<std::size_t>(k)] = room(k);
                rooms_[k] = set[static_cast<std::size_t>(k)];
            }
            load();
        }
        parts_ = static_cast<int>(sr * kMaxSeconds) / kPart + 1;
        for (int c = 0; c < 2; ++c) histRe_[c].assign(static_cast<std::size_t>(parts_ * (kPart + 1)), 0.f), histIm_[c].assign(histRe_[c].size(), 0.f), pre_[c].prepare(static_cast<int>(sr * 0.21));
        sm_.prepare(sr);
    }
    void reset() override {
        for (int c = 0; c < 2; ++c) std::fill(histRe_[c].begin(), histRe_[c].end(), 0.f), std::fill(histIm_[c].begin(), histIm_[c].end(), 0.f), std::fill_n(in_[c], kFft, 0.f), std::fill_n(out_[c], kPart, 0.f), std::fill_n(outOld_[c], kPart, 0.f), pre_[c].reset(), hp_[c].reset(), lp_[c].reset();
        fill_ = head_ = 0, sm_.reset(), space_ = -1;
    }
    std::shared_ptr<const Impulse> room(int k) const {  // original impulse responses, synthesized
        struct R { float t60, bright, early, density, width; };
        static constexpr R kR[kSpaces] = {{0.45f, 9000.f, 0.9f, 1.f, 0.7f}, {1.4f, 7000.f, 0.6f, 1.f, 0.9f}, {2.8f, 5200.f, 0.4f, 1.f, 1.f}, {1.9f, 12000.f, 0.f, 1.f, 1.f}, {2.2f, 3800.f, 0.f, 0.02f, 0.3f}, {5.f, 3000.f, 0.f, 1.f, 1.f}};
        const auto& r = kR[k];
        const int n = static_cast<int>(sr_ * std::min(5.8, 1.15 * static_cast<double>(r.t60)));
        std::vector<float> h[2] = {std::vector<float>(static_cast<std::size_t>(n)), std::vector<float>(static_cast<std::size_t>(n))};
        Noise z;
        z.s = 0x1234567u * static_cast<unsigned>(k + 1);
        float lp[2] = {};
        for (int i = 0; i < n; ++i) {
            const float t = static_cast<float>(i / sr_), env = std::pow(10.f, -3.f * t / r.t60) * (k == 5 ? std::min(1.f, t / 0.6f) : std::min(1.f, t / 0.012f + 0.2f));
            const float cut = r.bright * std::exp(-1.6f * t / r.t60), a = 1.f - std::exp(-2.f * kPi * cut / static_cast<float>(sr_));
            const float hit = 0.5f + 0.5f * z.next(), m = z.next(), s = z.next();
            for (int c = 0; c < 2; ++c) {
                float x = m + r.width * (c ? -s : s);
                if (hit > r.density) x = 0.f; else x /= std::sqrt(r.density);
                lp[c] += a * (x - lp[c]);
                h[c][static_cast<std::size_t>(i)] = lp[c] * env;
            }
        }
        for (int e = 0; e < 14 && r.early > 0.f; ++e)
            for (int c = 0; c < 2; ++c) {
                const auto at = static_cast<std::size_t>(sr_ * (0.004 + 0.06 * static_cast<double>(r.t60) * std::pow(0.5 + 0.5 * static_cast<double>(hashed(e * 2 + c, static_cast<std::uint32_t>(k) + 5u)), 1.3)));
                if (at < h[c].size()) h[c][at] += r.early * 2.2f * hashed(e + 40 * c, 77u) * std::exp(-static_cast<float>(e) * 0.12f);
            }
        return Impulse::build(h[0], h[1]);
    }
    void load() {  // hand the new response to the audio thread; the old one is kept until it is no longer used
        std::shared_ptr<const Impulse> h;
        if (user_) {
            const double ratio = user_->rate / sr_;
            const int n = std::min(static_cast<int>(user_->frames / ratio), static_cast<int>(sr_ * (kMaxSeconds - 0.1)));
            std::vector<float> l(static_cast<std::size_t>(std::max(1, n))), r(l);
            for (int i = 0; i < n; ++i) l[static_cast<std::size_t>(i)] = user_->read(0, i * ratio, ratio), r[static_cast<std::size_t>(i)] = user_->read(1, i * ratio, ratio);
            h = Impulse::build(l, r);
        }
        kept_.push_back(h);
        custom_.store(h.get(), std::memory_order_release);
        if (kept_.size() > 2 && epoch_.load(std::memory_order_acquire) > epochAtLoad_ + 1) kept_.erase(kept_.begin(), kept_.end() - 2);
        epochAtLoad_ = epoch_.load(std::memory_order_acquire);
    }
    void convolve(const Impulse* h, int c, float* out) {
        std::fill_n(wr_, kPart + 1, 0.f), std::fill_n(wi_, kPart + 1, 0.f);
        const int n = std::min(h->parts, parts_);
        for (int p = 0; p < n; ++p) {
            const auto at = static_cast<std::size_t>(((head_ - p + parts_) % parts_) * (kPart + 1)), k = static_cast<std::size_t>(p * (kPart + 1));
            const float *xr = &histRe_[c][at], *xi = &histIm_[c][at], *hr = &h->re[c][k], *hi = &h->im[c][k];
            for (int i = 0; i <= kPart; ++i) wr_[i] += xr[i] * hr[i] - xi[i] * hi[i], wi_[i] += xr[i] * hi[i] + xi[i] * hr[i];
        }
        for (int i = 1; i < kPart; ++i) wr_[kFft - i] = wr_[i], wi_[kFft - i] = -wi_[i];
        fft(wr_, wi_, kFft, true);
        for (int i = 0; i < kPart; ++i) out[i] = wr_[kPart + i] / kFft;
    }
    void block(const Impulse* now, const Impulse* was) {
        head_ = (head_ + 1) % parts_;
        for (int c = 0; c < 2; ++c) {
            std::copy_n(in_[c], kFft, wr_), std::fill_n(wi_, kFft, 0.f);
            fft(wr_, wi_, kFft, false);
            std::copy_n(wr_, kPart + 1, &histRe_[c][static_cast<std::size_t>(head_ * (kPart + 1))]), std::copy_n(wi_, kPart + 1, &histIm_[c][static_cast<std::size_t>(head_ * (kPart + 1))]);
            convolve(now, c, out_[c]);
            if (was != now) {
                convolve(was, c, outOld_[c]);
                for (int i = 0; i < kPart; ++i) { const float w = static_cast<float>(i) / kPart; out_[c][i] = outOld_[c][i] + w * (out_[c][i] - outOld_[c][i]); }
            }
            std::copy_n(in_[c] + kPart, kPart, in_[c]);
        }
    }
    void process(const ProcessContext& c, Io& io) override {
        sm_.set(0, static_cast<float>(std::max(1.0, static_cast<double>(io.param(1)) * 0.001 * sr_))), sm_.set(1, std::log2(io.param(2))), sm_.set(2, std::log2(io.param(3))), sm_.set(3, io.param(4)), sm_.ready();
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            if (isTick(i)) gh_ = Svf::warp(std::exp2(sm_[1]), sr_), gl_ = Svf::warp(std::exp2(sm_[2]), sr_);
            const float wet = std::min(1.f, 2.f * sm_[3]), dry = std::min(1.f, 2.f - 2.f * sm_[3]);
            for (int ch = 0; ch < 2; ++ch) {
                const float x = io.in(0).audio->ch[ch][i];
                pre_[ch].write(x);
                in_[ch][kPart + fill_] = pre_[ch].read(sm_[0]);
                hp_[ch].tick(out_[ch][fill_], gh_, 1.414f), lp_[ch].tick(hp_[ch].hp, gl_, 1.414f);
                io.out(0).audio.ch[ch][i] = dry * x + wet * lp_[ch].lp;
            }
            if (++fill_ == kPart) {
                fill_ = 0;
                epoch_.fetch_add(1, std::memory_order_release);
                const int space = static_cast<int>(io.param(0));
                const Impulse* user = custom_.load(std::memory_order_acquire);
                const Impulse* now = space == kSpaces && user ? user : rooms_[std::min(space, kSpaces - 1)].get();
                block(now, space_ < 0 || !last_ ? now : last_);
                last_ = now, space_ = space;
            }
        }
    }
    double sr_ = 0.0;
    std::shared_ptr<const Impulse> rooms_[kSpaces];
    std::shared_ptr<const Sample> user_;
    std::vector<std::shared_ptr<const Impulse>> kept_;
    std::atomic<const Impulse*> custom_{nullptr};
    std::atomic<std::uint64_t> epoch_{0};
    std::uint64_t epochAtLoad_ = 0;
    const Impulse* last_ = nullptr;
    int parts_ = 1, head_ = 0, fill_ = 0, space_ = -1;
    std::vector<float> histRe_[2], histIm_[2];
    float in_[2][kFft] = {}, out_[2][kPart] = {}, outOld_[2][kPart] = {}, wr_[kFft] = {}, wi_[kFft] = {}, gh_ = 0.01f, gl_ = 0.5f;
    DelayLine pre_[2];
    Svf hp_[2], lp_[2];
    Smooth<4> sm_;
};

// ---- NEBULA -------------------------------------------------------------------------
class Nebula : public Processor {  // four taps into a diffusing, degrading feedback loop
    void prepare(double sr) override {
        sr_ = sr, sm_.prepare(sr);
        for (auto& t : time_) t.prepare(sr, 180.0);
        for (auto& l : line_) l.prepare(static_cast<int>(sr * 4.2));
        for (auto& d : diff_) for (auto& l : d) l.prepare(static_cast<int>(sr * 0.09));
    }
    void reset() override {
        for (auto& l : line_) l.reset();
        for (auto& d : diff_) for (auto& l : d) l.reset();
        for (int c = 0; c < 2; ++c) lp_[c].reset(), hp_[c].reset(), held_[c] = 0.f;
        sm_.reset(), first_ = true, ph_ = 0.0, count_ = 0.f, noise_ = {}, env_ = 0.f;
    }
    void process(const ProcessContext& c, Io& io) override {
        const double base = io.param(1) > 0.5f ? division(io.param(2)) * 60.0 / c.transport.bpm : static_cast<double>(io.param(0)) * 0.001;
        for (int t = 0; t < 4; ++t) {
            const float v = static_cast<float>(std::clamp(base * static_cast<double>(io.param(3 + 3 * t)), 0.001, 4.0) * sr_);
            first_ ? time_[t].snap(v) : time_[t].target(v);
            sm_.set(t * 2, io.param(4 + 3 * t) * std::min(1.f, 1.f - io.param(5 + 3 * t))), sm_.set(t * 2 + 1, io.param(4 + 3 * t) * std::min(1.f, 1.f + io.param(5 + 3 * t)));
        }
        first_ = false;
        for (int k = 0; k < 9; ++k) sm_.set(8 + k, k == 2 || k == 3 ? std::log2(io.param(15 + k)) : io.param(15 + k));
        sm_.ready();
        const float down = onePole(200.0, sr_);
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            if (isTick(i)) gh_ = Svf::warp(std::exp2(sm_[10]), sr_), gl_ = Svf::warp(std::exp2(sm_[11] + 4.f * io.in(1).cv->v[i / kCvStep]), sr_);
            ph_ += 0.31 / sr_, ph_ -= std::floor(ph_);
            const float mod = sm_[14] * 0.006f * static_cast<float>(sr_);
            float wet[2] = {}, back[2] = {};
            for (int t = 0; t < 4; ++t) {
                const float d = time_[t].next() + mod * (1.f + std::sin(2.f * kPi * (static_cast<float>(ph_) + 0.25f * static_cast<float>(t))));
                for (int ch = 0; ch < 2; ++ch) {
                    const float x = line_[ch].read(d);
                    wet[ch] += x * sm_[t * 2 + ch];
                    if (t == 0) back[ch] = x;
                }
            }
            const float hold = 1.f + 30.f * sm_[12] * sm_[12];
            const bool fresh = (count_ += 1.f) >= hold;
            if (fresh) count_ -= hold;
            float in[2] = {io.in(0).audio->ch[0][i], io.in(0).audio->ch[1][i]};
            const float peak = std::max(std::fabs(in[0]), std::fabs(in[1]));
            env_ += (peak > env_ ? 1.f : down) * (peak - env_);
            for (int ch = 0; ch < 2; ++ch) {
                float x = in[ch] + sm_[8] * back[1 - ch];  // the loop crosses sides
                for (int k = 0; k < 4; ++k) {
                    static constexpr float kMs[4] = {13.7f, 27.1f, 43.9f, 71.3f};
                    const float z = diff_[ch][k].read(kMs[k] * (ch ? 1.09f : 1.f) * 0.001f * static_cast<float>(sr_)), a = 0.68f * sm_[9], v = x - a * z;
                    diff_[ch][k].write(v), x = z + a * v;
                    if (sm_[9] < 0.001f) x = v;  // no diffusion, no extra delay
                }
                hp_[ch].tick(x, gh_, 1.414f), lp_[ch].tick(hp_[ch].hp, gl_, 1.414f), x = lp_[ch].lp;
                if (fresh) held_[ch] = std::round(x * 40.f) / 40.f;
                x += sm_[12] * (held_[ch] - x) + 0.03f * sm_[13] * env_ * noise_.next();
                line_[ch].write(std::tanh(x));
            }
            for (int ch = 0; ch < 2; ++ch) io.out(0).audio.ch[ch][i] = in[ch] * std::min(1.f, 2.f - 2.f * sm_[16]) + wet[ch] * std::min(1.f, 2.f * sm_[16]) * (1.f - sm_[15] * std::min(1.f, 3.f * env_));
        }
    }
    double sr_ = 48000.0, ph_ = 0.0;
    Smooth<17> sm_;
    Smoothed time_[4];
    DelayLine line_[2], diff_[2][4];
    Svf lp_[2], hp_[2];
    float gh_ = 0.01f, gl_ = 0.5f, held_[2] = {}, count_ = 0.f, env_ = 0.f;
    Noise noise_;
    bool first_ = true;
};

class Sluice : public Processor {  // gate and downward expander with hysteresis
    void prepare(double sr) override { sr_ = sr; }
    void reset() override { gain_ = 0.f, hold_ = 0, open_ = false; for (auto& f : hp_) f.reset(); }
    void process(const ProcessContext& c, Io& io) override {
        const float thr = dbToGain(io.param(0)), low = thr * dbToGain(-io.param(1)), floor = io.param(2) <= -79.5f ? 0.f : dbToGain(io.param(2)), up = onePole(io.param(3), sr_), down = onePole(io.param(5), sr_), g = Svf::warp(io.param(6), sr_), env = onePole(6.0, sr_);
        const auto& key = io.in(1).connected ? *io.in(1).audio : *io.in(0).audio;
        for (int i = c.offset; i < c.end(); ++i) {
            float peak = 0.f;
            for (int ch = 0; ch < 2; ++ch) hp_[ch].tick(key.ch[ch][i], g, 1.414f), peak = std::max(peak, std::fabs(io.param(6) > 20.5f ? hp_[ch].hp : key.ch[ch][i]));
            env_ += (peak > env_ ? 1.f : env) * (peak - env_);
            const bool was = open_;
            if (env_ > thr) open_ = true, hold_ = static_cast<int>(io.param(4) * 0.001 * sr_);
            else if (env_ < low) { if (hold_ > 0) --hold_; else open_ = false; }
            if (open_ != was) send(io.out(1), open_ ? Event::GateOn : Event::GateOff, i, 0, open_ ? std::min(1.f, env_) : 0.f);
            const float to = open_ ? 1.f : floor;
            gain_ += (to > gain_ ? up : down) * (to - gain_);
            for (int ch = 0; ch < 2; ++ch) io.out(0).audio.ch[ch][i] = io.in(0).audio->ch[ch][i] * gain_;
        }
    }
    double sr_ = 48000.0;
    float env_ = 0.f, gain_ = 0.f;
    int hold_ = 0;
    bool open_ = false;
    Svf hp_[2];
};

class Triband : public Processor {  // three-band compressor; bands always sum flat in level
    struct Lr { Svf a, b; void reset() { a.reset(), b.reset(); } void tick(float x, float g, float& lo, float& hi) { a.tick(x, g, 1.41421356f); lo = a.lp; const float ref = x - 2.f * 1.41421356f * a.bp; b.tick(lo, g, 1.41421356f); lo = b.lp; hi = ref - lo; } };
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr); }
    void reset() override { sm_.reset(), gr_[0] = gr_[1] = gr_[2] = 0.f; for (auto& c : x_) for (auto& f : c) f.reset(); for (auto& f : ap_) f.reset(); }
    void process(const ProcessContext& c, Io& io) override {
        sm_.set(0, std::log2(io.param(0))), sm_.set(1, std::log2(std::max(io.param(1), io.param(0) * 1.5f)));
        for (int b = 0; b < 3; ++b) sm_.set(2 + b, dbToGain(io.param(6 + b * 4)) * (io.param(b + 15) > 0.5f ? 0.f : 1.f));
        sm_.set(5, io.param(18)), sm_.ready();
        const float up = onePole(io.param(2), sr_), down = onePole(io.param(19), sr_);
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            if (isTick(i)) g1_ = Svf::warp(std::exp2(sm_[0]), sr_), g2_ = Svf::warp(std::exp2(sm_[1]), sr_);
            float band[3][2];
            for (int ch = 0; ch < 2; ++ch) {
                float low, rest;
                x_[ch][0].tick(io.in(0).audio->ch[ch][i], g1_, low, rest), x_[ch][1].tick(rest, g2_, band[1][ch], band[2][ch]);
                ap_[ch].tick(low, g2_, 1.41421356f), band[0][ch] = low - 2.f * 1.41421356f * ap_[ch].bp;  // match the upper crossover's phase
            }
            float y[2] = {};
            for (int b = 0; b < 3; ++b) {
                const float peak = std::max(std::fabs(band[b][0]), std::fabs(band[b][1])), over = gainToDb(peak) - io.param(3 + b * 4), want = over > 0.f ? over * (1.f - 1.f / io.param(4 + b * 4)) : 0.f;
                gr_[b] += (want > gr_[b] ? up * io.param(5 + b * 4) : down) * (want - gr_[b]);
                const float g = 1.f + sm_[5] * (dbToGain(-gr_[b]) - 1.f);
                for (int ch = 0; ch < 2; ++ch) y[ch] += band[b][ch] * g * sm_[2 + b];
                if (isTick(i)) io.out(1 + b).cv.v[i / kCvStep] = std::min(1.f, gr_[b] / 24.f);
            }
            for (int ch = 0; ch < 2; ++ch) io.out(0).audio.ch[ch][i] = y[ch];
        }
    }
    double sr_ = 48000.0;
    Smooth<6> sm_;
    Lr x_[2][2];
    Svf ap_[2];
    float gr_[3] = {}, g1_ = 0.02f, g2_ = 0.2f;
};

class Voxmesh : public Processor {  // 24-band vocoder with band shift and an envelope output
    static constexpr int kBands = 24;
    void prepare(double sr) override { sr_ = sr, sm_.prepare(sr); }
    void reset() override { for (auto& b : m_) b[0].reset(), b[1].reset(); for (auto& b : c_) for (auto& f : b) f.reset(); std::fill_n(env_, kBands, 0.f), sm_.reset(), noise_ = {}, hiss_.reset(); }
    void process(const ProcessContext& c, Io& io) override {
        const int n = static_cast<int>(io.param(0)) == 0 ? 8 : static_cast<int>(io.param(0)) == 1 ? 16 : 24;
        const float up = onePole(io.param(1), sr_), down = onePole(io.param(2), sr_), shift = std::exp2(io.param(3) / 12.f);
        for (int k = 0; k < 3; ++k) sm_.set(k, io.param(4 + k));
        sm_.ready();
        for (int i = c.offset; i < c.end(); ++i) {
            sm_.next();
            if (isTick(i) || n != bands_) {
                bands_ = n;
                for (int b = 0; b < n; ++b) {
                    const float hz = 110.f * std::pow(80.f, static_cast<float>(b) / static_cast<float>(n - 1));
                    gm_[b] = Svf::warp(hz, sr_), gc_[b] = Svf::warp(hz * shift, sr_);
                }
                q_ = std::min(1.2f, 2.f * std::sinh(0.5f * std::log(80.f) / static_cast<float>(n - 1)));
            }
            const float mod = 0.5f * (io.in(0).audio->ch[0][i] + io.in(0).audio->ch[1][i]);
            hiss_.tick(mod, Svf::warp(4500.f, sr_), 1.f);
            air_ += (std::fabs(hiss_.hp) > air_ ? up : down) * (std::fabs(hiss_.hp) - air_);
            const float s = noise_.next() * air_ * sm_[1] * 1.5f;
            float y[2] = {s, s}, total = 0.f;
            for (int b = 0; b < n; ++b) {
                m_[b][0].tick(mod, gm_[b], q_), m_[b][1].tick(m_[b][0].bp * q_, gm_[b], q_);
                const float e = std::fabs(m_[b][1].bp * q_);
                env_[b] += (e > env_[b] ? up : down) * (e - env_[b]), total += env_[b];
                for (int ch = 0; ch < 2; ++ch) {
                    c_[b][ch * 2].tick(io.in(1).audio->ch[ch][i], gc_[b], q_), c_[b][ch * 2 + 1].tick(c_[b][ch * 2].bp * q_, gc_[b], q_);
                    y[ch] += c_[b][ch * 2 + 1].bp * q_ * env_[b] * 9.f;
                }
            }
            if (isTick(i)) io.out(1).cv.v[i / kCvStep] = std::min(1.f, total);
            for (int ch = 0; ch < 2; ++ch) io.out(0).audio.ch[ch][i] = (std::tanh(y[ch]) * sm_[0] + mod * (1.f - sm_[0])) * sm_[2];
        }
    }
    double sr_ = 48000.0;
    int bands_ = 0;
    float gm_[kBands] = {}, gc_[kBands] = {}, env_[kBands] = {}, q_ = 0.3f, air_ = 0.f;
    Svf m_[kBands][2], c_[kBands][4], hiss_;
    Noise noise_;
    Smooth<3> sm_;
};

}  // namespace

void registerSpaceDevices(Registry& r) {
    using C = ParamDesc::Curve;
    const PortDesc in{0, "Audio", Signal::Audio}, out{0, "Audio", Signal::Audio};
    DeviceDesc c{"fx.chamber", "CHAMBER Convolution",
                 {{0, "Space", 0.f, 6.f, 1.f, C::Stepped}, {1, "Pre-delay", 0.f, 200.f, 0.f, C::Linear, "ms"}, {2, "Low cut", 20.f, 1000.f, 80.f, C::Log, "Hz"}, {3, "High cut", 1000.f, 20000.f, 14000.f, C::Log, "Hz"}, {4, "Mix", 0.f, 1.f, 0.25f}}, {in}, {out}};
    c.sampleSlots = 1;
    r.add(c, [] { return std::make_unique<Chamber>(); });
    DeviceDesc n{"fx.nebula", "NEBULA Space Delay", {{0, "Time", 10.f, 2000.f, 400.f, C::Log, "ms"}, {1, "Sync", 0.f, 1.f, 1.f, C::Stepped}, {2, "Division", 0.f, 13.f, 5.f, C::Stepped}}, {in, {1, "High cut CV", Signal::Cv}}, {out}};
    static constexpr float kT[4][3] = {{1.f, 0.8f, 0.f}, {0.75f, 0.45f, -0.6f}, {0.5f, 0.35f, 0.6f}, {0.25f, 0.2f, 0.f}};
    for (int t = 0; t < 4; ++t) {
        const std::string s = "Tap " + std::to_string(t + 1) + " ";
        n.params.push_back({10 + t * 3, s + "time", 0.05f, 1.f, kT[t][0]}), n.params.push_back({11 + t * 3, s + "level", 0.f, 1.f, kT[t][1]}), n.params.push_back({12 + t * 3, s + "pan", -1.f, 1.f, kT[t][2]});
    }
    for (auto& p : std::vector<ParamDesc>{{30, "Feedback", 0.f, 1.05f, 0.45f}, {31, "Diffusion", 0.f, 1.f, 0.5f}, {32, "Low cut", 20.f, 2000.f, 100.f, C::Log, "Hz"}, {33, "High cut", 300.f, 18000.f, 6500.f, C::Log, "Hz"}, {34, "Crush", 0.f, 1.f, 0.f}, {35, "Dust", 0.f, 1.f, 0.f}, {36, "Drift", 0.f, 1.f, 0.2f}, {37, "Ducking", 0.f, 1.f, 0.f}, {38, "Mix", 0.f, 1.f, 0.35f}}) n.params.push_back(p);
    r.add(n, [] { return std::make_unique<Nebula>(); });
    r.add({"dyn.sluice", "SLUICE Gate",
           {{0, "Threshold", -70.f, 0.f, -36.f, C::Linear, "dB"}, {1, "Hysteresis", 0.f, 18.f, 6.f, C::Linear, "dB"}, {2, "Floor", -80.f, 0.f, -80.f, C::Linear, "dB"}, {3, "Attack", 0.05f, 100.f, 0.5f, C::Log, "ms"}, {4, "Hold", 0.f, 1000.f, 30.f, C::Linear, "ms"}, {5, "Release", 5.f, 2000.f, 80.f, C::Log, "ms"}, {6, "Key high-pass", 20.f, 2000.f, 20.f, C::Log, "Hz"}},
           {in, {1, "Key", Signal::Audio}}, {out, {1, "Gate", Signal::Gate}}},
          [] { return std::make_unique<Sluice>(); });
    DeviceDesc t{"dyn.triband", "TRIBAND Dynamics", {{0, "Low crossover", 40.f, 1000.f, 180.f, C::Log, "Hz"}, {1, "High crossover", 800.f, 12000.f, 3000.f, C::Log, "Hz"}, {2, "Attack", 0.1f, 100.f, 8.f, C::Log, "ms"}}, {in}, {out}};
    static constexpr const char* kB[3] = {"Low ", "Mid ", "High "};
    for (int b = 0; b < 3; ++b) {
        const std::string s = kB[b];
        for (auto& p : std::vector<ParamDesc>{{10 + b * 10, s + "threshold", -60.f, 0.f, -20.f, C::Linear, "dB"}, {11 + b * 10, s + "ratio", 1.f, 20.f, 3.f, C::Log}, {12 + b * 10, s + "attack trim", 0.1f, 1.f, 1.f}, {13 + b * 10, s + "gain", -18.f, 18.f, 0.f, C::Linear, "dB"}}) t.params.push_back(p);
        t.outputs.push_back({1 + b, s + "reduction CV", Signal::Cv});
    }
    for (int b = 0; b < 3; ++b) t.params.insert(t.params.end(), {40 + b, std::string(kB[b]) + "mute", 0.f, 1.f, 0.f, C::Stepped});
    t.params.push_back({50, "Amount", 0.f, 1.f, 1.f});
    t.params.push_back({51, "Release", 5.f, 2000.f, 120.f, C::Log, "ms"});
    r.add(t, [] { return std::make_unique<Triband>(); });
    r.add({"fx.voxmesh", "VOXMESH Vocoder",
           {{0, "Bands", 0.f, 2.f, 1.f, C::Stepped}, {1, "Attack", 0.5f, 100.f, 3.f, C::Log, "ms"}, {2, "Release", 5.f, 1000.f, 40.f, C::Log, "ms"}, {3, "Shift", -24.f, 24.f, 0.f, C::Linear, "st"}, {4, "Mix", 0.f, 1.f, 1.f}, {5, "Air", 0.f, 1.f, 0.4f}, {6, "Output", 0.f, 2.f, 1.f}},
           {{0, "Voice", Signal::Audio}, {1, "Carrier", Signal::Audio}}, {out, {1, "Envelope CV", Signal::Cv}}},
          [] { return std::make_unique<Voxmesh>(); });
}

}  // namespace vektur
