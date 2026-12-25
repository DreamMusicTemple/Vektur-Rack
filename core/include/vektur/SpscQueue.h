// Wait-free single-producer single-consumer queue. Capacity must be a power of two.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>

namespace vektur {

template <typename T, std::size_t N>
class SpscQueue {
    static_assert((N & (N - 1)) == 0);

public:
    bool push(const T& v) {
        const auto w = w_.load(std::memory_order_relaxed);
        if (w - r_.load(std::memory_order_acquire) == N) return false;
        d_[w & (N - 1)] = v;
        w_.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v) {
        const auto r = r_.load(std::memory_order_relaxed);
        if (r == w_.load(std::memory_order_acquire)) return false;
        v = d_[r & (N - 1)];
        r_.store(r + 1, std::memory_order_release);
        return true;
    }

private:
    alignas(64) std::atomic<std::size_t> w_{0};
    alignas(64) std::atomic<std::size_t> r_{0};
    std::array<T, N> d_{};
};

}  // namespace vektur
