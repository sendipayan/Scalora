#pragma once
#include<string>

namespace Utility{

    std::string usage_text();

    bool parse_positive_int(std::string_view text, int &value);

    int usage_error(const std::string &message);

    std::string toLower(std::string);
    
}