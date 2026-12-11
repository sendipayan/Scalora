#include <charconv>
#include <iostream>
#include <string>
#include <string_view>

namespace {

void print_usage(std::ostream& output) {
    output << "Scalora: find how many users your server can hold\n"
           << "Usage: scalora-engine watch --port <port> [--interval <ms>] [--json]\n"
           << "\n"
           << "Options:\n"
           << "  --port <port>       Port to inspect (required, 1-65535)\n"
           << "  --interval <ms>     Sample interval in ms (default: 1000)\n"
           << "  --json              Print one JSON line per sample\n"
           << "  -h, --help          Show this help message\n";
}

bool parse_positive_int(std::string_view text, int& value) {
    if (text.empty()) {
        return false;
    }

    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() && value > 0;
}

int usage_error(const std::string& message) {
    std::cerr << "Error: " << message << "\n\n";
    print_usage(std::cerr);
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    int port = 0;
    int interval_ms = 1000;
    bool json = false;
    bool has_port = false;
    bool has_watch = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view argument{argv[i]};

        if (argument == "-h" || argument == "--help") {
            print_usage(std::cout);
            return 0;
        }

        if (argument == "watch") {
            if (has_watch) {
                return usage_error("the 'watch' subcommand may only be specified once");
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
                return usage_error("missing value for " + std::string(argument));
            }

            int value = 0;
            if (!parse_positive_int(argv[++i], value)) {
                return usage_error(std::string(argument) + " must be a positive integer");
            }

            if (is_port) {
                if (value > 65535) {
                    return usage_error("--port must be between 1 and 65535");
                }
                port = value;
                has_port = true;
            } else {
                interval_ms = value;
            }
            continue;
        }

        return usage_error("unknown argument: " + std::string(argument));
    }

    if (!has_watch) {
        return usage_error("a subcommand is required (try 'watch')");
    }
    if (!has_port) {
        return usage_error("--port is required for 'watch'");
    }

    std::cout << "watch port=" << port << '\n'
              << "interval=" << interval_ms << "ms\n"
              << "json=" << (json ? "true" : "false") << '\n';
    return 0;
}
