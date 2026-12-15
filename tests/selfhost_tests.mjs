import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";

function collectCFiles(dir) {
    const out = [];
    for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, ent.name);
        if (ent.isDirectory()) {
            out.push(...collectCFiles(full));
        } else if (ent.isFile() && ent.name.endsWith(".c")) {
            out.push(full);
        }
    }
    return out;
}

export async function runSelfhostTests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const ROOT = process.cwd();
    const coreInc = path.join(ROOT, "core");
    const cInc = path.join(ROOT, "lang", "c");
    const libcInc = path.join(ROOT, "runtime", "libc", "include");
    const outDir = path.join(OUT_DIR, "selfhost");
    fs.mkdirSync(outDir, { recursive: true });

    const sources = [
        ...collectCFiles(path.join(ROOT, "core")),
        ...collectCFiles(path.join(ROOT, "lang", "c")),
        ...collectCFiles(path.join(ROOT, "runtime", "libc", "src")),
        path.join(ROOT, "tests", "selfhost_entry.c"),
    ];

    const objs = [];
    for (const src of sources) {
        const rel = path.relative(ROOT, src).replace(/[\\/]/g, "_");
        const objPath = path.join(outDir, `${rel}.o`);
        const r = spawnSync(
            WASMICC,
            ["-c", "-I", coreInc, "-I", cInc, "-I", libcInc, src, "-o", objPath],
            { encoding: "utf8" }
        );
        if (r.status !== 0) {
            fail(`selfhost -c ${rel} failed:\n${r.stderr}`);
            return;
        }
        objs.push(objPath);
    }

    const stage1Wasm = path.join(outDir, "wasmicc_stage1.wasm");
    const linkRes = spawnSync(WASMICC, [...objs, "-o", stage1Wasm], { encoding: "utf8" });
    if (linkRes.status !== 0) {
        fail(`selfhost link failed:\n${linkRes.stderr}`);
        return;
    }

    const val1 = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, stage1Wasm], { encoding: "utf8" });
    if (val1.status !== 0) {
        fail(`selfhost stage1 validate failed:\n${val1.stderr}`);
        return;
    }

    const stage1Bytes = fs.readFileSync(stage1Wasm);
    let mem = null;
    const { instance } = await WebAssembly.instantiate(stage1Bytes, {
        env: {
            wasmicc_read_fd: () => 0, wasmicc_write_fd: (_fd, _ptr, len) => len,
            wasmicc_exit: (code) => { throw new Error(`exit(${code})`); },
        },
    });
    mem = instance.exports.memory;

    const writeCStr = (str) => {
        const buf = Buffer.from(str, "utf8");
        const ptr = instance.exports.sh_alloc(buf.length + 1);
        new Uint8Array(mem.buffer, ptr, buf.length).set(buf);
        new Uint8Array(mem.buffer, ptr + buf.length, 1)[0] = 0;
        return { ptr, len: buf.length };
    };

    const sampleC =
        "#include <stdint.h>\n" +
        "#include <wasmicc.h>\n" +
        "static int32_t fib(int32_t n) { return n <= 1 ? n : fib(n - 1) + fib(n - 2); }\n" +
        "WASMICC_EXPORT(\"entry\") int32_t entry(void) {\n" +
        "    int32_t arr[4] = { 1, 2, 3, 4 };\n" +
        "    return fib(7) + arr[2];\n" +
        "}\n";

    instance.exports.sh_reset();
    const pIn = writeCStr("sample.c");
    const pOut = writeCStr("sample.wasm");
    const pSrc = writeCStr(sampleC);
    instance.exports.sh_add_file(pIn.ptr, pSrc.ptr, pSrc.len);
    const rc = instance.exports.sh_run_compile(pIn.ptr, pOut.ptr);

    if (rc !== 0) {
        const ep = instance.exports.sh_err_ptr();
        const el = instance.exports.sh_err_len();
        const errText = Buffer.from(new Uint8Array(mem.buffer, ep, el)).toString("utf8");
        fail(`selfhost stage1 compile failed (rc=${rc}):\n${errText}`);
        return;
    }

    // NFR-RES-01: peak linear memory < 64 MB
    if (mem.buffer.byteLength >= 64 * 1024 * 1024) {
        fail(`selfhost peak linear memory ${mem.buffer.byteLength} >= 64 MB`);
    }

    const outPtr = instance.exports.sh_out_ptr();
    const outLen = instance.exports.sh_out_len();
    const selfBytes = Buffer.from(new Uint8Array(mem.buffer, outPtr, outLen));
    fs.writeFileSync(path.join(outDir, "sample_self.wasm"), selfBytes);

    const nativeIn = path.join(outDir, "sample.c");
    const nativeOut = path.join(outDir, "sample_native.wasm");
    fs.writeFileSync(nativeIn, sampleC);
    const nr = spawnSync(WASMICC, [nativeIn, "-o", nativeOut], { encoding: "utf8" });
    if (nr.status !== 0) {
        fail(`selfhost native compile failed:\n${nr.stderr}`);
        return;
    }
    const nativeBytes = fs.readFileSync(nativeOut);

    if (Buffer.compare(selfBytes, nativeBytes) !== 0) {
        fail(`selfhost output not byte-identical to native (self=${selfBytes.length}, native=${nativeBytes.length})`);
    } else {
        console.log(`[selfhost] stage1=${stage1Bytes.length} B, mem=${(mem.buffer.byteLength / (1024 * 1024)).toFixed(2)} MB, byte-identical output=${selfBytes.length} B`);
    }
}
