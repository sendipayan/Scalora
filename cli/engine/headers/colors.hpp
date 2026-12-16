#pragma once

// ANSI color codes with a runtime on/off switch.
//
// Existing code keeps working unchanged: Colors::RED, Colors::RESET, etc. are still
// usable with std::cout and printf("%s"). They simply become empty strings when color
// is disabled, so no stray "[36m" text appears in pipes, files, or old consoles.
//
// Call Colors::enable(...) once at startup, before anything is printed:
//     Colors::enable(caps.color);

namespace Colors {

namespace detail {
    inline constexpr char RESET_[]       = "\033[0m";
    inline constexpr char GREEN_[]       = "\033[32m";
    inline constexpr char RED_[]         = "\033[31m";
    inline constexpr char CYAN_[]        = "\033[36m";
    inline constexpr char YELLOW_[]      = "\033[33m";
    inline constexpr char GRAY_[]        = "\033[90m";
    inline constexpr char BOLD_PURPLE_[] = "\033[1;38;2;167;139;250m";
    inline constexpr char CLEAR_LINE_[]  = "\033[2K";
}  // namespace detail

// The names used everywhere else in the code. Start with color on.
inline const char* RESET       = detail::RESET_;
inline const char* GREEN       = detail::GREEN_;
inline const char* RED         = detail::RED_;
inline const char* CYAN        = detail::CYAN_;
inline const char* YELLOW      = detail::YELLOW_;
inline const char* GRAY        = detail::GRAY_;
inline const char* BOLD_PURPLE = detail::BOLD_PURPLE_;
inline const char* CLEAR_LINE  = detail::CLEAR_LINE_;

inline bool g_enabled = true;

// Turn color on or off. Call once at startup, before any output and before any
// threads are started (it changes shared pointers).
inline void enable(bool on) {
    g_enabled = on;
    RESET       = on ? detail::RESET_       : "";
    GREEN       = on ? detail::GREEN_       : "";
    RED         = on ? detail::RED_         : "";
    CYAN        = on ? detail::CYAN_        : "";
    YELLOW      = on ? detail::YELLOW_      : "";
    GRAY        = on ? detail::GRAY_        : "";
    BOLD_PURPLE = on ? detail::BOLD_PURPLE_ : "";
    CLEAR_LINE  = on ? detail::CLEAR_LINE_  : "";
}

inline bool enabled() { return g_enabled; }

}  // namespace Colors