// Locates the native wasmicc binaries built by xmake for the current platform.
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");

const PLAT = { win32: "windows", linux: "linux", darwin: "macosx" }[process.platform] || process.platform;
const ARCHES = { x64: ["x64", "x86_64"], arm64: ["arm64", "arm64-v8a"], ia32: ["x86", "i386"] }[process.arch] || [process.arch];

/** File extension for native executables on this platform. */
export const EXE_EXT = process.platform === "win32" ? ".exe" : "";

function findBinDir() {
    if (process.env.WASMICC_BIN_DIR) return path.resolve(process.env.WASMICC_BIN_DIR);
    for (const arch of ARCHES) {
        const dir = path.join(ROOT, "build", PLAT, arch, "release");
        if (fs.existsSync(path.join(dir, `wasmicc${EXE_EXT}`))) return dir;
    }
    return path.join(ROOT, "build", PLAT, ARCHES[0], "release");
}

/** xmake release output folder (override with WASMICC_BIN_DIR). */
export const BIN_DIR = findBinDir();
export const WASMICC = path.join(BIN_DIR, `wasmicc${EXE_EXT}`);
export const WASMICCPP = path.join(BIN_DIR, `wasmicc++${EXE_EXT}`);
