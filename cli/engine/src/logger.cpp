#include "../headers/logger.hpp"
#include "../headers/colors.hpp"
#include <iostream>

namespace Logger {

    void banner(bool fancy) {
        if (fancy){
        std::cout << '\n'
                  << Colors::BOLD_PURPLE
                  << "   ███████╗ ██████╗ █████╗ ██╗      ██████╗ ██████╗  █████╗\n"
                  << "   ██╔════╝██╔════╝██╔══██╗██║     ██╔═══██╗██╔══██╗██╔══██╗\n"
                  << "   ███████╗██║     ███████║██║     ██║   ██║██████╔╝███████║\n"
                  << "   ╚════██║██║     ██╔══██║██║     ██║   ██║██╔══██╗██╔══██║\n"
                  << "   ███████║╚██████╗██║  ██║███████╗╚██████╔╝██║  ██║██║  ██║\n"
                  << "   ╚══════╝ ╚═════╝╚═╝  ╚═╝╚══════╝ ╚═════╝ ╚═╝  ╚═╝╚═╝  ╚═╝\n"
                  << Colors::RESET
                  << Colors::GRAY << "        Application Capacity Analyzer" << Colors::RESET
                  << '\n';
        } else {
            std::cout<<'\n'
            <<"SCALORA - Application Capacity Analyzer"
            <<'\n';
        }
    }

    void success(const std::string& message) {
        if (Colors::enabled())
            std::cout << Colors::GREEN << "Success\n" << Colors::RESET;
        std::cout << message << '\n';
    }

    void error(const std::string& message) {
        if (Colors::enabled())
            std::cerr << Colors::RED << "Error\n" << Colors::RESET;
        std::cerr << message << '\n';
    }

    void info(const std::string& message) {
        if (Colors::enabled())
            std::cout << Colors::CYAN << "[i] Info\n" << Colors::RESET;
        std::cout << message << '\n';
    }

    void warning(const std::string& message) {
        if (Colors::enabled())
            std::cout << Colors::YELLOW << "Warning\n" << Colors::RESET;
        std::cout << message << '\n';
    }

}
