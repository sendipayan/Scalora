#!/usr/bin/env node

const { spawn } = require("node:child_process");
const path = require("node:path");
const fs = require("node:fs");
const {banner, success, error, info}= require("../ui")

if(process.platform == "win32"){
    console.error("Scalora not supported for windows now. Run on WSL2");
    process.exit(1);
}

const enginePath = path.resolve(
    __dirname,
    "../engine/build/scalora-engine"
);

const args = process.argv.slice(2);

if (!fs.existsSync(enginePath)) {
    console.error("Scalora engine not found:", enginePath);
    process.exit(1);
}

banner()

const engine = spawn(enginePath, args, {
    stdio: "inherit"
});


process.on("SIGINT", () => {});
process.on("SIGTERM", () => engine.kill("SIGTERM"));

engine.on("error", (error) => {
    console.error("Engine execution failed:", error);
    process.exitCode = 1;
});

engine.on("close", (code, signal) => {
  process.exitCode = code ?? (signal ? 128 : 1);
});