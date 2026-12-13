// Single-file JS host shim for wasmicc_webgpu (LIB-WGPU-01..07)
export function wasmiccCreateWebGpuHost(opts = {}) {
    const {
        canvas = null,
        resolveCanvas = null,
        getMemory = () => null,
        getTable = () => null,
        isDisplayClaimed = () => false,
        onClaimDisplay = () => {},
        mallocFn = null,
    } = opts;

    let nextH = 1;
    let nextFutureId = 1;
    const objs = new Map();
    const doneFutures = new Set();
    const pendingEvents = [];
    let tAdapter = 1, tDevice = 2, tMap = 3;

    const addObj = (kind, val) => {
        const h = nextH++;
        objs.set(h, { kind, val });
        return h;
    };
    const getObj = (h) => objs.get(h >>> 0)?.val || null;
    const memU8 = (p, n) => {
        const m = getMemory();
        if (!m || (p >>> 0) + n > m.buffer.byteLength) return null;
        return new Uint8Array(m.buffer, p >>> 0, n);
    };
    const memStr = (p, l) => {
        const b = memU8(p, l >>> 0);
        return b ? new TextDecoder().decode(b) : "";
    };

    const texFmt = (f) => {
        if (f === 0x16) return "rgba8unorm";
        if (f === 0x1b) return "bgra8unorm";
        if (f === 0x28) return "depth24plus";
        return "bgra8unorm";
    };
    const vtxFmt = (f) => {
        if (f === 0x1b) return "float32x2";
        if (f === 0x1c) return "float32x3";
        if (f === 0x1d) return "float32x4";
        if (f === 0x09) return "unorm8x4";
        return "float32x4";
    };
    const topoName = (t) => {
        if (t === 1) return "point-list";
        if (t === 2) return "line-list";
        if (t === 3) return "line-strip";
        if (t === 5) return "triangle-strip";
        return "triangle-list";
    };

    function processEvents() {
        const tbl = getTable();
        const batch = pendingEvents.splice(0, pendingEvents.length);
        for (const ev of batch) {
            doneFutures.add(ev.fid);
            if (tbl) {
                const tramp = tbl.get(ev.tramp);
                if (tramp) tramp(...ev.args);
            }
        }
    }

    const imports = {
        wgpu_next_event: (kp, cp, sp, hp, u1p, u2p) => {
            if (pendingEvents.length === 0) return 0;
            const ev = pendingEvents.shift();
            doneFutures.add(ev.fid);
            const m = getMemory();
            if (!m) return 0;
            const kind = ev.tramp === 1 ? 1 : ev.tramp === 2 ? 2 : 3;
            const dv = new DataView(m.buffer);
            dv.setUint32(kp >>> 0, kind, true);
            dv.setUint32(cp >>> 0, ev.args[0] >>> 0, true);
            dv.setUint32(sp >>> 0, ev.args[1] >>> 0, true);
            if (kind === 3) {
                dv.setUint32(hp >>> 0, 0, true);
                dv.setUint32(u1p >>> 0, ev.args[2] >>> 0, true);
                dv.setUint32(u2p >>> 0, ev.args[3] >>> 0, true);
            } else {
                dv.setUint32(hp >>> 0, ev.args[2] >>> 0, true);
                dv.setUint32(u1p >>> 0, ev.args[3] >>> 0, true);
                dv.setUint32(u2p >>> 0, ev.args[4] >>> 0, true);
            }
            return 1;
        },
        wgpu_create_instance: () => addObj("instance", { created: true }),
        wgpu_process_events: () => {},
        wgpu_future_done: (id) => (doneFutures.has(id >>> 0) ? 1 : 0),

        wgpu_request_adapter: (_inst, pwr, cb, u1, u2) => {
            const fid = nextFutureId++;
            const nav = globalThis.navigator;
            if (!nav || !nav.gpu) {
                pendingEvents.push({
                    fid,
                    tramp: tAdapter,
                    args: [cb >>> 0, 3 /* Unavailable */, 0, u1 >>> 0, u2 >>> 0],
                });
                return fid;
            }
            const powerPreference = pwr === 1 ? "low-power" : pwr === 2 ? "high-performance" : undefined;
            nav.gpu.requestAdapter(powerPreference ? { powerPreference } : undefined)
                .then((ad) => {
                    const ah = ad ? addObj("adapter", ad) : 0;
                    const st = ad ? 1 /* Success */ : 3 /* Unavailable */;
                    pendingEvents.push({ fid, tramp: tAdapter, args: [cb >>> 0, st, ah, u1 >>> 0, u2 >>> 0] });
                })
                .catch(() => {
                    pendingEvents.push({ fid, tramp: tAdapter, args: [cb >>> 0, 3 /* Unavailable */, 0, u1 >>> 0, u2 >>> 0] });
                });
            return fid;
        },

        wgpu_create_surface: (_inst, selP, selLen) => {
            if (isDisplayClaimed()) {
                return 0;
            }
            let cv = canvas;
            if (selP && selLen && resolveCanvas) {
                cv = resolveCanvas(memStr(selP, selLen)) || canvas;
            } else if (selP && selLen && typeof document !== "undefined") {
                cv = document.querySelector(memStr(selP, selLen)) || canvas;
            }
            if (!cv) return 0;
            const ctx = cv.getContext("webgpu");
            if (!ctx) return 0;
            onClaimDisplay("webgpu");
            return addObj("surface", { canvas: cv, ctx });
        },

        wgpu_request_device: (adH, cb, u1, u2) => {
            const fid = nextFutureId++;
            const ad = getObj(adH);
            if (!ad) {
                pendingEvents.push({ fid, tramp: tDevice, args: [cb >>> 0, 4 /* Error */, 0, u1 >>> 0, u2 >>> 0] });
                return fid;
            }
            ad.requestDevice()
                .then((dev) => {
                    const dh = dev ? addObj("device", dev) : 0;
                    pendingEvents.push({ fid, tramp: tDevice, args: [cb >>> 0, dev ? 1 : 4, dh, u1 >>> 0, u2 >>> 0] });
                })
                .catch(() => {
                    pendingEvents.push({ fid, tramp: tDevice, args: [cb >>> 0, 4, 0, u1 >>> 0, u2 >>> 0] });
                });
            return fid;
        },

        wgpu_get_queue: (devH) => {
            const dev = getObj(devH);
            return dev ? addObj("queue", dev.queue) : 0;
        },

        wgpu_create_buffer: (devH, usage, size, mapped) => {
            const dev = getObj(devH);
            if (!dev) return 0;
            const buf = dev.createBuffer({ size: size >>> 0, usage: usage >>> 0, mappedAtCreation: !!mapped });
            return addObj("buffer", { buf, size: size >>> 0, mappedPtr: 0 });
        },

        wgpu_create_shader: (devH, codeP, codeLen) => {
            const dev = getObj(devH);
            if (!dev) return 0;
            return addObj("shader", dev.createShaderModule({ code: memStr(codeP, codeLen) }));
        },

        wgpu_create_rpipe: (devH, vsH, veP, veL, fsH, feP, feL, stride, attrsP, attrCnt, fmt, topo, hasBlend) => {
            const dev = getObj(devH);
            const vs = getObj(vsH);
            const fs = getObj(fsH);
            if (!dev || !vs) return 0;
            const attributes = [];
            if (attrCnt > 0 && attrsP) {
                const ab = memU8(attrsP, attrCnt * 12);
                if (ab) {
                    const dv = new DataView(ab.buffer, ab.byteOffset, ab.byteLength);
                    for (let i = 0; i < attrCnt; ++i) {
                        attributes.push({
                            shaderLocation: dv.getUint32(i * 12, true),
                            offset: dv.getUint32(i * 12 + 4, true),
                            format: vtxFmt(dv.getUint32(i * 12 + 8, true)),
                        });
                    }
                }
            }
            const desc = {
                layout: "auto",
                vertex: {
                    module: vs,
                    entryPoint: veP && veL ? memStr(veP, veL) : "vs_main",
                    buffers: stride ? [{ arrayStride: stride >>> 0, attributes }] : [],
                },
                primitive: { topology: topoName(topo) },
            };
            if (fs) {
                desc.fragment = {
                    module: fs,
                    entryPoint: feP && feL ? memStr(feP, feL) : "fs_main",
                    targets: [{
                        format: texFmt(fmt),
                        blend: hasBlend ? {
                            color: { srcFactor: "src-alpha", dstFactor: "one-minus-src-alpha" },
                            alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha" },
                        } : undefined,
                    }],
                };
            }
            return addObj("rpipe", dev.createRenderPipeline(desc));
        },

        wgpu_create_cpipe: (devH, csH, epP, epL) => {
            const dev = getObj(devH);
            const cs = getObj(csH);
            if (!dev || !cs) return 0;
            return addObj("cpipe", dev.createComputePipeline({
                layout: "auto",
                compute: { module: cs, entryPoint: epP && epL ? memStr(epP, epL) : "main" },
            }));
        },

        wgpu_get_bgl: (pipeH, idx) => {
            const p = getObj(pipeH);
            return p ? addObj("bgl", p.getBindGroupLayout(idx >>> 0)) : 0;
        },

        wgpu_create_bg: (devH, bglH, entP, cnt) => {
            const dev = getObj(devH);
            const bgl = getObj(bglH);
            if (!dev || !bgl) return 0;
            const entries = [];
            const ab = memU8(entP, cnt * 16);
            if (ab) {
                const dv = new DataView(ab.buffer, ab.byteOffset, ab.byteLength);
                for (let i = 0; i < cnt; ++i) {
                    const binding = dv.getUint32(i * 16, true);
                    const bufObj = getObj(dv.getUint32(i * 16 + 4, true));
                    const offset = dv.getUint32(i * 16 + 8, true);
                    const sz = dv.getUint32(i * 16 + 12, true);
                    if (bufObj) {
                        const resource = sz === 0xffffffff ? { buffer: bufObj.buf, offset } : { buffer: bufObj.buf, offset, size: sz };
                        entries.push({ binding, resource });
                    }
                }
            }
            return addObj("bg", dev.createBindGroup({ layout: bgl, entries }));
        },

        wgpu_create_enc: (devH) => {
            const dev = getObj(devH);
            return dev ? addObj("enc", dev.createCommandEncoder()) : 0;
        },

        wgpu_write_buf: (qH, bufH, off, dataP, sz) => {
            const q = getObj(qH);
            const b = getObj(bufH);
            const d = memU8(dataP, sz >>> 0);
            if (q && b && d) q.writeBuffer(b.buf, off >>> 0, d.slice());
        },

        wgpu_submit: (qH, cmdsP, cnt) => {
            const q = getObj(qH);
            const ab = memU8(cmdsP, cnt * 4);
            if (!q || !ab) return;
            const dv = new DataView(ab.buffer, ab.byteOffset, ab.byteLength);
            const list = [];
            for (let i = 0; i < cnt; ++i) {
                const c = getObj(dv.getUint32(i * 4, true));
                if (c) list.push(c);
            }
            q.submit(list);
        },

        wgpu_surf_cfg: (surfH, devH, fmt, _w, _h) => {
            const s = getObj(surfH);
            const d = getObj(devH);
            if (!s || !d) return;
            s.ctx.configure({ device: d, format: texFmt(fmt), alphaMode: "premultiplied" });
        },

        wgpu_surf_tex: (surfH, outStP) => {
            const s = getObj(surfH);
            if (!s) return 0;
            const tex = s.ctx.getCurrentTexture();
            const st = memU8(outStP, 4);
            if (st) new DataView(st.buffer, st.byteOffset, 4).setUint32(0, tex ? 1 : 7, true);
            return tex ? addObj("tex", tex) : 0;
        },

        wgpu_surf_present: () => 1 /* Success */,

        wgpu_tex_view: (texH) => {
            const t = getObj(texH);
            return t ? addObj("view", t.createView()) : 0;
        },

        wgpu_begin_rp: (encH, viewH, loadOp, storeOp, r, g, b, a) => {
            const enc = getObj(encH);
            const view = getObj(viewH);
            if (!enc || !view) return 0;
            const rp = enc.beginRenderPass({
                colorAttachments: [{
                    view,
                    loadOp: loadOp === 1 ? "load" : "clear",
                    storeOp: storeOp === 2 ? "discard" : "store",
                    clearValue: { r, g, b, a },
                }],
            });
            return addObj("rp", rp);
        },

        wgpu_begin_cp: (encH) => {
            const enc = getObj(encH);
            return enc ? addObj("cp", enc.beginComputePass()) : 0;
        },

        wgpu_copy_b2b: (encH, srcH, soff, dstH, doff, sz) => {
            const enc = getObj(encH), src = getObj(srcH), dst = getObj(dstH);
            if (enc && src && dst) enc.copyBufferToBuffer(src.buf, soff >>> 0, dst.buf, doff >>> 0, sz >>> 0);
        },

        wgpu_enc_finish: (encH) => {
            const enc = getObj(encH);
            return enc ? addObj("cmd", enc.finish()) : 0;
        },

        wgpu_rp_pipe: (rpH, pH) => { const rp = getObj(rpH), p = getObj(pH); if (rp && p) rp.setPipeline(p); },
        wgpu_rp_vb: (rpH, sl, bH, off, sz) => {
            const rp = getObj(rpH), b = getObj(bH);
            if (rp && b) rp.setVertexBuffer(sl >>> 0, b.buf, off >>> 0, sz === 0xffffffff ? undefined : sz >>> 0);
        },
        wgpu_rp_ib: (rpH, bH, fmt, off, sz) => {
            const rp = getObj(rpH), b = getObj(bH);
            if (rp && b) rp.setIndexBuffer(b.buf, fmt === 1 ? "uint16" : "uint32", off >>> 0, sz === 0xffffffff ? undefined : sz >>> 0);
        },
        wgpu_rp_bg: (rpH, idx, bgH) => { const rp = getObj(rpH), bg = getObj(bgH); if (rp && bg) rp.setBindGroup(idx >>> 0, bg); },
        wgpu_rp_draw: (rpH, vc, ic, fv, fi) => { const rp = getObj(rpH); if (rp) rp.draw(vc >>> 0, ic >>> 0, fv >>> 0, fi >>> 0); },
        wgpu_rp_draw_idx: (rpH, ic, inc, fi, bv, finst) => { const rp = getObj(rpH); if (rp) rp.drawIndexed(ic >>> 0, inc >>> 0, fi >>> 0, bv | 0, finst >>> 0); },
        wgpu_rp_end: (rpH) => { const rp = getObj(rpH); if (rp) rp.end(); },

        wgpu_cp_pipe: (cpH, pH) => { const cp = getObj(cpH), p = getObj(pH); if (cp && p) cp.setPipeline(p); },
        wgpu_cp_bg: (cpH, idx, bgH) => { const cp = getObj(cpH), bg = getObj(bgH); if (cp && bg) cp.setBindGroup(idx >>> 0, bg); },
        wgpu_cp_disp: (cpH, x, y, z) => { const cp = getObj(cpH); if (cp) cp.dispatchWorkgroups(x >>> 0, y >>> 0, z >>> 0); },
        wgpu_cp_end: (cpH) => { const cp = getObj(cpH); if (cp) cp.end(); },

        wgpu_buf_map: (bH, mode, off, sz, cb, u1, u2) => {
            const fid = nextFutureId++;
            const b = getObj(bH);
            if (!b) {
                pendingEvents.push({ fid, tramp: tMap, args: [cb >>> 0, 4, u1 >>> 0, u2 >>> 0] });
                return fid;
            }
            const msz = sz === 0xffffffff ? b.size - (off >>> 0) : (sz >>> 0);
            b.buf.mapAsync(mode >>> 0, off >>> 0, msz)
                .then(() => {
                    b.mappedData = new Uint8Array(b.buf.getMappedRange(off >>> 0, msz)).slice();
                    pendingEvents.push({ fid, tramp: tMap, args: [cb >>> 0, 1, u1 >>> 0, u2 >>> 0] });
                })
                .catch(() => {
                    pendingEvents.push({ fid, tramp: tMap, args: [cb >>> 0, 4, u1 >>> 0, u2 >>> 0] });
                });
            return fid;
        },

        wgpu_buf_mapped: (bH, off, sz) => {
            const b = getObj(bH);
            if (!b || !b.mappedData) return 0;
            const len = sz === 0xffffffff ? b.mappedData.byteLength - (off >>> 0) : (sz >>> 0);
            if (!b.mappedPtr && mallocFn) {
                b.mappedPtr = mallocFn(b.mappedData.byteLength) >>> 0;
            }
            if (!b.mappedPtr) return 0;
            const dst = memU8(b.mappedPtr, len);
            if (dst) dst.set(b.mappedData.subarray(off >>> 0, (off >>> 0) + len));
            return b.mappedPtr;
        },

        wgpu_buf_unmap: (bH) => {
            const b = getObj(bH);
            if (b) {
                b.buf.unmap();
                b.mappedData = null;
            }
        },

        wgpu_release: (h) => {
            const o = objs.get(h >>> 0);
            if (o && o.kind === "buffer" && o.val?.buf?.destroy) o.val.buf.destroy();
            objs.delete(h >>> 0);
        },
    };

    return { imports, processEvents };
}
