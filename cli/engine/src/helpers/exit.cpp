
#include "../../headers/exit.hpp"

#ifdef _WIN32

#include <conio.h>

bool isEscapePressed() {
    if (_kbhit()) {
        return _getch() == 27;
    }

    return false;
}

#else

#include <termios.h>
#include <unistd.h>
#include <sys/select.h>

bool isEscapePressed() {
    static bool initialized = false;
    static termios oldTerm{};

    if (!initialized) {
        termios newTerm{};

        tcgetattr(STDIN_FILENO, &oldTerm);

        newTerm = oldTerm;
        newTerm.c_lflag &= ~(ICANON | ECHO);

        tcsetattr(STDIN_FILENO, TCSANOW, &newTerm);

        initialized = true;
    }

    fd_set set;
    FD_ZERO(&set);
    FD_SET(STDIN_FILENO, &set);

    timeval timeout{0, 0};

    if (select(STDIN_FILENO + 1, &set, nullptr, nullptr, &timeout) > 0) {
        char key;

        if (read(STDIN_FILENO, &key, 1) == 1) {
            return key == 27;
        }
    }

    return false;
}

#endif
