// Immutable audio held in memory, and the hand-over that lets the control thread
// replace it while the audio thread is playing.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "vektur/SpscQueue.h"

namespace vektur {

class Sample {
public:
    static constexpr int kLevels = 3;  // full rate, half, quarter: used when pitching up
    // Control thread. Stereo or mono, any length; builds the lower levels and finds the slices.
    static std::shared_ptr<const Sample> create(std::string name, double rate, std::vector<float> left, std::vector<float> right);
    static std::shared_ptr<const Sample> readWav(const std::string& path, std::string* error = nullptr);
    static std::shared_ptr<const Sample> parseWav(const std::uint8_t* bytes, std::size_t size, const std::string& name, std::string* error = nullptr);
    std::vector<std::uint8_t> toWav() const;  // 32-bit float

    std::string name;
    double rate = 48000.0;
    int frames = 0;
    std::vector<float> level[kLevels][2];
    std::vector<int> slices;  // start frames; the first is 0

    // Four-point interpolation. step chooses the level that avoids aliasing.
    float read(int ch, double pos, double step) const {
        const int l = step > 2.8 ? 2 : step > 1.4 ? 1 : 0;
        const auto& d = level[l][ch];
        pos /= 1 << l;
        const auto i = static_cast<std::ptrdiff_t>(pos);
        const auto n = static_cast<std::ptrdiff_t>(d.size());
        if (pos < 0.0 || i >= n) return 0.f;
        const float f = static_cast<float>(pos - static_cast<double>(i));
        const auto at = [&](std::ptrdiff_t k) { return k < 0 || k >= n ? 0.f : d[static_cast<std::size_t>(k)]; };
        const float a = at(i - 1), b = at(i), c = at(i + 1), e = at(i + 2);
        const float c1 = 0.5f * (c - a), c2 = a - 2.5f * b + 2.f * c - 0.5f * e, c3 = 0.5f * (e - a) + 1.5f * (b - c);
        return ((c3 * f + c2) * f + c1) * f + b;
    }

    mutable std::atomic<int> users{0};
};

// Counts one user on the audio thread.
class SampleRef {
public:
    SampleRef() = default;
    SampleRef(const SampleRef& o) { set(o.p_); }
    SampleRef& operator=(const SampleRef& o) { set(o.p_); return *this; }
    ~SampleRef() { set(nullptr); }
    void set(const Sample* p) {
        if (p) p->users.fetch_add(1, std::memory_order_relaxed);
        if (p_) p_->users.fetch_sub(1, std::memory_order_release);
        p_ = p;
    }
    const Sample* get() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    const Sample* operator->() const { return p_; }

private:
    const Sample* p_ = nullptr;
};

class SampleSlot {
public:
    void set(std::shared_ptr<const Sample> s) {  // control thread
        for (std::size_t k = 0; k + 1 < kept_.size();) {  // free what the audio thread has let go
            if (kept_[k].first <= taken_.load(std::memory_order_acquire) && (!kept_[k].second || kept_[k].second->users.load(std::memory_order_acquire) == 0))
                kept_.erase(kept_.begin() + static_cast<std::ptrdiff_t>(k));
            else ++k;
        }
        if (!queue_.push(s.get())) return;  // sixteen changes inside one audio block: ignore the extra
        kept_.push_back({++sent_, std::move(s)});
    }
    const Sample* poll() {  // audio thread
        const Sample* p = nullptr;
        while (queue_.pop(p)) current_.set(p), taken_.store(++count_, std::memory_order_release);
        return current_.get();
    }
    std::size_t retained() const { return kept_.size(); }

private:
    SpscQueue<const Sample*, 16> queue_;
    std::vector<std::pair<std::uint64_t, std::shared_ptr<const Sample>>> kept_;
    std::uint64_t sent_ = 0, count_ = 0;
    std::atomic<std::uint64_t> taken_{0};
    SampleRef current_;  // declared last: released before the samples it points to
};

}  // namespace vektur
