#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

namespace Hit
{
    class MixScheduler
    {
    public:
        explicit MixScheduler(const std::vector<double> &weights)
        {
            double sum = 0.0;
            for (double weight : weights)
                sum += weight;
            if (sum <= 0.0)
                return;

            for (double weight : weights)
                share_.push_back(weight / sum);
            issued_.assign(share_.size(), 0);
        }

        int next()
        {
            std::lock_guard lock(mutex_);
            if (share_.empty())
                return 0;

            ++n_;
            int best = 0;
            double best_gap = -1e300;
            for (std::size_t i = 0; i < share_.size(); ++i)
            {
                const double gap = share_[i] * static_cast<double>(n_) -
                                   static_cast<double>(issued_[i]);
                if (gap > best_gap)
                {
                    best_gap = gap;
                    best = static_cast<int>(i);
                }
            }
            ++issued_[static_cast<std::size_t>(best)];
            return best;
        }

    private:
        std::mutex mutex_;
        std::vector<double> share_;
        std::vector<std::uint64_t> issued_;
        std::uint64_t n_ = 0;
    };
}
