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
               watch_usage_text() + "\n" + hit_usage_text()+ Colors::CYAN+ "\n" + "-h/--help         " + Colors::RESET + "Show this help message.\n";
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
               Colors::RESET + "    Measure CPU, memory, threads, and file descriptors over a set number of windows.\n" +
               Colors::GRAY + "Options:\n" +
               Colors::GREEN + "  --port <port>     " + Colors::RESET + "Port to inspect (required, 1-65535)\n" +
               Colors::YELLOW + "  --interval <ms>   " + Colors::RESET + "Sample interval in ms (default: 1000)\n" +
               Colors::YELLOW + "  -n <count>        " + Colors::RESET + "Number of measurement windows to print (default: 60)\n" +
               Colors::YELLOW + "  --json            " + Colors::RESET + "Print one JSON line per sample\n" +
               Colors::CYAN + "  -h, --help        " + Colors::RESET + "Show this help message\n";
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

    int usage_error(const std::string &message, std::string_view command)
    {
        const std::string usage = command == "hit" ? hit_usage_text()
                                : command == "watch" ? watch_usage_text()
                                : usage_text();
        Logger::error(message + "\n\n" + usage);
        return 2;
    }

    std::string toLower(std::string str) {
    std::transform(str.begin(), str.end(), str.begin(),
        [](unsigned char c) {
            return std::tolower(c);
        });

    return str;
}

}
