#include "../../headers/hit.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/exit.hpp"
#include "../../headers/http_client.hpp"
#include "../../headers/mix_scheduler.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <future>
#include <latch>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace Hit
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        constexpr int kMaxConcurrency = 2000;

        struct RouteWorkerStats
        {
            LatencyHistogram latency;
            std::uint64_t success = 0;
            std::uint64_t errors = 0;
            std::uint64_t transport_errors = 0;
            std::uint64_t non_2xx = 0;
            std::uint64_t late_requests = 0;
            std::uint64_t bytes = 0;
            std::map<int, std::uint64_t> status;
            std::string first_error;
        };

        struct alignas(64) WorkerStats
        {
            std::vector<RouteWorkerStats> routes;
        };

        HitProgress progress_snapshot(
            std::uint64_t total,
            const std::atomic<std::uint64_t> &sent,
            const std::atomic<std::uint64_t> &failed,
            const std::atomic<std::uint64_t> &completed,
            const std::atomic<std::uint64_t> &total_latency_us,
            const std::atomic<std::uint64_t> &bytes)
        {
            return {total,
                    sent.load(std::memory_order_relaxed),
                    failed.load(std::memory_order_relaxed),
                    completed.load(std::memory_order_acquire),
                    total_latency_us.load(std::memory_order_relaxed),
                    bytes.load(std::memory_order_relaxed)};
        }

        bool wait_interruptibly(Clock::duration duration, Clock::time_point deadline,
                                const std::function<bool()> &stopped)
        {
            const auto end = Clock::now() + duration;
            constexpr auto max_slice = std::chrono::milliseconds(50);
            while (!stopped())
            {
                const auto now = Clock::now();
                if (now >= end || now >= deadline)
                    return true;
                const auto remaining = std::min(end, deadline) - now;
                std::this_thread::sleep_for(std::min(
                    std::chrono::duration_cast<Clock::duration>(max_slice), remaining));
            }
            return false;
        }
    }

    HitResult execute_hit(const HitOptions &options)
    {
        HitResult result;
        if (options.method == Request::HttpMethod::Connect)
        {
            result.error = "CONNECT opens a proxy tunnel and cannot be used for load testing";
            return result;
        }
        if (options.concurrency > kMaxConcurrency)
        {
            result.error = "-c cannot be greater than " + std::to_string(kMaxConcurrency);
            return result;
        }
        if (!std::isfinite(options.step_time_s) || !std::isfinite(options.settle_s) ||
            options.step_time_s < 0.0 || options.settle_s < 0.0 || options.think_ms < 0 ||
            (options.step_time_s > 0.0 && options.settle_s >= options.step_time_s))
        {
            result.error = "invalid timed-run options";
            return result;
        }

        UrlParts url;
        std::string error;
        if (!parse_url(options.url, url, error))
        {
            result.error = error;
            return result;
        }

        result.method = Request::http_method_name(options.method);
        std::vector<HitRoute> routes = options.routes;
        if (routes.empty())
        {
            std::vector<std::string> headers = options.headers;
            if (!options.body.empty() && !Request::has_header_named(headers, "content-type"))
                headers.push_back("Content-Type: " + Request::guess_content_type(options.body));
            HitRoute route;
            route.label = result.method + " " + url.path;
            route.wire_request = build_request(result.method, url, headers, options.body);
            route.head = options.method == Request::HttpMethod::Head;
            routes.push_back(std::move(route));
        }

        std::vector<double> weights;
        weights.reserve(routes.size());
        double weight_sum = 0.0;
        for (const HitRoute &route : routes)
        {
            if (!std::isfinite(route.weight) || route.weight <= 0.0)
            {
                result.error = "route weights must be finite and greater than zero";
                return result;
            }
            weights.push_back(route.weight);
            weight_sum += route.weight;
        }
        if (routes.empty() || !std::isfinite(weight_sum) || weight_sum <= 0.0)
        {
            result.error = "at least one route with positive traffic is required";
            return result;
        }
        MixScheduler scheduler(weights);
        result.routes.reserve(routes.size());
        for (const HitRoute &route : routes)
        {
            RouteResult route_result;
            route_result.label = route.label;
            route_result.weight_pct = route.weight / weight_sum * 100.0;
            result.routes.push_back(std::move(route_result));
        }

        {
            HttpClient probe(url.host, url.port, options.timeout_ms);
            if (!probe.connect(error))
            {
                result.error = "cannot connect to " + url.host + ":" + url.port + " (" + error + ")";
                return result;
            }
        }

        const int workers = options.concurrency;
        result.workers = workers;
        const std::uint64_t warmup_total = static_cast<std::uint64_t>(options.warmup);
        const std::uint64_t total = static_cast<std::uint64_t>(options.requests);
        const bool time_based = options.step_time_s > 0.0;
        std::atomic<bool> internal_stop{false};

        auto stopped = [&]
        {
            return internal_stop.load(std::memory_order_relaxed) ||
                   (options.stop != nullptr && options.stop->load(std::memory_order_relaxed));
        };

        std::vector<WorkerStats> stats(static_cast<std::size_t>(workers));
        for (WorkerStats &worker_stats : stats)
            worker_stats.routes.resize(routes.size());
        std::atomic<std::uint64_t> next_request{0};
        std::atomic<std::uint64_t> next_warmup{0};
        std::atomic<std::uint64_t> sent_requests{0};
        std::atomic<std::uint64_t> completed_requests{0};
        std::atomic<std::uint64_t> failed_requests{0};
        std::atomic<std::uint64_t> total_latency_us{0};
        std::atomic<std::uint64_t> received_bytes{0};
        std::atomic<bool> progress_done{false};
        Clock::time_point t0{};
        Clock::time_point measure_start{};
        Clock::time_point deadline = Clock::time_point::max();
        std::latch ready(workers);
        std::latch warmup_done(workers);
        std::promise<void> go_signal;
        auto go = go_signal.get_future().share();
        std::promise<void> measurement_signal;
        auto measurement_go = measurement_signal.get_future().share();

        std::vector<std::jthread> threads;
        threads.reserve(static_cast<std::size_t>(workers));
        for (int worker_index = 0; worker_index < workers; ++worker_index)
        {
            threads.emplace_back([&, worker_index]
            {
                WorkerStats &worker_stats = stats[static_cast<std::size_t>(worker_index)];
                std::seed_seq seed{std::random_device{}(), static_cast<unsigned>(worker_index),
                    static_cast<unsigned>(Clock::now().time_since_epoch().count())};
                std::mt19937 random(seed);
                HttpClient client(url.host, url.port, options.timeout_ms);
                std::string connect_error;
                client.connect(connect_error);
                ready.count_down();
                go.wait();

                while (!stopped())
                {
                    const std::uint64_t index = next_warmup.fetch_add(1);
                    if (index >= warmup_total)
                        break;
                    const HitRoute &route = routes[static_cast<std::size_t>(scheduler.next())];
                    client.send(route.wire_request, route.head);
                }
                warmup_done.count_down();
                measurement_go.wait();

                if (time_based && Clock::now() < measure_start &&
                    !wait_interruptibly(measure_start - Clock::now(), deadline, stopped))
                    return;
                if (time_based && Clock::now() >= deadline)
                    return;

                if (options.think_ms > 0)
                {
                    std::uniform_int_distribution<long long> first_delay(0, options.think_ms);
                    wait_interruptibly(std::chrono::milliseconds(first_delay(random)),
                        deadline, stopped);
                }

                while (!stopped())
                {
                    if (time_based && Clock::now() >= deadline)
                        break;
                    if (!time_based && next_request.fetch_add(1) >= total)
                        break;
                    const std::size_t route_index = static_cast<std::size_t>(scheduler.next());
                    const HitRoute &route = routes[route_index];
                    RouteWorkerStats &route_stats = worker_stats.routes[route_index];
                    const auto begin = Clock::now();
                    if (time_based && begin >= deadline)
                        break;
                    const bool recorded = !time_based ||
                        (begin >= measure_start && begin < deadline);
                    if (recorded)
                        sent_requests.fetch_add(1, std::memory_order_relaxed);
                    const HttpResult response = time_based
                        ? client.send_with_timeout(route.wire_request, route.head,
                                                   options.timeout_ms, stopped)
                        : client.send(route.wire_request, route.head);
                    const auto done = Clock::now();
                    const auto elapsed_us = static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(done - begin).count());
                    const bool late = recorded && time_based && done > deadline;

                    if (recorded)
                    {
                        if (late)
                            ++route_stats.late_requests;

                        if (!response.ok)
                        {
                            ++route_stats.transport_errors;
                            ++route_stats.errors;
                            failed_requests.fetch_add(1, std::memory_order_relaxed);
                            if (route_stats.first_error.empty())
                                route_stats.first_error = response.error;
                        }
                        else
                        {
                            route_stats.bytes += response.bytes;
                            received_bytes.fetch_add(response.bytes, std::memory_order_relaxed);
                            ++route_stats.status[response.status];
                            const bool expected = route.expected_status.empty()
                                ? response.status >= 200 && response.status < 300
                                : std::find(route.expected_status.begin(), route.expected_status.end(),
                                            response.status) != route.expected_status.end();
                            if (!expected)
                            {
                                ++route_stats.non_2xx;
                                ++route_stats.errors;
                                failed_requests.fetch_add(1, std::memory_order_relaxed);
                            }
                            else if (late)
                            {
                                ++route_stats.errors;
                                failed_requests.fetch_add(1, std::memory_order_relaxed);
                            }
                            else
                            {
                                ++route_stats.success;
                                route_stats.latency.record(elapsed_us);
                                total_latency_us.fetch_add(elapsed_us, std::memory_order_relaxed);
                                completed_requests.fetch_add(1, std::memory_order_release);
                            }
                        }
                    }

                    if (options.think_ms > 0)
                    {
                        const long long half = options.think_ms / 2;
                        const long long one_and_half =
                            static_cast<long long>(options.think_ms) * 3 / 2;
                        std::uniform_int_distribution<long long> pause(
                            half, std::max(half, one_and_half));
                        if (!wait_interruptibly(std::chrono::milliseconds(pause(random)),
                                                deadline, stopped))
                            break;
                    }
                }
            });
        }

        ready.wait();
        if (options.warmup > 0 && options.on_status)
            options.on_status("Firing up warmup requests\n");
        go_signal.set_value();
        warmup_done.wait();
        if (options.warmup > 0 && options.on_status)
            options.on_status("Warmup requests complete\n");

        t0 = Clock::now();
        measure_start = time_based
            ? t0 + std::chrono::duration_cast<Clock::duration>(
                  std::chrono::duration<double>(options.settle_s))
            : t0;
        deadline = time_based
            ? t0 + std::chrono::duration_cast<Clock::duration>(
                  std::chrono::duration<double>(options.step_time_s))
            : Clock::time_point::max();
        result.measure_start = measure_start;
        measurement_signal.set_value();

        std::jthread progress_thread;
        const bool show_progress = !options.quiet && Colors::enabled() && !options.json &&
                                   static_cast<bool>(options.on_progress);
        if (show_progress)
        {
            progress_thread = std::jthread([&]
            {
                while (!progress_done.load(std::memory_order_acquire))
                {
                    if (isEscapePressed())
                        internal_stop.store(true, std::memory_order_relaxed);
                    options.on_progress(progress_snapshot(total, sent_requests,
                        failed_requests, completed_requests, total_latency_us, received_bytes));
                    if (!progress_done.load(std::memory_order_acquire))
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            });
        }

        while (time_based && Clock::now() < measure_start && !stopped())
        {
            const auto remaining = measure_start - Clock::now();
            const auto max_slice = std::chrono::duration_cast<Clock::duration>(
                std::chrono::milliseconds(50));
            std::this_thread::sleep_for(std::min(remaining, max_slice));
        }
        if (!stopped())
        {
            if (options.on_measure_start)
                options.on_measure_start();
        }

        while (time_based && Clock::now() < deadline && !stopped())
        {
            const auto remaining = deadline - Clock::now();
            const auto max_slice = std::chrono::duration_cast<Clock::duration>(
                std::chrono::milliseconds(50));
            std::this_thread::sleep_for(std::min(remaining, max_slice));
        }
        if (time_based && !stopped() && options.on_window_end)
            options.on_window_end();

        for (auto &thread : threads)
            thread.join();
        progress_done.store(true, std::memory_order_release);
        if (progress_thread.joinable())
            progress_thread.join();

        if (time_based)
        {
            result.measure_end = deadline;
        }
        else
        {
            result.measure_end = Clock::now();
        }
        result.seconds = std::max(0.001,
            std::chrono::duration<double>(result.measure_end - result.measure_start).count());
        for (std::size_t route_index = 0; route_index < routes.size(); ++route_index)
        {
            RouteResult &route_result = result.routes[route_index];
            for (WorkerStats &worker_stats : stats)
            {
                RouteWorkerStats &route_stats = worker_stats.routes[route_index];
                route_result.latency.merge(route_stats.latency);
                route_result.ok += route_stats.success;
                route_result.errors += route_stats.errors;
                route_result.transport_errors += route_stats.transport_errors;
                route_result.unexpected_status += route_stats.non_2xx;
                route_result.late_requests += route_stats.late_requests;
                route_result.bytes += route_stats.bytes;
                for (const auto &[code, count] : route_stats.status)
                {
                    route_result.status[code] += count;
                    result.status[code] += count;
                }
                if (route_result.first_error.empty())
                    route_result.first_error = route_stats.first_error;
            }

            result.latency.merge(route_result.latency);
            result.completed += route_result.ok;
            result.failed += route_result.errors;
            result.transport_errors += route_result.transport_errors;
            result.non_2xx += route_result.unexpected_status;
            result.late_requests += route_result.late_requests;
            result.bytes += route_result.bytes;
            if (result.first_error.empty())
                result.first_error = route_result.first_error;
        }
        result.deadline_missed = result.late_requests > 0;
        result.interrupted = stopped();

        if (options.body_from_file)
            result.body_label = options.body_file + " (" + std::to_string(options.body.size()) + " bytes)";
        else if (options.body.empty())
            result.body_label = "(none)";
        else
            result.body_label = options.body;
        return result;
    }
}
