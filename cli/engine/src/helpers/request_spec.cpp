#include "../../headers/request_spec.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/utility.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <utility>

namespace Request
{
    bool parse_http_method(std::string_view input, HttpMethod &method)
    {
        std::string uppercase_method(input);
        std::transform(uppercase_method.begin(), uppercase_method.end(),
                       uppercase_method.begin(), [](unsigned char c)
                       { return static_cast<char>(std::toupper(c)); });

        if (uppercase_method.empty())
            return false;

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
            return lower_url.size() > std::string_view("http://").size();

        if (!lower_url.starts_with("localhost"))
            return false;

        return lower_url.size() == std::string_view("localhost").size() ||
               lower_url[std::string_view("localhost").size()] == ':' ||
               lower_url[std::string_view("localhost").size()] == '/' ||
               lower_url[std::string_view("localhost").size()] == '?' ||
               lower_url[std::string_view("localhost").size()] == '#';
    }

    std::string guess_content_type(const std::string &body)
    {
        const auto first = body.find_first_not_of(" \t\r\n");
        if (first != std::string::npos && (body[first] == '{' || body[first] == '['))
            return "application/json";
        return "text/plain";
    }

    namespace
    {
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

    FlagResult parse_request_flag(int argc, char **argv, int &i,
                                  RequestSpec &spec, std::string &error)
    {
        if (i >= argc)
            return FlagResult::NotMine;
        const std::string_view argument{argv[i]};
        if (argument != "-m" && argument != "-b" && argument != "-H" &&
            argument != "--body-file" && argument != "--timeout")
            return FlagResult::NotMine;

        if (i + 1 >= argc)
        {
            error = "missing value for " + std::string(Colors::RED) + std::string(argument);
            return FlagResult::Error;
        }

        const std::string_view value{argv[++i]};
        if (argument == "--timeout")
        {
            int parsed_value = 0;
            if (!Utility::parse_positive_int(value, parsed_value))
            {
                error = std::string(Colors::RED) + "--timeout" + Colors::RESET +
                        " must be a positive integer";
                return FlagResult::Error;
            }
            if (parsed_value < 100)
            {
                error = std::string(Colors::RED) + "--timeout" + Colors::RESET +
                        " must be at least 100 ms";
                return FlagResult::Error;
            }
            spec.timeout_ms = parsed_value;
        }
        else if (argument == "-m")
        {
            if (!parse_http_method(value, spec.method))
            {
                error = "unsupported HTTP method: " + std::string(Colors::RED) + std::string(value);
                return FlagResult::Error;
            }
        }
        else if (argument == "-H")
        {
            std::string header, header_error;
            if (!parse_custom_header(value, header, header_error))
            {
                error = std::string(Colors::RED) + "-H" + Colors::RESET + " " + header_error;
                return FlagResult::Error;
            }
            spec.headers.push_back(std::move(header));
        }
        else if (argument == "--body-file")
        {
            if (spec.body_set)
            {
                error = std::string(Colors::RED) + "--body-file" + Colors::RESET +
                        " cannot be used together with " +
                        std::string(Colors::GREEN) + "-b" + Colors::RESET;
                return FlagResult::Error;
            }
            spec.body_file = value;
            spec.body_from_file = true;
        }
        else
        {
            if (spec.body_from_file)
            {
                error = std::string(Colors::GREEN) + "-b" + Colors::RESET +
                        " cannot be used together with " +
                        std::string(Colors::RED) + "--body-file" + Colors::RESET;
                return FlagResult::Error;
            }
            spec.body = value;
            spec.body_set = true;
        }
        return FlagResult::Consumed;
    }

    bool finalize_request(RequestSpec &spec, std::string &error)
    {
        if (spec.body_set && spec.body_from_file)
        {
            error = std::string(Colors::RED) + "--body-file" + Colors::RESET +
                    " cannot be used together with " +
                    std::string(Colors::GREEN) + "-b" + Colors::RESET;
            return false;
        }
        if (!spec.body_from_file)
            return true;

        std::ifstream input(spec.body_file, std::ios::binary);
        if (!input)
        {
            error = "cannot read body file: " + spec.body_file;
            return false;
        }
        try
        {
            spec.body.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        }
        catch (const std::exception &)
        {
            error = "cannot read body file: " + spec.body_file;
            return false;
        }
        if (input.bad())
        {
            error = "cannot read body file: " + spec.body_file;
            return false;
        }
        return true;
    }
}
