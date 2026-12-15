export const WASMICC_PACK_FORMAT_VERSION = 1;
export const WASMICC_ABI_VERSION = 1;
export const WASMICC_COMPILER_VERSION = "0.1.0";

function b64ToBytes(b64) {
    if (typeof Buffer !== "undefined") {
        return new Uint8Array(Buffer.from(b64, "base64"));
    }
    const bin = atob(b64);
    const out = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
}

function bytesToB64(bytes) {
    if (typeof Buffer !== "undefined") {
        return Buffer.from(bytes).toString("base64");
    }
    let s = "";
    for (let i = 0; i < bytes.length; i++) s += String.fromCharCode(bytes[i]);
    return btoa(s);
}

export async function sha256Hex(bytes) {
    const buf = await globalThis.crypto.subtle.digest("SHA-256", bytes);
    return Array.from(new Uint8Array(buf), (b) => b.toString(16).padStart(2, "0")).join("");
}

export async function verifyPack(pack, manifestEntry) {
    if (!pack || pack.formatVersion !== WASMICC_PACK_FORMAT_VERSION) {
        throw new Error(`pack format mismatch: expected ${WASMICC_PACK_FORMAT_VERSION}`);
    }
    if (pack.abiVersion !== WASMICC_ABI_VERSION) {
        throw new Error(`pack ABI version mismatch: expected ${WASMICC_ABI_VERSION}, got ${pack.abiVersion}`);
    }
    if (pack.compilerVersion !== WASMICC_COMPILER_VERSION) {
        throw new Error(`pack compiler version mismatch: expected ${WASMICC_COMPILER_VERSION}, got ${pack.compilerVersion}`);
    }
    const keys = Object.keys(pack.files || {}).sort();
    const ordered = {};
    for (const k of keys) ordered[k] = pack.files[k];
    const hash = await sha256Hex(new TextEncoder().encode(JSON.stringify(ordered)));
    const expected = manifestEntry ? manifestEntry.sha256 : pack.sha256;
    if (hash !== expected || (pack.sha256 && hash !== pack.sha256)) {
        throw new Error(`pack '${pack.name}' SHA-256 mismatch: expected ${expected}, got ${hash}`);
    }
    return true;
}

function createInProcessEngine(mod) {
    const enc = new TextEncoder();
    const dec = new TextDecoder();
    const vfs = new Map();
    let inst = null;

    const ensureInst = async () => {
        if (!inst) inst = await WebAssembly.instantiate(mod, {});
        return inst;
    };

    const writeCString = (exp, s) => {
        const b = enc.encode(s);
        const p = exp.wasmicc_alloc(b.length + 1);
        const m = new Uint8Array(exp.memory.buffer, p, b.length + 1);
        m.set(b);
        m[b.length] = 0;
        return p;
    };

    const mountIntoVfs = (exp, path, bytes) => {
        const pp = writeCString(exp, path);
        const dp = exp.wasmicc_alloc(bytes.length > 0 ? bytes.length : 1);
        if (bytes.length > 0) new Uint8Array(exp.memory.buffer, dp, bytes.length).set(bytes);
        exp.wasmicc_vfs_add(pp, dp, bytes.length);
        exp.wasmicc_free(pp);
        exp.wasmicc_free(dp);
    };

    return {
        mountFiles(files) {
            for (const [k, v] of Object.entries(files)) {
                const bytes = typeof v === "string" ? enc.encode(v) : new Uint8Array(v);
                if (k === "/wasmicc/lib/index" && vfs.has(k)) {
                    const prev = dec.decode(vfs.get(k));
                    const next = dec.decode(bytes);
                    vfs.set(k, enc.encode(prev.trimEnd() + "\n" + next));
                } else {
                    vfs.set(k, bytes);
                }
            }
        },
        async compile(userFiles, args) {
            const instance = await ensureInst();
            const exp = instance.exports;
            exp.wasmicc_reset();
            for (const [p, b] of vfs.entries()) mountIntoVfs(exp, p, b);
            for (const [p, v] of Object.entries(userFiles || {})) {
                mountIntoVfs(exp, p, typeof v === "string" ? enc.encode(v) : new Uint8Array(v));
            }
            const parts = args.map((a) => enc.encode(a));
            const total = parts.reduce((acc, p) => acc + p.length + 1, 0);
            const ap = exp.wasmicc_alloc(total > 0 ? total : 1);
            const buf = new Uint8Array(exp.memory.buffer, ap, total);
            let off = 0;
            for (const p of parts) { buf.set(p, off); off += p.length; buf[off++] = 0; }
            const rc = exp.compile(ap, total);
            exp.wasmicc_free(ap);
            const ol = exp.wasmicc_output_len();
            const op = exp.wasmicc_output_ptr();
            const wasm = ol > 0 ? new Uint8Array(exp.memory.buffer.slice(op, op + ol)) : new Uint8Array(0);
            const dl = exp.wasmicc_diag_json_len();
            const dp = exp.wasmicc_diag_json_ptr();
            const diags = JSON.parse(dec.decode(new Uint8Array(exp.memory.buffer, dp, dl)));
            const el = exp.wasmicc_stderr_len();
            const ep = exp.wasmicc_stderr_ptr();
            const stderr = el > 0 ? dec.decode(new Uint8Array(exp.memory.buffer, ep, el)) : "";
            return { ok: rc === 0, rc, wasm, diags, stderr };
        },
        terminate() {},
    };
}

function createWorkerEngine(wasmBytes) {
    const workerSrc = `
let inst = null;
const vfs = new Map();
const enc = new TextEncoder();
const dec = new TextDecoder();
function wcs(exp, s) {
    const b = enc.encode(s), p = exp.wasmicc_alloc(b.length + 1);
    const m = new Uint8Array(exp.memory.buffer, p, b.length + 1);
    m.set(b); m[b.length] = 0; return p;
}
function addF(exp, path, bytes) {
    const pp = wcs(exp, path), dp = exp.wasmicc_alloc(bytes.length || 1);
    if (bytes.length) new Uint8Array(exp.memory.buffer, dp, bytes.length).set(bytes);
    exp.wasmicc_vfs_add(pp, dp, bytes.length); exp.wasmicc_free(pp); exp.wasmicc_free(dp);
}
self.onmessage = async (e) => {
    const m = e.data;
    try {
        if (m.type === "init") {
            inst = (await WebAssembly.instantiate(m.wasmBytes, {})).instance;
            self.postMessage({ id: m.id, ok: true });
        } else if (m.type === "mount") {
            for (const [k, v] of m.entries) {
                if (k === "/wasmicc/lib/index" && vfs.has(k)) {
                    vfs.set(k, enc.encode(dec.decode(vfs.get(k)).trimEnd() + "\\n" + dec.decode(v)));
                } else vfs.set(k, v);
            }
            self.postMessage({ id: m.id, ok: true });
        } else if (m.type === "compile") {
            const exp = inst.exports;
            exp.wasmicc_reset();
            for (const [p, b] of vfs.entries()) addF(exp, p, b);
            for (const [p, b] of m.userEntries) addF(exp, p, b);
            const parts = m.args.map((a) => enc.encode(a));
            const total = parts.reduce((acc, p) => acc + p.length + 1, 0);
            const ap = exp.wasmicc_alloc(total || 1);
            const buf = new Uint8Array(exp.memory.buffer, ap, total);
            let off = 0;
            for (const p of parts) { buf.set(p, off); off += p.length; buf[off++] = 0; }
            const rc = exp.compile(ap, total);
            exp.wasmicc_free(ap);
            const ol = exp.wasmicc_output_len(), op = exp.wasmicc_output_ptr();
            const wasm = ol > 0 ? new Uint8Array(exp.memory.buffer.slice(op, op + ol)) : new Uint8Array(0);
            const dl = exp.wasmicc_diag_json_len(), dp = exp.wasmicc_diag_json_ptr();
            const diags = JSON.parse(dec.decode(new Uint8Array(exp.memory.buffer, dp, dl)));
            const el = exp.wasmicc_stderr_len(), ep = exp.wasmicc_stderr_ptr();
            const stderr = el > 0 ? dec.decode(new Uint8Array(exp.memory.buffer, ep, el)) : "";
            self.postMessage({ id: m.id, ok: true, res: { ok: rc === 0, rc, wasm, diags, stderr } }, [wasm.buffer]);
        }
    } catch (err) {
        self.postMessage({ id: m.id, ok: false, error: err && err.message ? err.message : String(err) });
    }
};`;
    const url = URL.createObjectURL(new Blob([workerSrc], { type: "text/javascript" }));
    const worker = new Worker(url);
    let nextId = 1;
    const pending = new Map();
    worker.onmessage = (e) => {
        const p = pending.get(e.data.id);
        if (!p) return;
        pending.delete(e.data.id);
        if (e.data.ok) p.resolve(e.data.res);
        else p.reject(new Error(e.data.error));
    };
    const call = (msg, transfer = []) => new Promise((resolve, reject) => {
        const id = nextId++;
        pending.set(id, { resolve, reject });
        worker.postMessage({ ...msg, id }, transfer);
    });
    const enc = new TextEncoder();
    const ready = call({ type: "init", wasmBytes });
    return {
        async mountFiles(files) {
            await ready;
            const entries = Object.entries(files).map(([k, v]) => [k, typeof v === "string" ? enc.encode(v) : new Uint8Array(v)]);
            await call({ type: "mount", entries });
        },
        async compile(userFiles, args) {
            await ready;
            const userEntries = Object.entries(userFiles || {}).map(([k, v]) => [k, typeof v === "string" ? enc.encode(v) : new Uint8Array(v)]);
            return call({ type: "compile", userEntries, args });
        },
        terminate() { worker.terminate(); URL.revokeObjectURL(url); },
    };
}

/** Fetches a URL; file: URLs are read from disk so the defaults also work in Node. */
async function wasmiccFetch(fetchFn, url) {
    const href = String(url);
    if (href.startsWith("file:") && fetchFn === globalThis.fetch) {
        const fsMod = "node:fs/promises";
        const { readFile } = await import(/* @vite-ignore */ /* webpackIgnore: true */ fsMod);
        const buf = await readFile(new URL(href));
        return {
            ok: true,
            arrayBuffer: async () => buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength),
            json: async () => JSON.parse(new TextDecoder().decode(buf)),
        };
    }
    const resp = await fetchFn(href);
    if (resp && resp.ok === false) throw new Error(`failed to fetch ${href}: ${resp.status}`);
    return resp;
}

export async function wasmiccCreateCompiler(options = {}) {
    const fetchFn = options.fetchImpl || globalThis.fetch;
    // With no compiler and no manifest given, use the files next to this module (the npm/CDN layout).
    const useDefaults = !options.wasmBytes && !options.wasmUrl && !options.manifest && !options.manifestUrl;
    const wasmUrl = options.wasmUrl ? String(options.wasmUrl)
        : useDefaults ? new URL("./wasmicc.wasm", import.meta.url).href : null;
    const manifestUrl = options.manifestUrl ? String(options.manifestUrl)
        : useDefaults ? new URL("./packs/manifest.json", import.meta.url).href : null;
    let wasmBytes = options.wasmBytes ? new Uint8Array(options.wasmBytes) : null;
    if (!wasmBytes) {
        if (!wasmUrl) throw new Error("wasmBytes or wasmUrl required");
        wasmBytes = new Uint8Array(await (await wasmiccFetch(fetchFn, wasmUrl)).arrayBuffer());
    }

    let manifest = options.manifest || null;
    if (!manifest && manifestUrl) {
        manifest = await (await wasmiccFetch(fetchFn, manifestUrl)).json();
    }
    const baseUrl = options.baseUrl || (manifestUrl ? manifestUrl.replace(/[^/]+$/, "") : "");
    const useWorker = Boolean(options.useWorker && typeof Worker !== "undefined" && typeof Blob !== "undefined");
    const engine = useWorker
        ? createWorkerEngine(wasmBytes)
        : createInProcessEngine(await WebAssembly.compile(wasmBytes));
    const loadedPacks = new Set();

    const loadPack = async (name) => {
        if (loadedPacks.has(name)) return;
        let pack = options.packs && options.packs[name];
        const entry = manifest && manifest.packs ? manifest.packs[name] : null;
        if (!pack) {
            if (!entry) throw new Error(`unknown pack '${name}'`);
            const url = baseUrl ? `${baseUrl.replace(/\/packs\/$/, "/")}${entry.url}` : entry.url;
            pack = await (await wasmiccFetch(fetchFn, url)).json();
        }
        await verifyPack(pack, entry);
        const decoded = {};
        for (const [p, b64] of Object.entries(pack.files)) decoded[p] = b64ToBytes(b64);
        await engine.mountFiles(decoded);
        loadedPacks.add(name);
    };

    if (options.loadBase !== false && manifest && manifest.packs) {
        for (const [name, entry] of Object.entries(manifest.packs)) {
            if (entry.tier === "base") {
                if (entry.cppOnly && !options.cpp && !(options.packs && options.packs[name])) continue;
                await loadPack(name);
            }
        }
    }

    /** Loads any on-demand pack whose headers the sources include. */
    const loadIncludedPacks = async (files) => {
        if (options.autoLoadPacks === false || !manifest || !manifest.packs) return;
        const dec = new TextDecoder();
        for (const [name, entry] of Object.entries(manifest.packs)) {
            if (entry.tier !== "on-demand" || !entry.headers || loadedPacks.has(name)) continue;
            const used = Object.values(files).some((v) => {
                const text = typeof v === "string" ? v : dec.decode(v);
                return entry.headers.some((h) => new RegExp(`#\\s*include\\s*[<"]${h.replace(/\./g, "\\.")}[>"]`).test(text));
            });
            if (used) await loadPack(name);
        }
    };

    return {
        loadPack,
        hasPack: (name) => loadedPacks.has(name),
        compile: async ({ files = {}, args = [] }) => {
            await loadIncludedPacks(files);
            return engine.compile(files, args);
        },
        terminate: () => engine.terminate(),
    };
}

/** Returns one HTML file that runs the program when opened from disk; stdin is given to the program as its input. */
export function exportStandaloneHtml({ title = "wasmicc app", wasmBytes, entry = "main", stdin = "" }) {
    const b64 = bytesToB64(wasmBytes), inB64 = bytesToB64(typeof stdin === "string" ? new TextEncoder().encode(stdin) : stdin);
    const safeTitle = String(title).replace(/[<>&"]/g, (c) => ({ "<": "&lt;", ">": "&gt;", "&": "&amp;", '"': "&quot;" }[c]));
    return `<!doctype html>
<html lang="en">
<head><meta charset="utf-8"><title>${safeTitle}</title></head>
<body style="font-family:monospace;background:#111;color:#eee;padding:16px">
<h3>${safeTitle}</h3>
<canvas id="c" width="320" height="240" style="border:1px solid #444;display:block;margin-bottom:8px"></canvas>
<pre id="out" style="background:#000;padding:8px;min-height:48px"></pre>
<script>
(async () => {
  const b64 = "${b64}", inBin = atob("${inB64}");
  let inPos = 0, frameIdx = 0;
  const bin = atob(b64), bytes = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
  const cv = document.getElementById("c"), ctx = cv.getContext("2d");
  const out = document.getElementById("out"), dec = new TextDecoder();
  let mem = null;
  const ok = (p, l) => mem && p >= 0 && l >= 0 && p <= mem.buffer.byteLength && l <= mem.buffer.byteLength - p;
  const rgba = (u) => { u >>>= 0; return \`rgba(\${(u>>>24)&255},\${(u>>>16)&255},\${(u>>>8)&255},\${(u&255)/255})\`; };
  const imp = {
    wasmicc_gfx: {
      gfx_init: (w, h) => { cv.width = w; cv.height = h; return 0; },
      gfx_width: () => cv.width, gfx_height: () => cv.height,
      gfx_clear: (c) => { ctx.fillStyle = rgba(c); ctx.fillRect(0, 0, cv.width, cv.height); },
      gfx_fill_rect: (x, y, w, h, c) => { ctx.fillStyle = rgba(c); ctx.fillRect(x, y, w, h); },
      gfx_stroke_rect: (x, y, w, h, c, lw) => { ctx.strokeStyle = rgba(c); ctx.lineWidth = lw||1; ctx.strokeRect(x, y, w, h); },
      gfx_draw_line: (x0, y0, x1, y1, c, lw) => { ctx.strokeStyle = rgba(c); ctx.lineWidth = lw||1; ctx.beginPath(); ctx.moveTo(x0,y0); ctx.lineTo(x1,y1); ctx.stroke(); },
      gfx_fill_circle: (cx, cy, r, c) => { ctx.fillStyle = rgba(c); ctx.beginPath(); ctx.arc(cx,cy,r,0,Math.PI*2); ctx.fill(); },
      gfx_draw_text: (p, l, x, y, s, c) => { if (!ok(p>>>0, l|0)) return -1; ctx.fillStyle = rgba(c); ctx.font = (s||12)+"px monospace"; ctx.fillText(dec.decode(new Uint8Array(mem.buffer, p>>>0, l|0)), x, y); return 0; },
      gfx_present: (p, w, h) => { if (!ok(p>>>0, w*h*4)) return -1; cv.width = w; cv.height = h; ctx.putImageData(new ImageData(new Uint8ClampedArray(mem.buffer.slice(p>>>0, (p>>>0)+w*h*4)), w, h), 0, 0); return 0; },
    },
    wasmicc_input: { input_key_down:()=>0, input_key_pressed:()=>0, input_pointer_x:()=>0, input_pointer_y:()=>0, input_pointer_buttons:()=>0, input_gamepad_buttons:()=>0, input_gamepad_axis:()=>0, input_poll_events:()=>0 },
    wasmicc_audio: { audio_init:()=>0, audio_submit_pcm:(_,n)=>n, audio_sample_rate:()=>44100, audio_queued_frames:()=>0 },
    wasmicc_sys: { sys_abi_version:()=>1, sys_monotonic_ms:()=>performance.now(), sys_wall_time_sec:()=>BigInt(Math.floor(Date.now()/1000)), sys_wall_time_ms:()=>Date.now(), sys_set_frame_cb:(i)=>{ frameIdx = i|0; }, sys_kv_get:()=>-1, sys_kv_set:()=>0, sys_kv_delete:()=>0 },
    env: { wasmicc_read_fd: (fd, p, l) => { if (fd|0 || !ok(p>>>0, l|0)) return -1; const n = Math.min(l|0, inBin.length - inPos), u = new Uint8Array(mem.buffer, p>>>0, Math.max(n, 0)); for (let i = 0; i < n; i++) u[i] = inBin.charCodeAt(inPos++); return Math.max(n, 0); },
           wasmicc_write_fd: (fd, p, l) => { if (!ok(p>>>0, l|0)) return -1; out.textContent += dec.decode(new Uint8Array(mem.buffer, p>>>0, l|0)); return l|0; },
           wasmicc_exit: (s) => { throw { wasmiccExit: s|0 }; } },
  };
  const { instance } = await WebAssembly.instantiate(bytes, imp);
  mem = instance.exports.memory;
  const fn = instance.exports["${entry}"] || instance.exports._start;
  if (typeof fn === "function") {
    try {
      window.__wasmiccResult = fn.length >= 2 ? fn(0, 0) : fn();
      if (instance.exports.__wasmicc_finish) instance.exports.__wasmicc_finish();
    } catch (e) {
      if (e && typeof e.wasmiccExit === "number") window.__wasmiccResult = e.wasmiccExit; else throw e;
    }
  }
  const table = instance.exports.__indirect_function_table, t0 = performance.now();
  const tick = () => {
    const f = frameIdx > 0 && table ? table.get(frameIdx) : null;
    if (!f) return;
    try { f(performance.now() - t0); } catch (e) { if (e && typeof e.wasmiccExit === "number") { window.__wasmiccResult = e.wasmiccExit; return; } throw e; }
    requestAnimationFrame(tick);
  };
  requestAnimationFrame(tick);
})();
</script>
</body>
</html>`;
}

export function formatV128Debug(bytes) {
    const u8 = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
    const dv = new DataView(u8.buffer, u8.byteOffset, 16);
    return {
        bytes: Array.from(u8.subarray(0, 16), (b) => b.toString(16).padStart(2, "0")),
        i32x4: [dv.getInt32(0, true), dv.getInt32(4, true), dv.getInt32(8, true), dv.getInt32(12, true)],
    };
}
