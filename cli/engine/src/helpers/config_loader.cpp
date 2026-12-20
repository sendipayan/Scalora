#include "../../headers/config_loader.hpp"
#include "../../headers/http_client.hpp"
#include "../../headers/request_spec.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace Analyze
{
    namespace
    {
        using Json = nlohmann::json;

        void set_error(std::string &error, const std::string &file,
                       const std::string &location, const std::string &detail)
        {
            error = file + ": " + location + ": " + detail;
        }

        bool known_keys(const Json &value, const std::set<std::string> &allowed,
                        const std::string &file, const std::string &location,
                        std::string &error)
        {
            for (auto it = value.begin(); it != value.end(); ++it)
            {
                if (!allowed.contains(it.key()))
                {
                    set_error(error, file, location + "." + it.key(), "unknown key");
                    return false;
                }
            }
            return true;
        }

        std::string encode_component(std::string_view text)
        {
            constexpr char hex[] = "0123456789ABCDEF";
            std::string encoded;
            for (unsigned char byte : text)
            {
                const bool unreserved =
                    (byte >= 'A' && byte <= 'Z') ||
                    (byte >= 'a' && byte <= 'z') ||
                    (byte >= '0' && byte <= '9') ||
                    byte == '-' || byte == '.' || byte == '_' || byte == '~';
                if (unreserved)
                {
                    encoded.push_back(static_cast<char>(byte));
                }
                else
                {
                    encoded.push_back('%');
                    encoded.push_back(hex[byte >> 4]);
                    encoded.push_back(hex[byte & 0x0f]);
                }
            }
            return encoded;
        }

        bool scalar_text(const Json &value, std::string &out)
        {
            if (value.is_string())
            {
                out = value.get<std::string>();
                return true;
            }
            if (value.is_number() || value.is_boolean())
            {
                out = value.dump();
                return true;
            }
            return false;
        }

        bool append_query_value(const Json &value, const std::string &key,
                                const std::string &file, const std::string &location,
                                std::string &query, std::string &error)
        {
            std::string text;
            if (!scalar_text(value, text))
            {
                set_error(error, file, location,
                          "expected a string, number, boolean, or an array of those values");
                return false;
            }
            if (!query.empty())
                query.push_back('&');
            query += encode_component(key);
            query.push_back('=');
            query += encode_component(text);
            return true;
        }

        bool read_body_file(const std::filesystem::path &config_path,
                            const std::string &body_file, std::string &body,
                            const std::string &file, const std::string &location,
                            std::string &error)
        {
            std::filesystem::path path(body_file);
            if (path.is_relative())
                path = config_path.parent_path() / path;
            std::ifstream input(path, std::ios::binary);
            if (!input)
            {
                set_error(error, file, location,
                          "cannot read body file " + Request::json_string(body_file));
                return false;
            }
            try
            {
                body.assign(std::istreambuf_iterator<char>(input),
                            std::istreambuf_iterator<char>());
            }
            catch (const std::exception &)
            {
                set_error(error, file, location,
                          "cannot read body file " + Request::json_string(body_file));
                return false;
            }
            if (input.bad())
            {
                set_error(error, file, location,
                          "cannot read body file " + Request::json_string(body_file));
                return false;
            }
            return true;
        }

        bool parse_route(const Json &value, const std::string &file,
                         const std::filesystem::path &config_path,
                         const std::string &base_path, std::set<std::string> &seen_paths,
                         Route &route, std::string &error)
        {
            const std::string location = "routes[" + std::to_string(seen_paths.size()) + "]";
            if (!value.is_object())
            {
                set_error(error, file, location, "expected an object");
                return false;
            }
            if (!known_keys(value,
                    {"path", "method", "query", "headers", "body", "body_file",
                     "expected_status", "traffic"},
                    file, location, error))
                return false;

            const auto path_it = value.find("path");
            if (path_it == value.end())
            {
                set_error(error, file, location + ".path", "required key is missing");
                return false;
            }
            if (!path_it->is_string())
            {
                set_error(error, file, location + ".path", "expected a string");
                return false;
            }
            std::string path = path_it->get<std::string>();
            if (path.find_first_of("?#") != std::string::npos)
            {
                set_error(error, file, location + ".path", "must not contain '?' or '#'; use query");
                return false;
            }
            if (path.empty() || path.front() != '/')
                path.insert(path.begin(), '/');
            std::string full_path = base_path;
            while (full_path.size() > 1 && full_path.back() == '/')
                full_path.pop_back();
            if (full_path.empty() || full_path == "/")
                full_path.clear();
            full_path += path;
            if (!seen_paths.insert(full_path).second)
            {
                set_error(error, file, location + ".path",
                          "duplicate route path " + Request::json_string(full_path));
                return false;
            }

            Request::HttpMethod parsed_method = Request::HttpMethod::Get;
            if (const auto method_it = value.find("method"); method_it != value.end())
            {
                if (!method_it->is_string())
                {
                    set_error(error, file, location + ".method", "expected a string");
                    return false;
                }
                const std::string method_text = method_it->get<std::string>();
                if (!Request::parse_http_method(method_text, parsed_method))
                {
                    set_error(error, file, location + ".method",
                              "unsupported method " + Request::json_string(method_text));
                    return false;
                }
                if (parsed_method == Request::HttpMethod::Connect)
                {
                    set_error(error, file, location + ".method",
                              "CONNECT opens a proxy tunnel and cannot be used for load testing");
                    return false;
                }
            }
            route.method = Request::http_method_name(parsed_method);
            route.head = parsed_method == Request::HttpMethod::Head;

            if (const auto query_it = value.find("query"); query_it != value.end())
            {
                if (!query_it->is_object())
                {
                    set_error(error, file, location + ".query", "expected an object");
                    return false;
                }
                std::string query;
                for (auto item = query_it->begin(); item != query_it->end(); ++item)
                {
                    const std::string item_location = location + ".query." + item.key();
                    if (item->is_array())
                    {
                        for (std::size_t index = 0; index < item->size(); ++index)
                        {
                            if (!append_query_value((*item)[index], item.key(), file,
                                    item_location + "[" + std::to_string(index) + "]",
                                    query, error))
                                return false;
                        }
                    }
                    else if (!append_query_value(*item, item.key(), file,
                                                  item_location, query, error))
                    {
                        return false;
                    }
                }
                if (!query.empty())
                {
                    full_path.push_back('?');
                    full_path += query;
                }
            }
            route.path_and_query = full_path;
            route.label = route.method + " " + route.path_and_query;

            if (const auto headers_it = value.find("headers"); headers_it != value.end())
            {
                if (!headers_it->is_object())
                {
                    set_error(error, file, location + ".headers", "expected an object");
                    return false;
                }
                for (auto item = headers_it->begin(); item != headers_it->end(); ++item)
                {
                    auto append_header = [&](const Json &header_value,
                                             const std::string &header_location)
                    {
                        if (!header_value.is_string())
                        {
                            set_error(error, file, header_location, "expected a string");
                            return false;
                        }
                        const std::string line = item.key() + ": " +
                                                 header_value.get<std::string>();
                        std::string canonical, header_error;
                        if (!Request::parse_custom_header(line, canonical, header_error))
                        {
                            set_error(error, file, header_location, header_error);
                            return false;
                        }
                        route.headers.push_back(std::move(canonical));
                        return true;
                    };
                    const std::string header_location = location + ".headers." + item.key();
                    if (item->is_array())
                    {
                        for (std::size_t index = 0; index < item->size(); ++index)
                        {
                            if (!append_header((*item)[index], header_location + "[" +
                                               std::to_string(index) + "]"))
                                return false;
                        }
                    }
                    else if (!append_header(*item, header_location))
                    {
                        return false;
                    }
                }
            }

            const auto body_it = value.find("body");
            const auto body_file_it = value.find("body_file");
            if (body_it != value.end() && body_file_it != value.end())
            {
                set_error(error, file, location + ".body_file",
                          "cannot be used together with body");
                return false;
            }
            if (body_it != value.end())
            {
                if (body_it->is_string())
                    route.body = body_it->get<std::string>();
                else if (body_it->is_object() || body_it->is_array())
                    route.body = body_it->dump();
                else
                {
                    set_error(error, file, location + ".body",
                              "expected a string, object, or array");
                    return false;
                }
            }
            else if (body_file_it != value.end())
            {
                if (!body_file_it->is_string())
                {
                    set_error(error, file, location + ".body_file", "expected a string");
                    return false;
                }
                if (!read_body_file(config_path, body_file_it->get<std::string>(),
                                    route.body, file, location + ".body_file", error))
                    return false;
            }

            if (!route.body.empty() && !Request::has_header_named(route.headers, "content-type"))
            {
                route.headers.push_back("Content-Type: " +
                                        Request::guess_content_type(route.body));
                route.content_type_added = true;
            }

            if (const auto expected_it = value.find("expected_status");
                expected_it != value.end())
            {
                auto append_status = [&](const Json &status, const std::string &status_location)
                {
                    if (!status.is_number_integer())
                    {
                        set_error(error, file, status_location, "expected an integer from 100 to 599");
                        return false;
                    }
                    const long long code = status.get<long long>();
                    if (code < 100 || code > 599)
                    {
                        set_error(error, file, status_location, "status must be between 100 and 599");
                        return false;
                    }
                    route.expected_status.push_back(static_cast<int>(code));
                    return true;
                };
                if (expected_it->is_array())
                {
                    for (std::size_t index = 0; index < expected_it->size(); ++index)
                    {
                        if (!append_status((*expected_it)[index], location +
                                           ".expected_status[" + std::to_string(index) + "]"))
                            return false;
                    }
                }
                else if (!append_status(*expected_it, location + ".expected_status"))
                {
                    return false;
                }
            }

            if (const auto traffic_it = value.find("traffic"); traffic_it != value.end())
            {
                if (!traffic_it->is_number())
                {
                    set_error(error, file, location + ".traffic", "expected a percentage from 0 to 100");
                    return false;
                }
                route.traffic = traffic_it->get<double>();
                if (!std::isfinite(route.traffic) || route.traffic < 0.0 || route.traffic > 100.0)
                {
                    set_error(error, file, location + ".traffic", "must be between 0 and 100");
                    return false;
                }
            }
            return true;
        }

        std::pair<std::size_t, std::size_t> line_column(std::string_view text,
                                                       std::size_t byte)
        {
            std::size_t line = 1;
            std::size_t column = 1;
            const std::size_t end = byte == 0 ? 0 : std::min(byte - 1, text.size());
            for (std::size_t i = 0; i < end; ++i)
            {
                if (text[i] == '\n')
                {
                    ++line;
                    column = 1;
                }
                else
                {
                    ++column;
                }
            }
            return {line, column};
        }
    }

    bool load_scenario(const std::string &file, Scenario &out, std::string &error)
    {
        std::ifstream input(file, std::ios::binary);
        if (!input)
        {
            set_error(error, file, "$", "cannot read config file");
            return false;
        }
        const std::string source((std::istreambuf_iterator<char>(input)),
                                 std::istreambuf_iterator<char>());
        if (input.bad())
        {
            set_error(error, file, "$", "cannot read config file");
            return false;
        }

        Json document;
        try
        {
            document = Json::parse(source);
        }
        catch (const Json::parse_error &exception)
        {
            const auto [line, column] = line_column(source, exception.byte);
            error = file + ": line " + std::to_string(line) + ", column " +
                    std::to_string(column) + ": bad JSON: " + exception.what();
            return false;
        }
        if (!document.is_object())
        {
            set_error(error, file, "$", "expected an object");
            return false;
        }
        if (!known_keys(document, {"url", "routes"}, file, "$", error))
            return false;

        const auto url_it = document.find("url");
        if (url_it == document.end())
        {
            set_error(error, file, "url", "required key is missing");
            return false;
        }
        if (!url_it->is_string())
        {
            set_error(error, file, "url", "expected a string");
            return false;
        }
        Scenario scenario;
        scenario.base_url = url_it->get<std::string>();
        if (scenario.base_url.find_first_of("?#") != std::string::npos)
        {
            set_error(error, file, "url", "must not contain a query or fragment");
            return false;
        }
        std::string url_error;
        if (!parse_url(scenario.base_url, scenario.base, url_error))
        {
            set_error(error, file, "url", url_error);
            return false;
        }

        const auto routes_it = document.find("routes");
        if (routes_it == document.end())
        {
            set_error(error, file, "routes", "required key is missing");
            return false;
        }
        if (!routes_it->is_array())
        {
            set_error(error, file, "routes", "expected an array");
            return false;
        }
        if (routes_it->empty())
        {
            set_error(error, file, "routes", "must contain at least one route");
            return false;
        }

        std::string base_path = scenario.base.path;
        while (base_path.size() > 1 && base_path.back() == '/')
            base_path.pop_back();
        std::set<std::string> seen_paths;
        scenario.routes.reserve(routes_it->size());
        double total_traffic = 0.0;
        const std::filesystem::path config_path(file);
        for (const Json &route_value : *routes_it)
        {
            Route route;
            if (!parse_route(route_value, file, config_path, base_path,
                             seen_paths, route, error))
                return false;
            total_traffic += route.traffic;
            scenario.routes.push_back(std::move(route));
        }
        if (!std::isfinite(total_traffic) || std::abs(total_traffic - 100.0) > 1e-6)
        {
            std::ostringstream total_text;
            total_text << total_traffic;
            set_error(error, file, "routes",
                      "traffic percentages must add up to 100 (total is " +
                      total_text.str() + "%)");
            return false;
        }
        out = std::move(scenario);
        return true;
    }

    std::string build_route_request(const Scenario &scenario, const Route &route)
    {
        UrlParts target = scenario.base;
        target.path = route.path_and_query;
        return build_request(route.method, target, route.headers, route.body);
    }
}
