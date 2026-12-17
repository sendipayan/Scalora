#include "../../headers/hit.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/logger.hpp"
#include "../../headers/utility.hpp"
#include "../../headers/histogram.hpp"
#include "../../headers/http_client.hpp"
#include "../../headers/exit.hpp"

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

        constexpr int kDefaultTimeoutMs = 10000; // default per send/receive wait

        enum class HttpMethod
        {
            Get,
            Head,
            Post,
            Put,
            Delete,
            Connect,
            Options,
            Trace,
            Patch
        };

        struct HitOptions
        {
            std::string url;
            int requests = 0;
            int concurrency = 1;
            int timeout_ms = kDefaultTimeoutMs;
            HttpMethod method = HttpMethod::Get;
            std::string body;
            bool body_set = false;              // -b was given (even if empty)
            bool body_from_file = false;        // --body-file was given
            std::string body_file;              // --body-file source path
            std::vector<std::string> headers;   // extra -H headers, canonical "Name: value"
            bool json = false;
            int warmup = 0;
        };

        bool parse_http_method(std::string_view input, HttpMethod &method)
        {
            std::string uppercase_method(input);
            std::transform(uppercase_method.begin(), uppercase_method.end(),
                           uppercase_method.begin(), [](unsigned char c)
                           { return static_cast<char>(std::toupper(c)); });

            if (uppercase_method.empty())
            {
                return false;
            }

            if (uppercase_method == "GET") method = HttpMethod::Get;
            else if (uppercase_method == "HEAD") method = HttpMethod::Head;
            else if (uppercase_method == "POST") method = HttpMethod::Post;
            else if (uppercase_method == "PUT") method = HttpMethod::Put;
            else if (uppercase_method == "DELETE") method = HttpMethod::Delete;
            else if (uppercase_method == "CONNECT") method = HttpMethod::Connect;
            else if (uppercase_method == "OPTIONS") method = HttpMethod::Options;
            else if (uppercase_method == "TRACE") method = HttpMethod::Trace;
            else if (uppercase_method == "PATCH") method = HttpMethod::Patch;
            else return false;

            return true;
        }

        std::string http_method_name(HttpMethod method)
        {
            switch (method)
            {
            case HttpMethod::Get: return "GET";
            case HttpMethod::Head: return "HEAD";
            case HttpMethod::Post: return "POST";
            case HttpMethod::Put: return "PUT";
            case HttpMethod::Delete: return "DELETE";
            case HttpMethod::Connect: return "CONNECT";
            case HttpMethod::Options: return "OPTIONS";
            case HttpMethod::Trace: return "TRACE";
            case HttpMethod::Patch: return "PATCH";
            }
            return "GET";
        }

        bool is_http_target(std::string_view url)
        {
            const std::string lower_url = Utility::toLower(std::string(url));
            if (lower_url.starts_with("http://"))
            {
                return lower_url.size() > std::string_view("http://").size();
            }

            if (!lower_url.starts_with("localhost"))
            {
                return false;
            }

            return lower_url.size() == std::string_view("localhost").size() ||
                   lower_url[std::string_view("localhost").size()] == ':' ||
                   lower_url[std::string_view("localhost").size()] == '/' ||
                   lower_url[std::string_view("localhost").size()] == '?' ||
                   lower_url[std::string_view("localhost").size()] == '#';
        }

        // ------------------------------------------------------------------
        // Load generation
        // ------------------------------------------------------------------

        using Clock = std::chrono::steady_clock;

        constexpr int kMaxConcurrency = 2000;   // one thread per connection for now

        std::atomic<bool> g_stop{false};
        void on_signal(int) { g_stop = true; }

        std::string human_bytes(double value);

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
                      << std::setw(16) << human_bytes(static_cast<double>(bytes)) << " |"
                      << std::flush;
        }

        // One of these per worker thread, so workers never share a cache line.
        struct alignas(64) WorkerStats
        {
            LatencyHistogram latency;
            std::uint64_t success = 0;          // got a 2xx response
            std::uint64_t transport_errors = 0; // connect failure, timeout, reset...
            std::uint64_t non_2xx = 0;
            std::uint64_t bytes = 0;
            std::map<int, std::uint64_t> status;
            std::string first_error;
        };

        int fail(const std::string &message)
        {
            std::cerr << Colors::RED << "Error: " << Colors::RESET << message << '\n';
            return 1;
        }

        std::string human_bytes(double value)
        {
            const char *units[] = {"B", "KB", "MB", "GB", "TB"};
            int unit = 0;
            while (value >= 1024.0 && unit < 4)
            {
                value /= 1024.0;
                ++unit;
            }
            char buffer[32];
            std::snprintf(buffer, sizeof buffer, "%.1f %s", value, units[unit]);
            return buffer;
        }

        double to_ms(std::uint64_t microseconds)
        {
            return static_cast<double>(microseconds) / 1000.0;
        }

        // Auto-pick a Content-Type for -b bodies when the user did not pass -H "Content-Type: ...".
        std::string guess_content_type(const std::string &body)
        {
            const auto first = body.find_first_not_of(" \t\r\n");
            if (first != std::string::npos && (body[first] == '{' || body[first] == '['))
            {
                return "application/json";
            }
            return "text/plain";
        }

        std::string_view trim_ows(std::string_view text)
        {
            while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
                text.remove_prefix(1);
            while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
                text.remove_suffix(1);
            return text;
        }

        bool valid_header_name(std::string_view name)
        {
            if (name.empty()) return false;
            for (unsigned char c : name)
            {
                if (std::isalnum(c)) continue;
                switch (c)
                {
                case '!': case '#': case '$': case '%': case '&': case '\'':
                case '*': case '+': case '-': case '.': case '^': case '_':
                case '`': case '|': case '~':
                    break;
                default:
                    return false;
                }
            }
            return true;
        }

        bool parse_custom_header(std::string_view input, std::string &canonical, std::string &error)
        {
            for (unsigned char c : input)
            {
                if (c == '\r' || c == '\n' || c == '\0' ||
                    (c < 0x20 && c != '\t') || c == 0x7f)
                {
                    error = "header contains control characters";
                    return false;
                }
            }

            const size_t colon = input.find(':');
            if (colon == std::string_view::npos)
            {
                error = "expects \"Name: value\"";
                return false;
            }

            const std::string_view name = trim_ows(input.substr(0, colon));
            const std::string_view value = trim_ows(input.substr(colon + 1));
            if (!valid_header_name(name))
            {
                error = "invalid header name: " + std::string(name);
                return false;
            }
            if (Utility::toLower(std::string(name)) == "content-length")
            {
                error = "cannot set Content-Length; use -b to set the body";
                return false;
            }

            canonical = std::string(name) + ": " + std::string(value);
            return true;
        }

        bool has_header_named(const std::vector<std::string> &headers, std::string_view wanted)
        {
            for (const auto &header : headers)
            {
                const size_t colon = header.find(':');
                if (colon == std::string::npos) continue;
                if (Utility::toLower(header.substr(0, colon)) == std::string(wanted))
                    return true;
            }
            return false;
        }

        std::string json_string(std::string_view value)
        {
            constexpr char hex[] = "0123456789abcdef";
            std::string escaped;
            escaped.reserve(value.size() + 2);
            escaped.push_back('"');
            for (unsigned char c : value)
            {
                switch (c)
                {
                case '"': escaped += "\\\""; break;
                case '\\': escaped += "\\\\"; break;
                case '\b': escaped += "\\b"; break;
                case '\f': escaped += "\\f"; break;
                case '\n': escaped += "\\n"; break;
                case '\r': escaped += "\\r"; break;
                case '\t': escaped += "\\t"; break;
                default:
                    if (c < 0x20)
                    {
                        escaped += "\\u00";
                        escaped.push_back(hex[c >> 4]);
                        escaped.push_back(hex[c & 0x0f]);
                    }
                    else
                    {
                        escaped.push_back(static_cast<char>(c));
                    }
                }
            }
            escaped.push_back('"');
            return escaped;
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
            const std::string url_json = json_string(options.url);
            const std::string method_json = json_string(method);
            const std::string body_json = json_string(body_label);
            const std::string first_error_json = first_error.empty()
                ? "null"
                : json_string(first_error);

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

            UrlParts url;
            std::string error;
            if (!parse_url(options.url, url, error))
            {
                return fail(error);
            }

            const std::string method = http_method_name(options.method);
            const bool head_request = options.method == HttpMethod::Head;
            std::vector<std::string> headers = options.headers;
            if (!options.body.empty() && !has_header_named(headers, "content-type"))
            {
                headers.push_back("Content-Type: " + guess_content_type(options.body));
            }
            const std::string request = build_request(method, url, headers, options.body);

            {   // fail fast with a clear message instead of reporting 100% errors
                HttpClient probe(url.host, url.port, options.timeout_ms);
                if (!probe.connect(error))
                {
                    return fail("cannot connect to " + url.host + ":" + url.port + " (" + error + ")");
                }
            }

            const int workers = options.concurrency;
            const std::uint64_t warmup_total = static_cast<std::uint64_t>(options.warmup);
            const std::uint64_t total = static_cast<std::uint64_t>(options.requests);

            g_stop = false;
            std::signal(SIGINT, on_signal);
            std::signal(SIGTERM, on_signal);

            std::vector<WorkerStats> stats(static_cast<std::size_t>(workers));
            std::atomic<std::uint64_t> next_request{0};
            std::atomic<std::uint64_t> next_warmup{0};
            std::atomic<std::uint64_t> sent_requests{0};
            std::atomic<std::uint64_t> completed_requests{0};
            std::atomic<std::uint64_t> failed_requests{0};
            std::atomic<std::uint64_t> total_latency_us{0};
            std::atomic<std::uint64_t> received_bytes{0};
            std::atomic<bool> progress_done{false};
            std::latch ready(workers);
            std::latch warmup_done(workers);
            std::promise<void> go_signal;
            auto go = go_signal.get_future().share();
            std::promise<void> measurement_signal;
            auto measurement_go = measurement_signal.get_future().share();

            std::vector<std::thread> threads;
            threads.reserve(static_cast<std::size_t>(workers));
            for (int w = 0; w < workers; ++w)
            {
                threads.emplace_back([&, w]
                {
                    WorkerStats &st = stats[static_cast<std::size_t>(w)];
                    HttpClient client(url.host, url.port, options.timeout_ms);
                    std::string connect_error;
                    client.connect(connect_error);   // pre-connect, so the timing starts clean
                    ready.count_down();
                    go.wait();

                    while (!g_stop)
                    {
                        const std::uint64_t index = next_warmup.fetch_add(1);
                        if (index >= warmup_total) break;
                        client.send(request, head_request); // Warm-up result is excluded.
                    }
                    warmup_done.count_down();
                    measurement_go.wait();

                    // All workers share the -n measured-request counter after warm-up.
                    while (!g_stop)
                    {
                        const std::uint64_t index = next_request.fetch_add(1);
                        if (index >= total) break;

                        sent_requests.fetch_add(1, std::memory_order_relaxed);
                        const auto begin = Clock::now();
                        const HttpResult result = client.send(request, head_request);
                        const auto done = Clock::now();
                        const auto elapsed_us = static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::microseconds>(done - begin).count());

                        if (!result.ok)
                        {
                            ++st.transport_errors;
                            failed_requests.fetch_add(1, std::memory_order_relaxed);
                            if (st.first_error.empty()) st.first_error = result.error;
                            continue;
                        }
                        st.bytes += result.bytes;
                        received_bytes.fetch_add(result.bytes, std::memory_order_relaxed);
                        ++st.status[result.status];
                        if (result.status < 200 || result.status >= 300)
                        {
                            ++st.non_2xx;
                            failed_requests.fetch_add(1, std::memory_order_relaxed);
                            continue;
                        }
                        ++st.success;
                        st.latency.record(elapsed_us);
                        total_latency_us.fetch_add(elapsed_us, std::memory_order_relaxed);
                        completed_requests.fetch_add(1, std::memory_order_release);
                    }
                });
            }

            ready.wait();
            if (options.warmup > 0)
            {
                std::ostream &status_output = options.json ? std::cerr : std::cout;
                status_output << "Firing up warmup requests\n" << std::flush;
            }
            go_signal.set_value();
            warmup_done.wait();
            if (options.warmup > 0)
            {
                std::ostream &status_output = options.json ? std::cerr : std::cout;
                status_output << "Warmup requests complete\n" << std::flush;
            }
            const auto started = Clock::now();
            measurement_signal.set_value();
            std::thread progress_thread;
            const bool show_progress = Colors::enabled() && !options.json;
            if (show_progress)
            {
                progress_thread = std::thread([&]
                {
                    std::cout << "\nLive hit progress (press ESC to stop)\n"
                              << kProgressRule << '\n'
                              << "| " << std::left << std::setw(16) << "Total requests" << " | "
                              << std::setw(15) << "Requests sent" << " | "
                              << std::setw(10) << "Failed" << " | "
                              << std::setw(14) << "Mean time" << " | "
                              << std::setw(16) << "Data received" << " |\n"
                              << kProgressRule << '\n'
                              << std::right;
                    while (!progress_done.load(std::memory_order_acquire))
                    {
                        if (isEscapePressed())
                        {
                            g_stop.store(true, std::memory_order_relaxed);
                        }
                        print_live_progress(
                            total,
                            sent_requests.load(std::memory_order_relaxed),
                            failed_requests.load(std::memory_order_relaxed),
                            completed_requests.load(std::memory_order_acquire),
                            total_latency_us.load(std::memory_order_relaxed),
                            received_bytes.load(std::memory_order_relaxed));
                        if (!progress_done.load(std::memory_order_acquire))
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(100));
                        }
                    }
                });
            }
            for (auto &thread : threads) thread.join();
            if (progress_thread.joinable())
            {
                progress_done.store(true, std::memory_order_release);
                progress_thread.join();
            }
            if (show_progress)
            {
                // Workers are joined, so these are the final counters. Replacing the
                // last periodic row guarantees the table shows complete values.
                print_live_progress(
                    total,
                    sent_requests.load(std::memory_order_relaxed),
                    failed_requests.load(std::memory_order_relaxed),
                    completed_requests.load(std::memory_order_acquire),
                    total_latency_us.load(std::memory_order_relaxed),
                    received_bytes.load(std::memory_order_relaxed));
                std::cout << '\n' << kProgressRule << '\n';
            }
            const double seconds = std::max(
                0.001, std::chrono::duration<double>(Clock::now() - started).count());

            // Merge the per-worker results.
            LatencyHistogram latency;
            std::map<int, std::uint64_t> status;
            std::uint64_t success = 0, transport_errors = 0, non_2xx = 0, bytes = 0;
            std::string first_error;
            for (auto &st : stats)
            {
                latency.merge(st.latency);
                success += st.success;
                transport_errors += st.transport_errors;
                non_2xx += st.non_2xx;
                bytes += st.bytes;
                for (auto &[code, count] : st.status) status[code] += count;
                if (first_error.empty()) first_error = st.first_error;
            }
            const std::uint64_t completed = success;
            const bool interrupted = g_stop.load();

            std::string body_label;
            if (options.body_from_file)
            {
                // Never dump a whole file into the report.
                body_label = options.body_file + " (" +
                             std::to_string(options.body.size()) + " bytes)";
            }
            else if (options.body.empty())
            {
                body_label = "(none)";
            }
            else
            {
                body_label = options.body;
            }

            const std::uint64_t failed = transport_errors + non_2xx;
            const std::uint64_t attempts = completed + failed;

            if (options.json)
            {
                print_json_report(options, method, workers, body_label, interrupted,
                                  completed, seconds, latency, status, failed,
                                  transport_errors, non_2xx, first_error, bytes);
            }
            else
            {
            // ---- report ----
            std::cout << '\n'
                      << Colors::CYAN << "Hit report" << Colors::RESET
                      << (interrupted ? "  (stopped early)" : "") << '\n';
            std::cout << Colors::GRAY << "URL          " << Colors::RESET << options.url << '\n';
            std::cout << Colors::GRAY << "Method       " << Colors::RESET << method
                      << Colors::GRAY << "   Concurrency " << Colors::RESET << workers
                      << Colors::GRAY << "   Body " << Colors::RESET
                      << body_label << '\n';
            std::cout << Colors::GRAY << "Warm-up      " << Colors::RESET << options.warmup
                      << " requests excluded from the report\n";

            char line[256];
            std::snprintf(line, sizeof line, "%llu of %d measured requests in %.2f s  ->  %.1f req/s",
                          static_cast<unsigned long long>(completed),
                          options.requests, seconds,
                          static_cast<double>(completed) / seconds);
            std::cout << Colors::GRAY << "Completed    " << Colors::RESET << line << '\n';

            if (latency.count() > 0)
            {
                std::snprintf(line, sizeof line,
                              "min %.1f  mean %.1f  p50 %.1f  p90 %.1f  p95 %.1f  p99 %.1f  max %.1f ms",
                              to_ms(latency.min_us()), latency.mean_us() / 1000.0,
                              to_ms(latency.percentile_us(50)), to_ms(latency.percentile_us(90)),
                              to_ms(latency.percentile_us(95)), to_ms(latency.percentile_us(99)),
                              to_ms(latency.max_us()));
                std::cout << Colors::GRAY << "Latency      " << Colors::RESET << line << '\n';
            }
            else
            {
                std::cout << Colors::GRAY << "Latency      " << Colors::RESET
                          << Colors::RED << "error: no successful responses"
                          << Colors::RESET << '\n';
            }

            std::cout << Colors::GRAY << "Status       " << Colors::RESET;
            if (status.empty()) std::cout << "none";
            for (auto &[code, count] : status)
            {
                const bool good = code >= 200 && code < 300;
                std::cout << (good ? Colors::GREEN : Colors::YELLOW) << code << Colors::RESET
                          << ": " << count << "   ";
            }
            std::cout << '\n';

            std::snprintf(line, sizeof line, "%llu failed (%llu transport, %llu non-2xx)  =  %.2f%%",
                          static_cast<unsigned long long>(failed),
                          static_cast<unsigned long long>(transport_errors),
                          static_cast<unsigned long long>(non_2xx),
                          attempts ? 100.0 * static_cast<double>(failed) / static_cast<double>(attempts) : 0.0);
            std::cout << Colors::GRAY << "Errors       " << Colors::RESET
                      << (failed ? Colors::RED : Colors::GREEN) << line << Colors::RESET << '\n';
            if (!first_error.empty())
            {
                std::cout << Colors::GRAY << "First error  " << Colors::RESET << first_error << '\n';
            }

            std::cout << Colors::GRAY << "Data         " << Colors::RESET << human_bytes(static_cast<double>(bytes))
                      << "  (" << human_bytes(static_cast<double>(bytes) / seconds) << "/s)\n";
            }

            return success == 0 ? 1 : 0;   // exit code 1 when no request succeeded
        }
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

        if (argc < 3 || !is_http_target(argv[2]))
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

            if (argument == "-n" || argument == "-c" ||
                argument == "-m" || argument == "-b" || argument == "-H" ||
                argument == "--timeout" || argument == "--body-file")
            {
                if (i + 1 >= argc)
                {
                    return usage_error(
                        "missing value for " + std::string(Colors::RED) +
                        std::string(argument));
                }

                const std::string_view value{argv[++i]};
                if (argument == "-n" || argument == "-c" ||
                    argument == "--timeout")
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
                    else if (argument == "-c")
                    {
                        options.concurrency = parsed_value;
                    }
                    else
                    {
                        if (parsed_value < 100)
                        {
                            return usage_error(
                                std::string(Colors::RED) + "--timeout" + Colors::RESET +
                                " must be at least 100 ms");
                        }
                        options.timeout_ms = parsed_value;
                    }
                }
                else if (argument == "-m")
                {
                    if (!parse_http_method(value, options.method))
                    {
                        return usage_error(
                            "unsupported HTTP method: " +
                            std::string(Colors::RED) + std::string(value));
                    }
                }
                else if (argument == "-H")
                {
                    std::string header, error;
                    if (!parse_custom_header(value, header, error))
                    {
                        return usage_error(
                            std::string(Colors::RED) + "-H" + Colors::RESET +
                            " " + error);
                    }
                    options.headers.push_back(header);
                }
                else if (argument == "--body-file")
                {
                    if (options.body_set)
                    {
                        return usage_error(
                            std::string(Colors::RED) + "--body-file" + Colors::RESET +
                            " cannot be used together with " +
                            std::string(Colors::GREEN) + "-b" + Colors::RESET);
                    }
                    options.body_file = value;
                    options.body_from_file = true;
                }
                else
                {
                    if (options.body_from_file)
                    {
                        return usage_error(
                            std::string(Colors::GREEN) + "-b" + Colors::RESET +
                            " cannot be used together with " +
                            std::string(Colors::RED) + "--body-file" + Colors::RESET);
                    }
                    options.body = value;
                    options.body_set = true;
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

        if (options.body_from_file)
        {
            // Read the body verbatim so newlines, indentation and non-ASCII bytes
            // survive without going through a shell argument parser.
            std::ifstream input(options.body_file, std::ios::binary);
            if (!input)
            {
                return fail("cannot read body file: " + options.body_file);
            }

            try
            {
                options.body.assign(std::istreambuf_iterator<char>(input),
                                    std::istreambuf_iterator<char>());
            }
            catch (const std::exception &)
            {
                // libstdc++ throws from the file buffer when the path is not a
                // readable regular file (for example a directory).
                return fail("cannot read body file: " + options.body_file);
            }

            if (input.bad())
            {
                return fail("cannot read body file: " + options.body_file);
            }
        }

        return run_hit(options);
    }
}
