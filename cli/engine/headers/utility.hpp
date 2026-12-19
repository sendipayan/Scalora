#pragma once
#include <string>
#include <string_view>

namespace Utility{

    std::string usage_text();
    std::string hit_usage_text();
    std::string watch_usage_text();
    std::string analyze_usage_text();
    std::string config_json();

    bool parse_positive_int(std::string_view text, int &value);
    bool parse_non_negative_int(std::string_view text, int &value);

    int usage_error(const std::string &message, std::string_view command = {});

    std::string toLower(std::string);
    
}
