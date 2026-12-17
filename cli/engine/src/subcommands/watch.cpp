#include "../../headers/watch.hpp"
#include "../../headers/window.hpp"
#include "../../headers/utility.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/logger.hpp"
#include "../../headers/exit.hpp"
#include "../../headers/signal.hpp"
#include <string_view>
#include <string>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <iostream>


static std::atomic<bool> g_stop{false};
static void on_signal(int) { g_stop = true; }

static double mb(long kb) { return kb < 0 ? 0.0 : kb / 1024.0; }

static const char *metric_label(MemMetric m)
{
    switch (m)
    {
    case MemMetric::Pss:     return "PSS";
    case MemMetric::Private: return "PRIVATE";
    case MemMetric::Rss:     return "RSS";
    }
    return "RSS";
}

static void print_json(const Window &w)
{
    std::printf(
        "{\"v\":2,\"t\":%.2f,\"window_ms\":%.1f,\"sub_samples\":%d,"
        "\"cpu_s\":%.3f,\"cpu_cores\":%.3f,"
        "\"mem_metric\":\"%s\","
        "\"mem_kb\":{\"last\":%ld,\"avg\":%ld,\"max\":%ld},"
        "\"rss_kb\":{\"last\":%ld,\"avg\":%ld,\"max\":%ld},"
        "\"hwm_kb\":%ld,\"threads\":{\"last\":%ld,\"max\":%ld},"
        "\"fds\":{\"last\":%ld,\"max\":%ld},"
        "\"workers\":%d,\"appeared\":%d,\"vanished\":%d,"
        "\"restarted\":%s,\"cpu_undercounted\":%s}",
        w.start_s, w.len_ms, w.sub_samples, w.cpu_seconds, w.cpu_cores,
        mem_metric_name(w.mem_metric),
        w.mem_kb.last, w.mem_kb.avg, w.mem_kb.max,
        w.rss_kb.last, w.rss_kb.avg, w.rss_kb.max,
        w.hwm_kb_max, w.threads.last, w.threads.max, w.fds.last, w.fds.max,
        w.workers, w.appeared, w.vanished,
        w.restarted ? "true" : "false", w.cpu_undercounted ? "true" : "false");
}

static void print_table_header(const Window &w)
{
    const char *metric = metric_label(w.mem_metric);
    const std::string avg_label = std::string(metric) + "_AVG";
    const std::string max_label = std::string(metric) + "_MAX";
    std::printf("%7s %6s %6s %11s %11s %9s %8s %6s %5s\n",
                "START", "LEN_MS", "CORES", avg_label.c_str(), max_label.c_str(),
                "RSS_LAST", "THREADS", "FDS", "PROCS");
}

static void print_row(const Window &w)
{
    char churn[32] = "";
    if (w.appeared || w.vanished)
        std::snprintf(churn, sizeof churn, "+%d/-%d", w.appeared, w.vanished);
    std::printf("%6.0fs %6.0f %6.2f %11.1f %11.1f %9.1f %8ld %6ld %5d %-7s%s\n",
                w.start_s, w.len_ms, w.cpu_cores,
                mb(w.mem_kb.avg), mb(w.mem_kb.max), mb(w.rss_kb.last),
                w.threads.last, w.fds.last, w.workers, churn,
                w.restarted ? " RESTARTED" : (w.cpu_undercounted ? " cpu-low" : ""));
}

namespace Watch
{
    static int usage_error(const std::string &message)
    {
        return Utility::usage_error(message, "watch");
    }

    int watch_command(int argc, char **argv)
    {
        WatchOptions options;
        bool has_port = false;

        for (int i = 2; i < argc; ++i)
        {
            const std::string_view argument{argv[i]};

            if (argument == "-h" || argument == "--help")
            {
                Logger::info(Utility::watch_usage_text());
                return 0;
            }

            if (argument == "--json")
            {
                options.json = true;
                continue;
            }

            if (argument == "--port" || argument == "--interval" || argument == "-n")
            {
                const bool is_port = argument == "--port";
                const bool is_interval = argument == "--interval";

                if (i + 1 >= argc)
                {
                    return usage_error("missing value for " +
                                                std::string(Colors::RED) +
                                                std::string(argument));
                }

                int value = 0;

                const std::string_view value_text{argv[++i]};
                bool valid_value = false;
                if (argument == "-n")
                {
                    const auto parsed = std::from_chars(
                        value_text.data(), value_text.data() + value_text.size(), value);
                    valid_value = !value_text.empty() && parsed.ec == std::errc{} &&
                                  parsed.ptr == value_text.data() + value_text.size() &&
                                  value >= 0;
                }
                else
                {
                    valid_value = Utility::parse_positive_int(value_text, value);
                }

                if (!valid_value)
                {
                    return usage_error(
                        std::string(Colors::RED) +
                        std::string(argument) +
                        std::string(Colors::RESET) +
                        (argument == "-n" ? " must be a non-negative integer"
                                           : " must be a positive integer"));
                }

                if (is_port)
                {
                    if (value > 65535)
                    {
                        return usage_error(
                            std::string(Colors::GREEN) +
                            "--port" + Colors::RESET +
                            " must be between 1 and 65535");
                    }

                    options.port = value;
                    has_port = true;
                }
                else if (is_interval)
                {
                    options.interval_ms = value;
                }
                else
                {
                    options.windows = value;
                }

                continue;
            }

            return usage_error(
                std::string(Colors::GRAY) +
                "unknown argument: " + std::string(argument));
        }

        if (!has_port)
        {
            return usage_error(
                std::string(Colors::GREEN) +
                "--port" + Colors::RESET +
                " is required for " + Colors::GREEN + "watch");
        }

        options.sub_interval_ms = std::max(1, options.interval_ms / 10);

        return run_watch(options);
    }

    int run_watch(const WatchOptions &o)
    {
        register_signal_handlers(on_signal);

        if (o.interval_ms < 200)
            Logger::warning(std::string("windows under 200 ms make CPU readings coarse "
                                        "(one clock tick is usually 10 ms)"));

        WindowSampler sampler(o.port, o.sub_interval_ms);
        std::string err;
        if (!sampler.prime(err))
        {
            Logger::error(err);
            return 1;
        }

        if (o.json)
            std::printf("[");

        if (!o.json)
        {
            std::cout
                << "Watching port " << Colors::GREEN << o.port
                << Colors::RESET << ", window " << Colors::GREEN << o.interval_ms
                << Colors::RESET << " ms, ";
            if (o.windows == 0)
                std::cout << "until " << Colors::RED << "ESC" << Colors::RESET << ", ";
            else
                std::cout << "for " << Colors::GREEN << o.windows
                          << Colors::RESET << " windows, ";
            std::cout << "gauges every " << Colors::GREEN << o.sub_interval_ms
                << Colors::GRAY << " ms (press " << Colors::RED << "ESC"
                << Colors::GRAY << " to stop)\n\n"
                << Colors::RESET;
        }
        else
        {
            std::cerr << "Press ESC to stop\n";
        }

        bool header_printed = false;
        long peak_rss = 0, peak_mem = 0;
        bool have_metric = false;
        MemMetric run_metric = MemMetric::Rss;
        double total_cpu = 0, total_ms = 0;
        int windows = 0, restarts = 0;

        while (!g_stop && (o.windows == 0 || windows < o.windows))
        {
            if (isEscapePressed())
            {
                break;
            }
            WindowResult r = sampler.run_window(o.interval_ms, g_stop);
            if (r.status == WindowStatus::Stopped)
                break;
            if (r.status == WindowStatus::TargetGone)
            {
                std::cerr << "scalora: target stopped listening\n";
                break;
            }
            const Window &w = r.w;
            if (o.json)
            {
                if (windows > 0)
                    std::printf(",");
                print_json(w);
            }
            else
            {
                if (!header_printed)
                {
                    if (w.mem_metric == MemMetric::Rss)
                        std::cout << "Memory metric: RSS (PSS/private memory unavailable; using RSS fallback)\n";
                    else
                        std::cout << "Memory metric: " << metric_label(w.mem_metric)
                                  << " (headline); RSS shown for comparison\n";
                    print_table_header(w);
                    header_printed = true;
                }
                print_row(w);
            }
            std::fflush(stdout);

            ++windows;
            if (!have_metric)
            {
                run_metric = w.mem_metric;
                have_metric = true;
            }
            if (w.restarted)
                ++restarts;
            peak_rss = std::max(peak_rss, w.hwm_kb_max); // kernel peak, not just samples
            peak_rss = std::max(peak_rss, w.rss_kb.max);
            peak_mem = std::max(peak_mem, w.mem_kb.max);
            total_cpu += w.cpu_seconds;
            total_ms += w.len_ms;
        }

        if (!o.json && windows > 0)
        {
            Logger::success("");
            std::printf("%d windows over %.1f s: CPU %.2f core-seconds (%.2f cores avg), "
                        "peak %s %.1f MB",
                        windows, total_ms / 1000.0, total_cpu,
                        total_ms > 0 ? total_cpu / (total_ms / 1000.0) : 0.0,
                        metric_label(run_metric), mb(peak_mem));
            if (run_metric != MemMetric::Rss)
                std::printf(", peak RSS %.1f MB", mb(peak_rss));
            std::printf("%s\n", restarts ? ", target restarted during the run" : "");
        }
        if (o.json)
        {
            std::printf("]\n");
            std::fflush(stdout);
        }
        return 0;
    }

}
