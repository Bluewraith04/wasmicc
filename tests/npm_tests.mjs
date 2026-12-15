// Packs the npm package, installs it into a fresh project, and uses it from Node and from Chromium.
import fs from "node:fs";
import path from "node:path";
import http from "node:http";
import { spawnSync } from "node:child_process";
import { pathToFileURL } from "node:url";
import { ROOT } from "../scripts/paths.mjs";
import { buildNpm } from "../scripts/build_npm.mjs";

const PLAYWRIGHT_ENTRY = path.join(ROOT, "tests", "browser_deps", "node_modules", "playwright", "index.mjs");
const MIME = { ".mjs": "application/javascript", ".js": "application/javascript", ".json": "application/json", ".wasm": "application/wasm", ".html": "text/html" };

const HELLO = '#include <stdio.h>\nint main(void) { printf("hello %d\\n", 6 * 7); return 0; }\n';
const SIMD = '#include <stdio.h>\n#include <wasm_simd128.h>\nint main(void) { v128_t v = wasm_i32x4_splat(5); printf("lane %d\\n", wasm_i32x4_extract_lane(v, 2)); return 0; }\n';

function fail(msg) {
    console.error(`[npm] FAIL: ${msg}`);
    process.exit(1);
}

function sh(cmd, cwd) {
    const r = spawnSync(cmd, { cwd, encoding: "utf8", shell: true });
    if (r.status !== 0) fail(`${cmd} failed:\n${r.stderr || r.stdout}`);
    return r.stdout;
}

/** Script run inside the consumer project: zero-option compile and run through the package. */
const CONSUMER = `
import { wasmiccCreateCompiler } from "wasmicc";
import { wasmiccCreateHost, runMain } from "wasmicc/host";
import fs from "node:fs";
const [src, simd] = JSON.parse(process.argv[2]);
const cc = await wasmiccCreateCompiler();
async function run(code, flags) {
    const res = await cc.compile({ files: { "/main.c": code }, args: [...flags, "/main.c", "-o", "/out.wasm"] });
    if (!res.ok) throw new Error(res.stderr);
    let out = "";
    const host = wasmiccCreateHost({ onStdout: (t) => { out += t; } });
    const { instance } = await WebAssembly.instantiate(res.wasm, host.importObject);
    host.bindMemory(instance.exports.memory);
    const rc = runMain(instance);
    return { out, rc, wasm: res.wasm };
}
const a = await run(src, []);
fs.writeFileSync("hello.wasm", a.wasm);
const b = await run(simd, ["-msimd128"]);
console.log(JSON.stringify({ hello: a.out, helloRc: a.rc, simd: b.out, power: cc.hasPack("power") }));
`;

async function browserCheck(pkgDir, version) {
    if (!fs.existsSync(PLAYWRIGHT_ENTRY)) {
        console.log("  [npm] browser check skipped (Playwright not installed)");
        return;
    }
    const { chromium } = await import(pathToFileURL(PLAYWRIGHT_ENTRY).href);
    // Serve the package under a CDN-style sub-path, as jsDelivr does.
    const prefix = `/npm/wasmicc@${version}/`;
    const server = http.createServer((req, res) => {
        const url = (req.url || "/").split("?")[0];
        if (url === "/") {
            res.writeHead(200, { "Content-Type": "text/html" });
            res.end("<!doctype html><title>npm check</title>");
            return;
        }
        const file = url.startsWith(prefix) ? path.join(pkgDir, url.slice(prefix.length)) : null;
        if (!file || !path.resolve(file).startsWith(path.resolve(pkgDir)) || !fs.existsSync(file) || fs.statSync(file).isDirectory()) {
            res.writeHead(404);
            res.end();
            return;
        }
        res.writeHead(200, { "Content-Type": MIME[path.extname(file)] || "application/octet-stream" });
        fs.createReadStream(file).pipe(res);
    });
    await new Promise((r) => server.listen(0, "127.0.0.1", r));
    const port = server.address().port;
    const browser = await chromium.launch({ headless: true });
    try {
        const page = await browser.newPage();
        await page.goto(`http://127.0.0.1:${port}/`);
        const out = await page.evaluate(async ({ base, src }) => {
            const { wasmiccCreateCompiler } = await import(`${base}dist/wasmicc_embed.mjs`);
            const { wasmiccCreateHost, runMain } = await import(`${base}dist/wasmicc_host.mjs`);
            const cc = await wasmiccCreateCompiler();
            const res = await cc.compile({ files: { "/main.c": src }, args: ["/main.c", "-o", "/out.wasm"] });
            if (!res.ok) return `compile error: ${res.stderr}`;
            let text = "";
            const host = wasmiccCreateHost({ onStdout: (t) => { text += t; } });
            const { instance } = await WebAssembly.instantiate(res.wasm, host.importObject);
            host.bindMemory(instance.exports.memory);
            runMain(instance);
            return text;
        }, { base: `http://127.0.0.1:${port}${prefix}`, src: HELLO });
        if (out !== "hello 42\n") fail(`browser zero-option compile printed ${JSON.stringify(out)}`);
        console.log("  [npm] Chromium, CDN-style sub-path, zero options: PASSED");
    } finally {
        await browser.close();
        server.close();
    }
}

export async function runNpmTests() {
    const { version, packageDir, tarball } = buildNpm();
    const consumer = path.join(ROOT, "build", "npm", "consumer");
    fs.rmSync(consumer, { recursive: true, force: true });
    fs.mkdirSync(consumer, { recursive: true });
    fs.writeFileSync(path.join(consumer, "package.json"), JSON.stringify({ name: "consumer", private: true, type: "module" }));
    sh(`npm install --no-audit --no-fund "${tarball}"`, consumer);

    fs.writeFileSync(path.join(consumer, "use.mjs"), CONSUMER);
    const r = spawnSync(process.execPath, ["use.mjs", JSON.stringify([HELLO, SIMD])], { cwd: consumer, encoding: "utf8" });
    if (r.status !== 0) fail(`consumer script failed:\n${r.stderr}`);
    const got = JSON.parse(r.stdout.trim().split("\n").pop());
    if (got.hello !== "hello 42\n" || got.helloRc !== 0) fail(`Node zero-option compile printed ${JSON.stringify(got.hello)} rc=${got.helloRc}`);
    if (got.simd !== "lane 5\n" || !got.power) fail(`power pack on demand: printed ${JSON.stringify(got.simd)}, loaded=${got.power}`);
    console.log("  [npm] Node, installed package, zero options, power pack on demand: PASSED");

    const runOut = sh("npx --no-install wasmicc-run hello.wasm", consumer);
    if (runOut !== "hello 42\n") fail(`wasmicc-run printed ${JSON.stringify(runOut)}`);
    console.log("  [npm] wasmicc-run bin: PASSED");

    await browserCheck(packageDir, version);
    console.log(`[npm] wasmicc@${version}: ALL PASSED`);
}

if (process.argv[1] && path.resolve(process.argv[1]) === path.join(ROOT, "tests", "npm_tests.mjs")) {
    await runNpmTests();
}
