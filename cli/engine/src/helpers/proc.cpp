#include "../../headers/proc.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;

static bool is_number(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(),
        [](unsigned char c) { return std::isdigit(c); });
}

// Port -> socket inodes of LISTEN sockets (IPv4 and IPv6).
std::set<unsigned long> listening_inodes(int port) {
    std::set<unsigned long> out;
    for (const char* file : {"/proc/net/tcp", "/proc/net/tcp6"}) {
        std::ifstream f(file);
        std::string line;
        std::getline(f, line);                                   // header
        while (std::getline(f, line)) {
            std::istringstream ss(line);
            std::string sl, local, remote, state, queues, timer, rexmit, uid, timeout;
            unsigned long inode = 0;
            ss >> sl >> local >> remote >> state >> queues >> timer
               >> rexmit >> uid >> timeout >> inode;
            if (state != "0A") continue;                         // 0A = LISTEN
            auto pos = local.rfind(':');
            if (pos == std::string::npos) continue;
            try {
                int p = std::stoi(local.substr(pos + 1), nullptr, 16);
                if (p == port && inode != 0) out.insert(inode);
            } catch (...) {}
        }
    }
    return out;
}

// Inodes -> PIDs holding those sockets open (needs permission on /proc/<pid>/fd).
std::set<int> pids_for_inodes(const std::set<unsigned long>& inodes) {
    std::set<std::string> targets;
    for (auto i : inodes) targets.insert("socket:[" + std::to_string(i) + "]");

    std::set<int> pids;
    std::error_code ec;
    for (auto& proc : fs::directory_iterator("/proc", ec)) {
        std::string name = proc.path().filename().string();
        if (!is_number(name)) continue;
        std::error_code e2;
        fs::directory_iterator it(proc.path() / "fd",
                                  fs::directory_options::skip_permission_denied, e2);
        if (e2) continue;
        for (; it != fs::directory_iterator(); it.increment(e2)) {
            if (e2) break;
            std::error_code e3;
            auto t = fs::read_symlink(it->path(), e3);
            if (!e3 && targets.count(t.string())) { pids.insert(std::stoi(name)); break; }
        }
    }
    return pids;
}

static int read_ppid(int pid) {
    std::ifstream st("/proc/" + std::to_string(pid) + "/status");
    std::string line;
    while (std::getline(st, line))
        if (line.rfind("PPid:", 0) == 0) return std::stoi(line.substr(5));
    return -1;
}

std::vector<int> process_tree(const std::set<int>& roots) {
    std::map<int, std::vector<int>> children;
    std::error_code ec;
    for (auto& p : fs::directory_iterator("/proc", ec)) {
        std::string name = p.path().filename().string();
        if (!is_number(name)) continue;
        int pid = std::stoi(name);
        int ppid = read_ppid(pid);
        if (ppid >= 0) children[ppid].push_back(pid);
    }
    std::vector<int> out;
    std::set<int> seen;                                  // dedup: a master and its
    for (int r : roots) if (seen.insert(r).second) out.push_back(r);   // workers may
    for (size_t i = 0; i < out.size(); ++i)                            // both be roots
        for (int c : children[out[i]])
            if (seen.insert(c).second) out.push_back(c);
    return out;
}

ProcSnapshot read_proc(int pid, bool want_pss, bool want_fds) {
    ProcSnapshot s;
    const std::string base = "/proc/" + std::to_string(pid);

    std::ifstream st(base + "/status");
    if (!st) return s;
    std::string line;
    while (std::getline(st, line)) {
        try {
            if      (line.rfind("PPid:", 0)    == 0) s.ppid    = std::stoi(line.substr(5));
            else if (line.rfind("VmRSS:", 0)   == 0) s.rss_kb  = std::stol(line.substr(6));
            else if (line.rfind("VmHWM:", 0)   == 0) s.hwm_kb  = std::stol(line.substr(6));
            else if (line.rfind("Threads:", 0) == 0) s.threads = std::stoi(line.substr(8));
        } catch (...) {}
    }

    // stat: the name in field 2 may contain spaces/parens, so parse after the LAST ')'.
    std::ifstream sf(base + "/stat");
    std::string stat((std::istreambuf_iterator<char>(sf)), {});
    auto close = stat.rfind(')');
    if (close == std::string::npos || close + 2 >= stat.size()) return s;
    std::istringstream rest(stat.substr(close + 2));
    std::string tok;
    unsigned long long utime = 0, stime = 0;
    try {
        for (int i = 0; i <= 19; ++i) {                  // i=0 is field 3
            if (!(rest >> tok)) return s;
            if (i == 11) utime = std::stoull(tok);       // field 14
            if (i == 12) stime = std::stoull(tok);       // field 15
            if (i == 19) s.start_ticks = std::stoull(tok); // field 22
        }
    } catch (...) { return s; }
    s.ticks = utime + stime;

    if (want_pss) {
        std::ifstream sm(base + "/smaps_rollup");        // fails without permission
        while (std::getline(sm, line))
            if (line.rfind("Pss:", 0) == 0) {
                try { s.pss_kb = std::stol(line.substr(4)); } catch (...) {}
                break;
            }
    }
    if (want_fds) {
        std::error_code ec;
        int n = 0;
        fs::directory_iterator it(base + "/fd", ec), end;
        if (!ec) {
            for (; it != end; it.increment(ec)) { if (ec) break; ++n; }
            s.fds = n;
        }
    }
    s.ok = true;
    return s;
}

int self_pid() { return static_cast<int>(getpid()); }
