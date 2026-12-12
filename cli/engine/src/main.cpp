#include <string>
#include <string_view>
#include <unordered_map>
#include <functional>
#include "../headers/colors.hpp"
#include "../headers/logger.hpp"
#include "../headers/utility.hpp"
#include "../headers/watch.hpp"
#include "../headers/fancy.hpp"

int main(int argc, char **argv)
{
    auto caps = fancy::setup_console();   // from the earlier step
    Colors::enable(caps.color);  
    Logger::banner(caps.unicode);

    using Command = std::function<int(int, char **)>;

    const std::unordered_map<std::string, Command> commands = {
        {"watch", Watch::watch_command}};

    if (argc < 2)
    {
        return Utility::usage_error(
            "a subcommand is required (try " +
            std::string(Colors::GREEN) + "watch" +
            Colors::RESET + " )");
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
