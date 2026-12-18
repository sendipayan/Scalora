#include <string>
#include <string_view>
#include <unordered_map>
#include <functional>
#include "../headers/colors.hpp"
#include "../headers/logger.hpp"
#include "../headers/utility.hpp"
#include "../headers/watch.hpp"
#include "../headers/fancy.hpp"
#include "../headers/hit.hpp"
#include "../headers/analyze.hpp"

int main(int argc, char **argv)
{
    auto caps = fancy::setup_console();
    Colors::enable(caps.color);

    bool json_output = false;
    for (int i = 2; i < argc; ++i)
    {
        if (std::string_view{argv[i]} == "--json")
        {
            json_output = true;
            break;
        }
    }

    // Banner is for interactive terminal runs only: never in JSON or pipes,
    // and Colors::enabled() is already false for pipes, NO_COLOR and SCALORA_ASCII.
    if (Colors::enabled() && !json_output)
    {
        Logger::banner(caps.unicode);
    }

    using Command = std::function<int(int, char **)>;

    const std::unordered_map<std::string, Command> commands = {
        {"watch", Watch::watch_command},
        {"hit", Hit::hit_command},
        {"analyze", Analyze::analyze_command}};

    if (argc < 2)
    {
        return Utility::usage_error("a subcommand is required.");
    }

    if (std::string{argv[1]} == "-h" || std::string{argv[1]} == "--help")
    {
        Logger::info(Utility::usage_text());
        return 0;
    }

    const auto command = commands.find(argv[1]);

    if (command == commands.end())
    {
        return Utility::usage_error(
            std::string(Colors::GRAY) +
            "unknown subcommand: " + Colors::RED + argv[1]);
    }

    return command->second(argc, argv);
}
