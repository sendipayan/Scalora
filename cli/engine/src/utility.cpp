#include "../headers/utility.hpp"
#include <charconv>
#include <string>
#include <string_view>
#include "../headers/colors.hpp"
#include "../headers/logger.hpp"

namespace Utility{
    std::string usage_text()
    {
        return std::string(Colors::GRAY) + "Usage:" + Colors::GREEN +
               " scalora watch --port <port> " + Colors::YELLOW + "[--interval <ms>] [--json]\n" + std::string("\n") +
               Colors::GRAY + "Options:" + Colors::GREEN + "\n"
                                                           "  --port <port>     " +
               Colors::RESET + "Port to inspect (required, 1-65535)\n" + Colors::YELLOW +
               "  --interval <ms>   " + Colors::RESET + "Sample interval in ms (default: 1000)\n" + Colors::YELLOW +
               "  --json            " + Colors::RESET + "Print one JSON line per sample\n" + Colors::CYAN +
               "  -h, --help        " + Colors::RESET + "Show this help message";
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

}