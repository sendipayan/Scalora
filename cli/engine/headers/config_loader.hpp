#pragma once

#include "http_client.hpp"

#include <string>
#include <vector>

namespace Analyze
{
    struct Route
    {
        std::string label;
        std::string path_and_query;
        std::string method;
        std::vector<std::string> headers;
        std::string body;
        std::vector<int> expected_status;
        double traffic = 1.0;
        bool head = false;
        bool content_type_added = false;
    };

    struct Scenario
    {
        std::string base_url;
        UrlParts base;
        std::vector<Route> routes;
    };

    bool load_scenario(const std::string &file, Scenario &out, std::string &error);
    std::string build_route_request(const Scenario &scenario, const Route &route);
}
