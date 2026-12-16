#include "../../headers/window.hpp"
#include "../../headers/proc.hpp"
#include <algorithm>
#include <numeric>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;

// Windows process CPU times are measured in 100-nanosecond units.
long WindowSampler::cpu_clock_ticks_per_second()
{
    return 10'000'000;
}

WindowSampler::WindowSampler(int port, int sub_interval_ms)
    : port_(port), sub_ms_(sub_interval_ms), t0_(Clock::now()) {}

// Edge = who is in the tree right now, plus their counters.
bool WindowSampler::take_edge(Edge &e)
{
    e.t = Clock::now();
    e.roots = pids_for_inodes(listening_inodes(port_));
    e.procs.clear();
    if (e.roots.empty())
        return false;
    for (int pid : process_tree(e.roots))
    {
        ProcSnapshot s = read_proc(pid, false, false);
        if (s.ok)
            e.procs[pid] = {s.ticks, s.start_ticks}; // vanished mid-read: skipped
    }
    return !e.procs.empty();
}

bool WindowSampler::prime(std::string &error)
{
    if (!take_edge(prev_))
    {
        error = "nothing is listening on port " + std::to_string(port_) +
                " (is the server running, as your user?)";
        return false;
    }
    t0_ = prev_.t;
    return true;
}

namespace
{
    struct Gauges
    {
        long rss = 0, hwm = 0, pss = -1, priv = -1, threads = 0, fds = -1;
    };

    Gauges read_gauges(const std::set<int> &roots, bool &any)
    {
        Gauges g;
        any = false;
        bool pss_ok = true, priv_ok = true;
        long pss_sum = 0, priv_sum = 0;
        for (int pid : process_tree(roots))
        {
            ProcSnapshot s = read_proc(pid, true, true);
            if (!s.ok)
                continue; // worker exited: skip quietly
            any = true;
            g.rss += s.rss_kb;
            g.hwm += s.hwm_kb;
            g.threads += s.threads;
            if (s.pss_kb >= 0) pss_sum += s.pss_kb; else pss_ok = false;
            if (s.private_kb >= 0) priv_sum += s.private_kb; else priv_ok = false;
            if (s.fds >= 0)
                g.fds = (g.fds < 0 ? 0 : g.fds) + s.fds;
        }
        if (any)
        {
            if (pss_ok) g.pss = pss_sum;
            if (priv_ok) g.priv = priv_sum;
        }
        return g;
    }

    Stat3 summarize(const std::vector<long> &v)
    {
        Stat3 s;
        if (v.empty())
            return s;
        s.last = v.back();
        s.max = *std::max_element(v.begin(), v.end());
        s.avg = std::accumulate(v.begin(), v.end(), 0L) / static_cast<long>(v.size());
        return s;
    }
} // namespace

WindowResult WindowSampler::run_window(int interval_ms, const std::atomic<bool> &stop)
{
    WindowResult r;
    const Edge start = prev_; // reuse last end edge: no gap
    const auto interval = std::chrono::milliseconds(interval_ms);
    const auto sub = std::chrono::milliseconds(sub_ms_);

    // Gauges are read several times inside the window; counters only at the edges.
    std::vector<long> rss, pss, priv, thr, fds, hwm;
    for (auto planned = std::min(sub, interval);; planned = std::min(planned + sub, interval))
    {
        std::this_thread::sleep_until(start.t + planned);
        if (stop)
        {
            r.status = WindowStatus::Stopped;
            return r;
        }
        bool any = false;
        Gauges g = read_gauges(start.roots, any);
        if (any)
        {
            rss.push_back(g.rss);
            thr.push_back(g.threads);
            hwm.push_back(g.hwm);
            if (g.pss >= 0)
                pss.push_back(g.pss);
            if (g.priv >= 0)
                priv.push_back(g.priv);
            if (g.fds >= 0)
                fds.push_back(g.fds);
        }
        if (planned >= interval)
            break;
    }

    Edge end;
    if (!take_edge(end))
    {
        r.status = WindowStatus::TargetGone;
        return r;
    }

    Window &w = r.w;
    w.start_s = std::chrono::duration<double>(start.t - t0_).count();
    w.len_ms = std::chrono::duration<double, std::milli>(end.t - start.t).count();
    w.sub_samples = static_cast<int>(rss.size());
    w.rss_kb = summarize(rss);
    w.threads = summarize(thr);
    w.fds = summarize(fds);
    w.hwm_kb_max = hwm.empty() ? 0 : *std::max_element(hwm.begin(), hwm.end());
    if (!priv.empty() && priv.size() == rss.size())
    {
        w.mem_metric = MemMetric::Private;
        w.mem_kb = summarize(priv);
    }
    else if (!pss.empty() && pss.size() == rss.size())
    {
        w.mem_metric = MemMetric::Pss;
        w.mem_kb = summarize(pss);
    }
    else
    {
        w.mem_metric = MemMetric::Rss;
        w.mem_kb = summarize(rss);
    }
    w.workers = static_cast<int>(end.procs.size());

    // Restart: no root in common means counters belong to a different process.
    std::set<int> common;
    std::set_intersection(start.roots.begin(), start.roots.end(),
                          end.roots.begin(), end.roots.end(),
                          std::inserter(common, common.begin()));
    w.restarted = common.empty();

    // CPU: per-PID deltas, only for PIDs present at BOTH edges with the same start time
    // (a different start time means the PID was reused by a new process).
    unsigned long long delta = 0;
    for (const auto &[pid, p] : end.procs)
    {
        auto it = start.procs.find(pid);
        if (it == start.procs.end() || it->second.start != p.start)
        {
            ++w.appeared;
            continue;
        }
        if (p.ticks >= it->second.ticks)
            delta += p.ticks - it->second.ticks;
    }
    for (const auto &[pid, p] : start.procs)
    {
        auto it = end.procs.find(pid);
        if (it == end.procs.end() || it->second.start != p.start)
            ++w.vanished;
    }
    if (!w.restarted)
    {
        w.cpu_seconds = static_cast<double>(delta) / static_cast<double>(cpu_clock_ticks_per_second());
        w.cpu_cores = w.len_ms > 0 ? w.cpu_seconds / (w.len_ms / 1000.0) : 0;
        w.cpu_undercounted = w.vanished > 0;
    }

    prev_ = end; // next window starts here
    return r;
}
