#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace Request
{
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

    struct RequestSpec
    {
        HttpMethod method = HttpMethod::Get;
        std::string body;
        std::string body_file;
        bool body_set = false;
        bool body_from_file = false;
        std::vector<std::string> headers;
        int timeout_ms = 10000;
    };

    enum class FlagResult { NotMine, Consumed, Error };

    bool parse_http_method(std::string_view input, HttpMethod &method);
    std::string http_method_name(HttpMethod method);
    bool is_http_target(std::string_view url);
    bool parse_custom_header(std::string_view input, std::string &canonical, std::string &error);
    bool has_header_named(const std::vector<std::string> &headers, std::string_view wanted);
    std::string guess_content_type(const std::string &body);
    std::string json_string(std::string_view value);
    std::string human_bytes(double value);

    // Parses -m, -b, -H, --body-file, and --timeout at argv[i].
    // On Consumed or Error, i has advanced over the value when one was present.
    FlagResult parse_request_flag(int argc, char **argv, int &i,
                                  RequestSpec &spec, std::string &error);
    bool finalize_request(RequestSpec &spec, std::string &error);
}
