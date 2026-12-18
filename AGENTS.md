# Scalora

C++20 CLI for Windows and Linux that measures how many users a server can hold.


## Rules
- Analyze first: write findings to WIRING_REPORT.md before editing any code.
- Keep the owner's hand-written command parser and headers; do not add CLI11 to the product.
- OS-specific code goes in separate files chosen by CMake.
- Never print raw ANSI codes; use Colors::.
= Don't make any git commits

## Build (fill in after the inventory)
- Linux (WSL): cmake -S cli/engine -B cli/engine/build && cmake --build cli/engine/build
- Windows: cmake -S cli/engine -B cli/engine/build-mingw && cmake --build cli/engine/build-mingw