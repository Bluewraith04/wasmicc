import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";

function countSubstr(str, sub) {
    let n = 0;
    let idx = 0;
    while ((idx = str.indexOf(sub, idx)) !== -1) {
        n++;
        idx += sub.length;
    }
    return n;
}

export async function runDiagTests({ WASMICC, OUT_DIR, fail }) {
    // 1. Macro expansion backtrace: use site + definition site note (FR-DIAG-02)
    {
        const p = path.join(OUT_DIR, "diag_macro_bt.c");
        fs.writeFileSync(
            p,
            "#define BAD_ADD(x) ((x) + unknown_sym)\nint f(int a) {\n    return BAD_ADD(a);\n}\n",
            "utf8"
        );
        const res = spawnSync(WASMICC, [p, "-o", path.join(OUT_DIR, "diag_macro_bt.wasm")], { encoding: "utf8" });
        if (res.status === 0) {
            fail("diag_macro_bt: expected failure");
        } else if (!res.stderr.includes(":3:12: error: use of undeclared identifier 'unknown_sym'") ||
                   !res.stderr.includes(":1:27: note: expanded from macro defined here")) {
            fail(`diag_macro_bt: expected use site :3:12 and def site :1:27 note, got:\n${res.stderr}`);
        }
    }

    // 2. Actionable fix on missing ';' reported on the ACTUAL line (FR-DIAG-03) + 0 cascades (FR-DIAG-05)
    {
        const p = path.join(OUT_DIR, "diag_missing_semi.c");
        fs.writeFileSync(
            p,
            "int f(void) {\n    int x = 1\n    int y = 2;\n    return x + y;\n}\n",
            "utf8"
        );
        const res = spawnSync(WASMICC, [p, "-o", path.join(OUT_DIR, "diag_missing_semi.wasm")], { encoding: "utf8" });
        if (res.status === 0) {
            fail("diag_missing_semi: expected failure");
        } else {
            const errCount = countSubstr(res.stderr, ": error: ");
            if (errCount !== 1) {
                fail(`diag_missing_semi: expected exactly 1 error (no cascade), got ${errCount}:\n${res.stderr}`);
            } else if (!res.stderr.includes(":2:14: error: expected ';' after declaration") ||
                       !res.stderr.includes("note: fix: insert ';'")) {
                fail(`diag_missing_semi: expected :2:14 and fix note, got:\n${res.stderr}`);
            }
        }
    }

    // 3. Single-mistake zero-cascade corpus (FR-DIAG-05)
    const singleMistakes = [
        { name: "missing_expr_rhs", code: "int f(void) {\n    int x = ;\n    return 0;\n}\n" },
        { name: "missing_rparen", code: "int f(int a) {\n    return (a + 1;\n}\n" },
        { name: "undeclared_var", code: "int f(void) {\n    return missing_v + 1;\n}\n" },
        { name: "bad_member", code: "struct S { int x; };\nint f(void) {\n    struct S s;\n    return s.y;\n}\n" },
        { name: "bad_top_decl", code: "123 invalid decl;\nint ok(void) { return 1; }\n" },
    ];
    for (const sm of singleMistakes) {
        const p = path.join(OUT_DIR, `diag_sm_${sm.name}.c`);
        fs.writeFileSync(p, sm.code, "utf8");
        const res = spawnSync(WASMICC, [p, "-o", path.join(OUT_DIR, `diag_sm_${sm.name}.wasm`)], { encoding: "utf8" });
        const errCount = countSubstr(res.stderr, ": error: ");
        if (res.status === 0 || errCount !== 1) {
            fail(`diag_sm_${sm.name}: expected exactly 1 error, got ${errCount}:\n${res.stderr}`);
        }
    }

    // 4. Multi-error recovery & configurable error limit (FR-DIAG-04)
    {
        const p = path.join(OUT_DIR, "diag_multi25.c");
        let code = "int f(void) {\n    int s = 0;\n";
        for (let i = 0; i < 25; i++) {
            code += `    s += bad_${i};\n`;
        }
        code += "    return s;\n}\n";
        fs.writeFileSync(p, code, "utf8");

        const res20 = spawnSync(WASMICC, [p, "-o", path.join(OUT_DIR, "diag_m20.wasm")], { encoding: "utf8" });
        const c20 = countSubstr(res20.stderr, ": error: ");
        if (res20.status === 0 || c20 !== 20) {
            fail(`diag_multi25 default limit: expected 20 errors, got ${c20}`);
        }

        const res5 = spawnSync(WASMICC, ["-ferror-limit=5", p, "-o", path.join(OUT_DIR, "diag_m5.wasm")], { encoding: "utf8" });
        const c5 = countSubstr(res5.stderr, ": error: ");
        if (res5.status === 0 || c5 !== 5) {
            fail(`diag_multi25 -ferror-limit=5: expected 5 errors, got ${c5}`);
        }
    }

    // 5. Semantic warnings (FR-DIAG-06)
    {
        const p = path.join(OUT_DIR, "diag_warnings.c");
        fs.writeFileSync(
            p,
            `int *ret_local_ptr(void) {
    int x = 5;
    return &x;
}
int *ret_local_arr(void) {
    int a[4] = {0};
    return a;
}
int use_uninit(void) {
    int u;
    return u + 1;
}
int missing_ret(int cond) {
    if (cond) return 1;
}
int ok_all_paths(int cond) {
    int v;
    if (cond) v = 1; else v = 2;
    return v;
}
_Noreturn void ok_noreturn(void) {
    __builtin_trap();
}
void exit(int);
int ok_else_returns(int k) {
    int w;
    if (k == 1) w = 8;
    else if (k == 4) w = 2;
    else return -1;
    return w;
}
int ok_forever(int n) {
    for (;;) { if (n > 9) return n; ++n; }
}
int ok_while_one(int n) {
    while (1) { if (n-- == 0) return 3; }
}
int ok_exit_end(int n) {
    if (n) return 1;
    exit(2);
}
int ok_switch_all(int n) {
    switch (n) { case 0: return 1; default: return 2; }
}
int bad_loop_break(int n) {
    for (;;) { if (n) break; }
}
int bad_switch_no_default(int n) {
    switch (n) { case 0: return 1; case 1: return 2; }
}
int bad_switch_break(int n) {
    switch (n) { case 0: break; default: return 2; }
}
`,
            "utf8"
        );
        const res = spawnSync(WASMICC, [p, "-o", path.join(OUT_DIR, "diag_warnings.wasm")], { encoding: "utf8" });
        if (res.status !== 0) {
            fail(`diag_warnings: expected compilation to succeed with warnings, got status=${res.status}\n${res.stderr}`);
        } else {
            const addrWarns = countSubstr(res.stderr, "warning: returning address of local variable");
            const uninitWarns = countSubstr(res.stderr, "warning: variable 'u' is uninitialized when used here");
            const retWarns = countSubstr(res.stderr, "warning: non-void function does not return a value in all control paths");
            if (addrWarns !== 2) fail(`diag_warnings: expected 2 local-addr warnings, got ${addrWarns}\n${res.stderr}`);
            if (uninitWarns !== 1) fail(`diag_warnings: expected 1 uninit warning, got ${uninitWarns}\n${res.stderr}`);
            if (retWarns !== 4) fail(`diag_warnings: expected 4 missing-return warnings, got ${retWarns}\n${res.stderr}`);
        }
    }
}
