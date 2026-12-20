#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Analyze
{
    enum class Verdict { Ok, Errors, TargetGone, CapacityLimit };

    inline const char *name(Verdict verdict)
    {
        switch (verdict)
        {
        case Verdict::Ok: return "ok";
        case Verdict::Errors: return "errors";
        case Verdict::TargetGone: return "target_gone";
        case Verdict::CapacityLimit: return "inflight_limit";
        }
        return "unknown";
    }

    struct RouteStep
    {
        std::string label;
        std::uint64_t ok = 0;
        std::uint64_t errors = 0;
        std::uint64_t transport_errors = 0;
        std::uint64_t unexpected_status = 0;
        std::uint64_t late_requests = 0;
        std::map<int, std::uint64_t> status;
        std::string first_transport_error;
        double share_pct = 0.0;
        double p50_ms = 0.0;
        double p95_ms = 0.0;
        double p99_ms = 0.0;
        std::uint64_t samples = 0;
        bool judged = false;
    };

    struct Step
    {
        int users = 0;
        double seconds = 0.0;
        double rps = 0.0;
        std::uint64_t ok = 0;
        std::uint64_t errors = 0;
        std::uint64_t late_requests = 0;
        double error_pct = 0.0;
        double mean_ms = 0.0;
        double p50_ms = 0.0;
        double p95_ms = 0.0;
        double p99_ms = 0.0;
        double server_cores = 0.0;
        double generator_cores = 0.0;
        long rss_kb = 0;
        bool deadline_missed = false;
        std::vector<RouteStep> routes;
        Verdict verdict = Verdict::Ok;
    };

    struct Limits
    {
        double max_error_pct = 75.0;
    };

    inline Verdict judge(const Step &step, const Limits &limits, bool check_error_rate = true)
    {
        if (check_error_rate && step.error_pct > limits.max_error_pct)
            return Verdict::Errors;
        return Verdict::Ok;
    }

    struct Line
    {
        double c0 = 0.0;
        double c1 = 0.0;
        double r2 = 0.0;
        bool valid = false;
    };

    inline Line fit_line(const std::vector<double> &x, const std::vector<double> &y)
    {
        Line line;
        if (x.size() != y.size() || x.size() < 2)
            return line;

        double mean_x = 0.0, mean_y = 0.0;
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            mean_x += x[i];
            mean_y += y[i];
        }
        mean_x /= static_cast<double>(x.size());
        mean_y /= static_cast<double>(y.size());

        double xx = 0.0, xy = 0.0, yy = 0.0;
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            const double dx = x[i] - mean_x;
            const double dy = y[i] - mean_y;
            xx += dx * dx;
            xy += dx * dy;
            yy += dy * dy;
        }
        if (xx <= 0.0)
            return line;

        line.c1 = xy / xx;
        line.c0 = mean_y - line.c1 * mean_x;
        double residual = 0.0;
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            const double delta = y[i] - (line.c0 + line.c1 * x[i]);
            residual += delta * delta;
        }
        line.r2 = yy > 0.0 ? 1.0 - residual / yy : (residual == 0.0 ? 1.0 : 0.0);
        line.valid = std::isfinite(line.c0) && std::isfinite(line.c1) && std::isfinite(line.r2);
        return line;
    }

    inline double rps_at_cpu(const Line &line, int cores, double fraction)
    {
        if (!line.valid || line.c1 <= 0.0)
            return 0.0;
        const double projected = (static_cast<double>(cores) * fraction - line.c0) / line.c1;
        return std::isfinite(projected) ? std::max(0.0, projected) : 0.0;
    }

    inline double users_for(double rps, double latency_s, double think_s)
    {
        const double users = rps * (latency_s + think_s);
        return std::isfinite(users) ? std::max(0.0, users) : 0.0;
    }
}
