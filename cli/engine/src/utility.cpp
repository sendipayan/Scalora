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
        return std::string(Colors::GREEN) +
               " scalora <command> " + Colors::YELLOW + "[--flag]/[-f]\n" + std::string("\n") +
                
               Colors::RESET+ "scalora"+ Colors::GREEN +" watch" + Colors::RESET + "    Measure your CPU, Memory, Threads usage.\n"+
               Colors::GRAY + "Options: \n" + 
               Colors::GREEN + "  --port <port>     " + Colors::RESET + "Port to inspect (required, 1-65535)\n" + 
               Colors::YELLOW +"  --interval <ms>   " + Colors::RESET + "Sample interval in ms (default: 1000)\n" + 
               Colors::YELLOW +"  --json            " + Colors::RESET + "Print one JSON line per sample\n\n"+
               
               Colors::RESET+ "scalora"+ Colors::GREEN +" hit <URL>" + Colors::RESET + "    Send requests to test your URL.\n"+ 
               Colors::GRAY + "Options: \n" + 
               Colors::GREEN + "  -n <no.>          " + Colors::RESET + "No. of Requests (required)\n" +
               Colors::YELLOW + "  -c <no.>          " + Colors::RESET + "No. of concurrent Requests (default: 1)\n" +
               Colors::YELLOW + "  -m <method>       " + Colors::RESET + "Req method (default: GET)\n" +
               Colors::YELLOW + "  -b <body>         " + Colors::RESET + "Req body (default: none)\n\n"+
               Colors::CYAN +   "  -h/--help         " + Colors::RESET + "Show this help message.";
    }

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

    int usage_error(const std::string &message)
    {
        Logger::error(message + "\n\n" + usage_text());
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