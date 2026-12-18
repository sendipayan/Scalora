#pragma once
// Platform-specific process readers. Implementations expose the same snapshot API.
#include <set>
#include <vector>

struct ProcSnapshot {
    bool ok = false;                 // false = process gone or unreadable
    int  ppid = 0;
    long rss_kb = 0;
    long hwm_kb = 0;                 // kernel's own peak RSS for this process
    long pss_kb = -1;                // Linux PSS; -1 = not requested or no permission
    long private_kb = -1;            // Windows private bytes; -1 = not available
    int  threads = 0;
    int  fds = -1;                   // -1 = not requested or no permission
    unsigned long long ticks = 0;        // utime + stime (counter)
    unsigned long long start_ticks = 0;  // process start time, detects PID reuse
};

std::set<unsigned long> listening_inodes(int port);
std::set<int>           pids_for_inodes(const std::set<unsigned long>& inodes);
// Roots plus all descendants, each PID exactly once.
std::vector<int>        process_tree(const std::set<int>& roots);
ProcSnapshot            read_proc(int pid, bool want_pss, bool want_fds);
int                     self_pid();
