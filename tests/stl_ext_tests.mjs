import { spawnSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";

const ROOT = process.cwd();
const WASMICCPP = path.join(ROOT, "build", "windows", "x64", "release", "wasmicc++.exe");
const OUT_DIR = path.join(ROOT, "build", "test_out", "stl_ext");

const EXPECTED_HEADERS = [
    "any", "bitset", "charconv", "chrono", "complex", "deque", "forward_list",
    "fstream", "functional", "iomanip", "iostream", "istream", "list", "map",
    "numeric", "optional", "ostream", "queue", "random", "ratio", "set",
    "sstream", "stack", "string_view", "tuple", "unordered_map", "unordered_set",
    "valarray", "variant",
];

function fail(msg) {
    console.error("FAIL [stl-ext]:", msg);
    process.exit(1);
}

function compileAndRun(name, source) {
    fs.mkdirSync(OUT_DIR, { recursive: true });
    const srcPath = path.join(OUT_DIR, `${name}.cpp`);
    const wasmPath = path.join(OUT_DIR, `${name}.wasm`);
    fs.writeFileSync(srcPath, source, "utf8");

    const comp = spawnSync(
        WASMICCPP,
        [
            "-I", path.join(ROOT, "subprojects", "cpp", "headers-extra"),
            "--sysroot", path.join(ROOT, "build", "dist", "sysroot"),
            "-lstl_rt",
            "-lc",
            "-o", wasmPath,
            srcPath,
        ],
        { encoding: "utf8" }
    );
    if (comp.status !== 0) {
        fail(`${name} compile failed:\n${comp.stderr || comp.stdout}`);
    }

    const val = spawnSync("wasm-tools", ["validate", wasmPath], { encoding: "utf8" });
    if (val.status !== 0) {
        fail(`${name} wasm-tools validate failed:\n${val.stderr || val.stdout}`);
    }

    const bytes = fs.readFileSync(wasmPath);
    const stdoutChunks = [];
    let instance;
    const mod = new WebAssembly.Module(bytes);
    const imports = {
        env: {
            wasmicc_write_fd(fd, ptr, len) {
                const mem = instance.exports.memory;
                if (!mem) return -1;
                const u8 = new Uint8Array(mem.buffer, ptr, len);
                const text = new TextDecoder().decode(u8);
                if (fd === 1 || fd === 2) stdoutChunks.push(text);
                return len;
            },
            wasmicc_abort() {
                throw new Error(`${name}: wasmicc_abort called`);
            },
        },
    };
    instance = new WebAssembly.Instance(mod, imports);
    const rc = instance.exports.main ? instance.exports.main() : 0;
    return { rc, stdout: stdoutChunks.join("") };
}

export async function runStlExtTests() {
    const hdrDir = path.join(ROOT, "subprojects", "cpp", "headers-extra");
    for (const h of EXPECTED_HEADERS) {
        if (!fs.existsSync(path.join(hdrDir, h))) {
            fail(`missing header subprojects/cpp/headers-extra/${h}`);
        }
    }

    const manifestPath = path.join(ROOT, "build", "dist", "packs", "manifest.json");
    if (!fs.existsSync(manifestPath)) fail("build/dist/packs/manifest.json missing");
    const manifest = JSON.parse(fs.readFileSync(manifestPath, "utf8"));
    const entry = manifest.packs && manifest.packs["stl-ext"];
    if (!entry) fail("stl-ext missing from build/dist/packs/manifest.json");
    if (entry.gzBytes > 160 * 1024) {
        fail(`stl-ext gzBytes ${entry.gzBytes} > 163840`);
    }
    const packPath = path.join(ROOT, "build", "dist", "packs", "stl-ext.pack.json");
    if (!fs.existsSync(packPath)) fail("build/dist/packs/stl-ext.pack.json missing");
    console.log(`  stl-ext pack: ${entry.gzBytes} B gz (budget <= 163840 B)`);

    // 1. iostream / iomanip / sstream / string_view
    const r1 = compileAndRun("stl_ext_io", `
#include <iostream>
#include <iomanip>
#include <sstream>
#include <string_view>

int main() {
    std::string_view sv("hello world");
    std::ostringstream oss;
    oss << sv.substr(0, 5) << " #" << std::setw(3) << 7;
    std::string built = oss.str();
    std::istringstream iss("42 100");
    int a = 0, b = 0;
    iss >> a >> b;
    std::cout << built << " sum=" << (a + b) << std::endl;
    return (a + b == 142 && built.size() == 10 && built[0] == 'h' && built[9] == '7') ? 0 : 1;
}
`);
    if (r1.rc !== 0 || !r1.stdout.includes("hello #  7 sum=142")) {
        fail(`stl_ext_io unexpected result rc=${r1.rc} stdout=${JSON.stringify(r1.stdout)}`);
    }

    // 2. containers: map, set, unordered_map, unordered_set, deque, list, forward_list, queue, stack
    const r2 = compileAndRun("stl_ext_containers", `
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <deque>
#include <list>
#include <forward_list>
#include <queue>
#include <stack>

int main() {
    std::map<int, int> m;
    m[3] = 30;
    m[1] = 10;
    m[2] = 20;
    if (m.size() != 3 || m[2] != 20) return 1;

    std::set<int> s;
    s.insert(5);
    s.insert(2);
    s.insert(5);
    if (s.size() != 2 || s.count(2) != 1) return 2;

    std::unordered_map<int, int> um;
    um[10] = 100;
    um[20] = 200;
    if (um.size() != 2 || um[10] != 100) return 3;

    std::unordered_set<int> us;
    us.insert(7);
    us.insert(8);
    us.insert(7);
    if (us.size() != 2) return 4;

    std::deque<int> dq;
    dq.push_back(2);
    dq.push_front(1);
    dq.push_back(3);
    if (dq.front() != 1 || dq.back() != 3 || dq.size() != 3) return 5;

    std::list<int> lst;
    lst.push_back(11);
    lst.push_front(5);
    if (lst.front() != 5 || lst.back() != 11) return 6;

    std::forward_list<int> fl;
    fl.push_front(9);
    if (fl.front() != 9) return 7;

    std::queue<int> q;
    q.push(4);
    q.push(8);
    if (q.front() != 4) return 8;
    q.pop();
    if (q.front() != 8) return 9;

    std::priority_queue<int> pq;
    pq.push(3);
    pq.push(9);
    pq.push(5);
    if (pq.top() != 9) return 10;

    std::stack<int> st;
    st.push(12);
    st.push(24);
    if (st.top() != 24) return 11;

    return 0;
}
`);
    if (r2.rc !== 0) {
        fail(`stl_ext_containers failed with rc=${r2.rc}`);
    }

    // 3. utilities: optional, tuple, variant, any, functional, numeric, bitset, chrono, random, charconv, valarray, complex, fstream
    const r3 = compileAndRun("stl_ext_utils", `
#include <optional>
#include <tuple>
#include <variant>
#include <any>
#include <functional>
#include <numeric>
#include <bitset>
#include <chrono>
#include <random>
#include <charconv>
#include <valarray>
#include <complex>
#include <fstream>
#include <vector>

int times2(int x) { return x * 2; }

int main() {
    std::optional<int> opt(42);
    if (!opt.has_value() || *opt != 42) return 1;
    opt.reset();
    if (opt.value_or(7) != 7) return 2;

    std::tuple<int, int> tp = std::make_tuple(10, 20);
    if (tp.first + tp.second != 30) return 3;

    std::variant<int, double> vr(15);
    if (vr.index() != 0 || vr.as0() != 15) return 4;

    std::any an = std::make_any(99);
    int anv = 0;
    if (!an.has_value() || !std::any_read(an, &anv) || anv != 99) return 5;

    std::plus<int> add;
    std::less<int> lt;
    if (add(5, 7) != 12 || !lt(3, 9)) return 6;

    std::vector<int> v(4);
    std::iota(&v[0], &v[0] + 4, 1);
    if (std::accumulate(&v[0], &v[0] + 4, 0) != 10) return 7;
    if (std::gcd(24, 18) != 6 || std::lcm(4, 6) != 12) return 8;

    std::bitset bs(0x0fu, 16);
    bs.set(7);
    if (bs.count() != 5 || !bs.test(7)) return 9;

    auto sec = std::chrono::seconds(2);
    auto ms = std::chrono::to_milliseconds(sec);
    if (ms.count() != 2000) return 10;

    std::mt19937 rng(123);
    std::uniform_int_distribution<int> dist(1, 10);
    int rval = dist(rng);
    if (rval < 1 || rval > 10) return 11;

    char buf[16];
    char *endp = nullptr;
    if (std::to_chars_ec(buf, buf + 16, -256, &endp, 10) != std::errc::ok) return 12;
    if (endp != buf + 4) return 18;
    int parsed[1];
    parsed[0] = 0;
    const char *fend = nullptr;
    if (std::from_chars_ec(buf, endp, &parsed[0], &fend, 10) != std::errc::ok) return 13;
    if (parsed[0] != -256) return 19;

    std::valarray<int> va(3, 4);
    if (va.sum() != 12) return 14;

    std::complex<double> c1(3.0, 4.0);
    if (std::norm(c1) != 25.0) return 15;

    std::ofstream ofs;
    if (ofs.is_open()) return 16;

    return 0;
}
`);
    if (r3.rc !== 0) {
        fail(`stl_ext_utils failed with rc=${r3.rc}`);
    }

    console.log("stl-ext tests: ALL PASSED");
}

if (import.meta.url === `file:///${process.argv[1].replace(/\\/g, "/")}` ||
    process.argv[1]?.endsWith("stl_ext_tests.mjs")) {
    await runStlExtTests();
}
