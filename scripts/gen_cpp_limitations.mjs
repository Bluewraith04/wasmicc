// Writes build/dist/cpp_limitations.md from the C++ checks in tests/feature_corpus_cpp.mjs.
import fs from "node:fs";
import path from "node:path";
import { pathToFileURL } from "node:url";

const ROOT = process.cwd();
const HEADERS_DIR = path.join(ROOT, "subprojects", "cpp", "headers");
const OUT_MD = path.join(ROOT, "build", "dist", "cpp_limitations.md");
const { CPP_FEATURES } = await import(pathToFileURL(path.join(ROOT, "tests", "feature_corpus_cpp.mjs")).href);

const headers = fs.readdirSync(HEADERS_DIR).sort();
const cell = (s) => String(s || "").replace(/\|/g, "\\|").replace(/\n/g, " ");
const count = (st) => CPP_FEATURES.filter((t) => t.status === st).length;

let md = `# \`wasmicc++\` C++ Support (experimental)\n\n`;
md += `Generated from \`tests/feature_corpus_cpp.mjs\`. Each check compiles a program with \`wasmicc++\` and with \`zig c++\` `;
md += `and compares the output (\`tests/feature_tests.mjs\`). "supported" means the outputs match; "limitation" means it is known not to work.\n\n`;
md += `C++ support is experimental: ${count("supported")} supported, ${count("limitation")} limitations, `;
md += `${count("reject")} must be rejected. ${headers.length} headers are embedded from \`subprojects/cpp/headers/\`.\n`;

const areas = [...new Set(CPP_FEATURES.map((t) => t.area))];
for (const area of areas) {
    md += `\n## ${area}\n\n| Check | Status | Note |\n| --- | --- | --- |\n`;
    for (const t of CPP_FEATURES.filter((x) => x.area === area)) {
        md += `| ${cell(t.title)} (\`${t.id}\`) | ${t.status} | ${cell(t.note)} |\n`;
    }
}

md += `\n## Not planned\n\n`;
md += `- Exceptions (\`try\` / \`catch\` / \`throw\`, \`-fexceptions\`): rejected; the library traps instead of throwing.\n`;
md += `- RTTI (\`dynamic_cast\` / \`typeid\`): rejected.\n`;

fs.mkdirSync(path.dirname(OUT_MD), { recursive: true });
fs.writeFileSync(OUT_MD, md, "utf8");
console.log(`Wrote ${OUT_MD}`);
