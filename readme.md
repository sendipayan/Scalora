# Scalora

**Estimate application capacity. Understand performance limits. Plan for scale.**

Scalora is an application capacity-estimation CLI powered by a high-performance C++ engine. It aims to help developers understand how their applications may behave under different workloads and make more informed infrastructure and scaling decisions.

The project is being built with performance, concurrency, and extensibility in mind.

## Project Goals

- Estimate application capacity under configurable workloads.
- Explore concurrency and resource utilization.
- Provide useful performance insights through a simple CLI.
- Use a multithreaded C++ engine for computationally intensive operations.
- Keep the interface simple and developer-friendly.

## Architecture

Scalora is designed around two components:

| Component  | Responsibility                             |
| ---------- | ------------------------------------------ |
| CLI        | User interaction and command execution     |
| C++ Engine | Core computation and concurrent processing |

The C++ engine is intended to handle performance-critical workloads, while the CLI provides a convenient interface for developers.

## Tech Stack

- **C++20** — Core engine
- **STL** — Data structures and concurrency primitives
- **Multithreading** — Parallel workload processing
- **Node.js / npm** — Planned JavaScript-facing CLI distribution

## Getting Started

### Prerequisites

- A C++20-compatible compiler (GCC 10+, Clang 12+, or equivalent)
- Git
- CMake (if using the planned CMake build system)

### Clone the Repository

```bash
git clone https://github.com/dipayan777/Scalora.git
cd Scalora
```

### Build

Once the C++ source and build configuration are available, the engine can be compiled with:

```bash
g++ -std=c++20 -O2 -Wall -Wextra -pthread main.cpp -o scalora
```

### Run

```bash
./scalora
```

## Project Status

\<badge>Under active development\</badge>

Scalora is currently in its early development stage. The core engine, workload simulation, capacity-estimation logic, and CLI interface are being developed.

Features and commands will be documented as they become available.

## Roadmap

- [ ] Establish the C++ engine architecture
- [ ] Implement the CLI interface
- [ ] Build the workload simulation engine
- [ ] Implement concurrent task processing
- [ ] Develop capacity-estimation algorithms
- [ ] Add configurable workload scenarios
- [ ] Generate performance and capacity reports
- [ ] Integrate the engine with the npm package
- [ ] Add automated tests and benchmarks
- [ ] Publish the first stable release

## Contributing

Contributions, suggestions, and discussions are welcome as the project evolves.

If you have ideas for improving Scalora, feel free to open an issue or submit a pull request.

## License

License information will be added before the first public release.

---

**Scalora — Built for understanding application capacity and scaling with confidence.**
