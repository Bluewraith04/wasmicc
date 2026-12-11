import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";

export async function runLinkTests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const linkDir = path.join(OUT_DIR, "link_tests");
    fs.mkdirSync(linkDir, { recursive: true });

    const run = (args) => spawnSync(WASMICC, args, { encoding: "utf8" });
    const validate = (wasmPath) => {
        const res = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, wasmPath], { encoding: "utf8" });
        if (res.status !== 0) {
            fail(`link_tests validate ${wasmPath}: ${res.stderr}`);
            return false;
        }
        return true;
    };

    // 1. Separate compilation (-c) + linking (.o + .o -> .wasm) with cross-TU calls, globals, and function pointers
    const aC = path.join(linkDir, "a.c");
    const bC = path.join(linkDir, "b.c");
    const aO = path.join(linkDir, "a.o");
    const bO = path.join(linkDir, "b.o");
    const linkedWasm = path.join(linkDir, "linked.wasm");

    fs.writeFileSync(aC,
        "#include <stdint.h>\n" +
        "#include <wasmicc.h>\n" +
        "typedef int32_t (*bin_op)(int32_t, int32_t);\n" +
        "extern int32_t g_shared;\n" +
        "int32_t add_cross(int32_t x, int32_t y);\n" +
        "bin_op get_fn(void);\n" +
        "WASMICC_EXPORT(\"entry\") int32_t entry(void) {\n" +
        "    bin_op fp = get_fn();\n" +
        "    return add_cross(g_shared, 5) + fp(3, 4);\n" +
        "}\n"
    );
    fs.writeFileSync(bC,
        "#include <stdint.h>\n" +
        "typedef int32_t (*bin_op)(int32_t, int32_t);\n" +
        "int32_t g_shared = 30;\n" +
        "static int32_t mul_local(int32_t x, int32_t y) { return x * y; }\n" +
        "int32_t add_cross(int32_t x, int32_t y) { return x + y; }\n" +
        "bin_op get_fn(void) { return mul_local; }\n"
    );

    let r = run(["-c", aC, "-o", aO]);
    if (r.status !== 0) fail(`link_tests -c a.c failed: ${r.stderr}`);
    r = run(["-c", bC, "-o", bO]);
    if (r.status !== 0) fail(`link_tests -c b.c failed: ${r.stderr}`);
    r = run([aO, bO, "-o", linkedWasm]);
    if (r.status !== 0) {
        fail(`link_tests link a.o b.o failed: ${r.stderr}`);
    } else if (validate(linkedWasm)) {
        const { instance } = await WebAssembly.instantiate(fs.readFileSync(linkedWasm), {});
        const got = instance.exports.entry();
        if (got !== 47) fail(`link_tests separate compile: expected 47, got ${got}`);
    }

    // 2. Direct multi-file compile (a.c b.c -o direct.wasm)
    const directWasm = path.join(linkDir, "direct.wasm");
    r = run([aC, bC, "-o", directWasm]);
    if (r.status !== 0) {
        fail(`link_tests direct multi-file failed: ${r.stderr}`);
    } else if (validate(directWasm)) {
        const { instance } = await WebAssembly.instantiate(fs.readFileSync(directWasm), {});
        const got = instance.exports.entry();
        if (got !== 47) fail(`link_tests direct multi-file: expected 47, got ${got}`);
    }

    // 3. Dead-code and dead-data elimination (FR-LINK-04)
    const deadC = path.join(linkDir, "dead.c");
    const deadWasm = path.join(linkDir, "dead.wasm");
    fs.writeFileSync(deadC,
        "#include <stdint.h>\n" +
        "#include <wasmicc.h>\n" +
        "const uint8_t g_unused_big[8192] = { 1, 2, 3 };\n" +
        "int32_t unused_fn(int32_t x) { return x + g_unused_big[0]; }\n" +
        "WASMICC_EXPORT(\"entry\") int32_t entry(void) { return 9; }\n"
    );
    r = run([deadC, "-o", deadWasm]);
    if (r.status !== 0) {
        fail(`link_tests dead.c failed: ${r.stderr}`);
    } else if (validate(deadWasm)) {
        const sz = fs.statSync(deadWasm).size;
        if (sz >= 1024) {
            fail(`link_tests DCE failed: expected <1024 bytes after stripping 8KB unused array, got ${sz}`);
        }
    }

    // 4. Unresolved symbol error naming all referencing .o files (FR-LINK-02)
    const u1C = path.join(linkDir, "u1.c");
    const u2C = path.join(linkDir, "u2.c");
    const u1O = path.join(linkDir, "u1.o");
    const u2O = path.join(linkDir, "u2.o");
    fs.writeFileSync(u1C,
        "#include <wasmicc.h>\n" +
        "int missing_sym(void);\n" +
        "int helper_u2(void);\n" +
        "WASMICC_EXPORT(\"entry\") int entry(void) { return missing_sym() + helper_u2(); }\n"
    );
    fs.writeFileSync(u2C,
        "int missing_sym(void);\n" +
        "int helper_u2(void) { return missing_sym(); }\n"
    );
    run(["-c", u1C, "-o", u1O]);
    run(["-c", u2C, "-o", u2O]);
    r = run([u1O, u2O, "-o", path.join(linkDir, "u_out.wasm")]);
    if (r.status === 0 || !r.stderr.includes("missing_sym") ||
        !r.stderr.includes("u1.o") || !r.stderr.includes("u2.o")) {
        fail(`link_tests unresolved error mismatch: status=${r.status}, stderr=${r.stderr}`);
    }

    // 5. Duplicate symbol error naming both defining .o files (FR-LINK-02)
    const d1C = path.join(linkDir, "d1.c");
    const d2C = path.join(linkDir, "d2.c");
    const d1O = path.join(linkDir, "d1.o");
    const d2O = path.join(linkDir, "d2.o");
    fs.writeFileSync(d1C, "int dup_fn(void) { return 1; }\n");
    fs.writeFileSync(d2C, "int dup_fn(void) { return 2; }\n");
    run(["-c", d1C, "-o", d1O]);
    run(["-c", d2C, "-o", d2O]);
    r = run([d1O, d2O, "-o", path.join(linkDir, "d_out.wasm")]);
    if (r.status === 0 || !r.stderr.includes("dup_fn") ||
        !r.stderr.includes("d1.o") || !r.stderr.includes("d2.o")) {
        fail(`link_tests duplicate error mismatch: status=${r.status}, stderr=${r.stderr}`);
    }

    // 6. Object version mismatch check (FR-LINK-05)
    const badO = path.join(linkDir, "bad_ver.o");
    const origBytes = fs.readFileSync(aO);
    const badBytes = Buffer.from(origBytes);
    badBytes[8] = 99; /* corrupt compiler major version */
    fs.writeFileSync(badO, badBytes);
    r = run([badO, bO, "-o", path.join(linkDir, "bad_out.wasm")]);
    if (r.status === 0 || !r.stderr.includes("incompatible object file version")) {
        fail(`link_tests version check mismatch: status=${r.status}, stderr=${r.stderr}`);
    }

    // 7. CLI flags: -D, -U, -std=c99, -O2, -Wall, -Wunknown-warn, -g, -x c
    const flagsC = path.join(linkDir, "flags.src");
    const flagsWasm = path.join(linkDir, "flags.wasm");
    fs.writeFileSync(flagsC,
        "#include <wasmicc.h>\n" +
        "#ifdef DROP_ME\n" +
        "#error should have been undefined\n" +
        "#endif\n" +
        "WASMICC_EXPORT(\"entry\") int entry(void) { return VAL; }\n"
    );
    r = run([
        "-std=c99", "-O2", "-Wall", "-Wtotally-unknown-flag", "-g",
        "-DDROP_ME=1", "-UDROP_ME", "-DVAL=123",
        "-x", "c", flagsC, "-o", flagsWasm
    ]);
    if (r.status !== 0) {
        fail(`link_tests CLI flags failed: ${r.stderr}`);
    } else if (validate(flagsWasm)) {
        const { instance } = await WebAssembly.instantiate(fs.readFileSync(flagsWasm), {});
        const got = instance.exports.entry();
        if (got !== 123) fail(`link_tests CLI flags: expected 123, got ${got}`);
    }
}
