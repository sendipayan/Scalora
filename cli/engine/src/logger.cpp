#include "../headers/logger.hpp"
#include "../headers/colors.hpp"
#include <iostream>

namespace Logger {

    void banner() {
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
    }

    void success(const std::string& message) {
        std::cout << Colors::GREEN << "✔ Success\n" << Colors::RESET
                  << message << '\n';
    }

    void error(const std::string& message) {
        std::cerr << Colors::RED << "✖ Error\n" << Colors::RESET
                  << message << '\n';
    }

    void info(const std::string& message) {
        std::cout << Colors::CYAN << "ℹ Info\n" << Colors::RESET
                  << message << '\n';
    }

    void warning(const std::string& message) {
        std::cout << Colors::YELLOW << "⚠ Warning\n" << Colors::RESET
                  << message << '\n';
    }

}
