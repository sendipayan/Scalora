#include "../../headers/hit.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/logger.hpp"
#include "../../headers/utility.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace Hit
{
    namespace
    {
        int usage_error(const std::string &message)
        {
            return Utility::usage_error(message, "hit");
        }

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
            HttpMethod method = HttpMethod::Get;
            std::string body;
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

        int run_hit(const HitOptions &options)
        {

            Logger::success(
                "URL: " + options.url +
                "\nRequests: " + std::to_string(options.requests) +
                "\nConcurrency: " + std::to_string(options.concurrency) +
                "\nMethod: " + http_method_name(options.method) +
                "\nBody: " + (options.body.empty() ? "(none)" : options.body));
            return 0;
        }
    }

    int hit_command(int argc, char **argv)
    {
        HitOptions options;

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

            if (argument == "-n" || argument == "-c" ||
                argument == "-m" || argument == "-b")
            {
                if (i + 1 >= argc)
                {
                    return usage_error(
                        "missing value for " + std::string(Colors::RED) +
                        std::string(argument));
                }

                const std::string_view value{argv[++i]};
                if (argument == "-n" || argument == "-c")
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
                    else
                    {
                        options.concurrency = parsed_value;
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
                else
                {
                    options.body = value;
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

        if (options.concurrency > options.requests)
        {
            return usage_error(
                std::string(Colors::GREEN) + "-c" + Colors::RESET + " (" +
                std::to_string(options.concurrency) + ") cannot be greater than " +
                std::string(Colors::GREEN) + "-n" + Colors::RESET + " (" +
                std::to_string(options.requests) + ")");
        }

        return run_hit(options);
    }
}
