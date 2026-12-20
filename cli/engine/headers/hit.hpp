#pragma once

#include "histogram.hpp"
#include "request_spec.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Hit
{
    struct HitRoute
    {
        std::string label;
        std::string wire_request;
        bool head = false;
        std::vector<int> expected_status;
        double weight = 1.0;
    };

    struct RouteResult
    {
        std::string label;
        double weight_pct = 0.0;
        std::uint64_t ok = 0;
        std::uint64_t errors = 0;
        std::uint64_t transport_errors = 0;
        std::uint64_t unexpected_status = 0;
        std::uint64_t late_requests = 0;
        std::uint64_t bytes = 0;
        std::map<int, std::uint64_t> status;
        LatencyHistogram latency;
        std::string first_error;
    };

    struct HitProgress
    {
        std::uint64_t total = 0;
        std::uint64_t sent = 0;
        std::uint64_t failed = 0;
        std::uint64_t completed = 0;
        std::uint64_t total_latency_us = 0;
        std::uint64_t bytes = 0;
    };

    struct HitOptions : Request::RequestSpec
    {
        std::string url;
        int requests = 0;
        int concurrency = 1;
        bool json = false;
        int warmup = 0;
        std::vector<HitRoute> routes;
        double step_time_s = 0.0;
        double settle_s = 0.0;
        int think_ms = 0;
        bool quiet = false;
        const std::atomic<bool> *stop = nullptr;
        std::function<void(std::string_view)> on_status;
        std::function<void(const HitProgress &)> on_progress;
        std::function<void()> on_measure_start;
        std::function<void()> on_window_end;
    };

    struct HitResult
    {
        std::vector<RouteResult> routes;
        int workers = 0;
        std::chrono::steady_clock::time_point measure_start{};
        std::chrono::steady_clock::time_point measure_end{};
        std::string method;
        std::string body_label;
        bool interrupted = false;
        std::uint64_t completed = 0;
        double seconds = 0.0;
        LatencyHistogram latency;
        std::map<int, std::uint64_t> status;
        std::uint64_t failed = 0;
        std::uint64_t transport_errors = 0;
        std::uint64_t non_2xx = 0;
        std::uint64_t late_requests = 0;
        bool deadline_missed = false;
        std::string first_error;
        std::uint64_t bytes = 0;
        std::string error;
    };

    HitResult execute_hit(const HitOptions &options);
    int run_hit(const HitOptions &options);
    int hit_command(int argc, char **argv);
}
