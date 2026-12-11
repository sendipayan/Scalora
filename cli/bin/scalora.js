#!/usr/bin/env node

const { spawn } = require("node:child_process");
const path = require("node:path");
const fs = require("node:fs");
const { banner, success, error, info } = require("../ui");

if (process.platform === "win32") {
    error("Scalora not supported for Windows now. Run on WSL2.");
    process.exit(1);
}

const enginePath = path.resolve(
    __dirname,
    "../engine/build/scalora-engine"
);

const args = process.argv.slice(2);

if (!fs.existsSync(enginePath)) {
    error(`Scalora engine not found: ${enginePath}`);
    process.exit(1);
}

banner();

const engine = spawn(enginePath, args, {
    stdio: ["inherit", "pipe", "pipe"]
});

let stdout = "";
let stderr = "";
let spawnFailed = false;

engine.stdout.setEncoding("utf8");
engine.stderr.setEncoding("utf8");
engine.stdout.on("data", (chunk) => {
    stdout += chunk;
});
engine.stderr.on("data", (chunk) => {
    stderr += chunk;
});

process.on("SIGINT", () => engine.kill("SIGINT"));
process.on("SIGTERM", () => engine.kill("SIGTERM"));

engine.on("error", (spawnError) => {
    spawnFailed = true;
    error(`Engine execution failed: ${spawnError.message}`);
    process.exitCode = 1;
});

engine.on("close", (code, signal) => {
    if (spawnFailed) {
        return;
    }

    const output = stdout.trim();
    const errorOutput = stderr.trim();
    const isHelp = args.includes("--help") || args.includes("-h");

    if (code === 0) {
        if (isHelp) {
            info(output || "Help requested.");
        } else if (output) {
            success(output);
        } else if (errorOutput) {
            info(errorOutput);
        }
    } else {
        error(errorOutput || output || `Engine exited with code ${code ?? signal ?? "unknown"}.`);
    }

    process.exitCode = code ?? (signal ? 128 : 1);
});
