#!/usr/bin/env node

const { spawn } = require("node:child_process");
const path = require("node:path");
const fs = require("node:fs");

const enginePath = path.resolve(
    __dirname,
    "../engine/build/scalora-engine"
);

console.log(process.argv);

const args = process.argv.slice(2);

if (!fs.existsSync(enginePath)) {
    console.error("Scalora engine not found:", enginePath);
    process.exit(1);
}

const engine = spawn(enginePath, args, {
    stdio: "inherit"
});

engine.on("error", (error) => {
    console.error("Engine execution failed:", error);
    process.exitCode = 1;
});

engine.on("close", (code) => {
    process.exitCode = code ?? 1;
});