#include "../../headers/watch.hpp"
#include "../../headers/utility.hpp"
#include "../../headers/colors.hpp"
#include "../../headers/logger.hpp"
#include<string_view>
#include<string>


namespace Watch{

    int watch_command(int argc, char **argv)
    {
        int port = 0;
        int interval_ms = 1000;
        bool json = false;
        bool has_port = false;

        for (int i = 2; i < argc; ++i)
        {
            const std::string_view argument{argv[i]};

            if (argument == "--json")
            {
                json = true;
                continue;
            }

            if (argument == "--port" || argument == "--interval")
            {
                const bool is_port = argument == "--port";

                if (i + 1 >= argc)
                {
                    return Utility::usage_error("missing value for " +
                                       std::string(Colors::RED) +
                                       std::string(argument));
                }

                int value = 0;

                if (!Utility::parse_positive_int(argv[++i], value))
                {
                    return Utility::usage_error(
                        std::string(Colors::RED) +
                        std::string(argument) +
                        std::string(Colors::RESET) +
                        " must be a positive integer");
                }

                if (is_port)
                {
                    if (value > 65535)
                    {
                        return Utility::usage_error(
                            std::string(Colors::GREEN) +
                            "--port" + Colors::RESET +
                            " must be between 1 and 65535");
                    }

                    port = value;
                    has_port = true;
                }
                else
                {
                    interval_ms = value;
                }

                continue;
            }

            return Utility::usage_error(
                std::string(Colors::GRAY) +
                "unknown argument: " + std::string(argument));
        }

        if (!has_port)
        {
            return Utility::usage_error(
                std::string(Colors::GREEN) +
                "--port" + Colors::RESET +
                " is required for " + Colors::GREEN + "watch");
        }

        Logger::success(
            "Watch configured: port=" + std::to_string(port) +
            ", interval=" + std::to_string(interval_ms) + "ms" +
            ", json=" + (json ? "true" : "false"));

        return 0;
    }
} 