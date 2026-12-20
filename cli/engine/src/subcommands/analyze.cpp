#include "../../headers/analyze.hpp"
#include "../../headers/capacity.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/config_loader.hpp"
#include "../../headers/exit.hpp"
#include "../../headers/http_client.hpp"
#include "../../headers/histogram.hpp"
#include "../../headers/hit.hpp"
#include "../../headers/logger.hpp"
#include "../../headers/mix_scheduler.hpp"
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
#include <memory>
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
        constexpr int kMaxAnalyzeWorkers = 2000;

        struct StepRun
        {
            explicit StepRun(int users_value) : users(users_value) {}

            int users;
            Hit::HitOptions options;
            Hit::HitResult hit;
            std::atomic<bool> window_finished{false};
            std::atomic<bool> run_finished{false};
            std::uint64_t generator_ticks_start = 0;
            std::uint64_t generator_ticks_end = 0;
            Clock::time_point generator_time_start{};
            Clock::time_point generator_time_end{};
            std::jthread engine;
        };

        bool reserve_worker_slots(std::atomic<int> &active, int requested)
        {
            int current = active.load(std::memory_order_relaxed);
            while (current <= kMaxAnalyzeWorkers - requested)
            {
                if (active.compare_exchange_weak(current, current + requested,
                                                 std::memory_order_acq_rel,
                                                 std::memory_order_relaxed))
                    return true;
            }
            return false;
        }

        struct Options
        {
            std::string config_file;
            std::string url;
            std::string out_file;
            int timeout_ms = 10000;
            int port = 0;
            int max_users = 0;
            int start_users = 1;
            int step_users = 5;
            int step_seconds = 10;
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
                Logger::info(Utility::analyze_usage_text()+Utility::config_json());
                return 0;
            }
            if (argc < 3)
            {
                return usage_error("a JSON config file is required");
            }
            const std::string_view config_argument{argv[2]};
            if (Request::is_http_target(config_argument) ||
                config_argument.find("://") != std::string_view::npos)
            {
                return usage_error("unknown argument: " + std::string(config_argument));
            }
            options.config_file = argv[2];

            for (int i = 3; i < argc; ++i)
            {
                const std::string_view argument{argv[i]};
                if (argument == "-h" || argument == "--help")
                {
                    Logger::info(Utility::analyze_usage_text()+Utility::config_json());
                    return 0;
                }
                if (argument == "--json")
                {
                    options.json = true;
                    continue;
                }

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
                else if (argument == "--timeout")
                {
                    if (!read_int_value(argc, argv, i, argument, false, int_value, error))
                        return usage_error(error);
                    if (int_value < 100)
                        return usage_error(std::string(Colors::GREEN) + "--timeout" + Colors::RESET +
                                           " must be at least 100 ms");
                    options.timeout_ms = int_value;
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

        double total_traffic(const Scenario &scenario)
        {
            double total = 0.0;
            for (const Route &route : scenario.routes)
                total += route.traffic;
            return total;
        }

        std::vector<std::size_t> active_route_indices(const Scenario &scenario)
        {
            std::vector<std::size_t> indices;
            indices.reserve(scenario.routes.size());
            for (std::size_t i = 0; i < scenario.routes.size(); ++i)
            {
                if (scenario.routes[i].traffic > 0.0)
                    indices.push_back(i);
            }
            return indices;
        }

        std::string expected_status_text(const std::vector<int> &statuses)
        {
            if (statuses.empty())
                return "2xx";
            std::ostringstream out;
            for (std::size_t i = 0; i < statuses.size(); ++i)
            {
                if (i != 0)
                    out << ", ";
                out << statuses[i];
            }
            return out.str();
        }

        bool status_is_expected(const Route &route, int status)
        {
            if (route.expected_status.empty())
                return status >= 200 && status < 300;
            return std::find(route.expected_status.begin(), route.expected_status.end(), status) !=
                   route.expected_status.end();
        }

        Step make_step(const StepRun &run, const ResourceTrack::Summary &resources,
                       double ticks_per_second, const Limits &limits,
                       bool check_error_rate)
        {
            const Hit::HitResult &hit = run.hit;
            Step step;
            step.users = run.users;
            step.seconds = hit.seconds;
            step.ok = hit.completed;
            step.errors = hit.failed;
            step.late_requests = hit.late_requests;
            step.deadline_missed = hit.deadline_missed;
            const std::uint64_t attempts = step.ok + step.errors;
            step.error_pct = attempts == 0 ? 100.0 : 100.0 *
                static_cast<double>(step.errors) / static_cast<double>(attempts);
            step.rps = static_cast<double>(step.ok) / step.seconds;
            if (hit.latency.count() > 0)
            {
                step.mean_ms = hit.latency.mean_us() / 1000.0;
                step.p50_ms = hit.latency.percentile_us(50) / 1000.0;
                step.p95_ms = hit.latency.percentile_us(95) / 1000.0;
                step.p99_ms = hit.latency.percentile_us(99) / 1000.0;
            }
            step.server_cores = resources.cores;
            step.rss_kb = resources.rss_kb_max;
            const double generator_seconds = run.generator_time_start == Clock::time_point{}
                ? hit.seconds
                : std::chrono::duration<double>(
                      run.generator_time_end - run.generator_time_start).count();
            if (ticks_per_second > 0.0 && generator_seconds > 0.0 &&
                run.generator_ticks_end >= run.generator_ticks_start)
            {
                step.generator_cores = static_cast<double>(
                    run.generator_ticks_end - run.generator_ticks_start) /
                    ticks_per_second / generator_seconds;
            }

            for (const Hit::RouteResult &route_result : hit.routes)
            {
                RouteStep route_step;
                route_step.label = route_result.label;
                route_step.ok = route_result.ok;
                route_step.errors = route_result.errors;
                route_step.transport_errors = route_result.transport_errors;
                route_step.unexpected_status = route_result.unexpected_status;
                route_step.late_requests = route_result.late_requests;
                route_step.status = route_result.status;
                route_step.first_transport_error = route_result.first_error;
                const std::uint64_t route_attempts = route_step.ok + route_step.errors;
                route_step.share_pct = attempts == 0 ? 0.0 :
                    100.0 * static_cast<double>(route_attempts) /
                    static_cast<double>(attempts);
                route_step.samples = route_result.latency.count();
                if (route_step.samples > 0)
                {
                    route_step.p50_ms = route_result.latency.percentile_us(50) / 1000.0;
                    route_step.p95_ms = route_result.latency.percentile_us(95) / 1000.0;
                    route_step.p99_ms = route_result.latency.percentile_us(99) / 1000.0;
                }
                route_step.judged = false;
                step.routes.push_back(std::move(route_step));
            }

            step.verdict = judge(step, limits, check_error_rate);
            return step;
        }

        void write_route_json(std::ostringstream &out, const RouteStep &route)
        {
            out << "{\"label\":" << Request::json_string(route.label)
                << ",\"ok\":" << route.ok
                << ",\"errors\":" << route.errors
                << ",\"transport_errors\":" << route.transport_errors
                << ",\"unexpected_status\":" << route.unexpected_status
                << ",\"late_requests\":" << route.late_requests
                << ",\"status_counts\":{";
            bool first_status = true;
            for (const auto &[status, count] : route.status)
            {
                if (!first_status)
                    out << ',';
                first_status = false;
                out << Request::json_string(std::to_string(status)) << ':' << count;
            }
            out << "},\"first_transport_error\":";
            if (route.first_transport_error.empty())
                out << "null";
            else
                out << Request::json_string(route.first_transport_error);
            out << ",\"share_pct\":" << route.share_pct
                << ",\"samples\":" << route.samples
                << ",\"latency_ms\":{\"p50\":" << route.p50_ms
                << ",\"p95\":" << route.p95_ms
                << ",\"p99\":" << route.p99_ms << '}'
                << ",\"judged\":" << (route.judged ? "true" : "false") << '}';
        }

        void print_step_route_errors(std::ostream &out, const Scenario &scenario,
                                     const Step &step,
                                     const std::vector<std::size_t> &active_indices)
        {
            const bool has_errors = std::any_of(step.routes.begin(), step.routes.end(),
                [](const RouteStep &route) { return route.errors > 0; });
            if (!has_errors)
                return;

            out << '\n' << Colors::YELLOW << "Route errors at step ("
                << step.users << " users)" << Colors::RESET << '\n';
            for (std::size_t i = 0; i < step.routes.size(); ++i)
            {
                const RouteStep &route_result = step.routes[i];
                if (route_result.errors == 0)
                    continue;

                out << "  " << route_result.label << ": " << route_result.errors
                    << " errors (" << route_result.transport_errors << " transport, "
                    << route_result.unexpected_status << " unexpected status, "
                    << route_result.late_requests << " late)\n";
                if (!route_result.status.empty())
                {
                    out << "    HTTP status counts: ";
                    bool first_status = true;
                    for (const auto &[status, count] : route_result.status)
                    {
                        if (!first_status)
                            out << ", ";
                        first_status = false;
                        out << status << "=" << count;
                        if (i >= active_indices.size() ||
                            !status_is_expected(scenario.routes[active_indices[i]], status))
                            out << " (unexpected)";
                    }
                    out << '\n';
                }
                if (!route_result.first_transport_error.empty())
                    out << "    First transport error: " << route_result.first_transport_error << '\n';
            }
        }

        void print_step_late_routes(std::ostream &out, const Step &step)
        {
            const bool has_late = std::any_of(step.routes.begin(), step.routes.end(),
                [](const RouteStep &route)
                { return route.late_requests > 0 && route.errors == 0; });
            if (!has_late)
                return;

            out << '\n' << Colors::YELLOW << "Late responses at step ("
                << step.users << " users; counted in metrics)" << Colors::RESET << '\n';
            for (const RouteStep &route_result : step.routes)
            {
                if (route_result.late_requests == 0 || route_result.errors != 0)
                    continue;
                out << "  " << route_result.label << ": " << route_result.late_requests
                    << " late\n";
            }
        }

        void print_resolved_scenario(std::ostream &out, const Scenario &scenario)
        {
            const double weights = total_traffic(scenario);
            out << Colors::CYAN << "Resolved scenario" << Colors::RESET
                << "  " << scenario.base_url << '\n';
            for (const Route &route : scenario.routes)
            {
                out << "  " << Colors::GREEN << std::fixed << std::setprecision(2)
                    << route.traffic / weights * 100.0 << "%" << Colors::RESET
                    << "  " << route.label << '\n';
                for (const std::string &header : route.headers)
                {
                    out << "    " << header;
                    if (route.content_type_added &&
                        Request::has_header_named({header}, "content-type"))
                        out << " (added)";
                    out << '\n';
                }
                out << "    Body: " << route.body.size() << " bytes\n"
                    << "    Expected status: " << expected_status_text(route.expected_status)
                    << '\n';
            }
        }

        bool is_local_host(std::string host)
        {
            host = Utility::toLower(std::move(host));
            return host == "localhost" || host == "127.0.0.1" || host == "::1";
        }

        void print_route_table(std::ostream &out, const Scenario &scenario,
                               const Step *best, double max_error_pct,
                               const std::vector<std::size_t> &active_indices)
        {
            if (!best)
                return;
            const double weights = total_traffic(scenario);
            out << '\n' << Colors::CYAN << "Per-route mix at safe step ("
                << best->users << " users)" << Colors::RESET << '\n'
                << std::left << std::setw(38) << "Route"
                << std::right << std::setw(12) << "Configured"
                << std::setw(12) << "Achieved"
                << std::setw(10) << "p95 ms"
                << std::setw(10) << "Errors" << '\n';
            for (std::size_t i = 0; i < best->routes.size(); ++i)
            {
                const RouteStep &step_route = best->routes[i];
                const double configured = i < active_indices.size()
                    ? scenario.routes[active_indices[i]].traffic / weights * 100.0
                    : step_route.share_pct;
                const std::uint64_t attempts = step_route.ok + step_route.errors;
                const double error_pct = attempts == 0 ? 0.0 :
                    100.0 * static_cast<double>(step_route.errors) /
                    static_cast<double>(attempts);
                const bool over_error_limit = attempts > 0 && error_pct > max_error_pct;
                if (over_error_limit)
                    out << Colors::RED;
                out << std::left << std::setw(38) << step_route.label
                    << std::right << std::fixed << std::setprecision(1)
                    << std::setw(11) << configured << '%'
                    << std::setw(11) << step_route.share_pct << '%'
                    << std::setw(10);
                if (over_error_limit || step_route.samples == 0)
                    out << '-';
                else
                    out << step_route.p95_ms;
                if (over_error_limit || step_route.samples == 0)
                out << std::setw(10) << step_route.errors << "> max-rate ("<<max_error_pct<<" %)"
                    << Colors::RESET << '\n';
                else
                out << std::setw(10) << step_route.errors 
                    << Colors::RESET << '\n';
                if (std::abs(step_route.share_pct - configured) > 3.0)
                    out << Colors::YELLOW << "Warning: achieved share for " << step_route.label
                        << " differs from configured mix by more than 3 points"
                        << Colors::RESET << '\n';
            }
        }

        void print_table_header(std::ostream &out)
        {
            out << '\n' << Colors::BOLD_PURPLE
                << "Users  Req/s  Errors%  Late  p95 ms  CPU cores  Gen cores  RSS MB  Verdict        Failure reason\n"
                << Colors::GRAY
                << "-----  -----  -------  ----  ------  ---------  ---------  ------  ------------  ------------------------\n"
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
            case Verdict::CapacityLimit: return "global in-flight request cap reached";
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
                << (step.deadline_missed ? Colors::YELLOW : "") << std::setw(4)
                << (step.deadline_missed ? "late" : "") << Colors::RESET << "  "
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

        std::string json_report(const Options &options, const Scenario &scenario,
                                double idle_cores,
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
                << ",\"routes\":[";
            double total_traffic = 0.0;
            for (const Route &route : scenario.routes)
                total_traffic += route.traffic;
            for (std::size_t i = 0; i < scenario.routes.size(); ++i)
            {
                if (i != 0)
                    out << ',';
                const Route &route = scenario.routes[i];
                out << "{\"label\":" << Request::json_string(route.label)
                    << ",\"weight_pct\":" << route.traffic / total_traffic * 100.0 << '}';
            }
            out << "],\"port\":" << options.port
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
                    << ",\"late_requests\":" << step.late_requests
                    << ",\"deadline_missed\":" << (step.deadline_missed ? "true" : "false")
                    << ",\"error_pct\":" << step.error_pct
                    << ",\"latency_ms\":{\"mean\":" << step.mean_ms
                    << ",\"p50\":" << step.p50_ms
                    << ",\"p95\":" << step.p95_ms
                    << ",\"p99\":" << step.p99_ms << '}'
                    << ",\"server_cores\":" << step.server_cores
                    << ",\"generator_cores\":" << step.generator_cores
                    << ",\"rss_kb\":" << step.rss_kb
                    << ",\"routes\":[";
                for (std::size_t route_index = 0; route_index < step.routes.size(); ++route_index)
                {
                    if (route_index != 0)
                        out << ',';
                    write_route_json(out, step.routes[route_index]);
                }
                out << "],\"verdict\":"
                    << Request::json_string(name(step.verdict)) << '}';
            }
            out << "],\"summary\":{\"safe_users\":" << (best ? best->users : 0)
                << ",\"safe_rps\":" << (best ? best->rps : 0.0)
                << ",\"achieved_mix\":[";
            if (best)
            {
                for (std::size_t i = 0; i < best->routes.size(); ++i)
                {
                    if (i != 0)
                        out << ',';
                    const RouteStep &route = best->routes[i];
                    out << "{\"label\":" << Request::json_string(route.label)
                        << ",\"share_pct\":" << route.share_pct << '}';
                }
            }
            out << "],\"last_step\":";
            if (steps.empty())
            {
                out << "null";
            }
            else
            {
                const Step &last_step = steps.back();
                out << "{\"users\":" << last_step.users
                    << ",\"verdict\":" << Request::json_string(name(last_step.verdict))
                    << ",\"late_requests\":" << last_step.late_requests
                    << ",\"deadline_missed\":"
                    << (last_step.deadline_missed ? "true" : "false")
                    << ",\"routes\":[";
                for (std::size_t i = 0; i < last_step.routes.size(); ++i)
                {
                    if (i != 0)
                        out << ',';
                    write_route_json(out, last_step.routes[i]);
                }
                out << "]}";
            }
            out << ",\"stopped_by\":";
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
            else if (stopped_by == Verdict::CapacityLimit)
                out << Colors::RED << "global in-flight worker cap ("
                    << kMaxAnalyzeWorkers << ") reached" << Colors::RESET << '\n';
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

        int run(const Options &options, const Scenario &scenario)
        {
            g_stop.store(false, std::memory_order_relaxed);
            register_signal_handlers(on_signal);
            std::ostream &display = options.json ? std::cerr : std::cout;
            print_resolved_scenario(display, scenario);
            const std::vector<std::size_t> active_indices = active_route_indices(scenario);
            for (const Route &route : scenario.routes)
            {
                if (route.traffic <= 0.0)
                    display << Colors::YELLOW << "Warning: route " << route.label
                            << " has 0% traffic; no requests will be sent to it."
                            << Colors::RESET << '\n';
            }

            if (!is_local_host(scenario.base.host))
            {
                display << Colors::YELLOW
                        << "Warning: resource numbers come from the local process listening on --port, "
                           "not from remote server " << scenario.base.host
                        << Colors::RESET << '\n';
            }

            std::vector<Hit::HitRoute> hit_routes;
            std::vector<double> route_weights;
            hit_routes.reserve(active_indices.size());
            route_weights.reserve(active_indices.size());
            for (std::size_t route_index : active_indices)
            {
                const Route &route = scenario.routes[route_index];
                Hit::HitRoute hit_route;
                hit_route.label = route.label;
                hit_route.wire_request = build_route_request(scenario, route);
                hit_route.head = route.head;
                hit_route.expected_status = route.expected_status;
                hit_route.weight = route.traffic;
                hit_routes.push_back(std::move(hit_route));
                route_weights.push_back(route.traffic);
            }

            for (std::size_t route_index : active_indices)
            {
                const Route &route = scenario.routes[route_index];
                HttpClient probe(scenario.base.host, scenario.base.port, options.timeout_ms);
                const HttpResult response = probe.send_with_timeout(
                    build_route_request(scenario, route), route.head, options.timeout_ms);
                if (!response.ok)
                    return fail("route " + route.label + ": request failed: " + response.error);
                const bool expected = route.expected_status.empty()
                    ? response.status >= 200 && response.status < 300
                    : std::find(route.expected_status.begin(), route.expected_status.end(),
                                response.status) != route.expected_status.end();
                if (!expected)
                {
                    return fail("route " + route.label + ": got " +
                                std::to_string(response.status) + ", expected " +
                                expected_status_text(route.expected_status));
                }
            }

            if (options.warmup_requests > 0)
            {
                display << Colors::CYAN << "Sending " << options.warmup_requests
                        << " warm-up request(s); validating responses before measurement."
                        << Colors::RESET << '\n';
                HttpClient warmup_client(scenario.base.host, scenario.base.port,
                                         options.timeout_ms);
                Hit::MixScheduler warmup_scheduler(route_weights);
                std::uint64_t warmup_ok = 0;
                std::uint64_t warmup_errors = 0;
                std::string first_warmup_error;
                for (int request_index = 0; request_index < options.warmup_requests; ++request_index)
                {
                    const Route &route = scenario.routes[active_indices[
                        static_cast<std::size_t>(warmup_scheduler.next())]];
                    const HttpResult response = warmup_client.send_with_timeout(
                        build_route_request(scenario, route), route.head, options.timeout_ms);
                    std::string request_error;
                    if (!response.ok)
                    {
                        request_error = "route " + route.label + ": " + response.error;
                    }
                    else if (!status_is_expected(route, response.status))
                    {
                        request_error = "route " + route.label + ": got " +
                            std::to_string(response.status) + ", expected " +
                            expected_status_text(route.expected_status);
                    }

                    if (request_error.empty())
                    {
                        ++warmup_ok;
                    }
                    else
                    {
                        ++warmup_errors;
                        if (first_warmup_error.empty())
                            first_warmup_error = std::move(request_error);
                    }

                    if (isEscapePressed())
                        g_stop.store(true, std::memory_order_relaxed);
                    if (g_stop.load(std::memory_order_relaxed))
                        return fail("stopped before any analysis step completed");
                }
                const double warmup_error_pct = 100.0 *
                    static_cast<double>(warmup_errors) /
                    static_cast<double>(options.warmup_requests);
                const bool warmup_failed = options.warmup_requests == 1
                    ? warmup_errors > 0
                    : warmup_error_pct > options.max_error_pct;
                if (warmup_failed)
                {
                    std::ostringstream message;
                    message << "warm-up failed: " << warmup_errors << "/"
                            << options.warmup_requests << " request(s) failed ("
                            << std::fixed << std::setprecision(2) << warmup_error_pct
                            << "% error rate; --max-errors " << options.max_error_pct
                            << "%); " << first_warmup_error;
                    return fail(message.str());
                }

                display << Colors::CYAN << "Warm-up passed: " << warmup_ok << "/"
                        << options.warmup_requests << " succeeded, " << warmup_errors
                        << " failed (" << std::fixed << std::setprecision(2)
                        << warmup_error_pct << "% error rate)."
                        << Colors::RESET << '\n';
            }

            ResourceTrack track(options.port, 1000);
            std::string error;
            if (!track.start(error))
                return fail(error);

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

            const double ticks_per_second =
                static_cast<double>(WindowSampler::cpu_clock_ticks_per_second());
            auto self_ticks = []
            {
                return read_proc(self_pid(), false, false).ticks;
            };

            Limits limits;
            limits.max_error_pct = options.max_error_pct;
            std::vector<std::unique_ptr<StepRun>> runs;
            std::vector<Step> steps;
            std::size_t good = 0;
            Verdict stopped_by = Verdict::Ok;
            std::atomic<int> reserved_workers{0};

            const auto error_limit_exceeded = [&](const Hit::HitResult &hit)
            {
                const std::uint64_t attempts = hit.completed + hit.failed;
                if (attempts == 0)
                    return true;
                const double error_pct = 100.0 * static_cast<double>(hit.failed) /
                                         static_cast<double>(attempts);
                return error_pct > limits.max_error_pct;
            };

            for (int users = options.start_users;
                 users <= options.max_users && !g_stop.load(std::memory_order_relaxed);)
            {
                bool stop_before_next_window = false;
                for (std::size_t index = 0; index + 1 < runs.size(); ++index)
                {
                    const StepRun &prior = *runs[index];
                    if (!prior.run_finished.load(std::memory_order_acquire))
                        continue;
                    if (!prior.hit.error.empty())
                    {
                        stopped_by = Verdict::TargetGone;
                        stop_before_next_window = true;
                        break;
                    }
                    if (index != 0 && error_limit_exceeded(prior.hit))
                    {
                        stopped_by = Verdict::Errors;
                        stop_before_next_window = true;
                        break;
                    }
                }
                if (stop_before_next_window)
                    break;

                if (!reserve_worker_slots(reserved_workers, users))
                {
                    stopped_by = Verdict::CapacityLimit;
                    display << Colors::RED << "Stopped ramp: the global in-flight request cap ("
                            << kMaxAnalyzeWorkers << ") cannot reserve " << users
                            << " workers for the next window." << Colors::RESET << '\n';
                    break;
                }

                auto run = std::make_unique<StepRun>(users);
                run->options.url = scenario.base_url;
                run->options.concurrency = users;
                run->options.routes = hit_routes;
                run->options.step_time_s = static_cast<double>(options.step_seconds);
                run->options.settle_s = static_cast<double>(options.settle_seconds);
                run->options.think_ms = options.think_ms;
                run->options.timeout_ms = options.timeout_ms;
                run->options.quiet = true;
                run->options.stop = &g_stop;
                StepRun *run_ptr = run.get();
                run->options.on_measure_start = [run_ptr, &self_ticks]
                {
                    run_ptr->generator_ticks_start = self_ticks();
                    run_ptr->generator_time_start = Clock::now();
                };
                run->options.on_window_end = [run_ptr]
                {
                    run_ptr->window_finished.store(true, std::memory_order_release);
                };
                runs.push_back(std::move(run));

                run_ptr->engine = std::jthread([run_ptr, &reserved_workers, &self_ticks]
                {
                    run_ptr->hit = Hit::execute_hit(run_ptr->options);
                    run_ptr->generator_time_end = Clock::now();
                    run_ptr->generator_ticks_end = self_ticks();
                    reserved_workers.fetch_sub(run_ptr->users, std::memory_order_release);
                    run_ptr->run_finished.store(true, std::memory_order_release);
                });

                while (!run_ptr->window_finished.load(std::memory_order_acquire) &&
                       !run_ptr->run_finished.load(std::memory_order_acquire))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    if (isEscapePressed())
                        g_stop.store(true, std::memory_order_relaxed);
                    if (track.target_gone())
                    {
                        stopped_by = Verdict::TargetGone;
                        g_stop.store(true, std::memory_order_relaxed);
                    }
                }

                for (int grace = 0;
                     run_ptr->window_finished.load(std::memory_order_acquire) &&
                     !run_ptr->run_finished.load(std::memory_order_acquire) && grace < 10;
                     ++grace)
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));

                if (track.target_gone())
                    stopped_by = Verdict::TargetGone;
                if (stopped_by == Verdict::TargetGone || g_stop.load(std::memory_order_relaxed))
                    break;
                if (run_ptr->run_finished.load(std::memory_order_acquire) &&
                    !run_ptr->hit.error.empty())
                {
                    stopped_by = Verdict::TargetGone;
                    break;
                }
                if (run_ptr->run_finished.load(std::memory_order_acquire) &&
                    run_ptr->hit.interrupted)
                    break;
                if (runs.size() > 1 &&
                    run_ptr->run_finished.load(std::memory_order_acquire) &&
                    error_limit_exceeded(run_ptr->hit))
                {
                    stopped_by = Verdict::Errors;
                    break;
                }

                if (!run_ptr->run_finished.load(std::memory_order_acquire))
                    display << Colors::YELLOW << "Window closed for " << users
                            << " users; pending requests will update this step after response/timeout."
                            << Colors::RESET << '\n';

                const int remaining_users = options.max_users - users;
                if (remaining_users <= 0)
                    break;
                users += std::min(options.step_users, remaining_users);
            }

            for (const auto &run : runs)
            {
                while (!run->run_finished.load(std::memory_order_acquire))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    if (isEscapePressed())
                        g_stop.store(true, std::memory_order_relaxed);
                    if (track.target_gone())
                    {
                        stopped_by = Verdict::TargetGone;
                        g_stop.store(true, std::memory_order_relaxed);
                    }
                }
                if (run->engine.joinable())
                    run->engine.join();
            }

            for (const auto &run : runs)
            {
                const Hit::HitResult &hit = run->hit;
                if (!hit.error.empty())
                {
                    if (stopped_by == Verdict::Ok)
                        stopped_by = Verdict::TargetGone;
                    continue;
                }
                if (hit.interrupted)
                    continue;

                const ResourceTrack::Summary resources =
                    track.summarize(hit.measure_start, hit.measure_end);
                steps.push_back(make_step(*run, resources, ticks_per_second, limits,
                                          !steps.empty()));
            }

            bool clean_prefix = true;
            for (const Step &step : steps)
            {
                if (clean_prefix && step.verdict == Verdict::Ok)
                    ++good;
                else
                    clean_prefix = false;
            }

            track.stop();

            print_table_header(display);
            for (const Step &step : steps)
                print_step(display, step);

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
                print_summary(display, options, idle_cores, good, stopped_by,
                              g_stop.load(std::memory_order_relaxed), generator_peak,
                              cpu_fit, cpu_model.median_fallback, memory_fit, best);
            else if (generator_peak > 0.25 * options.cores)
                std::cerr << Colors::YELLOW << "Warning: Scalora itself used "
                          << std::fixed << std::setprecision(2) << generator_peak
                          << " cores; results partly measure the load generator"
                          << Colors::RESET << '\n';

            if (options.think_ms == 0 && options.json)
                std::cerr << Colors::GRAY
                          << "Note: no --think-time: \"users\" are back-to-back clients; real users pause, so expect more"
                          << Colors::RESET << '\n';

            print_route_table(display, scenario, best, options.max_error_pct, active_indices);
            for (const Step &step : steps)
                print_step_route_errors(display, scenario, step, active_indices);
            for (const Step &step : steps)
                print_step_late_routes(display, step);
            const std::string report = json_report(options, scenario, idle_cores, steps, good,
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
            if (stopped_by == Verdict::CapacityLimit)
                return 1;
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
        Scenario scenario;
        if (!load_scenario(options.config_file, scenario, error))
            return fail(error);
        options.url = scenario.base_url;
        return run(options, scenario);
    }
}
