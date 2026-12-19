#include "../../headers/proc.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <climits>
#include <map>
#include <set>
#include <vector>

namespace
{
    unsigned long long filetime_value(const FILETIME &time)
    {
        ULARGE_INTEGER value{};
        value.LowPart = time.dwLowDateTime;
        value.HighPart = time.dwHighDateTime;
        return value.QuadPart;
    }

    bool read_process_entry(int pid, int &ppid, int &threads)
    {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE)
            return false;

        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        bool found = false;
        if (Process32FirstW(snapshot, &entry))
        {
            do
            {
                if (entry.th32ProcessID == static_cast<DWORD>(pid))
                {
                    ppid = static_cast<int>(entry.th32ParentProcessID);
                    threads = static_cast<int>(entry.cntThreads);
                    found = true;
                    break;
                }
            } while (Process32NextW(snapshot, &entry));
        }

        CloseHandle(snapshot);
        return found;
    }

    void add_listening_pids(int port, std::set<unsigned long> &out)
    {
        ULONG size = 0;
        DWORD result = GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET,
                                           TCP_TABLE_OWNER_PID_ALL, 0);
        if (result != ERROR_INSUFFICIENT_BUFFER || size == 0)
            return;

        std::vector<BYTE> buffer(size);
        auto *table = reinterpret_cast<PMIB_TCPTABLE_OWNER_PID>(buffer.data());
        result = GetExtendedTcpTable(table, &size, FALSE, AF_INET,
                                     TCP_TABLE_OWNER_PID_ALL, 0);
        if (result == NO_ERROR)
        {
            for (DWORD i = 0; i < table->dwNumEntries; ++i)
            {
                const auto &row = table->table[i];
                if (row.dwState == MIB_TCP_STATE_LISTEN &&
                    ntohs(static_cast<u_short>(row.dwLocalPort)) == port &&
                    row.dwOwningPid != 0)
                    out.insert(static_cast<unsigned long>(row.dwOwningPid));
            }
        }

        size = 0;
        result = GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET6,
                                     TCP_TABLE_OWNER_PID_ALL, 0);
        if (result != ERROR_INSUFFICIENT_BUFFER || size == 0)
            return;

        buffer.resize(size);
        auto *table6 = reinterpret_cast<PMIB_TCP6TABLE_OWNER_PID>(buffer.data());
        result = GetExtendedTcpTable(table6, &size, FALSE, AF_INET6,
                                     TCP_TABLE_OWNER_PID_ALL, 0);
        if (result == NO_ERROR)
        {
            for (DWORD i = 0; i < table6->dwNumEntries; ++i)
            {
                const auto &row = table6->table[i];
                if (row.dwState == MIB_TCP_STATE_LISTEN &&
                    ntohs(static_cast<u_short>(row.dwLocalPort)) == port &&
                    row.dwOwningPid != 0)
                    out.insert(static_cast<unsigned long>(row.dwOwningPid));
            }
        }
    }
}

// Windows exposes the owning PID directly in its TCP table, so these values
// occupy the same intermediate role as socket inodes in the Linux reader.
std::set<unsigned long> listening_inodes(int port)
{
    std::set<unsigned long> out;
    add_listening_pids(port, out);
    return out;
}

// The Windows listener table already identifies the processes holding the sockets.
std::set<int> pids_for_inodes(const std::set<unsigned long> &inodes)
{
    std::set<int> pids;
    for (unsigned long pid : inodes)
        if (pid != 0 && pid <= static_cast<unsigned long>(INT_MAX))
            pids.insert(static_cast<int>(pid));
    return pids;
}

std::vector<int> process_tree(const std::set<int> &roots)
{
    std::map<int, std::vector<int>> children;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry))
        {
            do
            {
                const int pid = static_cast<int>(entry.th32ProcessID);
                const int ppid = static_cast<int>(entry.th32ParentProcessID);
                children[ppid].push_back(pid);
            } while (Process32NextW(snapshot, &entry));
        }
        CloseHandle(snapshot);
    }

    std::vector<int> out;
    std::set<int> seen; // dedup: a master and its workers may both be roots
    for (int r : roots)
        if (seen.insert(r).second)
            out.push_back(r);
    for (size_t i = 0; i < out.size(); ++i)
        for (int c : children[out[i]])
            if (seen.insert(c).second)
                out.push_back(c);
    return out;
}

ProcSnapshot read_proc(int pid, bool want_pss, bool want_fds)
{
    ProcSnapshot s;
    (void)want_pss; // Windows has no direct equivalent to Linux smaps_rollup PSS.

    int ppid = 0;
    int threads = 0;
    if (!read_process_entry(pid, ppid, threads))
        return s;
    s.ppid = ppid;
    s.threads = threads;

    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ,
                                 FALSE, static_cast<DWORD>(pid));
    if (!process)
        return s;

    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(process, &creation, &exit, &kernel, &user))
    {
        CloseHandle(process);
        return s;
    }

    s.ticks = filetime_value(kernel) + filetime_value(user);
    s.start_ticks = filetime_value(creation);

    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (GetProcessMemoryInfo(process,
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory),
                             sizeof(memory)))
    {
        s.rss_kb = static_cast<long>(memory.WorkingSetSize / 1024);
        s.hwm_kb = static_cast<long>(memory.PeakWorkingSetSize / 1024);
        s.private_kb = static_cast<long>(memory.PrivateUsage / 1024);
    }

    if (want_fds)
    {
        DWORD handles = 0;
        if (GetProcessHandleCount(process, &handles))
            s.fds = static_cast<int>(handles);
    }

    s.ok = true;
    CloseHandle(process);
    return s;
}

int self_pid() { return static_cast<int>(GetCurrentProcessId()); }
