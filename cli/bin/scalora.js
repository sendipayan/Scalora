#!/usr/bin/env node

const { spawn } = require("node:child_process");
const path = require("node:path");

const enginePath = path.resolve(
    __dirname,
    process.platform === "win32"
        ? "../binaries/scalora-engine.exe"
        : "../engine/build/scalora-engine"
);

const engine = spawn(enginePath, process.argv.slice(2), { stdio: "inherit" });

engine.on("error", (spawnError) => {
    process.stderr.write(`Unable to start Scalora engine: ${spawnError.message}\n`);
    process.exitCode = 1;
});

engine.on("close", (code, signal) => {
    process.exitCode = code ?? (signal ? 128 : 1);
});
