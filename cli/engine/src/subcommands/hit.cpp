#include "../../headers/hit.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/logger.hpp"
#include "../../headers/utility.hpp"

#include <string>
#include <string_view>

namespace Hit
{
    namespace
    {
        struct HitOptions
        {
            std::string url;
            int requests = 0;
            int concurrency = 1;
            std::string method = "GET";
            std::string body;
        };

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

        int run_hit(const HitOptions &options)
        {

            Logger::success(
                "URL: " + options.url +
                "\nRequests: " + std::to_string(options.requests) +
                "\nConcurrency: " + std::to_string(options.concurrency) +
                "\nMethod: " + options.method +
                "\nBody: " + (options.body.empty() ? "(none)" : options.body));
            return 0;
        }
    }

    int hit_command(int argc, char **argv)
    {
        HitOptions options;

        if (argc < 3 || !is_http_target(argv[2]))
        {
            return Utility::usage_error(
                "a valid " + std::string(Colors::GREEN) +
                "http://" + Colors::RESET + " URL or " + Colors::GREEN +
                "localhost" + Colors::RESET + " target is required");
        }
        options.url = argv[2];

        for (int i = 3; i < argc; ++i)
        {
            const std::string_view argument{argv[i]};

            if (argument == "-n" || argument == "-c" ||
                argument == "-m" || argument == "-b")
            {
                if (i + 1 >= argc)
                {
                    return Utility::usage_error(
                        "missing value for " + std::string(Colors::RED) +
                        std::string(argument));
                }

                const std::string_view value{argv[++i]};
                if (argument == "-n" || argument == "-c")
                {
                    int parsed_value = 0;
                    if (!Utility::parse_positive_int(value, parsed_value))
                    {
                        return Utility::usage_error(
                            std::string(Colors::RED) + std::string(argument) +
                            std::string(Colors::RESET) +
                            " must be a positive integer");
                    }

                    if (argument == "-n")
                    {
                        options.requests = parsed_value;
                    }
                    else
                    {
                        options.concurrency = parsed_value;
                    }
                }
                else if (argument == "-m")
                {
                    if (value.empty())
                    {
                        return Utility::usage_error(
                            std::string(Colors::RED) + "-m" +
                            std::string(Colors::RESET) + " must not be empty");
                    }
                    options.method = value;
                }
                else
                {
                    options.body = value;
                }

                continue;
            }

            if (argument.starts_with('-'))
            {
                return Utility::usage_error(
                    std::string(Colors::GRAY) +
                    "unknown argument: " + std::string(argument));
            }

            return Utility::usage_error(
                "unexpected positional argument: " + std::string(argument));
        }

        if (options.requests == 0)
        {
            return Utility::usage_error(
                std::string(Colors::GREEN) + "-n" + Colors::RESET +
                " is required for " + Colors::GREEN + "hit");
        }

        return run_hit(options);
    }
}
