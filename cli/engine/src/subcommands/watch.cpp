#include "../../headers/watch.hpp"
#include "../../headers/window.hpp"
#include "../../headers/utility.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/logger.hpp"
#include "../../headers/exit.hpp"
#include "../../headers/colors.hpp"
#include <string_view>
#include <string>
#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <signal.h>

static std::atomic<bool> g_stop{false};
static void on_signal(int) { g_stop = true; }

static double mb(long kb) { return kb < 0 ? 0.0 : kb / 1024.0; }

static void print_json(const Window &w)
{
    std::printf(
        "{\"v\":1,\"t\":%.2f,\"window_ms\":%.1f,\"sub_samples\":%d,"
        "\"cpu_s\":%.3f,\"cpu_cores\":%.3f,"
        "\"rss_kb\":{\"last\":%ld,\"avg\":%ld,\"max\":%ld},"
        "\"pss_kb\":{\"last\":%ld,\"avg\":%ld,\"max\":%ld},"
        "\"hwm_kb\":%ld,\"threads\":{\"last\":%ld,\"max\":%ld},"
        "\"fds\":{\"last\":%ld,\"max\":%ld},"
        "\"workers\":%d,\"appeared\":%d,\"vanished\":%d,"
        "\"restarted\":%s,\"cpu_undercounted\":%s}\n",
        w.start_s, w.len_ms, w.sub_samples, w.cpu_seconds, w.cpu_cores,
        w.rss_kb.last, w.rss_kb.avg, w.rss_kb.max,
        w.pss_kb.last, w.pss_kb.avg, w.pss_kb.max,
        w.hwm_kb_max, w.threads.last, w.threads.max, w.fds.last, w.fds.max,
        w.workers, w.appeared, w.vanished,
        w.restarted ? "true" : "false", w.cpu_undercounted ? "true" : "false");
}

static void print_row(const Window &w)
{
    char churn[32] = "";
    if (w.appeared || w.vanished)
        std::snprintf(churn, sizeof churn, "+%d/-%d", w.appeared, w.vanished);
    std::printf("%6.0fs %6.0f %6.2f %9.1f %9.1f %9.1f %8ld %6ld %5d %-7s%s\n",
                w.start_s, w.len_ms, w.cpu_cores,
                mb(w.pss_kb.avg >= 0 ? w.pss_kb.avg : w.rss_kb.avg),
                mb(w.pss_kb.max >= 0 ? w.pss_kb.max : w.rss_kb.max),
                mb(w.rss_kb.last), w.threads.last, w.fds.last, w.workers, churn,
                w.restarted ? " RESTARTED" : (w.cpu_undercounted ? " cpu-low" : ""));
}

namespace Watch
{

    WatchOptions watch;

    int watch_command(int argc, char **argv)
    {
        bool has_port = false;

        for (int i = 2; i < argc; ++i)
        {
            const std::string_view argument{argv[i]};

            if (argument == "--json")
            {
                watch.json = true;
                continue;
            }

            if (argument == "--port" || argument == "--interval")
            {
                const bool is_port = argument == "--port";

                if (i + 1 >= argc)
                {
                    return Utility::usage_error("missing value for " +
                                                std::string(Colors::RED) +
                                                std::string(argument));
                }

                int value = 0;

                if (!Utility::parse_positive_int(argv[++i], value))
                {
                    return Utility::usage_error(
                        std::string(Colors::RED) +
                        std::string(argument) +
                        std::string(Colors::RESET) +
                        " must be a positive integer");
                }

                if (is_port)
                {
                    if (value > 65535)
                    {
                        return Utility::usage_error(
                            std::string(Colors::GREEN) +
                            "--port" + Colors::RESET +
                            " must be between 1 and 65535");
                    }

                    watch.port = value;
                    has_port = true;
                }
                else
                {
                    watch.interval_ms = value;
                }

                continue;
            }

            return Utility::usage_error(
                std::string(Colors::GRAY) +
                "unknown argument: " + std::string(argument));
        }

        if (!has_port)
        {
            return Utility::usage_error(
                std::string(Colors::GREEN) +
                "--port" + Colors::RESET +
                " is required for " + Colors::GREEN + "watch");
        }

        watch.sub_interval_ms = watch.interval_ms / 10;

        return run_watch(watch);
    }

    int run_watch(const WatchOptions &o)
    {
        struct sigaction sa{};
        sa.sa_handler = on_signal;
        sigaction(SIGINT, &sa, nullptr);
        sigaction(SIGTERM, &sa, nullptr);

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

        if (!o.json)
        {
            std::cout
                << "Watching port " << Colors::GREEN << o.port
                << Colors::RESET << ", window " << Colors::GREEN << o.interval_ms
                << Colors::RESET << " ms, gauges every " << Colors::GREEN << o.sub_interval_ms
                << Colors::GRAY << " ms (press " << Colors::RED << "ESC"
                << Colors::GRAY << " to stop)\n\n"
                << Colors::RESET;
            std::printf("%7s %6s %6s %9s %9s %9s %8s %6s %5s\n",
                        "START", "LEN_MS", "CORES", "MEM_AVG", "MEM_MAX", "RSS_LAST",
                        "THREADS", "FDS", "PROCS");
        }

        long peak_rss = 0, peak_pss = -1;
        double total_cpu = 0, total_ms = 0;
        int windows = 0, restarts = 0;

        while (!g_stop)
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
            o.json ? print_json(w) : print_row(w);
            std::fflush(stdout);

            ++windows;
            if (w.restarted)
                ++restarts;
            peak_rss = std::max(peak_rss, w.hwm_kb_max); // kernel peak, not just samples
            peak_rss = std::max(peak_rss, w.rss_kb.max);
            peak_pss = std::max(peak_pss, w.pss_kb.max);
            total_cpu += w.cpu_seconds;
            total_ms += w.len_ms;
        }

        if (!o.json && windows > 0)
        {
            Logger::success("");
            std::printf("%d windows over %.1f s: CPU %.2f core-seconds (%.2f cores avg), "
                        "peak RSS %.1f MB",
                        windows, total_ms / 1000.0, total_cpu,
                        total_ms > 0 ? total_cpu / (total_ms / 1000.0) : 0.0, mb(peak_rss));
            if (peak_pss >= 0)
                std::printf(", peak PSS %.1f MB", mb(peak_pss));
            std::printf("%s\n", restarts ? ", target restarted during the run" : "");
        }
        return 0;
    }

}