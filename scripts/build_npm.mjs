// Assembles the npm package in build/npm from build/dist and platform/, then packs it with npm pack.
import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { ROOT } from "./paths.mjs";

const DIST = path.join(ROOT, "build", "dist");
const OUT = path.join(ROOT, "build", "npm");
const PKG = path.join(OUT, "package");

// The C toolchain only: C++ is experimental and stays out of the package.
const PACKS = ["libc", "env", "power"];
const JS_FILES = [
    ["platform/embed/wasmicc_embed.mjs", "wasmicc_embed.mjs"],
    ["platform/host_abi/wasmicc_host.mjs", "wasmicc_host.mjs"],
    ["platform/host_abi/wasmicc_gpu.mjs", "wasmicc_gpu.mjs"],
    ["platform/host_abi/wasmicc_webgpu.mjs", "wasmicc_webgpu.mjs"],
    ["platform/host_abi/wasmicc_run.mjs", "wasmicc_run.mjs"],
];

function readJson(p) {
    return JSON.parse(fs.readFileSync(p, "utf8"));
}

/** Returns the package version; the manifest, packs and embed module must all agree. */
function checkVersion(manifest) {
    const version = manifest.compilerVersion;
    const embedSrc = fs.readFileSync(path.join(ROOT, "platform", "embed", "wasmicc_embed.mjs"), "utf8");
    const m = embedSrc.match(/WASMICC_COMPILER_VERSION\s*=\s*"([^"]+)"/);
    if (!m) throw new Error("WASMICC_COMPILER_VERSION not found in wasmicc_embed.mjs");
    if (m[1] !== version) throw new Error(`version mismatch: manifest ${version}, wasmicc_embed.mjs ${m[1]}`);
    for (const name of PACKS) {
        const entry = manifest.packs[name];
        if (!entry) throw new Error(`manifest has no '${name}' pack`);
        if (entry.compilerVersion !== version) throw new Error(`pack '${name}' is for ${entry.compilerVersion}, not ${version}`);
    }
    return version;
}

function npmReadme(version) {
    return `# wasmicc

A C compiler that runs in the browser (or Node) and compiles C to WebAssembly. This package holds
the compiler (\`wasmicc.wasm\`), the C library and header packs, and the JavaScript to compile and
run programs. C++ is not included.

Full documentation: https://github.com/Bluewraith04/wasmicc/blob/main/docs.md

## Use

\`\`\`js
import { wasmiccCreateCompiler } from "wasmicc";
import { wasmiccCreateHost, runMain } from "wasmicc/host";

const cc = await wasmiccCreateCompiler(); // loads wasmicc.wasm and packs/ next to the module
const res = await cc.compile({
  files: { "/main.c": '#include <stdio.h>\\nint main(void) { puts("hi"); return 0; }\\n' },
  args: ["/main.c", "-o", "/out.wasm"],
});
if (!res.ok) throw new Error(res.stderr);

const host = wasmiccCreateHost({ onStdout: (t) => console.log(t) });
const { instance } = await WebAssembly.instantiate(res.wasm, host.importObject);
host.bindMemory(instance.exports.memory);
runMain(instance);
\`\`\`

From a CDN, pin the full version so the compiler and packs always match:

\`\`\`js
import { wasmiccCreateCompiler } from "https://cdn.jsdelivr.net/npm/wasmicc@${version}/dist/wasmicc_embed.mjs";
\`\`\`

Run a compiled program in Node: \`npx wasmicc-run program.wasm\`.

## License

MIT
`;
}

export function buildNpm({ pack = true } = {}) {
    const manifestPath = path.join(DIST, "packs", "manifest.json");
    if (!fs.existsSync(path.join(DIST, "wasmicc.wasm")) || !fs.existsSync(manifestPath)) {
        throw new Error("build/dist is missing; run `node scripts/build_packs.mjs` first");
    }
    const manifest = readJson(manifestPath);
    const version = checkVersion(manifest);

    fs.rmSync(OUT, { recursive: true, force: true });
    const dist = path.join(PKG, "dist");
    fs.mkdirSync(path.join(dist, "packs"), { recursive: true });

    fs.copyFileSync(path.join(DIST, "wasmicc.wasm"), path.join(dist, "wasmicc.wasm"));
    const outManifest = { ...manifest, packs: {} };
    for (const name of PACKS) {
        const entry = manifest.packs[name];
        fs.copyFileSync(path.join(DIST, entry.url), path.join(dist, entry.url));
        outManifest.packs[name] = entry;
    }
    fs.writeFileSync(path.join(dist, "packs", "manifest.json"), JSON.stringify(outManifest, null, 2) + "\n");
    for (const [src, dst] of JS_FILES) fs.copyFileSync(path.join(ROOT, src), path.join(dist, dst));

    fs.copyFileSync(path.join(ROOT, "LICENSE"), path.join(PKG, "LICENSE"));
    fs.writeFileSync(path.join(PKG, "README.md"), npmReadme(version));

    const pkgJson = {
        name: "wasmicc",
        version,
        description: "A C compiler that runs in the browser and compiles C to WebAssembly",
        license: "MIT",
        type: "module",
        repository: { type: "git", url: "git+https://github.com/Bluewraith04/wasmicc.git" },
        keywords: ["c", "compiler", "webassembly", "wasm", "browser"],
        exports: {
            ".": "./dist/wasmicc_embed.mjs",
            "./host": "./dist/wasmicc_host.mjs",
            "./gpu": "./dist/wasmicc_gpu.mjs",
            "./webgpu": "./dist/wasmicc_webgpu.mjs",
            "./wasmicc.wasm": "./dist/wasmicc.wasm",
            "./packs/*": "./dist/packs/*",
            "./package.json": "./package.json",
        },
        bin: { "wasmicc-run": "./dist/wasmicc_run.mjs" },
        files: ["dist", "LICENSE", "README.md"],
        engines: { node: ">=18" },
    };
    fs.writeFileSync(path.join(PKG, "package.json"), JSON.stringify(pkgJson, null, 2) + "\n");

    let tarball = null;
    if (pack) {
        const r = spawnSync(`npm pack --json --pack-destination "${OUT}"`, { cwd: PKG, encoding: "utf8", shell: true });
        if (r.status !== 0) throw new Error(`npm pack failed:\n${r.stderr || r.stdout}`);
        const info = JSON.parse(r.stdout)[0];
        tarball = path.join(OUT, info.filename);
        console.log(`[build_npm] ${info.filename}: ${info.entryCount} files, packed ${info.size} B, unpacked ${info.unpackedSize} B`);
    }
    return { version, packageDir: PKG, tarball };
}

if (process.argv[1] && path.resolve(process.argv[1]) === path.join(ROOT, "scripts", "build_npm.mjs")) {
    buildNpm({ pack: !process.argv.includes("--no-pack") });
}
