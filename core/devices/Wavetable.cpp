#include "Wavetable.h"

namespace vektur::dsp {

void fft(float* re, float* im, int n, bool inverse) {
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(re[i], re[j]), std::swap(im[i], im[j]);
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double a = (inverse ? 2.0 : -2.0) * M_PI / len;
        const float wr = static_cast<float>(std::cos(a)), wi = static_cast<float>(std::sin(a));
        for (int i = 0; i < n; i += len) {
            float cr = 1.f, ci = 0.f;
            for (int k = 0; k < len / 2; ++k) {
                if ((k & 31) == 0) cr = static_cast<float>(std::cos(a * k)), ci = static_cast<float>(std::sin(a * k));  // keep the rotation exact
                const int p = i + k, q = p + len / 2;
                const float xr = re[q] * cr - im[q] * ci, xi = re[q] * ci + im[q] * cr;
                re[q] = re[p] - xr, im[q] = im[p] - xi, re[p] += xr, im[p] += xi;
                const float t = cr * wr - ci * wi;
                ci = cr * wi + ci * wr, cr = t;
            }
        }
    }
}

const char* Wavetables::name(int t) {
    static const char* n[kTables] = {"Classic", "Pulse sweep", "Vowels", "Bells", "Odd to even", "Comb", "Glass", "Formant rise", "Growl", "Organ", "Fold", "Static"};
    return n[std::clamp(t, 0, kTables - 1)];
}

const Wavetables& Wavetables::get() {
    static const Wavetables w;
    return w;
}

Wavetables::Wavetables() : data_(static_cast<std::size_t>(kTables * kFrames * kLevels * (kSize + 1))) {
    const auto peak = [](float h, float centre, float width) { const float d = (h - centre) / width; return std::exp(-d * d); };
    std::vector<float> re(kSize), im(kSize), amp(513), ph(513);
    for (int t = 0; t < kTables; ++t)
        for (int f = 0; f < kFrames; ++f) {
            const float x = static_cast<float>(f) / (kFrames - 1);
            for (int n = 1; n <= 512; ++n) {
                const float h = static_cast<float>(n), odd = n & 1 ? 1.f : 0.f;
                float a = 0.f, p = 0.f;
                switch (t) {
                    case 0: {  // sine -> triangle -> saw -> square
                        const float sine = n == 1, tri = odd / (h * h) * (n % 4 == 3 ? -1.f : 1.f), saw = 0.6f / h, sq = odd / h;
                        const float s = 3.f * x;
                        a = s < 1.f ? sine + s * (tri - sine) : s < 2.f ? tri + (s - 1.f) * (saw - tri) : saw + (s - 2.f) * (sq - saw);
                        break;
                    }
                    case 1: a = std::sin(kPi * h * (0.5f - 0.46f * x)) / h; p = 0.25f; break;
                    case 2: {  // five vowel-like formant sets
                        static constexpr float F[5][3] = {{6.5f, 10.9f, 24.f}, {4.f, 17.f, 24.5f}, {2.7f, 22.9f, 30.f}, {4.6f, 8.8f, 24.f}, {3.2f, 7.f, 22.f}};
                        const float s = x * 3.999f;
                        const int i = static_cast<int>(s);
                        for (int k = 0; k < 3; ++k) a += peak(h, F[i][k] + (s - static_cast<float>(i)) * (F[i + 1][k] - F[i][k]), 1.f + 0.5f * static_cast<float>(k)) / (1.f + static_cast<float>(k));
                        a += 0.25f / (h * h);
                        break;
                    }
                    case 3: a = (n == 1 ? 1.f : 0.f) + (n % 7 == 1 + (n / 7) % 3 ? 1.f : 0.f) * std::exp(-h * (0.16f - 0.13f * x)) * (0.3f + x); p = hashed(n, 3) * 0.5f; break;
                    case 4: a = (n & 1 ? 1.f - x * 0.95f * (n > 1) : x) / h; break;
                    case 5: a = std::fabs(std::cos(kPi * h * (0.04f + 0.21f * x))) / std::pow(h, 0.8f); break;
                    case 6: a = (n == 1 ? 0.8f : 0.f) + peak(h, 5.f + 40.f * x, 1.1f) + 0.6f * peak(h, 11.f + 73.f * x, 1.3f) + 0.35f * peak(h, 23.f + 111.f * x, 1.5f); break;
                    case 7: a = peak(h, 1.f + 60.f * x * x, 1.f + 9.f * x) + 0.2f / h; break;
                    case 8: a = (0.5f + 0.5f * std::sin(h * (0.7f + 2.3f * x) + 5.f * x)) / std::pow(h, 0.65f); p = 0.5f * std::sin(h * 1.7f * x) / kPi; break;
                    case 9: {  // drawbars pulled out one after another
                        static constexpr int bar[8] = {1, 2, 3, 4, 6, 8, 10, 16};
                        for (int k = 0; k < 8; ++k) if (n == bar[k]) a = std::clamp(8.f * x - static_cast<float>(k) + 1.f, 0.f, 1.f) * (1.f - 0.07f * static_cast<float>(k));
                        break;
                    }
                    case 10: break;  // built in time below
                    default: a = (0.5f + 0.5f * hashed(n * 31 + f, 99)) / std::pow(h, 1.1f - 0.8f * x); p = 0.5f * hashed(n * 17, 41);
                }
                amp[static_cast<std::size_t>(n)] = a, ph[static_cast<std::size_t>(n)] = p;
            }
            if (t == 10) {  // sine folded progressively harder
                for (int i = 0; i < kSize; ++i) re[static_cast<std::size_t>(i)] = std::sin((1.f + 9.f * x) * std::sin(2.f * kPi * static_cast<float>(i) / kSize)), im[static_cast<std::size_t>(i)] = 0.f;
                fft(re.data(), im.data(), kSize, false);
                for (std::size_t n = 1; n <= 512; ++n) amp[n] = std::hypot(re[n], im[n]) / kSize, ph[n] = std::atan2(im[n], re[n]) / (2.f * kPi) + 0.25f;
            }
            float scale = 0.f;
            for (int l = 0; l < kLevels; ++l) {
                std::fill(re.begin(), re.end(), 0.f), std::fill(im.begin(), im.end(), 0.f);
                for (std::size_t n = 1; n <= static_cast<std::size_t>(512 >> l); ++n) {
                    const float w = 2.f * kPi * (ph[n] - 0.25f);  // phase 0 is a sine
                    re[n] = amp[n] * std::cos(w), im[n] = amp[n] * std::sin(w);
                }
                fft(re.data(), im.data(), kSize, true);
                if (l == 0) {  // equal loudness: match RMS, within a peak limit
                    float sum = 0.f, top = 0.f;
                    for (const float v : re) sum += v * v, top = std::max(top, std::fabs(v));
                    scale = std::min(0.5f / std::sqrt(sum / kSize + 1e-12f), 1.25f / (top + 1e-9f));
                }
                auto* d = const_cast<float*>(at(t, f, l));
                for (int i = 0; i < kSize; ++i) d[i] = re[static_cast<std::size_t>(i)] * scale;
                d[kSize] = d[0];
            }
        }
}

}  // namespace vektur::dsp
