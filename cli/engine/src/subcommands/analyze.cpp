#include "../../headers/analyze.hpp"
#include "../../headers/capacity.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/exit.hpp"
#include "../../headers/http_client.hpp"
#include "../../headers/histogram.hpp"
#include "../../headers/load.hpp"
#include "../../headers/logger.hpp"
#include "../../headers/proc.hpp"
#include "../../headers/request_spec.hpp"
#include "../../headers/resource_track.hpp"
#include "../../headers/signal.hpp"
#include "../../headers/utility.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace Analyze
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        struct Options
        {
            std::string url;
            std::string out_file;
            Request::RequestSpec request;
            int port = 0;
            int max_users = 0;
            int start_users = 1;
            int step_users = 5;
            int step_seconds = 20;
            int settle_seconds = 5;
            int warmup_requests = 0;
            int think_ms = 0;
            double max_error_pct = 75.0;
            int cores = 0;
            bool has_port = false;
            bool has_max_users = false;
            bool json = false;
        };

        std::atomic<bool> g_stop{false};
        void on_signal(int) { g_stop.store(true, std::memory_order_relaxed); }

        int usage_error(const std::string &message)
        {
            return Utility::usage_error(message, "analyze");
        }

        int fail(const std::string &message)
        {
            Logger::error(message);
            return 1;
        }

        bool parse_non_negative_double(std::string_view text, double &value)
        {
            if (text.empty())
                return false;
            double parsed = 0.0;
            const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed,
                                                std::chars_format::general);
            if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
                !std::isfinite(parsed) || parsed < 0.0)
                return false;
            value = parsed;
            return true;
        }

        bool read_int_value(int argc, char **argv, int &i, std::string_view flag,
                            bool allow_zero, int &out, std::string &error)
        {
            if (i + 1 >= argc)
            {
                error = "missing value for " + std::string(Colors::RED) + std::string(flag);
                return false;
            }
            const std::string_view text{argv[++i]};
            const bool valid = allow_zero ? Utility::parse_non_negative_int(text, out)
                                          : Utility::parse_positive_int(text, out);
            if (!valid)
            {
                error = std::string(Colors::RED) + std::string(flag) + Colors::RESET +
                        (allow_zero ? " must be a non-negative integer"
                                    : " must be a positive integer");
                return false;
            }
            return true;
        }

        bool read_double_value(int argc, char **argv, int &i, std::string_view flag,
                               double &out, std::string &error)
        {
            if (i + 1 >= argc)
            {
                error = "missing value for " + std::string(Colors::RED) + std::string(flag);
                return false;
            }
            const std::string_view text{argv[++i]};
            if (!parse_non_negative_double(text, out))
            {
                error = std::string(Colors::RED) + std::string(flag) + Colors::RESET +
                        " must be a non-negative number";
                return false;
            }
            return true;
        }

        std::optional<int> parse_args(int argc, char **argv, Options &options)
        {
            if (argc >= 3 && (std::string_view(argv[2]) == "-h" ||
                              std::string_view(argv[2]) == "--help"))
            {
                Logger::info(Utility::analyze_usage_text());
                return 0;
            }
            if (argc < 3 || !Request::is_http_target(argv[2]))
            {
                return usage_error(
                    "a valid " + std::string(Colors::GREEN) + "http://" + Colors::RESET +
                    " URL or " + Colors::GREEN + "localhost" + Colors::RESET + " target is required");
            }
            options.url = argv[2];

            for (int i = 3; i < argc; ++i)
            {
                const std::string_view argument{argv[i]};
                if (argument == "-h" || argument == "--help")
                {
                    Logger::info(Utility::analyze_usage_text());
                    return 0;
                }
                if (argument == "--json")
                {
                    options.json = true;
                    continue;
                }

                std::string request_error;
                const Request::FlagResult request_flag = Request::parse_request_flag(
                    argc, argv, i, options.request, request_error);
                if (request_flag == Request::FlagResult::Consumed)
                    continue;
                if (request_flag == Request::FlagResult::Error)
                    return usage_error(request_error);

                int int_value = 0;
                double double_value = 0.0;
                std::string error;
                if (argument == "--port")
                {
                    if (!read_int_value(argc, argv, i, argument, false, int_value, error))
                        return usage_error(error);
                    if (int_value > 65535)
                        return usage_error(std::string(Colors::GREEN) + "--port" + Colors::RESET +
                                           " must be between 1 and 65535");
                    options.port = int_value;
                    options.has_port = true;
                }
                else if (argument == "--max-users")
                {
                    if (!read_int_value(argc, argv, i, argument, false, int_value, error))
                        return usage_error(error);
                    if (int_value > 2000)
                        return usage_error(std::string(Colors::GREEN) + "--max-users" + Colors::RESET +
                                           " cannot be greater than 2000");
                    options.max_users = int_value;
                    options.has_max_users = true;
                }
                else if (argument == "--start")
                {
                    if (!read_int_value(argc, argv, i, argument, false, int_value, error))
                        return usage_error(error);
                    options.start_users = int_value;
                }
                else if (argument == "--step")
                {
                    if (!read_int_value(argc, argv, i, argument, false, int_value, error))
                        return usage_error(error);
                    options.step_users = int_value;
                }
                else if (argument == "--step-time")
                {
                    if (!read_int_value(argc, argv, i, argument, false, int_value, error))
                        return usage_error(error);
                    options.step_seconds = int_value;
                }
                else if (argument == "--settle")
                {
                    if (!read_int_value(argc, argv, i, argument, true, int_value, error))
                        return usage_error(error);
                    options.settle_seconds = int_value;
                }
                else if (argument == "--warmup")
                {
                    if (!read_int_value(argc, argv, i, argument, true, int_value, error))
                        return usage_error(error);
                    options.warmup_requests = int_value;
                }
                else if (argument == "--think-time")
                {
                    if (!read_int_value(argc, argv, i, argument, true, int_value, error))
                        return usage_error(error);
                    options.think_ms = int_value;
                }
                else if (argument == "--max-errors")
                {
                    if (!read_double_value(argc, argv, i, argument, double_value, error))
                        return usage_error(error);
                    if (double_value > 100.0)
                        return usage_error(std::string(Colors::GREEN) + "--max-errors" + Colors::RESET +
                                           " must be between 0 and 100 percent");
                    options.max_error_pct = double_value;
                }
                else if (argument == "--cores")
                {
                    if (!read_int_value(argc, argv, i, argument, false, int_value, error))
                        return usage_error(error);
                    options.cores = int_value;
                }
                else if (argument == "--out")
                {
                    if (i + 1 >= argc)
                        return usage_error("missing value for " + std::string(Colors::RED) + "--out");
                    options.out_file = argv[++i];
                }
                else
                {
                    return usage_error(std::string(Colors::GRAY) +
                                       "unknown argument: " + std::string(argument));
                }
            }

            if (!options.has_port)
                return usage_error(std::string(Colors::GREEN) + "--port" + Colors::RESET + " is required for analyze");
            if (!options.has_max_users)
                return usage_error(std::string(Colors::GREEN) + "--max-users" + Colors::RESET + " is required for analyze");
            if (options.start_users > options.max_users)
                return usage_error(std::string(Colors::GREEN) + "--start" + Colors::RESET +
                                   " cannot be greater than --max-users");
            if (options.settle_seconds >= options.step_seconds)
                return usage_error(std::string(Colors::GREEN) + "--settle" + Colors::RESET +
                                   " must be less than --step-time");
            if (options.cores == 0)
            {
                options.cores = static_cast<int>(std::thread::hardware_concurrency());
                if (options.cores < 1)
                    options.cores = 1;
            }
            return std::nullopt;
        }

        std::string build_wire_request(const Request::RequestSpec &request, const UrlParts &url)
        {
            std::vector<std::string> headers = request.headers;
            if (!request.body.empty() && !Request::has_header_named(headers, "content-type"))
                headers.push_back("Content-Type: " + Request::guess_content_type(request.body));
            return build_request(Request::http_method_name(request.method), url, headers, request.body);
        }

        void print_table_header(std::ostream &out)
        {
            out << '\n' << Colors::BOLD_PURPLE
                << "Users  Req/s  Errors%  p95 ms  CPU cores  Gen cores  RSS MB  Verdict        Failure reason\n"
                << Colors::GRAY
                << "-----  -----  -------  ------  ---------  ---------  ------  ------------  ------------------------\n"
                << Colors::RESET;
        }

        const char *failure_reason(const Step &step)
        {
            if (step.verdict == Verdict::Ok)
                return "";
            if (step.ok == 0 && step.errors == 0)
                return "no completed requests";
            switch (step.verdict)
            {
            case Verdict::Errors: return "error rate exceeds --max-errors";
            case Verdict::TargetGone: return "server stopped listening";
            case Verdict::Ok: return "";
            }
            return "unknown";
        }

        void print_step(std::ostream &out, const Step &step)
        {
            const char *error_color = step.verdict == Verdict::Errors ? Colors::RED
                                    : step.error_pct > 0.0 ? Colors::YELLOW
                                    : Colors::GREEN;
            const char *verdict_color = step.verdict == Verdict::Ok ? Colors::GREEN : Colors::RED;
            out << std::right << std::setw(5) << step.users << "  "
                << std::setw(5) << std::fixed << std::setprecision(1) << step.rps << "  "
                << error_color << std::setw(7) << std::setprecision(2) << step.error_pct << Colors::RESET << "  "
                << std::setw(6) << std::setprecision(1) << step.p95_ms << "  "
                << std::setw(9) << std::setprecision(2) << step.server_cores << "  "
                << std::setw(9) << std::setprecision(2) << step.generator_cores << "  "
                << std::setw(6) << std::setprecision(1) << (step.rss_kb / 1024.0) << "  "
                << verdict_color << std::setw(12) << name(step.verdict) << Colors::RESET << "  ";
            if (step.verdict != Verdict::Ok)
                out << Colors::RED;
            out << failure_reason(step) << Colors::RESET << '\n';
            out.flush();
        }

        std::string optional_number(const Line &line, double value)
        {
            if (!line.valid || !std::isfinite(value))
                return "null";
            std::ostringstream out;
            out << std::setprecision(8) << value;
            return out.str();
        }

        struct CpuModel
        {
            Line line;
            bool median_fallback = false;
        };

        CpuModel fit_cpu_model(const std::vector<double> &rates,
                               const std::vector<double> &server_cores,
                               const std::vector<Step> &steps, std::size_t good,
                               double idle_cores)
        {
            CpuModel model;
            if (good < 2)
                return model;

            model.line = fit_line(rates, server_cores);
            if (model.line.valid && model.line.c1 > 0.0)
                return model;

            std::vector<double> measured_costs;
            measured_costs.reserve(good);
            for (std::size_t i = 0; i < good; ++i)
            {
                const Step &step = steps[i];
                const double active_cores = step.server_cores - idle_cores;
                if (step.rps <= 0.0 || active_cores <= 0.0)
                    continue;
                const double cost = active_cores / step.rps;
                if (std::isfinite(cost) && cost > 0.0)
                    measured_costs.push_back(cost);
            }
            if (measured_costs.size() < 2)
                return model;

            std::sort(measured_costs.begin(), measured_costs.end());
            const std::size_t middle = measured_costs.size() / 2;
            const double median_cost = measured_costs.size() % 2 == 0
                ? (measured_costs[middle - 1] + measured_costs[middle]) / 2.0
                : measured_costs[middle];
            model.line = {idle_cores, median_cost, 0.0, true};
            model.median_fallback = true;
            return model;
        }

        std::string json_report(const Options &options, double idle_cores,
                                const std::vector<Step> &steps, std::size_t good,
                                Verdict stopped_by, bool interrupted, double generator_peak,
                                const Line &cpu_fit, bool cpu_fit_fallback,
                                const Line &memory_fit,
                                const Step *best)
        {
            std::ostringstream out;
            out << std::setprecision(8);
            const bool cpu_projection_available = good >= 2 && cpu_fit.valid &&
                                                  cpu_fit.c1 > 0.0 && best != nullptr;
            out << "{\"v\":1,\"url\":" << Request::json_string(options.url)
                << ",\"port\":" << options.port
                << ",\"think_ms\":" << options.think_ms
                << ",\"cores\":" << options.cores
                << ",\"idle_cores\":" << idle_cores
                << ",\"steps\":[";
            for (std::size_t i = 0; i < steps.size(); ++i)
            {
                if (i != 0)
                    out << ',';
                const Step &step = steps[i];
                out << "{\"users\":" << step.users
                    << ",\"seconds\":" << step.seconds
                    << ",\"rps\":" << step.rps
                    << ",\"ok\":" << step.ok
                    << ",\"errors\":" << step.errors
                    << ",\"error_pct\":" << step.error_pct
                    << ",\"latency_ms\":{\"mean\":" << step.mean_ms
                    << ",\"p50\":" << step.p50_ms
                    << ",\"p95\":" << step.p95_ms
                    << ",\"p99\":" << step.p99_ms << '}'
                    << ",\"server_cores\":" << step.server_cores
                    << ",\"generator_cores\":" << step.generator_cores
                    << ",\"rss_kb\":" << step.rss_kb
                    << ",\"verdict\":" << Request::json_string(name(step.verdict)) << '}';
            }
            out << "],\"summary\":{\"safe_users\":" << (best ? best->users : 0)
                << ",\"safe_rps\":" << (best ? best->rps : 0.0)
                << ",\"stopped_by\":";
            const char *stop_name = interrupted ? "interrupted"
                                  : stopped_by == Verdict::Ok ? "max_users"
                                  : name(stopped_by);
            out << Request::json_string(stop_name) << ",\"cpu_projection_method\":"
                << Request::json_string(!cpu_projection_available ? "unavailable"
                    : cpu_fit_fallback ? "median_per_request" : "linear_fit")
                << ",\"cpu_ms_per_request\":";
            if (cpu_projection_available)
                out << optional_number(cpu_fit, cpu_fit.c1 * 1000.0);
            else
                out << "null";
            out << ",\"cpu_idle_fit\":" << optional_number(cpu_fit, cpu_fit.c0)
                << ",\"cpu_r2\":";
            if (cpu_projection_available && !cpu_fit_fallback)
                out << optional_number(cpu_fit, cpu_fit.r2);
            else
                out << "null";
            out
                << ",\"projection\":";
            if (cpu_projection_available)
            {
                const double projected_rps = rps_at_cpu(cpu_fit, options.cores, 0.7);
                const double projected_users = users_for(projected_rps,
                    best->mean_ms / 1000.0, options.think_ms / 1000.0);
                out << "{\"cores\":" << options.cores
                    << ",\"rps\":" << projected_rps
                    << ",\"users\":" << projected_users
                    << ",\"extrapolation_x\":"
                    << (best->rps > 0.0 ? projected_rps / best->rps : 0.0) << '}';
            }
            else
            {
                out << "null";
            }
            out << ",\"memory\":";
            if (good >= 2 && memory_fit.valid)
                out << "{\"base_mb\":" << memory_fit.c0
                    << ",\"per_user_mb\":" << memory_fit.c1 << '}';
            else
                out << "null";
            out << ",\"generator_peak_cores\":" << generator_peak << "}}\n";
            return out.str();
        }

        void print_summary(std::ostream &out, const Options &options, double idle_cores,
                           std::size_t good,
                           Verdict stopped_by, bool interrupted, double generator_peak,
                           const Line &cpu_fit, bool cpu_fit_fallback,
                           const Line &memory_fit, const Step *best)
        {
            out << '\n' << Colors::GRAY << "Safe load        " << Colors::RESET;
            if (best)
                out << Colors::GREEN << best->users << " users (" << std::fixed
                    << std::setprecision(0) << best->rps << " req/s, p95 " << best->p95_ms
                    << " ms) measured" << Colors::RESET << '\n';
            else
                out << Colors::RED << "no clean step measured" << Colors::RESET << '\n';

            out << Colors::GRAY << "Stopped by       " << Colors::RESET;
            if (interrupted)
                out << Colors::YELLOW << "you (ESC or Ctrl+C)" << Colors::RESET << '\n';
            else if (stopped_by == Verdict::Ok)
                out << Colors::GREEN << "reached --max-users" << Colors::RESET << '\n';
            else if (stopped_by == Verdict::TargetGone)
                out << Colors::RED << "server stopped listening" << Colors::RESET << '\n';
            else
                out << Colors::RED << name(stopped_by) << Colors::RESET << '\n';

            if (good >= 2 && cpu_fit.valid && cpu_fit.c1 > 0.0 && best)
            {
                const double projected_rps = rps_at_cpu(cpu_fit, options.cores, 0.7);
                const double projected_users = users_for(projected_rps,
                    best->mean_ms / 1000.0, options.think_ms / 1000.0);
                out << Colors::GRAY << (cpu_fit_fallback ? "CPU cost (median) " : "CPU cost          ")
                    << Colors::RESET << std::fixed << std::setprecision(2)
                    << cpu_fit.c1 * 1000.0 << " ms per request";
                if (cpu_fit_fallback)
                    out << " (median of measured clean steps; idle " << idle_cores << " measured)\n";
                else
                    out << " (idle " << idle_cores << " measured, " << cpu_fit.c0
                        << " fitted, R^2 " << cpu_fit.r2 << ")\n";
                out << Colors::GRAY << "CPU projection   " << Colors::RESET << options.cores << " cores at 70% -> "
                    << std::setprecision(0) << projected_rps << " req/s -> ~"
                    << projected_users << " users   extrapolated "
                    << (best->rps > 0.0 ? projected_rps / best->rps : 0.0)
                    << "x beyond tested";
                if (cpu_fit_fallback)
                    out << " (median CPU/request estimate)";
                out << '\n';
            }
            else if (good < 2)
                out << Colors::YELLOW << "CPU projection   needs at least 2 clean steps"
                    << Colors::RESET << '\n';
            else
                out << Colors::YELLOW << "CPU projection   unavailable: no positive CPU/request estimate"
                    << Colors::RESET << '\n';

            if (good >= 2 && memory_fit.valid)
                out << Colors::GRAY << "Memory (RSS)     " << Colors::RESET << std::setprecision(0) << memory_fit.c0
                    << " MB base + " << std::setprecision(2) << memory_fit.c1 << " MB per user\n";
            else if (good >= 2)
                out << Colors::GRAY << "Memory (RSS)     " << Colors::RESET
                    << Colors::YELLOW << "unavailable: no valid fit" << Colors::RESET << '\n';
            if (options.think_ms == 0)
                out << Colors::GRAY << "Note             no --think-time: \"users\" are back-to-back clients; real users pause, so expect more"
                    << Colors::RESET << '\n';
            if (generator_peak > 0.25 * options.cores)
                std::cerr << Colors::YELLOW << "Warning: Scalora itself used " << std::fixed << std::setprecision(2)
                          << generator_peak << " cores; results partly measure the load generator"
                          << Colors::RESET << '\n';
        }

        int run(const Options &options)
        {
            g_stop.store(false, std::memory_order_relaxed);
            register_signal_handlers(on_signal);

            UrlParts url;
            std::string error;
            if (!parse_url(options.url, url, error))
                return fail(error);
            if (options.request.method == Request::HttpMethod::Connect)
                return fail("CONNECT opens a proxy tunnel and cannot be used for load testing");

            {
                HttpClient probe(url.host, url.port, options.request.timeout_ms);
                if (!probe.connect(error))
                    return fail("cannot connect to " + url.host + ":" + url.port + " (" + error + ")");
            }

            ResourceTrack track(options.port, 1000);
            if (!track.start(error))
                return fail(error);

            std::ostream &display = options.json ? std::cerr : std::cout;
            display << Colors::CYAN << "Measuring idle baseline for 4 s..."
                    << Colors::RESET << '\n';
            const auto idle_from = Clock::now();
            const auto idle_to = idle_from + std::chrono::seconds(4);
            while (Clock::now() < idle_to && !g_stop.load(std::memory_order_relaxed))
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if (isEscapePressed())
                    g_stop.store(true, std::memory_order_relaxed);
                if (track.target_gone())
                    break;
            }
            const double idle_cores = track.summarize(idle_from, idle_to).cores;
            if (track.target_gone())
            {
                track.stop();
                return fail("server stopped listening during the idle baseline");
            }
            if (g_stop.load(std::memory_order_relaxed))
            {
                track.stop();
                return fail("stopped before any analysis step completed");
            }

            const std::string wire_request = build_wire_request(options.request, url);
            const bool head_request = options.request.method == Request::HttpMethod::Head;
            if (options.warmup_requests > 0)
            {
                display << Colors::CYAN << "Sending " << options.warmup_requests
                        << " warm-up request(s); excluding them from measurements."
                        << Colors::RESET << '\n';
                HttpClient warmup_client(url.host, url.port, options.request.timeout_ms);
                for (int request_index = 0; request_index < options.warmup_requests; ++request_index)
                {
                    const HttpResult warmup_result = warmup_client.send_with_timeout(
                        wire_request, head_request, options.request.timeout_ms);
                    (void)warmup_result;

                    if (isEscapePressed())
                        g_stop.store(true, std::memory_order_relaxed);
                    if (track.target_gone())
                    {
                        track.stop();
                        return fail("server stopped listening during warm-up requests");
                    }
                    if (g_stop.load(std::memory_order_relaxed))
                    {
                        track.stop();
                        return fail("stopped before any analysis step completed");
                    }
                }
                display << Colors::CYAN << "Warm-up request phase complete (results discarded)."
                        << Colors::RESET << '\n';
            }

            Load::Config config;
            config.url = url;
            config.request = wire_request;
            config.head = head_request;
            config.timeout_ms = options.request.timeout_ms;
            config.think_ms = options.think_ms;
            Load::Generator generator(std::move(config));
            const double ticks_per_second = static_cast<double>(WindowSampler::cpu_clock_ticks_per_second());
            auto self_ticks = []
            {
                return read_proc(self_pid(), false, false).ticks;
            };

            Limits limits;
            limits.max_error_pct = options.max_error_pct;
            std::vector<Step> steps;
            std::vector<Load::Sample> carry;
            std::size_t good = 0;
            Verdict stopped_by = Verdict::Ok;
            print_table_header(display);

            for (int users = options.start_users;
                 users <= options.max_users && !g_stop.load(std::memory_order_relaxed);)
            {
                generator.set_users(users);
                const auto step_start = Clock::now();
                const auto measure_start = step_start + std::chrono::seconds(options.settle_seconds);
                auto step_end = step_start + std::chrono::seconds(options.step_seconds);
                generator.resume();

                LatencyHistogram latency;
                std::uint64_t ok = 0;
                std::uint64_t bad = 0;
                auto absorb = [&]
                {
                    generator.drain(carry);
                    std::vector<Load::Sample> later;
                    later.reserve(carry.size());
                    for (const Load::Sample &sample : carry)
                    {
                        if (sample.end >= step_end)
                        {
                            later.push_back(sample);
                            continue;
                        }
                        if (sample.end < measure_start)
                            continue; // this step's settling time, including late prior-step work
                        if (sample.status >= 200 && sample.status < 300)
                        {
                            ++ok;
                            latency.record(sample.latency_us);
                        }
                        else
                        {
                            ++bad;
                        }
                    }
                    carry = std::move(later);
                };

                std::uint64_t generator_ticks_start = 0;
                std::uint64_t generator_ticks_end = 0;
                Clock::time_point generator_time_start{};
                Clock::time_point generator_time_end{};
                bool generator_marked = false;
                if (options.settle_seconds == 0)
                {
                    generator_ticks_start = self_ticks();
                    generator_time_start = Clock::now();
                    generator_marked = true;
                }
                while (Clock::now() < step_end && !g_stop.load(std::memory_order_relaxed))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    if (isEscapePressed())
                        g_stop.store(true, std::memory_order_relaxed);
                    absorb();
                    const auto now = Clock::now();
                    if (!generator_marked && now >= measure_start)
                    {
                        generator_ticks_start = self_ticks();
                        generator_time_start = now;
                        generator_marked = true;
                    }
                    if (track.target_gone())
                    {
                        stopped_by = Verdict::TargetGone;
                        break;
                    }
                }

                if (g_stop.load(std::memory_order_relaxed) || stopped_by == Verdict::TargetGone)
                    break; // a partial step is never reported

                generator.pause();
                if (track.target_gone())
                    stopped_by = Verdict::TargetGone;
                std::size_t pending = generator.in_flight();
                generator.drain(carry);
                while (pending > 0 && !g_stop.load(std::memory_order_relaxed) &&
                       stopped_by != Verdict::TargetGone)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    if (isEscapePressed())
                        g_stop.store(true, std::memory_order_relaxed);
                    if (track.target_gone())
                    {
                        stopped_by = Verdict::TargetGone;
                        break;
                    }
                    pending = generator.in_flight();
                }

                if (g_stop.load(std::memory_order_relaxed) || stopped_by == Verdict::TargetGone)
                    break; // do not report a step interrupted while requests were draining

                step_end = Clock::now();
                absorb();
                generator_ticks_end = self_ticks();
                generator_time_end = Clock::now();
                if (!generator_marked)
                {
                    generator_ticks_start = generator_ticks_end;
                    generator_time_start = generator_time_end;
                }

                {
                    Step step;
                    step.users = users;
                    step.seconds = std::chrono::duration<double>(step_end - measure_start).count();
                    step.ok = ok;
                    step.errors = bad;
                    const std::uint64_t attempts = ok + bad;
                    step.error_pct = attempts == 0 ? 100.0 : 100.0 * static_cast<double>(bad) /
                                                               static_cast<double>(attempts);
                    step.rps = static_cast<double>(ok) / step.seconds;
                    if (latency.count() > 0)
                    {
                        step.mean_ms = latency.mean_us() / 1000.0;
                        step.p50_ms = latency.percentile_us(50) / 1000.0;
                        step.p95_ms = latency.percentile_us(95) / 1000.0;
                        step.p99_ms = latency.percentile_us(99) / 1000.0;
                    }
                    const ResourceTrack::Summary resources = track.summarize(measure_start, step_end);
                    step.server_cores = resources.cores;
                    step.rss_kb = resources.rss_kb_max;
                    const double generator_seconds = std::chrono::duration<double>(
                        generator_time_end - generator_time_start).count();
                    if (ticks_per_second > 0.0 && generator_seconds > 0.0 &&
                        generator_ticks_end >= generator_ticks_start)
                        step.generator_cores = static_cast<double>(generator_ticks_end - generator_ticks_start) /
                                                ticks_per_second / generator_seconds;

                    step.verdict = judge(step, limits, !steps.empty());
                    steps.push_back(step);
                    print_step(display, steps.back());
                    if (step.verdict != Verdict::Ok)
                    {
                        stopped_by = step.verdict;
                        break;
                    }
                    ++good;
                }

                if (options.step_users > options.max_users - users)
                    break;
                users += options.step_users;
            }

            generator.stop();
            track.stop();

            std::vector<double> rates, server_cpu, user_counts, rss_mb;
            for (std::size_t i = 0; i < good; ++i)
            {
                rates.push_back(steps[i].rps);
                server_cpu.push_back(steps[i].server_cores);
                user_counts.push_back(steps[i].users);
                rss_mb.push_back(steps[i].rss_kb / 1024.0);
            }
            const CpuModel cpu_model = fit_cpu_model(rates, server_cpu, steps, good, idle_cores);
            const Line cpu_fit = cpu_model.line;
            const Line memory_fit = good >= 2 ? fit_line(user_counts, rss_mb) : Line{};
            const Step *best = good > 0 ? &steps[good - 1] : nullptr;
            double generator_peak = 0.0;
            for (const Step &step : steps)
                generator_peak = std::max(generator_peak, step.generator_cores);

            if (!options.json)
                print_summary(std::cout, options, idle_cores, good, stopped_by,
                              g_stop.load(std::memory_order_relaxed), generator_peak,
                              cpu_fit, cpu_model.median_fallback, memory_fit, best);
            else if (generator_peak > 0.25 * options.cores)
                std::cerr << Colors::YELLOW << "Warning: Scalora itself used " << std::fixed << std::setprecision(2)
                          << generator_peak << " cores; results partly measure the load generator"
                          << Colors::RESET << '\n';

            if (options.think_ms == 0 && options.json)
                std::cerr << Colors::GRAY << "Note: no --think-time: \"users\" are back-to-back clients; real users pause, so expect more"
                          << Colors::RESET << '\n';

            const std::string report = json_report(options, idle_cores, steps, good,
                stopped_by, g_stop.load(std::memory_order_relaxed), generator_peak,
                cpu_fit, cpu_model.median_fallback, memory_fit, best);
            if (!options.out_file.empty())
            {
                std::ofstream file(options.out_file, std::ios::binary);
                if (!file)
                    return fail("cannot write JSON report: " + options.out_file);
                file << report;
                if (!file)
                    return fail("cannot write JSON report: " + options.out_file);
            }
            if (options.json)
            {
                std::cout << report;
                std::cout.flush();
            }
            if (good == 0)
            {
                Logger::error("no step finished cleanly, so there is nothing to estimate");
                return 1;
            }
            return 0;
        }
    }

    int analyze_command(int argc, char **argv)
    {
        Options options;
        if (const auto code = parse_args(argc, argv, options))
            return *code;
        std::string error;
        if (!Request::finalize_request(options.request, error))
            return fail(error);
        return run(options);
    }
}
