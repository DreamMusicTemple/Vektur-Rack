#include "vektur/Sample.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace vektur {
namespace {

std::vector<float> halve(const std::vector<float>& x) {  // 31-tap half-band low-pass, then every second sample
    static const auto h = [] {
        std::vector<float> t(31);
        double sum = 0;
        for (int i = 0; i < 31; ++i) {
            const double n = i - 15, w = 0.42 + 0.5 * std::cos(M_PI * n / 16) + 0.08 * std::cos(2 * M_PI * n / 16);
            const double s = n == 0 ? 0.46 : std::sin(0.46 * M_PI * n) / (M_PI * n);
            t[static_cast<std::size_t>(i)] = static_cast<float>(s * w), sum += s * w;
        }
        for (auto& v : t) v = static_cast<float>(v / sum);
        return t;
    }();
    const auto n = static_cast<std::ptrdiff_t>(x.size());
    std::vector<float> y(static_cast<std::size_t>((n + 1) / 2));
    for (std::size_t i = 0; i < y.size(); ++i) {
        float s = 0.f;
        for (int k = 0; k < 31; ++k) {
            const auto at = static_cast<std::ptrdiff_t>(2 * i) + k - 15;
            if (at >= 0 && at < n) s += h[static_cast<std::size_t>(k)] * x[static_cast<std::size_t>(at)];
        }
        y[i] = s;
    }
    return y;
}

std::vector<int> findSlices(const std::vector<float>& l, const std::vector<float>& r, double rate) {
    // A hit is a sudden rise in high-passed energy against the recent average.
    const int hop = 64, n = static_cast<int>(l.size()) / hop;
    std::vector<float> e(static_cast<std::size_t>(n));
    float last = 0.f, top = 0.f;
    for (int i = 0; i < n; ++i) {
        float s = 0.f;
        for (int k = 0; k < hop; ++k) {
            const float x = l[static_cast<std::size_t>(i * hop + k)] + r[static_cast<std::size_t>(i * hop + k)], d = x - 0.9f * last;
            last = x, s += d * d;
        }
        e[static_cast<std::size_t>(i)] = std::sqrt(s / hop), top = std::max(top, e[static_cast<std::size_t>(i)]);
    }
    const auto onset = [&](int i) {  // step back from the detected block to the first sample of the hit
        const int a = std::max(0, (i - 1) * hop), b = std::min(static_cast<int>(l.size()), (i + 1) * hop + hop);
        const auto size = [&](int k) { const float x = l[static_cast<std::size_t>(k)] + r[static_cast<std::size_t>(k)], y = k ? l[static_cast<std::size_t>(k - 1)] + r[static_cast<std::size_t>(k - 1)] : 0.f; return std::fabs(x - 0.9f * y); };
        float high = 0.f;
        for (int k = a; k < b; ++k) high = std::max(high, size(k));
        for (int k = a; k < b; ++k) if (size(k) > 0.25f * high) return std::max(0, k - 4);
        return a;
    };
    std::vector<int> out{0};
    const int gap = static_cast<int>(0.045 * rate / hop);
    for (int i = 2; i < n; ++i) {
        float before = 0.f;
        const int m = std::min(i, 12);
        for (int k = 1; k <= m; ++k) before += e[static_cast<std::size_t>(i - k)];
        before /= static_cast<float>(m);
        const float now = e[static_cast<std::size_t>(i)];
        if (now > 0.06f * top && now > 2.2f * before && i - out.back() / hop > gap && out.size() < 64) out.push_back(onset(i));
    }
    if (out.size() > 1 && out[1] < gap * hop) out.erase(out.begin() + 1);
    return out;
}

template <typename T>
T get(const std::uint8_t* p) { T v; std::memcpy(&v, p, sizeof v); return v; }

}  // namespace

std::shared_ptr<const Sample> Sample::create(std::string name, double rate, std::vector<float> l, std::vector<float> r) {
    if (l.empty() || rate < 1000.0) return nullptr;
    if (r.size() != l.size()) r = l;
    for (auto* v : {&l, &r}) for (auto& x : *v) if (!std::isfinite(x)) x = 0.f;
    auto s = std::make_shared<Sample>();
    s->name = std::move(name), s->rate = rate, s->frames = static_cast<int>(l.size());
    s->slices = findSlices(l, r, rate);
    s->level[0][0] = std::move(l), s->level[0][1] = std::move(r);
    for (int k = 1; k < kLevels; ++k) for (int c = 0; c < 2; ++c) s->level[k][c] = halve(s->level[k - 1][c]);
    return s;
}

std::shared_ptr<const Sample> Sample::parseWav(const std::uint8_t* b, std::size_t size, const std::string& name, std::string* error) {
    const auto fail = [&](const char* m) { if (error) *error = m; return nullptr; };
    if (size < 12 || std::memcmp(b, "RIFF", 4) || std::memcmp(b + 8, "WAVE", 4)) return fail("Not a WAV file");
    int format = 0, channels = 0, bits = 0;
    double rate = 0;
    for (std::size_t at = 12; at + 8 <= size;) {
        const std::size_t len = get<std::uint32_t>(b + at + 4), body = at + 8, left = std::min(len, size - body);
        if (!std::memcmp(b + at, "fmt ", 4) && left >= 16) {
            format = get<std::uint16_t>(b + body), channels = get<std::uint16_t>(b + body + 2);
            rate = get<std::uint32_t>(b + body + 4), bits = get<std::uint16_t>(b + body + 14);
            if (format == 0xFFFE && left >= 26) format = get<std::uint16_t>(b + body + 24);
        } else if (!std::memcmp(b + at, "data", 4)) {
            const bool known = (format == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (format == 3 && bits == 32);
            if (!known || channels < 1 || channels > 32) return fail("This WAV encoding is not supported");
            const std::size_t bytes = static_cast<std::size_t>(bits / 8), stride = bytes * static_cast<std::size_t>(channels), n = left / stride;
            if (!n) return fail("The file has no audio");
            std::vector<float> ch[2];
            for (int c = 0; c < 2; ++c) {
                ch[c].resize(n);
                const auto* p = b + body + static_cast<std::size_t>(std::min(c, channels - 1)) * bytes;
                for (std::size_t i = 0; i < n; ++i, p += stride)
                    ch[c][i] = format == 3 ? get<float>(p) : bits == 8 ? static_cast<float>(p[0] - 128) / 128.f : bits == 16 ? static_cast<float>(get<std::int16_t>(p)) / 32768.f
                             : bits == 24 ? static_cast<float>(static_cast<std::int32_t>(static_cast<std::uint32_t>(p[0]) << 8 | static_cast<std::uint32_t>(p[1]) << 16 | static_cast<std::uint32_t>(p[2]) << 24)) / 2147483648.f
                                          : static_cast<float>(get<std::int32_t>(p)) / 2147483648.f;
            }
            auto s = create(name, rate, std::move(ch[0]), std::move(ch[1]));
            return s ? s : fail("The file has no usable audio");
        }
        at = body + len + (len & 1);
    }
    return fail("The file has no audio");
}

std::shared_ptr<const Sample> Sample::readWav(const std::string& path, std::string* error) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { if (error) *error = "Cannot open the file"; return nullptr; }
    std::vector<std::uint8_t> b;
    std::uint8_t chunk[65536];
    for (std::size_t n; (n = std::fread(chunk, 1, sizeof chunk, f)) > 0;) b.insert(b.end(), chunk, chunk + n);
    std::fclose(f);
    const auto slash = path.find_last_of('/');
    auto name = slash == std::string::npos ? path : path.substr(slash + 1);
    if (name.size() > 4 && (name.substr(name.size() - 4) == ".wav" || name.substr(name.size() - 4) == ".WAV")) name.resize(name.size() - 4);
    return parseWav(b.data(), b.size(), name, error);
}

std::vector<std::uint8_t> Sample::toWav() const {
    const auto bytes = static_cast<std::uint32_t>(frames) * 8u;
    std::vector<std::uint8_t> o(44 + bytes);
    const auto put = [&](std::size_t at, auto v) { std::memcpy(o.data() + at, &v, sizeof v); };
    std::memcpy(o.data(), "RIFF....WAVEfmt ", 16);
    put(4, 36u + bytes), put(16, 16u), put(20, std::uint16_t{3}), put(22, std::uint16_t{2}), put(24, static_cast<std::uint32_t>(rate));
    put(28, static_cast<std::uint32_t>(rate) * 8u), put(32, std::uint16_t{8}), put(34, std::uint16_t{32});
    std::memcpy(o.data() + 36, "data", 4), put(40, bytes);
    for (int i = 0; i < frames; ++i)
        for (int c = 0; c < 2; ++c) put(44 + 8 * static_cast<std::size_t>(i) + 4 * static_cast<std::size_t>(c), level[0][c][static_cast<std::size_t>(i)]);
    return o;
}

}  // namespace vektur
