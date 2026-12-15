#pragma once
// Fixed-memory latency histogram (values in microseconds).
// Log-linear buckets: exact below 64 us, then 32 buckets per power of two
// (about 3% worst-case error). Memory never grows, however long the run is.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

class LatencyHistogram {
public:
    LatencyHistogram() : counts_(kBuckets, 0) {}

    void record(uint64_t us) {
        us = std::min<uint64_t>(us, kMaxUs);
        ++counts_[index(us)];
        ++total_;
        sum_ += us;
        max_ = std::max(max_, us);
        min_ = std::min(min_, us);
    }

    void merge(const LatencyHistogram& o) {
        for (int i = 0; i < kBuckets; ++i) counts_[i] += o.counts_[i];
        total_ += o.total_;
        sum_ += o.sum_;
        max_ = std::max(max_, o.max_);
        min_ = std::min(min_, o.min_);
    }

    uint64_t count() const { return total_; }
    double   mean_us() const { return total_ ? double(sum_) / double(total_) : 0.0; }
    uint64_t min_us() const { return total_ ? min_ : 0; }
    uint64_t max_us() const { return max_; }

    uint64_t percentile_us(double p) const {
        if (!total_) return 0;
        auto target = static_cast<uint64_t>(std::ceil(p / 100.0 * double(total_)));
        target = std::clamp<uint64_t>(target, 1, total_);
        uint64_t cum = 0;
        for (int i = 0; i < kBuckets; ++i) {
            cum += counts_[i];
            if (cum >= target) return std::min(value_of(i), max_);
        }
        return max_;
    }

private:
    static constexpr int      kBuckets = 1024;
    static constexpr uint64_t kMaxUs = (1ULL << 36) - 1;   // about 19 hours

    static int index(uint64_t v) {
        if (v < 64) return static_cast<int>(v);
        int e = 0;
        for (uint64_t t = v; t >>= 1;) ++e;                 // floor(log2(v))
        int sub = static_cast<int>(v >> (e - 5)) - 32;      // 0..31
        return 64 + (e - 6) * 32 + sub;
    }
    static uint64_t value_of(int idx) {                      // bucket midpoint
        if (idx < 64) return static_cast<uint64_t>(idx);
        int k = idx - 64, e = 6 + k / 32, sub = k % 32;
        uint64_t lo = static_cast<uint64_t>(32 + sub) << (e - 5);
        return lo + (1ULL << (e - 5)) / 2;
    }

    std::vector<uint64_t> counts_;
    uint64_t total_ = 0, sum_ = 0, max_ = 0, min_ = UINT64_MAX;
};
