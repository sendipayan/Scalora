#pragma once

namespace Watch
{

    int watch_command(int argc, char **argv);
    struct WatchOptions
    {
        int port = 0;
        int interval_ms = 1000;    // window length
        int sub_interval_ms = 100; // gauge sampling inside a window
        bool json = false;
    };
    int run_watch(const WatchOptions &opts); // returns an exit code

}