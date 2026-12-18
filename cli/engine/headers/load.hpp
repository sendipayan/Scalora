#pragma once

#include "http_client.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <mutex>

namespace Load
{
    using Clock = std::chrono::steady_clock;

    struct Config
    {
        UrlParts url;
        std::string request;
        bool head = false;
        int timeout_ms = 10000;
        int think_ms = 0;
    };

    struct Sample
    {
        Clock::time_point end;
        int status = 0; // 0 means transport failure
        std::uint64_t latency_us = 0;
    };

    class Generator
    {
    public:
        explicit Generator(Config config) : config_(std::move(config)) {}
        Generator(const Generator &) = delete;
        Generator &operator=(const Generator &) = delete;

        ~Generator() { stop(); }

        void set_users(int users)
        {
            while (static_cast<int>(workers_.size()) < users)
            {
                const unsigned index = static_cast<unsigned>(workers_.size());
                workers_.emplace_back([this, index](std::stop_token token)
                {
                    run_user(token, index);
                });
            }
        }

        void drain(std::vector<Sample> &out)
        {
            std::lock_guard lock(samples_mutex_);
            out.insert(out.end(), std::make_move_iterator(samples_.begin()),
                       std::make_move_iterator(samples_.end()));
            samples_.clear();
        }

        void pause()
        {
            std::lock_guard lock(request_gate_mutex_);
            paused_ = true;
        }

        void resume()
        {
            {
                std::lock_guard lock(request_gate_mutex_);
                paused_ = false;
            }
            request_gate_cv_.notify_all();
        }

        std::size_t in_flight() const
        {
            std::lock_guard lock(request_gate_mutex_);
            return in_flight_;
        }

        void stop()
        {
            for (auto &worker : workers_)
                worker.request_stop();
            request_gate_cv_.notify_all();
            workers_.clear(); // jthread destructors join before returning
        }

    private:
        static bool wait_for(std::stop_token token, std::chrono::milliseconds duration)
        {
            constexpr auto kPoll = std::chrono::milliseconds(25);
            while (!token.stop_requested() && duration.count() > 0)
            {
                const auto part = std::min(duration, kPoll);
                std::this_thread::sleep_for(part);
                duration -= part;
            }
            return !token.stop_requested();
        }

        bool begin_request(std::stop_token token)
        {
            std::unique_lock lock(request_gate_mutex_);
            while (paused_ && !token.stop_requested())
                request_gate_cv_.wait_for(lock, std::chrono::milliseconds(25));
            if (token.stop_requested())
                return false;
            ++in_flight_;
            return true;
        }

        void finish_request()
        {
            {
                std::lock_guard lock(request_gate_mutex_);
                if (in_flight_ > 0)
                    --in_flight_;
            }
            request_gate_cv_.notify_all();
        }

        void publish(int status, std::uint64_t latency_us)
        {
            std::lock_guard lock(samples_mutex_);
            // Timestamp while holding the queue lock: a drained sample cannot
            // have an end time earlier than the drain that missed it.
            samples_.push_back({Clock::now(), status, latency_us});
        }

        void run_user(std::stop_token token, unsigned index)
        {
            std::seed_seq seed{std::random_device{}(), index,
                               static_cast<unsigned>(Clock::now().time_since_epoch().count())};
            std::mt19937 random(seed);
            if (config_.think_ms > 0)
            {
                const auto first_max = static_cast<long long>(config_.think_ms);
                std::uniform_int_distribution<long long> first_delay(0, first_max);
                if (!wait_for(token, std::chrono::milliseconds(first_delay(random))))
                    return;
            }

            HttpClient client(config_.url.host, config_.url.port, config_.timeout_ms);
            while (!token.stop_requested())
            {
                if (!begin_request(token))
                    break;
                const auto started = Clock::now();
                const HttpResult result = client.send_with_timeout(
                    config_.request, config_.head, config_.timeout_ms);
                const auto ended = Clock::now();
                const auto latency = std::chrono::duration_cast<std::chrono::microseconds>(ended - started);
                publish(result.ok ? result.status : 0,
                        static_cast<std::uint64_t>(std::max<std::int64_t>(0, latency.count())));
                finish_request();

                if (config_.think_ms > 0)
                {
                    const auto half = static_cast<long long>(config_.think_ms) / 2;
                    const auto one_and_half = static_cast<long long>(config_.think_ms) * 3 / 2;
                    std::uniform_int_distribution<long long> pause(half, std::max(half, one_and_half));
                    if (!wait_for(token, std::chrono::milliseconds(pause(random))))
                        break;
                }
            }
        }

        Config config_;
        std::vector<std::jthread> workers_;
        std::mutex samples_mutex_;
        std::vector<Sample> samples_;
        mutable std::mutex request_gate_mutex_;
        std::condition_variable request_gate_cv_;
        bool paused_ = true;
        std::size_t in_flight_ = 0;
    };
}
