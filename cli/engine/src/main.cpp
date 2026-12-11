#include <charconv>
#include <string>
#include <string_view>
#include "../headers/colors.hpp"
#include "../headers/logger.hpp"

namespace {

std::string usage_text() {
    return std::string(Colors::GRAY) + "Usage:" + Colors::GREEN +
           " scalora watch --port <port> "+ Colors::YELLOW +"[--interval <ms>] [--json]\n"
           + std::string("\n") +
           Colors::GRAY + "Options:" + Colors::GREEN + "\n"
           "  --port <port>     " +  Colors::RESET   +"Port to inspect (required, 1-65535)\n"
           + Colors::YELLOW +
           "  --interval <ms>   " + Colors::RESET   +"Sample interval in ms (default: 1000)\n"
           + Colors::YELLOW +
           "  --json            " + Colors::RESET   +"Print one JSON line per sample\n"
           + Colors::CYAN +
           "  -h, --help        "+ Colors::RESET   +"Show this help message";
}

bool parse_positive_int(std::string_view text, int& value) {
    if (text.empty()) {
        return false;
    }

    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() && value > 0;
}

int usage_error(const std::string& message) {
    Logger::error(message + "\n\n" + usage_text());
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    Logger::banner();

    int port = 0;
    int interval_ms = 1000;
    bool json = false;
    bool has_port = false;
    bool has_watch = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view argument{argv[i]};

        if (argument == "-h" || argument == "--help") {
            Logger::info(usage_text());
            return 0;
        }

        if (argument == "watch") {
            if (has_watch) {
                return usage_error("the"+ std::string(Colors::GREEN) +"watch"+ Colors::RESET +"subcommand may only be specified once");
            }
            has_watch = true;
            continue;
        }

        if (argument == "--json") {
            json = true;
            continue;
        }

        if (argument == "--port" || argument == "--interval") {
            const bool is_port = argument == "--port";
            if (i + 1 >= argc) {
                return usage_error("missing value for " + std::string(Colors::RED)+ std::string(argument));
            }

            int value = 0;
            if (!parse_positive_int(argv[++i], value)) {
                return usage_error(std::string(Colors::RED)+ std::string(argument) +std::string(Colors::RESET)+  " must be a positive integer");
            }

            if (is_port) {
                if (value > 65535) {
                    return usage_error(std::string(Colors::GREEN)+"--port"+ Colors::RESET +"must be between 1 and 65535");
                }
                port = value;
                has_port = true;
            } else {
                interval_ms = value;
            }
            continue;
        }

        return usage_error(std::string(Colors::GRAY)+ "unknown argument: " + std::string(argument));
    }

    if (!has_watch) {
        return usage_error("a subcommand is required (try "+ std::string(Colors::GREEN) +"watch"+ Colors::RESET +" )");
    }
    if (!has_port) {
        return usage_error(std::string(Colors::GREEN)+ "--port"+ Colors::RESET +" is required for "+ Colors::GREEN +"watch");
    }

    Logger::success("Watch configured: port=" + std::to_string(port)
                    + ", interval=" + std::to_string(interval_ms) + "ms"
                    + ", json=" + (json ? "true" : "false"));
    return 0;
}
