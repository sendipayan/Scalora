# Scalora

**Find out how many users your server can hold before it breaks.**

Scalora is a command-line tool that watches a running server, measures how much memory and CPU it uses, and (as the project grows) pushes load at it to find its limits. The goal is a plain-language answer to two questions every developer eventually asks:

- *"I have 1 GB of RAM. How many users fit?"*
- *"I expect 1,000 requests per second. What size server do I need?"*

> **Only test servers you own or have permission to test.** Sending heavy traffic to someone else's server can look like an attack and may be illegal.

---

## Status

Scalora is early and under active development. Here is what exists today and what is coming.

| Command | What it does | Status |
|---|---|---|
| `scalora watch` | Measures CPU, memory, threads and open files of whatever is listening on a port | **Available now** |
| `scalora hit` | Sends a fixed amount of load to a URL and reports speed and errors | **Available now** |
| `scalora budget` | "I have X MB of memory: how many users fit?" | Planned |
| `scalora target` | "I need Y requests per second: what resources does that take?" | Planned |
| `--ssh user@host` | Measure a remote server over your own SSH connection | Planned |

Supported platforms: **Windows** and **Linux**. macOS is not supported yet.

---

## Install

Install Scalora globally from npm:

```
npm i -g scalora
```

Then check it works:

```
scalora --help
```

Standalone executables for Windows and Linux are also available in the latest tagged [Releases](https://github.com/sendipayan/Scalora/releases/latest).

Download a ready-made binary from the [**Releases**](https://github.com/sendipayan/Scalora/releases/latest) page (look for tags starting with `v`, for example `v0.1.0`). There is nothing to compile.

1. Open the [**Releases**](https://github.com/sendipayan/Scalora/releases/latest) page and pick the latest `v` tag.
2. Download the file for your system (Windows or Linux).
3. Unpack it and put it somewhere on your `PATH`, or run it from the folder you unpacked it in.
4. Check it works:

```
scalora --help
```

Each release lists checksums so you can verify the download.

### Build from source (optional)

You need a C++20 compiler and CMake.

```
cmake -S cli/engine -B cli/engine/build
cmake --build cli/engine/build
```

---

## Quick start: `scalora watch`

1. Start any server, for example your web app on port 3000.
2. In another terminal:

```
scalora watch --port 3000
```

Scalora finds the program listening on port 3000, includes any worker processes it started, and prints one line per measurement window until you press **Ctrl+C**.

Example output:

```
Watching port 3000, window 1000 ms, gauges every 100 ms (press ESC to stop)

Memory metric: PSS (headline); RSS shown for comparison
  START LEN_MS  CORES    PSS_AVG    PSS_MAX  RSS_LAST  THREADS    FDS PROCS
     0s   1001   0.10       17.1       17.6      19.1        1      4     1
     1s   1001   0.09       17.1       17.7      19.1        1      4     1
```

Now use your app (click around, or run a load tool against it) and watch the numbers move.

### Options

| Option | Meaning | Default |
|---|---|---|
| `--port N` | The port your server listens on (required) | none |
| `--interval MS` | Length of each measurement window, in milliseconds | 1000 |
| `--json` | Print one JSON object per window instead of a table (good for scripts) | off |
| `--help` | Show help | none |

### What the columns mean

| Column | Meaning |
|---|---|
| `START` | Seconds since the measurement began |
| `LEN_MS` | The real length of the window (slightly different from the requested one, and it is measured, not assumed) |
| `CORES` | CPU used during the window. `1.0` means one full CPU core was busy the whole time |
| `PSS_AVG` / `PSS_MAX` (Linux), `PRIVATE_AVG` / `PRIVATE_MAX` (Windows) | Average and highest headline memory during the window, in MB. The column is labeled with the metric in use |
| `RSS_LAST` | The most recent RSS reading in MB, for comparison with other tools |
| `THREADS` | Threads in use at the end of the window |
| `FDS` | Open files and network connections |
| `PROCS` | Number of processes in the server (a server may use several workers) |

When workers start or stop during a window you will also see `+1/-1` (one started, one stopped), and `cpu-low` means a worker exited mid-window so its last bit of CPU time could not be counted. `RESTARTED` means the server itself was restarted.

When you stop with Ctrl+C, Scalora prints a summary: total CPU used, average cores, and peak memory.

### Which memory number to trust

Scalora's headline memory number is the app's own footprint, the amount of RAM you would need to provide for it. On Linux that is PSS (explained below); on Windows it is private bytes. If PSS cannot be read, Scalora falls back to RSS, which can overstate memory for servers with several workers, and shows `RSS` in the column label and `"mem_metric":"rss"` in JSON output. Always check which one the output says it is using, and do not compare memory numbers between Windows and Linux too precisely, because the two systems measure memory differently.

`--json` prints one JSON object per window (schema version 2), including a `"mem_metric"` field set to `"pss"`, `"private"`, or `"rss"`.

---

## Quick start: `scalora hit`

`scalora hit` sends a fixed number of requests to an HTTP URL and reports speed, delay and errors.

```
scalora hit http://localhost:3000/ -n 100 -c 10
```

### Options

| Option | Meaning | Default |
|---|---|---|
| `-n N` | Number of requests to send (required) | none |
| `-c N` | Concurrent connections (1 to 2000, and no more than `-n`) | 1 |
| `-m METHOD` | HTTP method: GET, HEAD, POST, PUT, DELETE, OPTIONS, TRACE, PATCH | GET |
| `-b BODY` | Request body, passed as one string | none |
| `--body-file PATH` | Read the request body from a file and send it byte for byte | none |
| `-H "Name: value"` | Extra request header, repeatable (for example `Authorization: Bearer <token>`) | none |
| `--timeout MS` | How long one send or receive may wait for the server, in milliseconds | 10000 |
| `-h`, `--help` | Show help | none |

When `-b` or `--body-file` is given without a `Content-Type` header, Scalora guesses `application/json` if the body starts with `{` or `[`, and `text/plain` otherwise. Use `-H "Content-Type: ..."` to set any content type yourself, such as `application/xml`, `application/x-www-form-urlencoded`, or `multipart/form-data; boundary=...`; your header replaces the guess.

`--body-file` reads the file as raw bytes, so newlines and indentation in a JSON file are preserved. `Content-Length` is the file size, and the content-type guess works the same way as with `-b`. The report shows the file name and size instead of the body. `-b` and `--body-file` cannot be used together, and a missing or unreadable file stops the run with an error.

`-H` can also override Scalora's default `Host`, `User-Agent` and `Accept` headers. Header values are never printed in the hit report, so tokens stay out of logs. `Content-Length` is always calculated from the body and cannot be set with `-H`.

**Quoting on Windows PowerShell.** Windows PowerShell 5.1 removes the double quotes that are inside an argument passed to a native program. This command does not send valid JSON:

```
scalora hit http://localhost:3000/api/items -m POST -b '{"name":"test"}'
```

The server receives `{name:test}`. Use one of these forms instead:

```
# escape the inner quotes
scalora hit http://localhost:3000/api/items -m POST -b '{\"name\":\"test\"}'

# or keep the JSON in a file (recommended)
scalora hit http://localhost:3000/api/items -m POST --body-file payload.json
```

PowerShell 7.3 and later handle native arguments differently and usually do not need the backslashes. Bash and Linux shells pass arguments directly, so the unescaped form works there.

`Completed` counts only 2xx responses. Failed responses still appear under `Status` and `Errors`, but they are left out of the latency percentiles. If no request succeeds, the latency line shows `error: no successful responses` and Scalora exits with code 1.

`--timeout` applies to each individual send and receive, not to the whole request. A slow server can therefore keep one request alive longer than the timeout as long as it keeps sending data. A request that waits longer than the timeout for the next chunk fails as a transport error.

Examples:

```
scalora hit http://localhost:3000/api/items -n 50 -m POST -H "Authorization: Bearer your-token" -H "Content-Type: application/json" -b '{"name":"test"}'
```

```
scalora hit http://localhost:3000/form -n 20 -m POST -H "Content-Type: application/x-www-form-urlencoded" -b "name=test&age=1"
```

```
# body from a file; works the same on every shell
scalora hit http://localhost:3000/api/items -n 50 -m POST -H "Content-Type: application/json" --body-file payload.json
```

---

## What Scalora will do (the plan)

Scalora is being built in stages. Each stage produces something you can run.

1. **Watch a server** (available now): live CPU, memory, threads and worker counts for the process behind any port.
2. **Generate load** (`hit`): send controlled traffic to a URL and record speed, delays and errors.
3. **Find stable numbers**: wait until memory stops moving before recording it, so warm-up and garbage collection don't give false results.
4. **Budget mode**: ramp up users until memory reaches the limit you set, then report how many users that was. It stops early if the server slows down or starts failing first, because memory is often not the first thing to run out.
5. **Target mode**: apply the request rate you expect and report the memory and CPU needed, then recommend a server size.
6. **Remote servers**: measure a server on another machine over SSH, with a small read-only helper that only streams numbers back.
7. **Per-route profiles**: measure each page or API route separately, since a login or file upload costs far more than a health check.
8. **Dependencies**: account for limits outside your app, such as a database connection pool.
9. **Realism checks**: test inside containers with real memory limits, and warn about things that distort results, such as development-mode servers or debug builds.
10. **Config suggestions**: generate rate-limit and concurrency settings for nginx or Envoy from the measured costs.

Every number Scalora reports will be labeled as one of:

- **measured**: observed directly during a test.
- **projected**: calculated from measurements, not tested directly.
- **declared**: a limit you told Scalora about, such as a database pool size.

---

## Limits you should know about

- **It is an estimate, not a guarantee.** Expect results to be right to within about a factor of two, good enough to tell "2 GB" from "16 GB", but not for exact capacity planning.
- **Memory is rarely the first limit.** CPU, database connections and file limits often run out first. Scalora aims to say which one.
- **Your laptop is not your server.** Cloud CPUs are often slower, and a real network adds delay. Test against a production build with realistic data, and confirm once on the real server.
- **Development servers use far more memory** than production builds. Measure the production build.
- **One user is not one connection.** Real people pause between clicks, so one connection stands in for many real users.
- **Permissions.** Scalora can only inspect processes you own, unless you run it with administrator or root rights.

---

## Plain-English glossary

**Server**: a program that waits for requests (from browsers, apps or other programs) and answers them.

**Port**: a numbered door on a computer. Your web app might listen on port 3000, and requests addressed to that number reach it.

**Process**: a running program. One server may be several processes: a main one plus worker processes that do the real work.

**PID (process ID)**: the number the operating system gives each process.

**Memory (RAM)**: the fast, temporary storage a running program uses. If a server needs more than the machine has, it slows down or gets killed.

**RSS (resident set size)**: how much RAM a process is currently holding, counting shared pieces in full. It is what tools like `top` and `ps` show. When several workers share the same code in memory, adding their RSS values counts the shared part many times.

**PSS (proportional set size)**: like RSS, but shared pieces are split fairly between the processes using them. Adding PSS across workers gives the true total. Linux only.

**Private bytes / private working set**: the Windows way of counting memory that belongs only to one process. It is the closest Windows match to what you would need to budget for.

**Peak memory**: the highest memory reached. A server gets killed for running out of memory at its peak, not at its average, so this matters more than it looks.

**CPU core**: one processing unit in the computer's processor. Scalora reports CPU as a number of cores: `0.5` means half a core was busy, `2.0` means two full cores.

**Thread**: a unit of work inside a process. Many threads let a program do several things at once.

**File descriptor (FD)**: a handle to an open file or network connection. Every user connection uses one, and systems limit how many a process can have open.

**Concurrent users / connections**: how many users are connected at the same moment (not how many visit per day).

**Requests per second (req/s)**: how many requests a server finishes each second, also called throughput.

**Latency**: how long one request takes from start to finish.

**p95 / p99 latency**: the time that 95% (or 99%) of requests beat. If p99 is 500 ms, 1 request in 100 took longer than that. It shows slow outliers that an average hides.

**Load test**: deliberately sending lots of traffic to see how a server behaves under pressure.

**Warm-up**: the period after a server starts when it is busy preparing itself (compiling, filling caches). Memory is often unusually high or unstable at this time, so Scalora ignores it when measuring.

**Settled / stable**: memory that has stopped moving up and down. Scalora waits for this before recording a value.

**Garbage collection (GC)**: automatic cleanup of unused memory in languages like JavaScript, Java and Go. It makes memory rise and fall in bursts instead of smoothly.

**Memory leak**: memory that keeps growing and never comes back, usually a bug.

**Knee point**: the load level where a server stops coping smoothly and delays suddenly climb. Safe capacity is below it.

**Bottleneck**: the first resource to run out (CPU, memory, database connections, and so on). It decides your real limit.

**Window**: one slice of measurement time, such as one second. Scalora summarizes each window: CPU used during it, and memory levels seen inside it.

**Worker**: an extra process or thread a server starts to share the work. Workers can start and stop while the server runs.

**Production build vs development mode**: a production build is the optimized version you deploy to real users. Development mode includes extra tooling and uses much more memory.

**SSH**: a secure way to log in to another computer from the command line. Scalora can use your existing SSH access to read a remote server's numbers, without opening any extra ports.

**Agent**: a small helper program that runs on the server you want to measure and reports its numbers. Scalora's agent is read-only: it never changes anything and makes no outbound connections.

**Container / Docker**: a way to run a program in a boxed-off environment with its own limits, such as a fixed amount of memory.

**Measured / projected / declared**: the three labels Scalora puts on its numbers (see above).

---

## Frequently asked questions

**Do I need to change my app?** No. `scalora watch` only looks at the process from outside.

**Does it slow my server down?** Barely. It reads a few operating system counters once or a few times per second.

**Can it measure a server on another machine?** Not yet. SSH support is planned. For now, run it on the same machine as the server.

**Why does the first window show no CPU?** CPU is measured as a change over time, so the first window starts from a baseline. From the second window on it is accurate.

**It says nothing is listening on my port.** Make sure the server is running on the same machine (and, on Windows with WSL, in the same environment) as Scalora, and that you started it as your own user.

---

## Contributing and feedback

Bug reports and ideas are welcome through the repository's Issues page. Please include your operating system, the Scalora version (release tag or `package.json`) and the exact command you ran.

## License

`LICENSE` under PolyForm-Noncommercial-1.0.0.
