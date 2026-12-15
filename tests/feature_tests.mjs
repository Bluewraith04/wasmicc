// Feature coverage suite: one program per language/library feature, checked against Clang.
//
// Every C and C++ test is a normal program with main(). It is built twice:
//   wasmicc / wasmicc++  (our libc and C++ library, run on the wasmicc host)
//   zig cc / zig c++ -target wasm32-wasi (Clang + wasi-libc + libc++, run on node:wasi)
// and the two runs must print the same stdout and return the same exit code.
//
// Each entry has a status:
//   supported   must match Clang
//   limitation  known not to work; the suite fails if it starts matching (so docs get updated)
//   difference  documented difference; wasmicc must print `expect`
//   reject      non-goal; wasmicc must refuse it with an error containing `expectError`
//
// Run: node tests/feature_tests.mjs [filter]
// Writes build/test_out/features/status.txt (the table the docs are written from).
import fs from "node:fs";
import path from "node:path";
import crypto from "node:crypto";
import os from "node:os";
import { spawn, spawnSync } from "node:child_process";
import { C_FEATURES } from "./feature_corpus_c.mjs";
import { CPP_FEATURES } from "./feature_corpus_cpp.mjs";
import { CLI_FEATURES } from "./feature_corpus_cli.mjs";

const ROOT = process.cwd();
const BIN_DIR = path.join(ROOT, "build", "windows", "x64", "release");
const WASMICC = path.join(BIN_DIR, "wasmicc.exe");
const WASMICCPP = path.join(BIN_DIR, "wasmicc++.exe");
const SYSROOT = path.join(ROOT, "build", "dist", "sysroot");
const OUT_DIR = path.join(ROOT, "build", "test_out", "features");
const REF_DIR = path.join(OUT_DIR, "ref");
const REF_VERSION = "1";

/** Runs a command asynchronously and resolves with status/stdout/stderr. */
function run(cmd, args, opts = {}) {
    return new Promise((resolve) => {
        const p = spawn(cmd, args, { ...opts, windowsHide: true });
        let stdout = "";
        let stderr = "";
        p.stdout.on("data", (d) => { stdout += d; });
        p.stderr.on("data", (d) => { stderr += d; });
        p.on("close", (status) => resolve({ status, stdout, stderr }));
        p.on("error", (err) => resolve({ status: -1, stdout, stderr: String(err) }));
    });
}

/** Limits how many zig (Clang) builds run at once; libc++ builds use a lot of memory. */
const ZIG_MAX = 3;
let zigActive = 0;
const zigWaiting = [];
async function zigLimit(fn) {
    if (zigActive >= ZIG_MAX) await new Promise((resolve) => zigWaiting.push(resolve));
    zigActive++;
    try {
        return await fn();
    } finally {
        zigActive--;
        const next = zigWaiting.shift();
        if (next) next();
    }
}

/** Maps items through an async fn with bounded concurrency. */
async function pool(items, limit, fn) {
    const results = new Array(items.length);
    let next = 0;
    const workers = Array.from({ length: Math.min(limit, items.length) }, async () => {
        while (next < items.length) {
            const i = next++;
            results[i] = await fn(items[i], i);
        }
    });
    await Promise.all(workers);
    return results;
}

/** Writes a test's source and extra files into its own directory. */
function writeSources(tc) {
    const dir = path.join(OUT_DIR, tc.id);
    fs.mkdirSync(dir, { recursive: true });
    const ext = tc.lang === "cpp" ? "cpp" : "c";
    const src = path.join(dir, `main.${ext}`);
    fs.writeFileSync(src, tc.code, "utf8");
    for (const [name, content] of Object.entries(tc.files || {})) {
        fs.mkdirSync(path.dirname(path.join(dir, name)), { recursive: true });
        fs.writeFileSync(path.join(dir, name), content);
    }
    return { dir, src };
}

function firstLines(text, n = 3) {
    return String(text || "").trim().split(/\r?\n/).slice(0, n).join(" | ");
}

const RUN_ONE = path.join(ROOT, "tests", "feature_run_one.mjs");

/** Runs a compiled program in a child process (mode "ours" or "wasi") with a time limit. */
async function runProgram(mode, wasmPath, dir) {
    const r = await run(process.execPath, ["--no-warnings", RUN_ONE, mode, wasmPath, dir], { timeout: 20000 });
    try {
        return JSON.parse(r.stdout);
    } catch {
        return { stdout: "", rc: null, error: r.status === null ? "timed out after 20 s" : `runner failed: ${firstLines(r.stderr, 2)}` };
    }
}

/** Builds and runs the Clang reference, cached by source hash. */
async function reference(tc, dir, src) {
    const std = tc.std || (tc.lang === "cpp" ? "c++17" : "c17");
    const key = crypto.createHash("sha256")
        .update(REF_VERSION).update(tc.lang).update(std).update(tc.code)
        .update(JSON.stringify(tc.files || {})).update(JSON.stringify(tc.refArgs || []))
        .digest("hex").slice(0, 24);
    const cacheFile = path.join(REF_DIR, `${key}.json`);
    if (fs.existsSync(cacheFile)) return JSON.parse(fs.readFileSync(cacheFile, "utf8"));

    const wasm = path.join(dir, "ref.wasm");
    const args = tc.lang === "cpp"
        ? ["c++", "-target", "wasm32-wasi", `-std=${std}`, "-fno-exceptions", "-fno-rtti"]
        : ["cc", "-target", "wasm32-wasi", `-std=${std}`];
    args.push("-O1", "-fno-sanitize=all", "-w", "-I", dir, ...(tc.refArgs || []), src, "-o", wasm, "-lm");
    const c = await zigLimit(() => run("zig", args, { cwd: dir }));
    if (c.status !== 0) {
        return { compiled: false, error: firstLines(c.stderr, 6) };
    }
    const r = await runProgram("wasi", wasm, dir);
    const res = { compiled: true, stdout: r.stdout, rc: r.rc, error: r.error || null };
    if (!res.error) fs.writeFileSync(cacheFile, JSON.stringify(res), "utf8");
    return res;
}

/** Builds and runs the wasmicc version. */
async function ours(tc, dir, src) {
    const wasm = path.join(dir, "ours.wasm");
    const isCpp = tc.lang === "cpp";
    const args = [src];
    if (!isCpp) args.push(`-std=${tc.std || "c17"}`);
    args.push("-I", dir, "--sysroot", SYSROOT, ...(tc.args || []));
    if (isCpp) args.push("-lstl_rt");
    args.push("-lc", "-o", wasm);
    const c = spawnSync(isCpp ? WASMICCPP : WASMICC, args, { encoding: "utf8", cwd: dir });
    if (c.status !== 0) {
        return { compiled: false, error: firstLines(c.stderr || c.stdout, 4) };
    }
    const r = await runProgram("ours", wasm, dir);
    return { compiled: true, stdout: r.stdout, rc: r.rc, error: r.error || null };
}

function sameRun(a, b) {
    return a.compiled && b.compiled && !a.error && !b.error && a.stdout === b.stdout && a.rc === b.rc;
}

/** Describes the first difference between our run and Clang's. */
function diffDetail(o, r) {
    if (!o.compiled) return `wasmicc: ${o.error}`;
    if (o.error) return `wasmicc run: ${o.error}; stdout so far ${JSON.stringify(o.stdout.slice(-120))}`;
    if (o.rc !== r.rc) return `exit code wasmicc=${o.rc} clang=${r.rc}`;
    const a = o.stdout.split("\n");
    const b = r.stdout.split("\n");
    const diffs = [];
    for (let i = 0; i < Math.max(a.length, b.length) && diffs.length < 8; i++) {
        if (a[i] !== b[i]) diffs.push(`line ${i + 1}: wasmicc=${JSON.stringify(a[i])} clang=${JSON.stringify(b[i])}`);
    }
    return diffs.length ? diffs.join(" ; ") : "outputs differ";
}

/** Checks one C or C++ feature test and returns a result row. */
async function checkProgram(tc) {
    const { dir, src } = writeSources(tc);
    const row = { id: tc.id, area: tc.area, title: tc.title, status: tc.status, note: tc.note || "" };

    if (tc.status === "reject") {
        const o = await ours(tc, dir, src);
        const ok = !o.compiled && o.error.toLowerCase().includes(tc.expectError.toLowerCase());
        return { ...row, ok, detail: ok ? `rejected: ${o.error}` : `expected error containing '${tc.expectError}', got ${o.compiled ? "a successful build" : o.error}` };
    }

    const [o, r] = await Promise.all([ours(tc, dir, src), reference(tc, dir, src)]);
    if (!r.compiled || r.error) {
        return { ...row, ok: false, detail: `bad test: clang reference failed: ${r.error}` };
    }
    const match = sameRun(o, r);
    if (tc.status === "supported") {
        return { ...row, ok: match, detail: match ? "matches clang" : diffDetail(o, r) };
    }
    if (tc.status === "limitation") {
        return { ...row, ok: !match, detail: match ? "now matches clang: change status to supported and update the docs" : diffDetail(o, r) };
    }
    if (tc.status === "difference") {
        const got = o.compiled && !o.error ? o.stdout : null;
        const ok = got === tc.expect && !match;
        return { ...row, ok, detail: ok ? `documented difference; clang prints ${JSON.stringify(r.stdout.trim())}` : `expected ${JSON.stringify(tc.expect)}, got ${got === null ? diffDetail(o, r) : JSON.stringify(got)}` };
    }
    return { ...row, ok: false, detail: `unknown status ${tc.status}` };
}

/** Checks one command-line flag test. */
async function checkCli(tc) {
    const dir = path.join(OUT_DIR, tc.id);
    fs.mkdirSync(dir, { recursive: true });
    const ext = tc.lang === "cpp" ? "cpp" : "c";
    const src = path.join(dir, `main.${ext}`);
    fs.writeFileSync(src, tc.code || "int main(void) { return 0; }\n", "utf8");
    for (const [name, content] of Object.entries(tc.files || {})) {
        fs.mkdirSync(path.dirname(path.join(dir, name)), { recursive: true });
        fs.writeFileSync(path.join(dir, name), content);
    }
    for (const name of fs.readdirSync(dir)) {
        if (/\.(wasm|o|d|s|out)$/.test(name) || name === "a.out") fs.rmSync(path.join(dir, name), { force: true });
    }
    const subst = (a) => a.replace("{SRC}", src).replace("{DIR}", dir).replace("{OUT}", path.join(dir, "out.wasm")).replace("{SYSROOT}", SYSROOT);
    const bin = tc.lang === "cpp" ? WASMICCPP : WASMICC;
    if (tc.prebuild) {
        const args = tc.prebuild.map(subst);
        const outIdx = args.indexOf("-o");
        if (outIdx >= 0) fs.mkdirSync(path.dirname(args[outIdx + 1]), { recursive: true });
        spawnSync(bin, args, { encoding: "utf8", cwd: dir });
    }
    const r = spawnSync(bin, tc.args.map(subst), { encoding: "utf8", cwd: dir });
    let works = r.status === 0;
    let why = works ? "accepted" : `rejected: ${firstLines(r.stderr || r.stdout, 2)}`;
    if (works && tc.check) {
        const msg = tc.check({ dir, stdout: r.stdout, stderr: r.stderr, out: path.join(dir, "out.wasm") });
        if (msg) { works = false; why = `accepted but ${msg}`; }
    }
    const row = { id: tc.id, area: tc.area, title: tc.title, status: tc.status, note: tc.note || "" };
    if (tc.status === "supported") return { ...row, ok: works, detail: why };
    if (tc.status === "limitation") return { ...row, ok: !works, detail: works ? "now works: change status to supported and update the docs" : why };
    if (tc.status === "reject") return { ...row, ok: !works, detail: why };
    return { ...row, ok: false, detail: `unknown status ${tc.status}` };
}

function pad(s, n) {
    s = String(s);
    return s.length >= n ? s : s + " ".repeat(n - s.length);
}

/** Writes the status table used to write the docs. */
function writeReport(rows) {
    const lines = [];
    lines.push("wasmicc FEATURE STATUS (generated by tests/feature_tests.mjs; do not edit)");
    lines.push(`Generated ${new Date().toISOString()}`);
    lines.push("");
    const byStatus = {};
    for (const r of rows) byStatus[r.status] = (byStatus[r.status] || 0) + 1;
    lines.push(`Totals: ${Object.entries(byStatus).map(([k, v]) => `${k}=${v}`).join(", ")}, failing=${rows.filter((r) => !r.ok).length}`);
    const areas = [...new Set(rows.map((r) => r.area))];
    for (const area of areas) {
        lines.push("");
        lines.push(`== ${area}`);
        for (const r of rows.filter((x) => x.area === area)) {
            lines.push(`${r.ok ? "  " : "!!"} ${pad(r.status, 10)} ${pad(r.id, 34)} ${r.title}`);
            if (r.status !== "supported" || !r.ok) lines.push(`${" ".repeat(15)}${r.note ? r.note + " — " : ""}${r.detail}`);
        }
    }
    fs.writeFileSync(path.join(OUT_DIR, "status.txt"), lines.join("\n") + "\n", "utf8");
}

export async function runFeatureTests({ fail, filter = null } = {}) {
    fs.mkdirSync(REF_DIR, { recursive: true });
    if (!fs.existsSync(path.join(SYSROOT, "lib", "index"))) {
        const { buildPacks } = await import("../scripts/build_packs.mjs");
        buildPacks();
    }
    const match = (tc) => !filter || tc.id.includes(filter) || tc.area.includes(filter);
    const programs = [...C_FEATURES, ...CPP_FEATURES].map((tc) => ({ lang: "c", ...tc })).filter(match);
    const cli = CLI_FEATURES.filter(match);

    const ids = new Set();
    for (const tc of [...programs, ...cli]) {
        if (ids.has(tc.id)) fail(`feature id '${tc.id}' is used twice`);
        ids.add(tc.id);
    }

    const t0 = Date.now();
    const progRows = await pool(programs, Math.max(2, os.cpus().length - 1), checkProgram);
    const cliRows = [];
    for (const tc of cli) cliRows.push(await checkCli(tc));
    const rows = [...progRows, ...cliRows];
    if (!filter) writeReport(rows);

    for (const r of rows) {
        if (!r.ok) fail(`feature ${r.id} [${r.status}] ${r.title}: ${r.detail}`);
    }
    const count = (s) => rows.filter((r) => r.status === s).length;
    console.log(
        `[features] ${rows.length} checks in ${((Date.now() - t0) / 1000).toFixed(1)} s: ` +
        `supported=${count("supported")} limitation=${count("limitation")} difference=${count("difference")} reject=${count("reject")}, ` +
        `failing=${rows.filter((r) => !r.ok).length}`
    );
    return rows;
}

if (process.argv[1] && process.argv[1].endsWith("feature_tests.mjs")) {
    let failures = 0;
    await runFeatureTests({ fail: (m) => { failures++; console.error(`FAIL: ${m}`); }, filter: process.argv[2] || null });
    if (failures > 0) {
        console.error(`[features] FAILED: ${failures}`);
        process.exit(1);
    }
    console.log("[features] ALL PASSED");
}
