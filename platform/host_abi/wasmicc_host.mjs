export const WASMICC_HOST_ABI_VERSION = 1;

const CORE_MODULES = new Set([
    "wasmicc_gfx",
    "wasmicc_input",
    "wasmicc_audio",
    "wasmicc_sys",
    "env",
]);

export function validateModuleImports(mod, options = {}) {
    const allowJs = Boolean(options.allowJs);
    const extensions = new Set(options.extensions || []);
    const imports = WebAssembly.Module.imports(mod);
    for (const imp of imports) {
        if (imp.module === "wasmicc_js") {
            if (!allowJs) {
                throw new Error(
                    "unsupported host module 'wasmicc_js': JavaScript interop requires a browser page host"
                );
            }
            continue;
        }
        if (CORE_MODULES.has(imp.module) || extensions.has(imp.module)) {
            continue;
        }
        if (imp.module === "wasmicc_gpu") {
            throw new Error(
                "module imports wasmicc_gpu (gpu library), which is not supported by this host"
            );
        }
        if (imp.module === "wasmicc_webgpu") {
            throw new Error(
                "module imports wasmicc_webgpu (webgpu library), which is not supported by this host"
            );
        }
        if (imp.module.startsWith("wasmicc_")) {
            throw new Error(
                `unsupported host extension group '${imp.module}': not loaded in this host`
            );
        }
        throw new Error(`unsupported host import module '${imp.module}'`);
    }
}

function rgbaComponents(rgba) {
    const u = rgba >>> 0;
    return [
        (u >>> 24) & 0xff,
        (u >>> 16) & 0xff,
        (u >>> 8) & 0xff,
        u & 0xff,
    ];
}

function rgbaCss(rgba) {
    const [r, g, b, a] = rgbaComponents(rgba);
    return `rgba(${r},${g},${b},${(a / 255).toFixed(4)})`;
}

export function wasmiccCreateHost(options = {}) {
    let memory = options.memory || null;
    const decoder = new TextDecoder();
    const encoder = new TextEncoder();

    const onStdout = options.onStdout || ((text) => {
        if (typeof process !== "undefined" && process.stdout) process.stdout.write(text);
    });
    const onStderr = options.onStderr || ((text) => {
        if (typeof process !== "undefined" && process.stderr) process.stderr.write(text);
    });
    const onHostError = options.onHostError || (() => {});

    // Pluggable KV store (localStorage in browser, Map in headless)
    let memKv = options.kvMap || new Map();
    const kv = options.kvStore || {
        get(key) {
            if (typeof localStorage !== "undefined") {
                const v = localStorage.getItem(`wasmicc_kv:${key}`);
                return v === null ? null : encoder.encode(v);
            }
            return memKv.has(key) ? memKv.get(key) : null;
        },
        set(key, bytes) {
            if (typeof localStorage !== "undefined") {
                localStorage.setItem(`wasmicc_kv:${key}`, decoder.decode(bytes));
                return;
            }
            memKv.set(key, new Uint8Array(bytes));
        },
        del(key) {
            if (typeof localStorage !== "undefined") {
                localStorage.removeItem(`wasmicc_kv:${key}`);
                return;
            }
            memKv.delete(key);
        },
    };

    // Bounds-checking helper (LIB-HOST-05, LIB-HOST-06)
    const checkRange = (ptr, len) => {
        if (!memory || !(memory instanceof WebAssembly.Memory)) return false;
        if (typeof ptr !== "number" || typeof len !== "number") return false;
        if (!Number.isFinite(ptr) || !Number.isFinite(len)) return false;
        if (!Number.isInteger(ptr) || !Number.isInteger(len)) return false;
        if (ptr < 0 || len < 0) return false;
        const bufLen = memory.buffer.byteLength;
        if (ptr > bufLen || len > bufLen - ptr) {
            onHostError(`OOB linear memory access: ptr=${ptr}, len=${len}, mem=${bufLen}`);
            return false;
        }
        return true;
    };

    const safe = (fn, fallback = 0) => (...args) => {
        try {
            return fn(...args);
        } catch (err) {
            onHostError(err && err.message ? err.message : String(err));
            return fallback;
        }
    };

    // Graphics state (canvas 2D + headless RGBA software framebuffer)
    const canvas = options.canvas || null;
    const ctx2d = canvas && typeof canvas.getContext === "function" ? canvas.getContext("2d") : null;
    let gfxW = 320;
    let gfxH = 240;
    let framebuffer = new Uint8ClampedArray(gfxW * gfxH * 4);

    const resizeGfx = (w, h) => {
        if (!Number.isInteger(w) || !Number.isInteger(h) || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
            return -1;
        }
        gfxW = w;
        gfxH = h;
        framebuffer = new Uint8ClampedArray(w * h * 4);
        if (canvas) {
            canvas.width = w;
            canvas.height = h;
        }
        if (options.onResize) {
            options.onResize(w, h);
        }
        return 0;
    };

    const setPixel = (px, py, r, g, b, a) => {
        if (px < 0 || py < 0 || px >= gfxW || py >= gfxH) return;
        const idx = (py * gfxW + px) * 4;
        framebuffer[idx + 0] = r;
        framebuffer[idx + 1] = g;
        framebuffer[idx + 2] = b;
        framebuffer[idx + 3] = a;
    };

    const wasmicc_gfx = {
        gfx_init: safe((w, h) => resizeGfx(w | 0, h | 0), -1),
        gfx_width: safe(() => gfxW, 0),
        gfx_height: safe(() => gfxH, 0),
        gfx_present: safe((fbPtr, w, h) => {
            const iw = w | 0;
            const ih = h | 0;
            if (iw <= 0 || ih <= 0 || iw > 4096 || ih > 4096) return -1;
            const byteLen = iw * ih * 4;
            if (!checkRange(fbPtr >>> 0, byteLen)) return -1;
            if (iw !== gfxW || ih !== gfxH) {
                if (resizeGfx(iw, ih) !== 0) return -1;
            }
            const src = new Uint8ClampedArray(memory.buffer, fbPtr >>> 0, byteLen);
            framebuffer.set(src);
            if (ctx2d && typeof ImageData !== "undefined") {
                const img = new ImageData(new Uint8ClampedArray(framebuffer), gfxW, gfxH);
                ctx2d.putImageData(img, 0, 0);
            }
            return 0;
        }, -1),
        gfx_clear: safe((rgba) => {
            const [r, g, b, a] = rgbaComponents(rgba);
            for (let i = 0; i < framebuffer.length; i += 4) {
                framebuffer[i + 0] = r;
                framebuffer[i + 1] = g;
                framebuffer[i + 2] = b;
                framebuffer[i + 3] = a;
            }
            if (ctx2d) {
                ctx2d.fillStyle = rgbaCss(rgba);
                ctx2d.fillRect(0, 0, gfxW, gfxH);
            }
        }, undefined),
        gfx_fill_rect: safe((x, y, w, h, rgba) => {
            const ix = x | 0, iy = y | 0, iw = w | 0, ih = h | 0;
            if (iw <= 0 || ih <= 0) return;
            const [r, g, b, a] = rgbaComponents(rgba);
            const x0 = Math.max(0, ix), y0 = Math.max(0, iy);
            const x1 = Math.min(gfxW, ix + iw), y1 = Math.min(gfxH, iy + ih);
            for (let py = y0; py < y1; py++) {
                for (let px = x0; px < x1; px++) {
                    setPixel(px, py, r, g, b, a);
                }
            }
            if (ctx2d) {
                ctx2d.fillStyle = rgbaCss(rgba);
                ctx2d.fillRect(ix, iy, iw, ih);
            }
        }, undefined),
        gfx_stroke_rect: safe((x, y, w, h, rgba, lw) => {
            const ix = x | 0, iy = y | 0, iw = w | 0, ih = h | 0;
            if (iw <= 0 || ih <= 0) return;
            const [r, g, b, a] = rgbaComponents(rgba);
            const x0 = Math.max(0, ix), x1 = Math.min(gfxW, ix + iw);
            const y0 = Math.max(0, iy), y1 = Math.min(gfxH, iy + ih);
            if (iy >= 0 && iy < gfxH) {
                for (let px = x0; px < x1; px++) setPixel(px, iy, r, g, b, a);
            }
            if (iy + ih - 1 >= 0 && iy + ih - 1 < gfxH) {
                for (let px = x0; px < x1; px++) setPixel(px, iy + ih - 1, r, g, b, a);
            }
            if (ix >= 0 && ix < gfxW) {
                for (let py = y0; py < y1; py++) setPixel(ix, py, r, g, b, a);
            }
            if (ix + iw - 1 >= 0 && ix + iw - 1 < gfxW) {
                for (let py = y0; py < y1; py++) setPixel(ix + iw - 1, py, r, g, b, a);
            }
            if (ctx2d) {
                ctx2d.strokeStyle = rgbaCss(rgba);
                ctx2d.lineWidth = Math.max(1, lw | 0);
                ctx2d.strokeRect(ix, iy, iw, ih);
            }
        }, undefined),
        gfx_draw_line: safe((x0, y0, x1, y1, rgba, lw) => {
            let ix0 = x0 | 0, iy0 = y0 | 0, ix1 = x1 | 0, iy1 = y1 | 0;
            const [r, g, b, a] = rgbaComponents(rgba);
            const dx = Math.abs(ix1 - ix0), sx = ix0 < ix1 ? 1 : -1;
            const dy = -Math.abs(iy1 - iy0), sy = iy0 < iy1 ? 1 : -1;
            let err = dx + dy;
            for (let steps = 0; steps < 16384; steps++) {
                setPixel(ix0, iy0, r, g, b, a);
                if (ix0 === ix1 && iy0 === iy1) break;
                const e2 = 2 * err;
                if (e2 >= dy) { err += dy; ix0 += sx; }
                if (e2 <= dx) { err += dx; iy0 += sy; }
            }
            if (ctx2d) {
                ctx2d.strokeStyle = rgbaCss(rgba);
                ctx2d.lineWidth = Math.max(1, lw | 0);
                ctx2d.beginPath();
                ctx2d.moveTo(x0 | 0, y0 | 0);
                ctx2d.lineTo(x1 | 0, y1 | 0);
                ctx2d.stroke();
            }
        }, undefined),
        gfx_fill_circle: safe((cx, cy, r, rgba) => {
            const icx = cx | 0, icy = cy | 0, ir = r | 0;
            if (ir <= 0 || ir > 4096) return;
            const [cr, cg, cb, ca] = rgbaComponents(rgba);
            const r2 = ir * ir;
            const dy0 = Math.max(-ir, -icy), dy1 = Math.min(ir, gfxH - 1 - icy);
            const dx0 = Math.max(-ir, -icx), dx1 = Math.min(ir, gfxW - 1 - icx);
            for (let dy = dy0; dy <= dy1; dy++) {
                for (let dx = dx0; dx <= dx1; dx++) {
                    if (dx * dx + dy * dy <= r2) {
                        setPixel(icx + dx, icy + dy, cr, cg, cb, ca);
                    }
                }
            }
            if (ctx2d) {
                ctx2d.fillStyle = rgbaCss(rgba);
                ctx2d.beginPath();
                ctx2d.arc(icx, icy, ir, 0, Math.PI * 2);
                ctx2d.fill();
            }
        }, undefined),
        gfx_draw_text: safe((ptr, len, x, y, size, rgba) => {
            if (!checkRange(ptr >>> 0, len | 0)) return -1;
            const text = decoder.decode(new Uint8Array(memory.buffer, ptr >>> 0, len | 0));
            if (ctx2d) {
                ctx2d.fillStyle = rgbaCss(rgba);
                ctx2d.font = `${Math.max(8, size | 0)}px monospace`;
                ctx2d.fillText(text, x | 0, y | 0);
            }
            return 0;
        }, -1),
    };

    // Input state
    const keysDown = new Set();
    const keysPressed = new Set();
    const eventQueue = [];
    let pointerX = 0;
    let pointerY = 0;
    let pointerButtons = 0;
    const gamepadButtons = new Map();
    const gamepadAxes = new Map();

    const pushEvent = (type, code, value = 0) => {
        if (eventQueue.length < 1024) {
            eventQueue.push({ type: type | 0, code: code | 0, value: value | 0, reserved: 0 });
        }
        if (type === 1) {
            if (!keysDown.has(code)) keysPressed.add(code);
            keysDown.add(code);
        } else if (type === 2) {
            keysDown.delete(code);
        } else if (type === 3) {
            pointerX = code | 0;
            pointerY = value | 0;
        } else if (type === 4) {
            pointerButtons |= (1 << (code & 31));
        } else if (type === 5) {
            pointerButtons &= ~(1 << (code & 31));
        }
    };

    const wasmicc_input = {
        input_key_down: safe((code) => (keysDown.has(code | 0) ? 1 : 0), 0),
        input_key_pressed: safe((code) => {
            const c = code | 0;
            if (keysPressed.has(c)) {
                keysPressed.delete(c);
                return 1;
            }
            return 0;
        }, 0),
        input_pointer_x: safe(() => pointerX | 0, 0),
        input_pointer_y: safe(() => pointerY | 0, 0),
        input_pointer_buttons: safe(() => pointerButtons | 0, 0),
        input_gamepad_buttons: safe((pad) => (gamepadButtons.get(pad | 0) || 0) | 0, 0),
        input_gamepad_axis: safe((pad, axis) => gamepadAxes.get(`${pad | 0}:${axis | 0}`) || 0.0, 0.0),
        input_poll_events: safe((outPtr, maxEvents) => {
            const maxN = maxEvents | 0;
            if (maxN <= 0 || maxN > 4096) return maxN === 0 ? 0 : -1;
            if (!checkRange(outPtr >>> 0, maxN * 16)) return -1;
            const n = Math.min(maxN, eventQueue.length);
            const dv = new DataView(memory.buffer, outPtr >>> 0, n * 16);
            for (let i = 0; i < n; i++) {
                const ev = eventQueue.shift();
                dv.setInt32(i * 16 + 0, ev.type, true);
                dv.setInt32(i * 16 + 4, ev.code, true);
                dv.setInt32(i * 16 + 8, ev.value, true);
                dv.setInt32(i * 16 + 12, ev.reserved, true);
            }
            return n;
        }, -1),
    };

    // Audio state
    let audioRate = 44100;
    let audioChannels = 2;
    let audioQueuedFrames = 0;
    const audioBuffers = [];

    const wasmicc_audio = {
        audio_init: safe((rate, channels, bufFrames) => {
            const r = rate | 0;
            const ch = channels | 0;
            if (r < 8000 || r > 192000 || ch < 1 || ch > 8 || (bufFrames | 0) < 0) return -1;
            audioRate = r;
            audioChannels = ch;
            return 0;
        }, -1),
        audio_submit_pcm: safe((ptr, frames) => {
            const nf = frames | 0;
            if (nf <= 0 || nf > 65536) return nf === 0 ? 0 : -1;
            const byteLen = nf * audioChannels * 4;
            if (!checkRange(ptr >>> 0, byteLen)) return -1;
            const copy = new Float32Array(memory.buffer.slice(ptr >>> 0, (ptr >>> 0) + byteLen));
            audioBuffers.push(copy);
            audioQueuedFrames += nf;
            return nf;
        }, -1),
        audio_sample_rate: safe(() => audioRate, 44100),
        audio_queued_frames: safe(() => audioQueuedFrames, 0),
    };

    // System state
    const t0 = typeof performance !== "undefined" ? performance.now() : Date.now();
    let frameCbIdx = -1;

    const wasmicc_sys = {
        sys_abi_version: safe(() => WASMICC_HOST_ABI_VERSION, WASMICC_HOST_ABI_VERSION),
        sys_monotonic_ms: safe(() => (typeof performance !== "undefined" ? performance.now() : Date.now()) - t0, 0.0),
        sys_wall_time_sec: safe(() => BigInt(Math.floor(Date.now() / 1000)), 0n),
        sys_wall_time_ms: safe(() => Number(Date.now()), 0.0),
        sys_set_frame_cb: safe((fnIdx) => { frameCbIdx = fnIdx | 0; }, undefined),
        sys_kv_get: safe((kPtr, kLen, vPtr, vCap) => {
            const kl = kLen | 0, vc = vCap | 0;
            if (kl < 0 || kl > 4096 || vc < 0) return -1;
            if (!checkRange(kPtr >>> 0, kl)) return -1;
            const key = decoder.decode(new Uint8Array(memory.buffer, kPtr >>> 0, kl));
            const val = kv.get(key);
            if (val === null) return -1;
            if (vc > 0 && !checkRange(vPtr >>> 0, vc)) return -1;
            const n = Math.min(val.length, vc);
            if (n > 0) {
                new Uint8Array(memory.buffer, vPtr >>> 0, n).set(val.subarray(0, n));
            }
            return val.length;
        }, -1),
        sys_kv_set: safe((kPtr, kLen, vPtr, vLen) => {
            const kl = kLen | 0, vl = vLen | 0;
            if (kl < 0 || kl > 4096 || vl < 0 || vl > 65536) return -1;
            if (!checkRange(kPtr >>> 0, kl) || !checkRange(vPtr >>> 0, vl)) return -1;
            const key = decoder.decode(new Uint8Array(memory.buffer, kPtr >>> 0, kl));
            const val = new Uint8Array(memory.buffer.slice(vPtr >>> 0, (vPtr >>> 0) + vl));
            kv.set(key, val);
            return 0;
        }, -1),
        sys_kv_delete: safe((kPtr, kLen) => {
            const kl = kLen | 0;
            if (kl < 0 || kl > 4096) return -1;
            if (!checkRange(kPtr >>> 0, kl)) return -1;
            const key = decoder.decode(new Uint8Array(memory.buffer, kPtr >>> 0, kl));
            kv.del(key);
            return 0;
        }, -1),
    };

    // stdin: options.stdin is a string or bytes, read once from the start; empty means end of input.
    // It can also be a function (maxBytes) => string | bytes | null, called synchronously whenever the
    // program needs more input (for interactive input); null or empty means end of input.
    const stdinFn = typeof options.stdin === "function" ? options.stdin : null;
    let stdinBytes = stdinFn ? new Uint8Array(0) : typeof options.stdin === "string" ? encoder.encode(options.stdin)
        : options.stdin ? new Uint8Array(options.stdin) : new Uint8Array(0);
    let stdinPos = 0;
    let stdinEof = false;
    const refillStdin = (max) => {
        if (!stdinFn || stdinEof || stdinPos < stdinBytes.length) return;
        const more = stdinFn(max);
        const bytes = typeof more === "string" ? encoder.encode(more) : more ? new Uint8Array(more) : new Uint8Array(0);
        if (bytes.length === 0) stdinEof = true;
        stdinBytes = bytes;
        stdinPos = 0;
    };

    const env = {
        wasmicc_read_fd: safe((fd, ptr, len) => {
            const ilen = len | 0;
            if ((fd | 0) !== 0 || ilen < 0) return -1;
            if (!checkRange(ptr >>> 0, ilen)) return -1;
            refillStdin(ilen);
            const n = Math.min(ilen, stdinBytes.length - stdinPos);
            if (n <= 0) return 0;
            new Uint8Array(memory.buffer, ptr >>> 0, n).set(stdinBytes.subarray(stdinPos, stdinPos + n));
            stdinPos += n;
            return n;
        }, -1),
        wasmicc_write_fd: safe((fd, ptr, len) => {
            const ilen = len | 0;
            if (ilen < 0) return -1;
            if (!checkRange(ptr >>> 0, ilen)) return -1;
            const text = decoder.decode(new Uint8Array(memory.buffer, ptr >>> 0, ilen));
            if ((fd | 0) === 2) {
                onStderr(text);
            } else {
                onStdout(text);
            }
            return ilen;
        }, -1),
        // Not wrapped in safe(): the throw is how exit() ends the program.
        wasmicc_exit: (status) => { throw new wasmicc_exit_signal(status | 0); },
    };

    const importObject = {
        wasmicc_gfx,
        wasmicc_input,
        wasmicc_audio,
        wasmicc_sys,
        env,
    };

    if (options.jsImports && typeof options.jsImports === "object") {
        const safeJs = {};
        for (const [k, v] of Object.entries(options.jsImports)) {
            if (typeof v === "function") {
                safeJs[k] = safe(v, 0);
            }
        }
        importObject.wasmicc_js = safeJs;
    }

    return {
        importObject,
        bindMemory(mem) { memory = mem; },
        getFramebuffer() { return { width: gfxW, height: gfxH, data: framebuffer }; },
        getAudioStats() { return { rate: audioRate, channels: audioChannels, queuedFrames: audioQueuedFrames }; },
        getFrameCallbackIndex() { return frameCbIdx; },
        pushEvent,
    };
}

/** Thrown by the exit() import to end a program with a status. */
export class wasmicc_exit_signal extends Error {
    constructor(status) {
        super(`exit(${status})`);
        this.status = status;
    }
}

/** Calls main like a C runtime: runs atexit handlers and flushes stdio on return; returns the exit status. */
export function runMain(instance) {
    const ex = instance.exports;
    const main = ex.main;
    if (typeof main !== "function") throw new Error("missing entry function 'main'");
    try {
        const rc = main.length >= 2 ? main(0, 0) : main();
        if (typeof ex.__wasmicc_finish === "function") ex.__wasmicc_finish();
        return typeof rc === "number" ? rc | 0 : 0;
    } catch (err) {
        if (err instanceof wasmicc_exit_signal) return err.status;
        throw err;
    }
}

/**
 * Calls the frame callback registered with sys_on_frame() once per animation frame.
 * Stops when the program clears it, calls exit(), or traps. Returns { stop, done }.
 */
export function startFrameLoop(instance, host, options = {}) {
    const ex = instance.exports;
    const table = ex.__indirect_function_table;
    const now = () => (typeof performance !== "undefined" ? performance.now() : Date.now());
    const requestFrame = options.requestFrame
        || (typeof requestAnimationFrame === "function" ? requestAnimationFrame : (f) => setTimeout(() => f(now()), 16));
    const t0 = now();
    let stopped = false, finish;
    const done = new Promise((resolve) => { finish = resolve; });
    const end = (result) => { if (!stopped) { stopped = true; finish(result); } };
    const tick = () => {
        if (stopped) return;
        const idx = host.getFrameCallbackIndex();
        const fn = idx > 0 && table ? table.get(idx) : null;
        if (!fn) return end({ status: 0 });
        try {
            options.beforeFrame?.();
            fn(now() - t0);
            options.afterFrame?.();
        } catch (err) {
            if (err instanceof wasmicc_exit_signal) return end({ status: err.status });
            return end({ status: -1, error: err });
        }
        requestFrame(tick);
    };
    requestFrame(tick);
    return { stop: () => end({ status: 0, stopped: true }), done };
}

/**
 * Feeds keyboard and pointer events on an element (usually the canvas) to wasm_input.h; returns a detach function.
 * host only needs pushEvent(type, a, b), so it can forward events to a worker. options.size() gives the
 * canvas size in pixels when the element cannot (a canvas handed to a worker with transferControlToOffscreen).
 */
export function wasmiccAttachInput(element, host, options = {}) {
    const pos = (e) => {
        const r = element.getBoundingClientRect();
        const [w, h] = options.size ? options.size() : [element.width, element.height];
        const sx = w && r.width ? w / r.width : 1;
        const sy = h && r.height ? h / r.height : 1;
        return [Math.round((e.clientX - r.left) * sx), Math.round((e.clientY - r.top) * sy)];
    };
    const handlers = {
        keydown: (e) => { host.pushEvent(1, e.keyCode); if (e.keyCode === 32 || (e.keyCode >= 37 && e.keyCode <= 40)) e.preventDefault(); },
        keyup: (e) => host.pushEvent(2, e.keyCode),
        pointermove: (e) => { const [x, y] = pos(e); host.pushEvent(3, x, y); },
        pointerdown: (e) => { const [x, y] = pos(e); host.pushEvent(3, x, y); host.pushEvent(4, e.button); element.focus?.(); },
        pointerup: (e) => host.pushEvent(5, e.button),
    };
    for (const [name, fn] of Object.entries(handlers)) element.addEventListener(name, fn);
    return () => { for (const [name, fn] of Object.entries(handlers)) element.removeEventListener(name, fn); };
}

export function createJsMemoryHelpers(memory, allocFn = null, freeFn = null) {
    const dec = new TextDecoder();
    const enc = new TextEncoder();
    const valid = (ptr, len) => (
        memory instanceof WebAssembly.Memory &&
        Number.isInteger(ptr) && Number.isInteger(len) &&
        ptr >= 0 && len >= 0 &&
        ptr <= memory.buffer.byteLength &&
        len <= memory.buffer.byteLength - ptr
    );
    return {
        readUtf8(ptr, len) {
            const p = ptr >>> 0, l = len | 0;
            if (!valid(p, l)) return "";
            return dec.decode(new Uint8Array(memory.buffer, p, l));
        },
        readBytes(ptr, len) {
            const p = ptr >>> 0, l = len | 0;
            if (!valid(p, l)) return new Uint8Array(0);
            return new Uint8Array(memory.buffer.slice(p, p + l));
        },
        writeBytes(bytes) {
            if (typeof allocFn !== "function" || !(bytes instanceof Uint8Array)) {
                return { ptr: 0, len: 0 };
            }
            const ptr = allocFn(bytes.length > 0 ? bytes.length : 1) >>> 0;
            if (!valid(ptr, bytes.length)) return { ptr: 0, len: 0 };
            if (bytes.length > 0) {
                new Uint8Array(memory.buffer, ptr, bytes.length).set(bytes);
            }
            return { ptr, len: bytes.length };
        },
        writeUtf8(str) {
            return this.writeBytes(enc.encode(String(str ?? "")));
        },
        free(ptr) {
            if (typeof freeFn === "function" && ptr) freeFn(ptr);
        },
    };
}
