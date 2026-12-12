#!/usr/bin/env node

const { spawn } = require("node:child_process");
const path = require("node:path");
const fs = require("node:fs");

const isWindows = process.platform === "win32";

// Only Windows and Linux binaries are shipped. The Linux one is built for x64.
if (!isWindows && !(process.platform === "linux" && process.arch === "x64")) {
    process.stderr.write(
        `Scalora has no binary for ${process.platform}-${process.arch}. ` +
        `Supported: Windows, and Linux x64.\n`
    );
    process.exit(1);
}

const enginePath = path.resolve(
    __dirname,
    isWindows ? "../binaries/scalora-engine.exe" : "../binaries/scalora-engine"
);

if (!fs.existsSync(enginePath)) {
    process.stderr.write(`Scalora engine not found: ${enginePath}\n`);
    process.exit(1);
}

// npm only guarantees the executable bit for files named in "bin", so restore it.
if (!isWindows) {
    try {
        fs.chmodSync(enginePath, 0o755);
    } catch {
        // read-only install location: carry on, spawn will report any real problem
    }
}

const engine = spawn(enginePath, process.argv.slice(2), { stdio: "inherit" });

// Ctrl+C reaches the engine directly (stdio is inherited). Ignore it here so the
// engine can print its summary before we exit.
process.on("SIGINT", () => {});
process.on("SIGTERM", () => engine.kill("SIGTERM"));

engine.on("error", (spawnError) => {
    process.stderr.write(`Unable to start Scalora engine: ${spawnError.message}\n`);
    if (spawnError.code === "EACCES") {
        process.stderr.write(`Try: chmod +x "${enginePath}"\n`);
    }
    process.exitCode = 1;
});

engine.on("close", (code, signal) => {
    process.exitCode = code ?? (signal ? 128 : 1);
});