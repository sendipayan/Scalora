#include "../headers/utility.hpp"
#include <charconv>
#include <string>
#include <algorithm>
#include <string_view>
#include <iomanip>
#include <cctype>
#include "../headers/colors.hpp"
#include "../headers/logger.hpp"

namespace Utility{
    std::string usage_text()
    {
        return std::string(Colors::GREEN) + "Usage: scalora <command> [options]\n\n" +
               watch_usage_text() + "\n" + hit_usage_text() + "\n" + analyze_usage_text() +
               Colors::CYAN + "\n" + "-h/--help         " + Colors::RESET + "Show this help message.\n";
    };

    std::string hit_usage_text(){
        return  std::string(Colors::RESET)+ "scalora"+ Colors::GREEN +" hit <URL>" + Colors::RESET + "    Send requests to test your URL.\n"+ 
               Colors::GRAY + "Options: \n" + 
               Colors::GREEN +  "  -n <no.>          " + Colors::RESET + "No. of Requests (required)\n" +
               Colors::YELLOW + "  -c <no.>          " + Colors::RESET + "No. of concurrent Requests (default: 1)\n" +
               Colors::YELLOW + "  -m <method>       " + Colors::RESET + "Req method (default: GET)\n" +
               Colors::YELLOW + "  -b <body>         " + Colors::RESET + "Req body (default: none; cannot use with --body-file)\n" +
               Colors::YELLOW + "  --body-file <path> " + Colors::RESET + "Read req body from a file (cannot use with -b)\n" +
               Colors::YELLOW + "  -H <header>       " + Colors::RESET + "Extra header \"Name: value\" (repeatable, e.g. Authorization)\n" +
               Colors::YELLOW + "  --timeout <ms>    " + Colors::RESET + "Per-request timeout (minimum: 100 ms; default: 10000)\n" +
               Colors::YELLOW + "  --warmup <count>  " + Colors::RESET + "Warm-up requests excluded from results (max: 50% of -n)\n" +
               Colors::YELLOW + "  --json            " + Colors::RESET + "Print the hit report as a JSON object\n" +
               Colors::CYAN + "  -h, --help        " + Colors::RESET + "Show this help message\n";
    };

    std::string watch_usage_text(){
        return std::string(Colors::RESET) + "scalora" + Colors::GREEN + " watch" +
               Colors::RESET + "    Measure CPU, memory, threads, and file descriptors over set windows or until ESC.\n" +
               Colors::GRAY + "Options:\n" +
               Colors::GREEN + "  --port <port>     " + Colors::RESET + "Port to inspect (required, 1-65535)\n" +
               Colors::YELLOW + "  --interval <ms>   " + Colors::RESET + "Sample interval in ms (default: 1000)\n" +
               Colors::YELLOW + "  -n <count>        " + Colors::RESET + "Windows to print (default: 60; 0 runs until ESC)\n" +
               Colors::YELLOW + "  --json            " + Colors::RESET + "Print one JSON line per sample\n" +
               Colors::CYAN + "  -h, --help        " + Colors::RESET + "Show this help message\n";
    };

    std::string analyze_usage_text(){
        return std::string(Colors::RESET) + "scalora" + Colors::GREEN +
               " analyze <URL> --port <port> --max-users <no.>\n" +
               Colors::RESET + "  Ramp users step by step, watch server resources, stop at the first sign\n" +
               "  of overload, and estimate capacity.\n" +
               Colors::GRAY + "Options:\n" +
               Colors::GREEN + "  --port <port>        " + Colors::RESET + "Port of the server process to measure (required, 1-65535)\n" +
               Colors::GREEN + "  --max-users <no.>    " + Colors::RESET + "Highest number of users to ramp to (required, max 2000)\n" +
               Colors::YELLOW + "  --start <no.>        " + Colors::RESET + "Users in the first step (default: 1)\n" +
               Colors::YELLOW + "  --step <no.>         " + Colors::RESET + "Users added per step (default: 5)\n" +
               Colors::YELLOW + "  --step-time <s>      " + Colors::RESET + "Minimum step time; waits for in-flight requests (default: 20)\n" +
               Colors::YELLOW + "  --settle <s>         " + Colors::RESET + "Seconds at each step start excluded from results (default: 5)\n" +
               Colors::YELLOW + "  --warmup <n>         " + Colors::RESET + "Ramp steps to discard before measuring (default: 0)\n" +
               Colors::YELLOW + "  --think-time <ms>    " + Colors::RESET + "Mean pause between one user's requests (default: 0)\n" +
               Colors::YELLOW + "  --slo <ms>           " + Colors::RESET + "Target p95 latency (default: 5x first step p95, min 50 ms)\n" +
               Colors::YELLOW + "  --max-errors <pct>   " + Colors::RESET + "Stop above this error rate (default: 1)\n" +
               Colors::YELLOW + "  --cores <no.>        " + Colors::RESET + "Deployment machine cores (default: this machine)\n" +
               Colors::YELLOW + "  -m, -b, --body-file, -H, --timeout " + Colors::RESET + "Same request options as hit\n" +
               Colors::YELLOW + "  --json               " + Colors::RESET + "Print the final report as JSON\n" +
               Colors::YELLOW + "  --out <file>         " + Colors::RESET + "Save each step and summary as JSON\n" +
               Colors::CYAN + "  -h, --help           " + Colors::RESET + "Show this help message\n";
    };

    bool parse_positive_int(std::string_view text, int &value)
    {
        if (text.empty())
        {
            return false;
        }

        const auto result = std::from_chars(
            text.data(), text.data() + text.size(), value);

        return result.ec == std::errc{} &&
               result.ptr == text.data() + text.size() &&
               value > 0;
    }

    bool parse_non_negative_int(std::string_view text, int &value)
    {
        int parsed_value = 0;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed_value);
        if (text.empty() || result.ec != std::errc{} ||
            result.ptr != text.data() + text.size() || parsed_value < 0)
            return false;
        value = parsed_value;
        return true;
    }

    int usage_error(const std::string &message, std::string_view command)
    {
        const std::string usage = command == "hit" ? hit_usage_text()
                                : command == "watch" ? watch_usage_text()
                                : command == "analyze" ? analyze_usage_text()
                                : usage_text();
        Logger::error(message + "\n\n" + usage);
        return command == "analyze" ? 1 : 2;
    }

    std::string toLower(std::string str) {
    std::transform(str.begin(), str.end(), str.begin(),
        [](unsigned char c) {
            return std::tolower(c);
        });

    return str;
}

}
