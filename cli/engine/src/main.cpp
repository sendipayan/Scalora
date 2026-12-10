#include <CLI/CLI.hpp>
#include <iostream>

int main(int argc, char** argv) {
    CLI::App app{"Scalora: find how many users your server can hold"};
    app.require_subcommand(1);          // must give exactly one command

    int  port = 0;
    int  interval_ms = 1000;
    bool json = false;

    auto* watch = app.add_subcommand("watch", "Sample memory and CPU of a port's process");

    watch->add_option("--port", port, "Port to inspect")
         ->required()
         ->check(CLI::Range(1, 65535));

    watch->add_option("--interval", interval_ms, "Sample interval in ms")
         ->check(CLI::PositiveNumber);
         
    watch->add_flag("--json", json, "Print one JSON line per sample");

    CLI11_PARSE(app, argc, argv);

    if (watch->parsed()) {
        std::cout << "watch port=" << port
                  << " interval=" << interval_ms
                  << " json=" << json << '\n';
    }
    return 0;
}