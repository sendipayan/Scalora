#include "../headers/logger.hpp"
#include <iostream>

namespace Logger {

    const std::string RESET = "\033[0m";
    const std::string GREEN = "\033[32m";
    const std::string RED = "\033[31m";
    const std::string CYAN = "\033[36m";
    const std::string YELLOW = "\033[33m";
    const std::string BANNER_PURPLE = "\033[1;38;2;167;139;250m";
    const std::string GRAY = "\033[90m";

    void banner() {
        std::cout << '\n'
                  << BANNER_PURPLE
                  << "   ███████╗ ██████╗ █████╗ ██╗      ██████╗ ██████╗  █████╗\n"
                  << "   ██╔════╝██╔════╝██╔══██╗██║     ██╔═══██╗██╔══██╗██╔══██╗\n"
                  << "   ███████╗██║     ███████║██║     ██║   ██║██████╔╝███████║\n"
                  << "   ╚════██║██║     ██╔══██║██║     ██║   ██║██╔══██╗██╔══██║\n"
                  << "   ███████║╚██████╗██║  ██║███████╗╚██████╔╝██║  ██║██║  ██║\n"
                  << "   ╚══════╝ ╚═════╝╚═╝  ╚═╝╚══════╝ ╚═════╝ ╚═╝  ╚═╝╚═╝  ╚═╝\n"
                  << RESET
                  << GRAY << "        Application Capacity Analyzer" << RESET
                  << '\n';
    }

    void success(const std::string& message) {
        std::cout << GREEN << "✔ Success\n" << RESET
                  << message << '\n';
    }

    void error(const std::string& message) {
        std::cerr << RED << "✖ Error\n" << RESET
                  << message << '\n';
    }

    void info(const std::string& message) {
        std::cout << CYAN << "ℹ Info\n" << RESET
                  << message << '\n';
    }

    void warning(const std::string& message) {
        std::cout << YELLOW << "⚠ Warning\n" << RESET
                  << message << '\n';
    }

}
