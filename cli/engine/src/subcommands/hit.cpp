#include "../../headers/hit.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/logger.hpp"
#include "../../headers/utility.hpp"
#include "../../headers/histogram.hpp"
#include "../../headers/http_client.hpp"
#include "../../headers/exit.hpp"
#include "../../headers/request_spec.hpp"
#include "../../headers/signal.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <latch>
#include <map>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace Hit
{
    namespace
    {
        int usage_error(const std::string &message)
        {
            return Utility::usage_error(message, "hit");
        }

        using Request::HttpMethod;

        // ------------------------------------------------------------------
        // Load generation
        // ------------------------------------------------------------------

        using Clock = std::chrono::steady_clock;

        constexpr int kMaxConcurrency = 2000;   // one thread per connection for now

        std::atomic<bool> g_cli_stop{false};
        void on_signal(int) { g_cli_stop.store(true, std::memory_order_relaxed); }

        constexpr char kProgressRule[] =
            "+------------------+-----------------+------------+----------------+------------------+";

        void print_live_progress(std::uint64_t total, std::uint64_t sent, std::uint64_t failed,
                                 std::uint64_t completed, std::uint64_t total_latency_us,
                                 std::uint64_t bytes)
        {
            const double mean_ms = completed == 0
                ? 0.0
                : static_cast<double>(total_latency_us) / static_cast<double>(completed) / 1000.0;

            char mean[32];
            std::snprintf(mean, sizeof mean, "%.2f ms", mean_ms);
            std::cout << '\r' << Colors::CLEAR_LINE
                      << "| " << std::right << std::setw(16) << total << " | "
                      << std::setw(15) << sent << " | "
                      << std::setw(10) << failed << " | "
                      << std::setw(14) << mean << " | "
                      << std::setw(16) << Request::human_bytes(static_cast<double>(bytes)) << " |"
                      << std::flush;
        }

        int fail(const std::string &message)
        {
            std::cerr << Colors::RED << "Error: " << Colors::RESET << message << '\n';
            return 1;
        }

        double to_ms(std::uint64_t microseconds)
        {
            return static_cast<double>(microseconds) / 1000.0;
        }

        void print_json_report(const HitOptions &options, const std::string &method,
                               int workers, const std::string &body_label,
                               bool interrupted, std::uint64_t completed, double seconds,
                               const LatencyHistogram &latency,
                               const std::map<int, std::uint64_t> &status,
                               std::uint64_t failed, std::uint64_t transport_errors,
                               std::uint64_t non_2xx, const std::string &first_error,
                               std::uint64_t bytes)
        {
            const std::uint64_t attempts = completed + failed;
            const std::string url_json = Request::json_string(options.url);
            const std::string method_json = Request::json_string(method);
            const std::string body_json = Request::json_string(body_label);
            const std::string first_error_json = first_error.empty()
                ? "null"
                : Request::json_string(first_error);

            std::printf(
                "{\n"
                "  \"url\": %s,\n"
                "  \"method\": %s,\n"
                "  \"concurrency\": %d,\n"
                "  \"body\": %s,\n"
                "  \"requested\": %d,\n"
                "  \"warmup_requests\": %d,\n"
                "  \"total_requests\": %llu,\n"
                "  \"completed\": %llu,\n"
                "  \"interrupted\": %s,\n"
                "  \"duration_s\": %.3f,\n"
                "  \"requests_per_second\": %.2f,\n"
                "  \"latency_ms\": ",
                url_json.c_str(), method_json.c_str(), workers, body_json.c_str(),
                options.requests, options.warmup,
                static_cast<unsigned long long>(options.requests) +
                    static_cast<unsigned long long>(options.warmup),
                static_cast<unsigned long long>(completed),
                interrupted ? "true" : "false", seconds,
                static_cast<double>(completed) / seconds);

            if (latency.count() == 0)
            {
                std::printf("null,\n");
            }
            else
            {
                std::printf(
                    "{\"min\": %.3f, \"mean\": %.3f, \"p50\": %.3f, "
                    "\"p90\": %.3f, \"p95\": %.3f, \"p99\": %.3f, \"max\": %.3f},\n",
                    to_ms(latency.min_us()), latency.mean_us() / 1000.0,
                    to_ms(latency.percentile_us(50)), to_ms(latency.percentile_us(90)),
                    to_ms(latency.percentile_us(95)), to_ms(latency.percentile_us(99)),
                    to_ms(latency.max_us()));
            }

            std::printf("  \"status\": {");
            bool first_status = true;
            for (const auto &[code, count] : status)
            {
                std::printf("%s\"%d\": %llu", first_status ? "" : ", ", code,
                            static_cast<unsigned long long>(count));
                first_status = false;
            }
            std::printf("},\n  \"errors\": {\"total\": %llu, \"transport\": %llu, "
                        "\"non_2xx\": %llu, \"rate_percent\": %.2f, \"first\": %s},\n"
                        "  \"data\": {\"bytes\": %llu, \"bytes_per_second\": %.2f}\n}\n",
                        static_cast<unsigned long long>(failed),
                        static_cast<unsigned long long>(transport_errors),
                        static_cast<unsigned long long>(non_2xx),
                        attempts ? 100.0 * static_cast<double>(failed) /
                                      static_cast<double>(attempts) : 0.0,
                        first_error_json.c_str(), static_cast<unsigned long long>(bytes),
                        static_cast<double>(bytes) / seconds);
        }


    }

    int run_hit(const HitOptions &options)
    {
        if (options.method == HttpMethod::Connect)
        {
            return usage_error(
                std::string(Colors::RED) + "CONNECT" + Colors::RESET +
                " opens a proxy tunnel and cannot be used for load testing");
        }
        if (options.concurrency > kMaxConcurrency)
        {
            return usage_error(
                std::string(Colors::GREEN) + "-c" + Colors::RESET +
                " cannot be greater than " + std::to_string(kMaxConcurrency));
        }

        g_cli_stop.store(false, std::memory_order_relaxed);
        register_signal_handlers(on_signal);

        HitOptions engine_options = options;
        engine_options.stop = &g_cli_stop;
        std::ostream &status_output = options.json ? std::cerr : std::cout;
        engine_options.on_status = [&](std::string_view message)
        {
            status_output << message << std::flush;
        };

        bool progress_started = false;
        if (!options.json && Colors::enabled())
        {
            engine_options.on_progress = [&](const HitProgress &progress)
            {
                if (!progress_started)
                {
                    progress_started = true;
                    std::cout << "\nLive hit progress (press ESC to stop)\n"
                              << kProgressRule << '\n'
                              << "| " << std::left << std::setw(16) << "Total requests" << " | "
                              << std::setw(15) << "Requests sent" << " | "
                              << std::setw(10) << "Failed" << " | "
                              << std::setw(14) << "Mean time" << " | "
                              << std::setw(16) << "Data received" << " |\n"
                              << kProgressRule << '\n'
                              << std::right;
                }
                print_live_progress(progress.total, progress.sent, progress.failed,
                                    progress.completed, progress.total_latency_us,
                                    progress.bytes);
            };
        }

        HitResult result = execute_hit(engine_options);
        if (!result.error.empty())
            return fail(result.error);

        if (progress_started)
        {
            const std::uint64_t attempts = result.completed + result.failed;
            const auto latency_total = static_cast<std::uint64_t>(
                result.latency.mean_us() * static_cast<double>(result.completed));
            print_live_progress(static_cast<std::uint64_t>(options.requests), attempts,
                                result.failed, result.completed, latency_total, result.bytes);
            std::cout << '\n' << kProgressRule << '\n';
        }

        const std::uint64_t attempts = result.completed + result.failed;
        if (options.json)
        {
            print_json_report(options, result.method, result.workers, result.body_label,
                              result.interrupted, result.completed, result.seconds,
                              result.latency, result.status, result.failed,
                              result.transport_errors, result.non_2xx,
                              result.first_error, result.bytes);
        }
        else
        {
            std::cout << '\n'
                      << Colors::CYAN << "Hit report" << Colors::RESET
                      << (result.interrupted ? "  (stopped early)" : "") << '\n';
            std::cout << Colors::GRAY << "URL          " << Colors::RESET << options.url << '\n';
            std::cout << Colors::GRAY << "Method       " << Colors::RESET << result.method
                      << Colors::GRAY << "   Concurrency " << Colors::RESET << result.workers
                      << Colors::GRAY << "   Body " << Colors::RESET
                      << result.body_label << '\n';
            std::cout << Colors::GRAY << "Warm-up      " << Colors::RESET << options.warmup
                      << " requests excluded from the report\n";

            char line[256];
            std::snprintf(line, sizeof line,
                          "%llu of %d measured requests in %.2f s  ->  %.1f req/s",
                          static_cast<unsigned long long>(result.completed),
                          options.requests, result.seconds,
                          static_cast<double>(result.completed) / result.seconds);
            std::cout << Colors::GRAY << "Completed    " << Colors::RESET << line << '\n';

            if (result.latency.count() > 0)
            {
                std::snprintf(line, sizeof line,
                              "min %.1f  mean %.1f  p50 %.1f  p90 %.1f  p95 %.1f  p99 %.1f  max %.1f ms",
                              to_ms(result.latency.min_us()), result.latency.mean_us() / 1000.0,
                              to_ms(result.latency.percentile_us(50)),
                              to_ms(result.latency.percentile_us(90)),
                              to_ms(result.latency.percentile_us(95)),
                              to_ms(result.latency.percentile_us(99)),
                              to_ms(result.latency.max_us()));
                std::cout << Colors::GRAY << "Latency      " << Colors::RESET << line << '\n';
            }
            else
            {
                std::cout << Colors::GRAY << "Latency      " << Colors::RESET
                          << Colors::RED << "error: no successful responses"
                          << Colors::RESET << '\n';
            }

            std::cout << Colors::GRAY << "Status       " << Colors::RESET;
            if (result.status.empty())
                std::cout << "none";
            for (const auto &[code, count] : result.status)
            {
                const bool good = code >= 200 && code < 300;
                std::cout << (good ? Colors::GREEN : Colors::YELLOW) << code
                          << Colors::RESET << ": " << count << "   ";
            }
            std::cout << '\n';

            std::snprintf(line, sizeof line,
                          "%llu failed (%llu transport, %llu non-2xx)  =  %.2f%%",
                          static_cast<unsigned long long>(result.failed),
                          static_cast<unsigned long long>(result.transport_errors),
                          static_cast<unsigned long long>(result.non_2xx),
                          attempts ? 100.0 * static_cast<double>(result.failed) /
                                         static_cast<double>(attempts) : 0.0);
            std::cout << Colors::GRAY << "Errors       " << Colors::RESET
                      << (result.failed ? Colors::RED : Colors::GREEN) << line
                      << Colors::RESET << '\n';
            if (!result.first_error.empty())
                std::cout << Colors::GRAY << "First error  " << Colors::RESET
                          << result.first_error << '\n';

            std::cout << Colors::GRAY << "Data         " << Colors::RESET
                      << Request::human_bytes(static_cast<double>(result.bytes))
                      << "  (" << Request::human_bytes(
                          static_cast<double>(result.bytes) / result.seconds) << "/s)\n";
        }

        return result.completed == 0 ? 1 : 0;
    }

    int hit_command(int argc, char **argv)
    {
        HitOptions options;

        if (argc >= 3)
        {
            const std::string_view first{argv[2]};
            if (first == "-h" || first == "--help")
            {
                Logger::info(Utility::hit_usage_text());
                return 0;
            }
        }

        if (argc < 3 || !Request::is_http_target(argv[2]))
        {
            return usage_error(
                "a valid " + std::string(Colors::GREEN) +
                "http://" + Colors::RESET + " URL or " + Colors::GREEN +
                "localhost" + Colors::RESET + " target is required");
        }
        options.url = argv[2];

        for (int i = 3; i < argc; ++i)
        {
            const std::string_view argument{argv[i]};

            std::string request_error;
            const Request::FlagResult request_flag =
                Request::parse_request_flag(argc, argv, i, options, request_error);
            if (request_flag == Request::FlagResult::Consumed)
                continue;
            if (request_flag == Request::FlagResult::Error)
                return usage_error(request_error);

            if (argument == "-h" || argument == "--help")
            {
                Logger::info(Utility::hit_usage_text());
                return 0;
            }

            if (argument == "--json")
            {
                options.json = true;
                continue;
            }

            if (argument == "--warmup")
            {
                if (i + 1 >= argc)
                {
                    return usage_error("missing value for " +
                                       std::string(Colors::RED) + "--warmup");
                }

                const std::string_view value{argv[++i]};
                int warmup = 0;
                const auto parsed = std::from_chars(
                    value.data(), value.data() + value.size(), warmup);
                if (value.empty() || parsed.ec != std::errc{} ||
                    parsed.ptr != value.data() + value.size() || warmup < 0)
                {
                    return usage_error(
                        std::string(Colors::RED) + "--warmup" + Colors::RESET +
                        " must be a non-negative integer");
                }

                options.warmup = warmup;
                continue;
            }

            if (argument == "-n" || argument == "-c")
            {
                if (i + 1 >= argc)
                {
                    return usage_error(
                        "missing value for " + std::string(Colors::RED) +
                        std::string(argument));
                }

                const std::string_view value{argv[++i]};
                if (argument == "-n" || argument == "-c")
                {
                    int parsed_value = 0;
                    if (!Utility::parse_positive_int(value, parsed_value))
                    {
                        return usage_error(
                            std::string(Colors::RED) + std::string(argument) +
                            std::string(Colors::RESET) +
                            " must be a positive integer");
                    }

                    if (argument == "-n")
                    {
                        options.requests = parsed_value;
                    }
                    else
                    {
                        options.concurrency = parsed_value;
                    }
                }

                continue;
            }

            if (argument.starts_with('-'))
            {
                return usage_error(
                    std::string(Colors::GRAY) +
                    "unknown argument: " + std::string(argument));
            }

            return usage_error(
                "unexpected positional argument: " + std::string(argument));
        }

        if (options.requests == 0)
        {
            return usage_error(
                std::string(Colors::GREEN) + "-n" + Colors::RESET +
                " is required for " + Colors::GREEN + "hit");
        }
        if (options.warmup > options.requests / 2)
        {
            return usage_error(
                std::string(Colors::GREEN) + "--warmup" + Colors::RESET +
                " cannot be greater than half of " +
                std::string(Colors::GREEN) + "-n");
        }

        if (options.concurrency > options.requests)
        {
            return usage_error(
                std::string(Colors::GREEN) + "-c" + Colors::RESET + " (" +
                std::to_string(options.concurrency) + ") cannot be greater than " +
                std::string(Colors::GREEN) + "-n" + Colors::RESET + " (" +
                std::to_string(options.requests) + ")");
        }

        std::string request_error;
        if (!Request::finalize_request(options, request_error))
        {
            return fail(request_error);
        }

        return run_hit(options);
    }
}
