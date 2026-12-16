# Scalora

C++20 CLI for Windows and Linux that measures how many users a server can hold.
Always read:
@docs/00_START_HERE.md
@docs/01_PROJECT_CONTEXT.md

Read when needed (not auto-loaded):
`docs/02_CURRENT_STATE.md`, `docs/03_WIRING_GUIDE.md`, `docs/04_CROSS_PLATFORM.md`,
`docs/05_MEASUREMENT_DESIGN.md`, `docs/06_NEXT_STEPS.md`, `docs/07_TESTING.md`,
`docs/08_RELEASE_AND_PACKAGING.md`

## Rules
- Analyze first: write findings to WIRING_REPORT.md before editing any code.
- Paths like scalora-engine/ and hit-update/ in the docs live under _handoff/.
- Keep the owner's hand-written command parser and headers; do not add CLI11 to the product.
- OS-specific code goes in separate files chosen by CMake.
- Never print raw ANSI codes; use Colors::.
- Make one git commit per step, and stop after each step for review.

## Build (fill in after the inventory)
- Linux (WSL): cmake -S cli/engine -B cli/engine/build && cmake --build cli/engine/build
- Windows: cmake -S cli/engine -B cli/engine/build-mingw && cmake --build cli/engine/build-mingw