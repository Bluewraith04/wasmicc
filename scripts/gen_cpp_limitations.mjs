import fs from "node:fs";
import path from "node:path";

const ROOT = process.cwd();
const HEADERS_DIR = path.join(ROOT, "subprojects", "cpp", "headers");
const OUT_MD = path.join(ROOT, "build", "dist", "cpp_limitations.md");

const headers = fs.readdirSync(HEADERS_DIR).sort();
const rows = [
    ["vector", "Core sequence container (`push_back`, `pop_back`, `resize`, `reserve`, `operator[]`, `at`, iterators)", "No custom allocators or exception-safe strong guarantees; traps on OOM/OOB"],
    ["string", "Owning byte string (`c_str`, `size`, `operator+`, `operator+=`, `operator[]`, `at`)", "ASCII/UTF-8 byte semantics only; no SSO or `std::locale`"],
    ["array", "Fixed-size stack array (`size`, `data`, `begin`, `end`, `operator[]`, `at`)", "Aggregate initialization; debug-mode bounds check traps on OOB"],
    ["span", "Non-owning contiguous view (`data`, `size`, `begin`, `end`, `operator[]`)", "Dynamic extent only; debug-mode bounds check traps on OOB"],
    ["memory", "`unique_ptr`, `make_unique`, `shared_ptr`, `weak_ptr`, `make_shared`", "Single-threaded refcounts; no custom deleters or `enable_shared_from_this`"],
    ["algorithm", "`min`, `max`, `swap`, `reverse`, `sort`, `find`, `fill`, `copy`", "Insertion sort for small/student datasets; no parallel execution policies"],
    ["utility", "`move`, `forward`, `swap`, `pair`, `make_pair`", "No `tuple` or `variant`/`optional` in Base (available in extension pack)"],
    ["type_traits", "`integral_constant`, `is_integral`, `is_floating_point`, `is_pointer`, `is_same`, `remove_reference`, `remove_const`, `conditional`", "Subset sufficient for STL and student templates; no general SFINAE"],
    ["limits", "`numeric_limits<int>`, `numeric_limits<unsigned int>`", "Integer limits in Base"],
    ["iterator", "`begin`, `end`, `distance`", "Random-access / pointer iterators"],
    ["initializer_list", "`initializer_list<T>`", "Basic size/begin/end wrapper"],
    ["new", "`operator new`, `operator delete`, placement `new`", "Replaced by `stl-rt`; traps on allocation failure instead of throwing `std::bad_alloc`"],
    ["cstddef / cstdint / cstdlib / cstring / cmath / climits", "C++ `<cxxx>` wrappers", "Re-exports `libc` symbols into `namespace std`"],
];

let md = `# \`wasmicc++\` Standard Library Support & Limitations\n\n`;
md += `Generated from \`subprojects/cpp/headers/\` (${headers.length} embedded headers).\n\n`;
md += `| Header | Supported Subset | Known Limitations |\n`;
md += `| --- | --- | --- |\n`;
for (const [h, sup, lim] of rows) {
    md += `| \`<${h}>\` | ${sup} | ${lim} |\n`;
}
md += `\n## Language Non-Goals (\`-fno-exceptions -fno-rtti\`)\n\n`;
md += `- Exceptions (\`try\` / \`catch\` / \`throw\`): rejected at compile time; STL traps on error.\n`;
md += `- RTTI (\`dynamic_cast\` / \`typeid\`): rejected at compile time.\n`;
md += `- Multiple and virtual inheritance: rejected at compile time; single inheritance + virtual dispatch supported.\n`;
md += `- General SFINAE / concepts / coroutines / modules: out of scope.\n`;

fs.mkdirSync(path.dirname(OUT_MD), { recursive: true });
fs.writeFileSync(OUT_MD, md, "utf8");
console.log(`Wrote ${OUT_MD}`);
