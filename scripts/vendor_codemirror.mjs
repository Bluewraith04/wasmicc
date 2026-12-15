// Bundles CodeMirror 6 into one ES module for the playground: platform/playground/vendor/codemirror.mjs,
// plus the license texts of every package in it. Run it only to update CodeMirror; the output is committed.
//   node scripts/vendor_codemirror.mjs
// It installs the pinned packages and esbuild into build/codemirror_vendor/ (needs npm and the network).
import fs from "node:fs";
import path from "node:path";
import { execSync } from "node:child_process";
import { fileURLToPath, pathToFileURL } from "node:url";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const WORK = path.join(ROOT, "build", "codemirror_vendor");
const OUT_DIR = path.join(ROOT, "platform", "playground", "vendor");

const DEPS = {
    "codemirror": "6.0.2",
    "@codemirror/commands": "6.11.2",
    "@codemirror/legacy-modes": "6.5.5",
    "@codemirror/language": "6.13.1",
    "@codemirror/lint": "6.9.8",
    "@codemirror/state": "6.7.6",
    "@codemirror/view": "6.44.3",
    "@lezer/highlight": "1.2.5",
    "esbuild": "0.28.2",
};

// Everything the playground's editor.mjs imports.
const ENTRY = `
export { basicSetup } from "codemirror";
export { EditorState, Compartment, StateEffect } from "@codemirror/state";
export { EditorView, keymap } from "@codemirror/view";
export { indentWithTab } from "@codemirror/commands";
export { StreamLanguage } from "@codemirror/language";
export { c } from "@codemirror/legacy-modes/mode/clike"; // the classic C mode: much smaller than the C++ grammar
export { HighlightStyle, syntaxHighlighting, indentUnit } from "@codemirror/language";
export { setDiagnostics, lintGutter } from "@codemirror/lint";
export { tags } from "@lezer/highlight";
`;

fs.mkdirSync(WORK, { recursive: true });
fs.writeFileSync(path.join(WORK, "package.json"), JSON.stringify({ private: true, type: "module", dependencies: DEPS }, null, 2));
fs.writeFileSync(path.join(WORK, "entry.mjs"), ENTRY);
execSync("npm install --no-audit --no-fund --silent", { cwd: WORK, stdio: "inherit" });

const esbuild = await import(pathToFileURL(path.join(WORK, "node_modules", "esbuild", "lib", "main.js")).href);
fs.mkdirSync(OUT_DIR, { recursive: true });
const result = await esbuild.build({
    entryPoints: [path.join(WORK, "entry.mjs")],
    bundle: true, format: "esm", minify: true, target: "es2020", metafile: true,
    outfile: path.join(OUT_DIR, "codemirror.mjs"),
    banner: { js: `// CodeMirror 6 (MIT), bundled by scripts/vendor_codemirror.mjs. Licenses: LICENSE-codemirror.txt` },
    legalComments: "none",
});

// One license file covering every package that ended up in the bundle.
const pkgDirs = new Set();
for (const input of Object.keys(result.metafile.inputs)) {
    const m = input.replace(/\\/g, "/").match(/node_modules\/((?:@[^/]+\/)?[^/]+)\//);
    if (m) pkgDirs.add(m[1]);
}
let licenses = "Licenses of the packages bundled into codemirror.mjs.\n";
for (const name of [...pkgDirs].sort()) {
    const dir = path.join(WORK, "node_modules", name);
    const pkg = JSON.parse(fs.readFileSync(path.join(dir, "package.json"), "utf8"));
    const file = fs.readdirSync(dir).find((f) => /^licen[cs]e/i.test(f));
    if (!file) throw new Error(`${name} has no license file`);
    licenses += `\n==== ${name} ${pkg.version} (${pkg.license}) ====\n\n${fs.readFileSync(path.join(dir, file), "utf8").trim()}\n`;
}
fs.writeFileSync(path.join(OUT_DIR, "LICENSE-codemirror.txt"), licenses);
const size = fs.statSync(path.join(OUT_DIR, "codemirror.mjs")).size;
console.log(`[vendor_codemirror] ${[...pkgDirs].length} packages, codemirror.mjs ${(size / 1024).toFixed(1)} KB`);
