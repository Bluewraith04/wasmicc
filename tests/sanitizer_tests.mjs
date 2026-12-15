// Builds wasmicc++ with AddressSanitizer and UndefinedBehaviorSanitizer and compiles every test program with it.
import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { ROOT, EXE_EXT } from "../scripts/paths.mjs";

const CC = process.env.CC || "gcc";
const OUT = path.join(ROOT, "build", "san");
const BIN = path.join(OUT, `wasmicc++${EXE_EXT}`);
const SYSROOT = path.join(ROOT, "build", "dist", "sysroot");
const SAN_FLAGS = ["-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer", "-g", "-O1"];

function listC(dir) {
    const out = [];
    for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
        const p = path.join(dir, e.name);
        if (e.isDirectory()) out.push(...listC(p));
        else if (e.name.endsWith(".c")) out.push(p);
    }
    return out;
}

function buildCompiler() {
    const srcs = [...listC(path.join(ROOT, "core")), ...listC(path.join(ROOT, "subprojects", "c")),
        ...listC(path.join(ROOT, "subprojects", "cpp")), path.join(ROOT, "cli", "main.c")];
    const inc = ["core", "subprojects/c", "subprojects/cpp"].map((d) => `-I${path.join(ROOT, d)}`);
    const r = spawnSync(CC, ["-std=c99", ...SAN_FLAGS, ...inc, "-DWASMICC_WITH_CPP=1", ...srcs, "-o", BIN], { encoding: "utf8" });
    if (r.status !== 0) throw new Error(`sanitizer build failed:\n${r.stderr}`);
}

/** Collects test inputs as { name, file, args }. */
async function collectInputs() {
    const srcDir = path.join(OUT, "inputs");
    fs.rmSync(srcDir, { recursive: true, force: true });
    fs.mkdirSync(srcDir, { recursive: true });
    const inputs = [];
    for (const m of ["m1_corpus", "m2_corpus", "cpp_corpus", "feature_corpus_c", "feature_corpus_cpp"]) {
        const mod = await import(`./${m}.mjs`);
        for (const arr of Object.values(mod)) {
            if (!Array.isArray(arr)) continue;
            arr.forEach((t, i) => {
                if (typeof t.code !== "string") return;
                const ext = m.includes("cpp") || t.lang === "cpp" ? ".cpp" : ".c";
                const file = path.join(srcDir, `${m}__${String(t.name || i).replace(/[^A-Za-z0-9_]/g, "_")}${ext}`);
                fs.writeFileSync(file, t.code);
                inputs.push({ name: path.basename(file), file, args: [] });
            });
        }
    }
    const stb = path.join(srcDir, "stb_image_impl.c");
    fs.writeFileSync(stb, '#define STB_IMAGE_IMPLEMENTATION\n#include "stb_image.h"\n');
    inputs.push({ name: "stb_image.h", file: stb, args: ["-I", path.join(ROOT, "tests", "fixtures")] });
    const selfInc = ["-I", path.join(ROOT, "core"), "-I", path.join(ROOT, "subprojects", "c"), "-DWASMICC_WITH_CPP=0"];
    for (const f of [...listC(path.join(ROOT, "core")), ...listC(path.join(ROOT, "subprojects", "c")), path.join(ROOT, "cli", "main.c")]) {
        inputs.push({ name: path.relative(ROOT, f), file: f, args: selfInc });
    }
    const ct = path.join(ROOT, "tests", "fixtures", "c-testsuite", "tests", "single-exec");
    if (fs.existsSync(ct)) {
        for (const f of fs.readdirSync(ct).filter((n) => n.endsWith(".c")).sort()) {
            inputs.push({ name: `c-testsuite/${f}`, file: path.join(ct, f), args: [] });
        }
    }
    return inputs;
}

export async function runSanitizerTests() {
    fs.mkdirSync(OUT, { recursive: true });
    buildCompiler();
    const inputs = await collectInputs();
    const obj = path.join(OUT, "out.o");
    const hits = [];
    for (const t of inputs) {
        const r = spawnSync(BIN, ["--sysroot", SYSROOT, ...t.args, t.file, "-c", "-o", obj], { encoding: "utf8" });
        const err = r.stderr || "";
        if (r.signal || /Sanitizer|runtime error:/.test(err)) {
            const first = err.split("\n").filter((l) => /ERROR: |runtime error:|^\s+#[0-2] /.test(l)).slice(0, 4).join("\n");
            hits.push(`${t.name}: ${r.signal ? `killed by ${r.signal}\n` : ""}${first}`);
        }
    }
    console.log(`[sanitizer] ${CC} ASan+UBSan: ${inputs.length} inputs, ${hits.length} reports`);
    if (hits.length > 0) {
        for (const h of hits) console.error(h);
        process.exit(1);
    }
}

if (process.argv[1] && path.resolve(process.argv[1]) === path.join(ROOT, "tests", "sanitizer_tests.mjs")) {
    await runSanitizerTests();
}
