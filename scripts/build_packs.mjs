import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";
import crypto from "node:crypto";
import { spawnSync } from "node:child_process";
import { buildWasmCompiler } from "./build_wasm.mjs";

const ROOT = process.cwd();
const DIST_DIR = path.join(ROOT, "build", "dist");
const PACKS_DIR = path.join(DIST_DIR, "packs");
const SYSROOT_DIR = path.join(DIST_DIR, "sysroot");
const WASMICC = path.join(ROOT, "build", "windows", "x64", "release", "wasmicc.exe");

export const WASMICC_PACK_FORMAT_VERSION = 1;
export const WASMICC_ABI_VERSION = 1;
export const WASMICC_COMPILER_VERSION = "0.1.0";

function canonicalPackPayload(filesObj) {
    const keys = Object.keys(filesObj).sort();
    const ordered = {};
    for (const k of keys) ordered[k] = filesObj[k];
    return JSON.stringify(ordered);
}

function makePack(name, tier, filesMap) {
    const filesObj = {};
    for (const [vfsPath, data] of Object.entries(filesMap)) {
        const buf = typeof data === "string" ? Buffer.from(data, "utf8") : Buffer.from(data);
        filesObj[vfsPath] = buf.toString("base64");
    }
    const payloadStr = canonicalPackPayload(filesObj);
    const sha256 = crypto.createHash("sha256").update(payloadStr, "utf8").digest("hex");
    const packObj = {
        formatVersion: WASMICC_PACK_FORMAT_VERSION,
        abiVersion: WASMICC_ABI_VERSION,
        compilerVersion: WASMICC_COMPILER_VERSION,
        name,
        tier,
        sha256,
        files: filesObj,
    };
    const jsonBytes = Buffer.from(JSON.stringify(packObj), "utf8");
    const gzBytes = zlib.gzipSync(jsonBytes, { level: 9 });
    return { packObj, jsonBytes, gzBytes, sha256 };
}

export function buildPacks() {
    fs.mkdirSync(PACKS_DIR, { recursive: true });
    fs.mkdirSync(path.join(SYSROOT_DIR, "include"), { recursive: true });
    fs.mkdirSync(path.join(SYSROOT_DIR, "lib"), { recursive: true });

    const wasmSrc = path.join(ROOT, "build", "wasmicc.wasm");
    if (!fs.existsSync(wasmSrc)) {
        buildWasmCompiler();
    }
    fs.copyFileSync(wasmSrc, path.join(DIST_DIR, "wasmicc.wasm"));

    const coreInc = path.join(ROOT, "core", "headers");
    const libcInc = path.join(ROOT, "runtime", "libc", "include");
    const libcSrcDir = path.join(ROOT, "runtime", "libc", "src");
    const envDir = path.join(ROOT, "runtime", "env");
    const tmpLibc = path.join(DIST_DIR, "tmp_libc");
    fs.mkdirSync(tmpLibc, { recursive: true });

    const libcSrcNames = ["malloc.c", "string.c", "ctype.c", "stdlib.c", "math.c", "stdio.c", "misc.c"];
    const libcObjNames = [];
    const libcFiles = {};

    for (const hdr of fs.readdirSync(libcInc)) {
        if (hdr.endsWith(".h")) {
            libcFiles[`/wasmicc/include/${hdr}`] = fs.readFileSync(path.join(libcInc, hdr));
            fs.copyFileSync(path.join(libcInc, hdr), path.join(SYSROOT_DIR, "include", hdr));
        }
    }

    for (const srcName of libcSrcNames) {
        const stem = srcName.replace(/\.c$/, "");
        const objName = `${stem}.o`;
        const objOut = path.join(tmpLibc, objName);
        const res = spawnSync(
            WASMICC,
            ["-c", "-I", libcInc, "-I", envDir, path.join(libcSrcDir, srcName), "-o", objOut],
            { encoding: "utf8" }
        );
        if (res.status !== 0) {
            throw new Error(`build_packs libc -c ${srcName} failed:\n${res.stderr}`);
        }
        libcObjNames.push(objName);
        libcFiles[`/wasmicc/lib/${objName}`] = fs.readFileSync(objOut);
    }
    libcFiles["/wasmicc/lib/index"] = `c: ${libcObjNames.join(" ")}\n`;

    const libcPack = makePack("libc", "base", libcFiles);
    fs.writeFileSync(path.join(PACKS_DIR, "libc.pack.json"), libcPack.jsonBytes);
    if (libcPack.gzBytes.length > 80 * 1024) {
        throw new Error(`libc pack gz=${libcPack.gzBytes.length} B > 80 KB`);
    }

    // Env pack (headers only, <= 8 KB gz)
    const envFiles = {};
    envFiles["/wasmicc/include/wasmicc.h"] = fs.readFileSync(path.join(coreInc, "wasmicc.h"));
    fs.copyFileSync(path.join(coreInc, "wasmicc.h"), path.join(SYSROOT_DIR, "include", "wasmicc.h"));
    for (const hdr of fs.readdirSync(envDir)) {
        if (hdr.endsWith(".h")) {
            envFiles[`/wasmicc/include/${hdr}`] = fs.readFileSync(path.join(envDir, hdr));
            fs.copyFileSync(path.join(envDir, hdr), path.join(SYSROOT_DIR, "include", hdr));
        }
    }
    const envPack = makePack("env", "base", envFiles);
    fs.writeFileSync(path.join(PACKS_DIR, "env.pack.json"), envPack.jsonBytes);
    if (envPack.gzBytes.length > 8 * 1024) {
        throw new Error(`env pack gz=${envPack.gzBytes.length} B > 8 KB`);
    }

    // On-demand test pack (LIB-DIST-07)
    const extraC = path.join(tmpLibc, "test_extra.c");
    const extraO = path.join(tmpLibc, "libtest_extra.o");
    fs.writeFileSync(extraC, "int wasmicc_extra_magic(int x) { return (x * 13) + 7; }\n", "utf8");
    const rEx = spawnSync(WASMICC, ["-c", extraC, "-o", extraO], { encoding: "utf8" });
    if (rEx.status !== 0) {
        throw new Error(`build_packs test_extra failed:\n${rEx.stderr}`);
    }
    const extraPack = makePack("test_extra", "on-demand", {
        "/wasmicc/include/test_extra.h": "#ifndef TEST_EXTRA_H\n#define TEST_EXTRA_H\nint wasmicc_extra_magic(int x);\n#endif\n",
        "/wasmicc/lib/libtest_extra.o": fs.readFileSync(extraO),
        "/wasmicc/lib/index": "test_extra: libtest_extra.o\n",
    });
    fs.writeFileSync(path.join(PACKS_DIR, "test_extra.pack.json"), extraPack.jsonBytes);

    // Manifest
    const manifest = {
        formatVersion: WASMICC_PACK_FORMAT_VERSION,
        abiVersion: WASMICC_ABI_VERSION,
        compilerVersion: WASMICC_COMPILER_VERSION,
        packs: {
            libc: {
                name: "libc",
                url: "packs/libc.pack.json",
                tier: "base",
                abiVersion: WASMICC_ABI_VERSION,
                compilerVersion: WASMICC_COMPILER_VERSION,
                sha256: libcPack.sha256,
                rawBytes: libcPack.jsonBytes.length,
                gzBytes: libcPack.gzBytes.length,
            },
            env: {
                name: "env",
                url: "packs/env.pack.json",
                tier: "base",
                abiVersion: WASMICC_ABI_VERSION,
                compilerVersion: WASMICC_COMPILER_VERSION,
                sha256: envPack.sha256,
                rawBytes: envPack.jsonBytes.length,
                gzBytes: envPack.gzBytes.length,
            },
            test_extra: {
                name: "test_extra",
                url: "packs/test_extra.pack.json",
                tier: "on-demand",
                abiVersion: WASMICC_ABI_VERSION,
                compilerVersion: WASMICC_COMPILER_VERSION,
                sha256: extraPack.sha256,
                rawBytes: extraPack.jsonBytes.length,
                gzBytes: extraPack.gzBytes.length,
            },
        },
    };
    const manifestBytes = Buffer.from(JSON.stringify(manifest, null, 2), "utf8");
    fs.writeFileSync(path.join(PACKS_DIR, "manifest.json"), manifestBytes);

    const baseExclLibcGz = zlib.gzipSync(Buffer.concat([envPack.jsonBytes, manifestBytes]), { level: 9 }).length;
    if (baseExclLibcGz > 16 * 1024) {
        throw new Error(`Base excl. libc gz=${baseExclLibcGz} B > 16 KB`);
    }

    // Clang wasm32 sysroot (libc.a)
    const sysObjs = [];
    for (const srcName of libcSrcNames) {
        const stem = srcName.replace(/\.c$/, "");
        const zObj = path.join(tmpLibc, `${stem}_sys.o`);
        const rz = spawnSync(
            "zig",
            [
                "cc", "--target=wasm32-freestanding",
                "-mcpu=mvp+sign_ext+bulk_memory+mutable_globals+nontrapping_fptoint",
                "-O2", "-fno-sanitize=undefined", "-c",
                "-I", libcInc, "-I", envDir,
                path.join(libcSrcDir, srcName), "-o", zObj,
            ],
            { encoding: "utf8" }
        );
        if (rz.status !== 0) {
            throw new Error(`sysroot zig cc ${srcName} failed:\n${rz.stderr}`);
        }
        sysObjs.push(zObj);
    }
    const libcA = path.join(SYSROOT_DIR, "lib", "libc.a");
    if (fs.existsSync(libcA)) fs.unlinkSync(libcA);
    const rar = spawnSync("zig", ["ar", "rcs", libcA, ...sysObjs], { encoding: "utf8" });
    if (rar.status !== 0) {
        throw new Error(`zig ar libc.a failed:\n${rar.stderr}`);
    }

    return {
        distDir: DIST_DIR,
        packsDir: PACKS_DIR,
        sysrootDir: SYSROOT_DIR,
        libcGz: libcPack.gzBytes.length,
        envGz: envPack.gzBytes.length,
        baseExclLibcGz,
        manifest,
    };
}

const isMain = process.argv[1] && path.resolve(process.argv[1]) === path.resolve(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, "$1"));
if (isMain) {
    const info = buildPacks();
    console.log(
        `[build_packs] libc=${(info.libcGz / 1024).toFixed(2)} KB gz, ` +
        `env=${(info.envGz / 1024).toFixed(2)} KB gz, ` +
        `base_excl_libc=${(info.baseExclLibcGz / 1024).toFixed(2)} KB gz`
    );
}
