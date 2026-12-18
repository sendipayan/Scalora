#pragma once

#include "window.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class ResourceTrack
{
public:
    using Clock = std::chrono::steady_clock;

    struct Summary
    {
        double cores = 0.0;
        long rss_kb_max = 0;
    };

    explicit ResourceTrack(int port, int interval_ms = 1000)
        : sampler_(std::make_unique<WindowSampler>(port, std::max(1, interval_ms))),
          interval_ms_(std::max(1, interval_ms))
    {
    }

    ResourceTrack(const ResourceTrack &) = delete;
    ResourceTrack &operator=(const ResourceTrack &) = delete;
    ~ResourceTrack() { stop(); }

    bool start(std::string &error)
    {
        if (!sampler_->prime(error))
            return false;
        t0_ = sampler_->t0();
        worker_ = std::jthread([this] { collect(); });
        return true;
    }

    void stop()
    {
        stop_.store(true, std::memory_order_relaxed);
        if (worker_.joinable())
        {
            worker_.request_stop();
            worker_.join();
        }
    }

    bool target_gone() const { return target_gone_.load(std::memory_order_relaxed); }
    Clock::time_point t0() const { return t0_; }

    Summary summarize(Clock::time_point from, Clock::time_point to) const
    {
        Summary result;
        double cpu_seconds = 0.0;
        double window_seconds = 0.0;
        std::lock_guard lock(windows_mutex_);
        for (const TimedWindow &sample : windows_)
        {
            if (sample.start < from || sample.end > to)
                continue;
            result.rss_kb_max = std::max(result.rss_kb_max, sample.window.rss_kb.max);
            if (sample.window.restarted)
                continue;
            cpu_seconds += sample.window.cpu_seconds;
            window_seconds += std::chrono::duration<double>(sample.end - sample.start).count();
        }
        if (window_seconds > 0.0)
            result.cores = cpu_seconds / window_seconds;
        return result;
    }

private:
    struct TimedWindow
    {
        Clock::time_point start;
        Clock::time_point end;
        Window window;
    };

    void collect()
    {
        while (!stop_.load(std::memory_order_relaxed))
        {
            WindowResult result = sampler_->run_window(interval_ms_, stop_);
            if (result.status == WindowStatus::Stopped)
                break;
            if (result.status == WindowStatus::TargetGone)
            {
                target_gone_.store(true, std::memory_order_relaxed);
                break;
            }

            const auto offset = std::chrono::duration_cast<Clock::duration>(
                std::chrono::duration<double>(result.w.start_s));
            const auto length = std::chrono::duration_cast<Clock::duration>(
                std::chrono::duration<double, std::milli>(result.w.len_ms));
            TimedWindow timed{t0_ + offset, t0_ + offset + length, std::move(result.w)};
            std::lock_guard lock(windows_mutex_);
            windows_.push_back(std::move(timed));
        }
    }

    std::unique_ptr<WindowSampler> sampler_;
    int interval_ms_;
    Clock::time_point t0_{};
    std::atomic<bool> stop_{false};
    std::atomic<bool> target_gone_{false};
    std::jthread worker_;
    mutable std::mutex windows_mutex_;
    std::vector<TimedWindow> windows_;
};
