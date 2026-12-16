#pragma once
// One measurement window: counters as deltas over the window, gauges as last/avg/max.
#include <atomic>
#include <chrono>
#include <map>
#include <set>
#include <string>

struct Stat3 {                    // a gauge summarized over one window
    long last = -1, avg = -1, max = -1;   // -1 = unavailable
};

enum class MemMetric { Pss, Private, Rss };

inline const char* mem_metric_name(MemMetric m) {
    switch (m) {
    case MemMetric::Pss:     return "pss";
    case MemMetric::Private: return "private";
    case MemMetric::Rss:     return "rss";
    }
    return "rss";
}

struct Window {
    double start_s = 0;           // seconds since the sampler was created
    double len_ms = 0;            // REAL elapsed time, not the requested interval
    int    sub_samples = 0;       // gauge reads inside the window

    // counters (end minus start, only for PIDs present at both edges)
    double cpu_seconds = 0;
    double cpu_cores = 0;         // cpu_seconds / window length; 1.0 = one full core

    // gauges (summed over the process tree at each sub-sample)
    Stat3 mem_kb;                 // headline memory metric (PSS, private, or RSS fallback)
    MemMetric mem_metric = MemMetric::Rss;
    Stat3 rss_kb;
    long  hwm_kb_max = 0;         // kernel peak RSS (Windows: peak working set)
    Stat3 threads, fds;

    // churn
    int workers = 0;              // processes at the end edge
    int appeared = 0, vanished = 0;
    bool restarted = false;       // root PID set changed completely: counters reset
    bool cpu_undercounted = false;// workers vanished, so their last CPU is missing
};

enum class WindowStatus { Ok, TargetGone, Stopped };
struct WindowResult { WindowStatus status = WindowStatus::Ok; Window w; };

class WindowSampler {
public:
    // sub_interval_ms: how often gauges are read inside a window (counters only at edges).
    WindowSampler(int port, int sub_interval_ms);

    // Takes the first edge reading. False (with `error`) if nothing listens on the port.
    bool prime(std::string& error);

    // Measures one window of interval_ms. Window N+1 starts at the exact instant
    // window N ended, so windows never overlap or leave gaps.
    WindowResult run_window(int interval_ms, const std::atomic<bool>& stop);

private:
    using Clock = std::chrono::steady_clock;
    struct Edge {
        Clock::time_point t;
        std::set<int> roots;
        struct P { unsigned long long ticks = 0, start = 0; };
        std::map<int, P> procs;
    };
    bool take_edge(Edge& e);
    // Defined by the OS-specific window.cpp/window_windows.cpp implementation.
    static long cpu_clock_ticks_per_second();

    int port_, sub_ms_;
    Clock::time_point t0_;
    Edge prev_;
};
