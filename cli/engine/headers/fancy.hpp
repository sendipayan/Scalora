#pragma once
#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
#else
  #include <unistd.h>
#endif

namespace fancy {

#ifdef _WIN32
inline UINT g_old_cp = 0;                     // only exists on Windows
inline void restore_cp() {
    if (g_old_cp) SetConsoleOutputCP(g_old_cp);
}
#endif

struct Caps { bool color; bool unicode; };

inline Caps setup_console() {
    Caps c{false, false};
    if (std::getenv("SCALORA_ASCII")) return c;
    bool no_color = std::getenv("NO_COLOR") != nullptr;
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) return c;   // piped
    c.color = !no_color && SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    g_old_cp = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    c.unicode = GetConsoleOutputCP() == CP_UTF8;
    std::atexit(restore_cp);
#else
    const bool tty = isatty(1) != 0;
    c.color = tty && !no_color;
    c.unicode = tty;
#endif
    return c;
}


}  // namespace fancy