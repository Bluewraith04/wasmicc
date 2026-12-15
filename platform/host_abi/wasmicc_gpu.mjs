const WB = "@group(0)@binding(",
    WH = `${WB}0)var<uniform>u:U;${WB}1)var s:sampler;${WB}2)var t:texture_2d<f32>;`;
const W2D = `struct U{sz:vec2f,ut:f32,p:f32}${WH}struct V{@location(0)p:vec2f,@location(1)uv:vec2f,@location(2)c:vec4f}struct O{@builtin(position)p:vec4f,@location(0)uv:vec2f,@location(1)c:vec4f}@vertex fn vs(v:V)->O{return O(vec4f(v.p.x*2./u.sz.x-1.,1.-v.p.y*2./u.sz.y,0.,1.),v.uv,v.c);}@fragment fn fs(o:O)->@location(0)vec4f{return select(o.c,textureSample(t,s,o.uv)*o.c,u.ut>.5);}`;
const W3D = `struct U{vp:mat4x4f,m:mat4x4f,ld:vec4f,lc:vec4f,ac:vec4f,ut:f32,a:f32,b:f32,c:f32}${WH}struct V{@location(0)p:vec3f,@location(1)n:vec3f,@location(2)uv:vec2f,@location(3)c:vec4f}struct O{@builtin(position)p:vec4f,@location(0)n:vec3f,@location(1)uv:vec2f,@location(2)c:vec4f}@vertex fn vs(v:V)->O{return O(u.vp*(u.m*vec4f(v.p,1.)),(u.m*vec4f(v.n,0.)).xyz,v.uv,v.c);}@fragment fn fs(o:O)->@location(0)vec4f{let l=u.ac.rgb+u.lc.rgb*max(dot(normalize(o.n),normalize(-u.ld.xyz)),0.);var b=o.c;if(u.ut>.5){b=b*textureSample(t,s,o.uv);}return vec4f(b.rgb*l,b.a);}`;
const G0 = "#version 300 es\n",
    GP = G0 + "precision mediump float;";
const GV2 =
    G0 +
    `layout(location=0)in vec2 p;layout(location=1)in vec2 u;layout(location=2)in vec4 c;uniform vec2 s;uniform float fy;out vec2 vu;out vec4 vc;void main(){gl_Position=vec4(p.x*2./s.x-1.,(1.-p.y*2./s.y)*fy,0.,1.);vu=u;vc=c;}`;
const GF2 =
    GP +
    `uniform float ut;uniform sampler2D tx;in vec2 vu;in vec4 vc;out vec4 oc;void main(){oc=ut>.5?texture(tx,vu)*vc:vc;}`;
const GV3 =
    G0 +
    `layout(location=0)in vec3 p;layout(location=1)in vec3 n;layout(location=2)in vec2 u;layout(location=3)in vec4 c;uniform mat4 vp,m;uniform float fy;out vec3 vn;out vec2 vu;out vec4 vc;void main(){vec4 q=vp*(m*vec4(p,1.));q.z=q.z*2.-q.w;q.y*=fy;gl_Position=q;vn=(m*vec4(n,0.)).xyz;vu=u;vc=c;}`;
const GF3 =
    GP +
    `uniform vec3 ld,lc,ac;uniform float ut;uniform sampler2D tx;in vec3 vn;in vec2 vu;in vec4 vc;out vec4 oc;void main(){float d=max(dot(normalize(vn),normalize(-ld)),0.);vec4 b=ut>.5?vc*texture(tx,vu):vc;oc=vec4(b.rgb*(ac+lc*d),b.a);}`;
const U8 = Uint8Array,
    F32 = Float32Array,
    T = true,
    F = false,
    W2 = "rgba8unorm",
    D2 = "depth24plus",
    OM = "one-minus-src-alpha",
    f3x = (n) => "float32x" + n,
    ID4 = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1],
    rgba = (c) => [
        ((c >>> 24) & 255) / 255,
        ((c >>> 16) & 255) / 255,
        ((c >>> 8) & 255) / 255,
        (c & 255) / 255,
    ];
const BL = {
    color: { srcFactor: "src-alpha", dstFactor: OM },
    alpha: { srcFactor: "one", dstFactor: OM },
};
export function wasmiccCreateGpuHost(o = {}) {
    const {
        canvas: cv = null,
        getMemory = () => null,
        getTable = () => null,
        preferredBackend = "auto",
        onStderr = () => {},
        isInFrame = () => T,
        is2dGfxActive = () => F,
    } = o;
    let be = 0,
        dev = null,
        q = null,
        cg = null,
        g = null,
        fmt = "bgra8unorm",
        lost = F,
        lCb = 0,
        dbg = F,
        le = "",
        T2,
        FB,
        AB,
        EB,
        UB,
        FL,
        RG,
        CA,
        SD;
    let nH = 1,
        objs = new Map(),
        bBuf = new Map(),
        bTex = new Map(),
        inP = F,
        pTgt = 0,
        enc = null,
        rp = null;
    let vpM = new F32(ID4),
        lD = [0, 0, -1],
        lC = [1, 1, 1],
        aC = [0.2, 0.2, 0.2],
        nRb = 1,
        rbs = new Map(),
        doneQ = [],
        g2 = null,
        g3 = null,
        vao = null,
        vbo = null,
        ibo = null,
        gDT = null,
        fbo = null,
        w2 = null,
        w3 = null,
        wDep = null,
        wDT = null,
        wSmp = null;
    const err = (m, r = -1) => {
        le = String(m);
        if (dbg) onStderr(`wasm_gpu error: ${le}\n`);
        return r;
    };
    const wO = (r = -1) =>
            be === 1 ? 1 : (err("custom shaders need WebGPU", r), 0),
        cO = (r = -1) =>
            be === 1
                ? 1
                : (err("compute is unavailable on this backend", r), 0);
    const getO = (h, k) =>
        lost
            ? err("device is lost", null)
            : !h
              ? err("handle 0", null)
              : objs.get(h >>> 0)?.k === k
                ? objs.get(h >>> 0)
                : err(`bad ${k} ${h}`, null);
    const addO = (v) => {
            const h = nH++;
            objs.set(h, v);
            return h;
        },
        dRes = (x) => {
            if (x.gpu?.destroy) x.gpu.destroy();
            else if (x.gl)
                x.k === "buf" ? g.deleteBuffer(x.gl) : g.deleteTexture(x.gl);
        };
    const delO = (h, k) => {
        const x = getO(h, k);
        return x ? (dRes(x), objs.delete(h >>> 0), 0) : -1;
    };
    const chk = () =>
        lost
            ? err("device is lost", F)
            : !be
              ? err("no backend", F)
              : is2dGfxActive()
                ? err("wasm_gfx active", F)
                : pTgt === 0 && !isInFrame()
                  ? err("outside frame", F)
                  : T;
    const mem = (p, n) => {
        const m = getMemory();
        return !m || (p >>> 0) + n > m.buffer.byteLength
            ? null
            : new U8(m.buffer, p >>> 0, n);
    };
    const mF32 = (p) => {
            const b = mem(p, 64);
            return b ? new F32(b.slice().buffer) : null;
        },
        cbRun = (f, ...a) => {
            if (f)
                try {
                    getTable()?.get(f)?.(...a);
                } catch {}
        };
    const DC = (k, a) => dev["create" + k](a),
        wCB = (s, u) => DC("Buffer", { size: s, usage: u }),
        wCT = (sz, f, u) => DC("Texture", { size: sz, format: f, usage: u }),
        wSM = (s) => DC("ShaderModule", { code: s }),
        wCE = () => DC("CommandEncoder"),
        wSub = (ce) => q.submit([ce.finish()]);
    const wB = (u, d) => {
        const b = wCB(Math.max(4, d.byteLength), u | 8);
        q.writeBuffer(b, 0, d);
        return b;
    };
    const wQT = (t, d, bpr, sz, or) =>
        q.writeTexture(
            or ? { texture: t, origin: or } : { texture: t },
            d,
            { bytesPerRow: bpr },
            sz,
        );
    const wBg = (l, e) => DC("BindGroup", { layout: l, entries: e }),
        wBg0 = (l, u, t) =>
            wBg(l, [
                { binding: 0, resource: { buffer: u } },
                { binding: 1, resource: wSmp },
                { binding: 2, resource: (t || wDT).createView() },
            ]);
    const wAt = (l, o, f) => ({ shaderLocation: l, offset: o, format: f }),
        dec = (b) => new TextDecoder().decode(b);
    const gB = (t, b) => g.bindBuffer(t, b),
        gBD = (t, b, d, u) => {
            gB(t, b);
            g.bufferData(t, d, u);
        },
        gT = (t) => g.bindTexture(T2, t),
        gFB = (f) => g.bindFramebuffer(FB, f),
        uL = (p, n) => g.getUniformLocation(p, n),
        gU = (p, m, n, ...v) => g["uniform" + m](uL(p, n), ...v);
    const glA = (sp, st) => {
        for (const [i, sz, tp, nm, of] of sp) {
            g.enableVertexAttribArray(i);
            g.vertexAttribPointer(i, sz, tp, nm, st, of);
        }
    };
    const gDraw = (p, tO) => {
        g.useProgram(p);
        gU(p, "1f", "ut", tO ? 1 : 0);
        gU(p, "1f", "fy", pTgt ? -1 : 1);
        g.activeTexture(g.TEXTURE0);
        gT(tO ? tO.gl : gDT);
        g.bindVertexArray(vao);
    };
    const mkGl = (vs, fs) => {
        const c = (t, s) => {
            const x = g.createShader(t);
            g.shaderSource(x, s);
            g.compileShader(x);
            return x;
        };
        const p = g.createProgram();
        g.attachShader(p, c(g.VERTEX_SHADER, vs));
        g.attachShader(p, c(g.FRAGMENT_SHADER, fs));
        g.linkProgram(p);
        return p;
    };
    const wRP = (lay, vs, fs, bufs, tf, bl, pr, dep) =>
        DC("RenderPipeline", {
            layout: lay,
            vertex: { module: vs, entryPoint: "vs", buffers: bufs },
            fragment: {
                module: fs,
                entryPoint: "fs",
                targets: [{ format: tf, blend: bl }],
            },
            primitive: { topology: pr || "triangle-list" },
            depthStencil: dep,
        });
    const mkWP = (src, tf, bufs, blend, dep) => {
        const sm = wSM(src),
            bgl = DC("BindGroupLayout", {
                entries: [
                    { binding: 0, visibility: 3, buffer: { type: "uniform" } },
                    { binding: 1, visibility: 2, sampler: {} },
                    { binding: 2, visibility: 2, texture: {} },
                ],
            });
        return {
            bgl,
            tf,
            pipe: wRP(
                DC("PipelineLayout", { bindGroupLayouts: [bgl] }),
                sm,
                sm,
                bufs,
                tf,
                blend,
                0,
                dep,
            ),
        };
    };
    const q2d = (t, a, b, c, d, col) => {
        const k = rgba(col);
        return d2d(
            new F32([
                ...a,
                ...k,
                ...b,
                ...k,
                ...c,
                ...k,
                ...a,
                ...k,
                ...c,
                ...k,
                ...d,
                ...k,
            ]),
            t,
        );
    };
    const r2d = (t, x, y, w, h, u0, v0, u1, v1, c) =>
        q2d(
            t,
            [x, y, u0, v0],
            [x + w, y, u1, v0],
            [x + w, y + h, u1, v1],
            [x, y + h, u0, v1],
            c,
        );
    const rbNew = () => {
        const id = nRb++;
        rbs.set(id, { status: 0 });
        return id;
    };
    const rbSub = (id, dst, cb, sz, copyFn, extFn) => {
        const st = wCB(sz, 9),
            ce = wCE();
        copyFn(ce, st);
        wSub(ce);
        st.mapAsync(1).then(() => {
            doneQ.push({
                id,
                dst,
                cb: cb >>> 0,
                data: extFn(new U8(st.getMappedRange())),
            });
            st.unmap();
            st.destroy();
        });
        return id;
    };
    const setBg = (ps, gp, sk) => {
        const e = [];
        for (const [sl, b] of bBuf.entries()) {
            if (sk && b.o.u & 1) ps.setVertexBuffer(sl, b.o.gpu, b.off);
            else
                e.push({
                    binding: sl,
                    resource: { buffer: b.o.gpu, offset: b.off },
                });
        }
        if (e.length) ps.setBindGroup(0, wBg(gp.getBindGroupLayout(0), e));
    };
    async function init() {
        objs.clear();
        bBuf.clear();
        bTex.clear();
        rbs.clear();
        doneQ = [];
        lost = F;
        inP = F;
        le = "";
        be = 0;
        if (!cv) return 0;
        const nav = globalThis.navigator;
        if (preferredBackend !== "webgl2" && nav?.gpu) {
            try {
                const ad = await nav.gpu.requestAdapter();
                if (ad) {
                    dev = await ad.requestDevice();
                    q = dev.queue;
                    cg = cv.getContext("webgpu");
                    if (dev && cg) {
                        fmt = nav.gpu.getPreferredCanvasFormat
                            ? nav.gpu.getPreferredCanvasFormat()
                            : "bgra8unorm";
                        cg.configure({
                            device: dev,
                            format: fmt,
                            alphaMode: "premultiplied",
                        });
                        dev.lost.then(() => {
                            lost = T;
                            objs.clear();
                            cbRun(lCb);
                        });
                        wSmp = DC("Sampler", {
                            magFilter: "nearest",
                            minFilter: "nearest",
                        });
                        wDT = wCT([1, 1], W2, 6);
                        wQT(wDT, new U8([255, 255, 255, 255]), 4, [1, 1]);
                        return (be = 1);
                    }
                }
            } catch {}
        }
        if (preferredBackend !== "webgpu") {
            g = cv.getContext("webgl2", {
                preserveDrawingBuffer: T,
                alpha: T,
                depth: T,
            });
            if (g) {
                [T2, FB, AB, EB, UB, FL, RG, CA, SD] = [
                    3553, 36160, 34962, 34963, 5121, 5126, 6408, 36064, 35040,
                ];
                g2 = mkGl(GV2, GF2);
                g3 = mkGl(GV3, GF3);
                vao = g.createVertexArray();
                vbo = g.createBuffer();
                ibo = g.createBuffer();
                fbo = g.createFramebuffer();
                gDT = g.createTexture();
                gT(gDT);
                g.texImage2D(
                    T2,
                    0,
                    g.RGBA8,
                    1,
                    1,
                    0,
                    RG,
                    UB,
                    new U8([255, 255, 255, 255]),
                );
                g.pixelStorei(g.UNPACK_ALIGNMENT, 1);
                g.depthRange(0, 1);
                be = 2;
            }
        }
        return be;
    }
    function d2d(vf, th) {
        if (!inP || !chk()) return -1;
        const tO = th ? getO(th, "tex") : null;
        if (th && !tO) return -1;
        const w = pTgt ? getO(pTgt, "tex").w : cv.width,
            h = pTgt ? getO(pTgt, "tex").h : cv.height;
        if (be === 1) {
            const tf = pTgt ? W2 : fmt;
            if (!w2 || w2.tf !== tf)
                w2 = mkWP(
                    W2D,
                    tf,
                    [
                        {
                            arrayStride: 32,
                            attributes: [
                                wAt(0, 0, f3x(2)),
                                wAt(1, 8, f3x(2)),
                                wAt(2, 16, f3x(4)),
                            ],
                        },
                    ],
                    BL,
                );
            rp.setPipeline(w2.pipe);
            rp.setBindGroup(
                0,
                wBg0(w2.bgl, wB(64, new F32([w, h, tO ? 1 : 0, 0])), tO?.gpu),
            );
            rp.setVertexBuffer(0, wB(32, vf));
            rp.draw(vf.length / 8);
            return 0;
        }
        gDraw(g2, tO);
        g.disable(g.DEPTH_TEST);
        g.enable(g.BLEND);
        g.blendFunc(g.SRC_ALPHA, g.ONE_MINUS_SRC_ALPHA);
        gU(g2, "2f", "s", w, h);
        gBD(AB, vbo, vf, SD);
        glA(
            [
                [0, 2, FL, F, 0],
                [1, 2, FL, F, 8],
                [2, 4, FL, F, 16],
            ],
            32,
        );
        g.drawArrays(g.TRIANGLES, 0, vf.length / 8);
        return 0;
    }
    function beginFrame() {
        const dq = doneQ;
        doneQ = [];
        for (const it of dq) {
            const d = mem(it.dst, it.data.byteLength);
            if (d) d.set(it.data);
            const rb = rbs.get(it.id);
            if (rb) rb.status = d ? 1 : -1;
            cbRun(it.cb, it.id, d ? 1 : -1);
        }
    }
    function releaseAll() {
        for (const x of objs.values()) dRes(x);
        objs.clear();
        bBuf.clear();
        bTex.clear();
    }
    const imports = {
        gpu_backend: () => be,
        gpu_has_compute: () => (be === 1 ? 1 : 0),
        gpu_is_lost: () => (lost ? 1 : 0),
        gpu_reinit: () => (releaseAll(), (lost = F), be),
        gpu_set_lost_cb: (cb) => ((lCb = cb >>> 0), 0),
        gpu_last_error: (p, c) => {
            const b = mem(p, c);
            if (!b || !c) return 0;
            const e = new TextEncoder().encode(le),
                n = Math.min(e.length, c - 1);
            b.set(e.subarray(0, n));
            b[n] = 0;
            return n;
        },
        gpu_set_debug: (e) => ((dbg = !!e), 0),
        gpu_release_all: releaseAll,
        gpu_begin_pass: (t, c, cd) => {
            pTgt = t >>> 0;
            if (!chk()) return -1;
            const tO = pTgt ? getO(pTgt, "tex") : null;
            if (pTgt && !tO) return -1;
            const [r, gr, b, a] = rgba(c),
                w = tO ? tO.w : cv.width,
                h = tO ? tO.h : cv.height;
            if (be === 1) {
                if (!wDep || wDep.width !== w || wDep.height !== h) {
                    if (wDep) wDep.destroy();
                    wDep = wCT([w, h], D2, 16);
                }
                enc = wCE();
                const ds = {
                    colorAttachments: [
                        {
                            view: (tO
                                ? tO.gpu
                                : cg.getCurrentTexture()
                            ).createView(),
                            loadOp: "clear",
                            storeOp: "store",
                            clearValue: { r, g: gr, b, a },
                        },
                    ],
                };
                if (cd)
                    ds.depthStencilAttachment = {
                        view: wDep.createView(),
                        depthClearValue: 1,
                        depthLoadOp: "clear",
                        depthStoreOp: "store",
                    };
                rp = enc.beginRenderPass(ds);
            } else {
                gFB(tO ? fbo : null);
                if (tO) g.framebufferTexture2D(FB, CA, T2, tO.gl, 0);
                g.viewport(0, 0, w, h);
                g.clearColor(r, gr, b, a);
                g.clear(g.COLOR_BUFFER_BIT | (cd ? g.DEPTH_BUFFER_BIT : 0));
            }
            return ((inP = T), 0);
        },
        gpu_end_pass: () => {
            if (!inP) return err("not in pass");
            if (be === 1) {
                rp.end();
                wSub(enc);
                rp = null;
                enc = null;
            } else {
                g.flush();
                gFB(null);
            }
            return ((inP = F), (pTgt = 0), 0);
        },
        gpu_viewport: (x, y, w, h) => (
            be === 1 && rp
                ? rp.setViewport(x, y, w, h, 0, 1)
                : be === 2 && g.viewport(x, y, w, h),
            0
        ),
        gpu_2d_tri: (x0, y0, x1, y1, x2, y2, c) => {
            const k = rgba(c);
            return d2d(
                new F32([
                    x0,
                    y0,
                    0,
                    0,
                    ...k,
                    x1,
                    y1,
                    0,
                    0,
                    ...k,
                    x2,
                    y2,
                    0,
                    0,
                    ...k,
                ]),
                0,
            );
        },
        gpu_2d_rect: (x, y, w, h, c) => r2d(0, x, y, w, h, 0, 0, 1, 1, c),
        gpu_2d_line: (x0, y0, x1, y1, lw, c) => {
            const dx = x1 - x0,
                dy = y1 - y0,
                l = Math.hypot(dx, dy) || 1,
                nx = (-dy / l) * lw * 0.5,
                ny = (dx / l) * lw * 0.5;
            return q2d(
                0,
                [x0 - nx, y0 - ny, 0, 0],
                [x0 + nx, y0 + ny, 0, 0],
                [x1 + nx, y1 + ny, 0, 0],
                [x1 - nx, y1 - ny, 0, 0],
                c,
            );
        },
        gpu_2d_tex_rect: (t, x, y, w, h, u0, v0, u1, v1, c) =>
            r2d(t, x, y, w, h, u0, v0, u1, v1, c),
        gpu_3d_set_view_proj: (p) => {
            const m = mF32(p);
            return m ? ((vpM = m), 0) : err("bad matrix");
        },
        gpu_3d_set_light: (dx, dy, dz, dc, ac) => (
            (lD = [dx, dy, dz]),
            (lC = rgba(dc).slice(0, 3)),
            (aC = rgba(ac).slice(0, 3)),
            0
        ),
        gpu_3d_draw_mesh: (vp, vc, ip, ic, mp, th) => {
            if (!inP || !chk()) return -1;
            const vbB = mem(vp, vc * 36),
                ibB = mem(ip, ic * 4);
            if (!vbB || !ibB) return err("bad mesh");
            const mdl = mp ? mF32(mp) : new F32(ID4),
                tO = th ? getO(th, "tex") : null;
            if (th && !tO) return -1;
            if (be === 1) {
                const tf = pTgt ? W2 : fmt;
                if (!w3 || w3.tf !== tf)
                    w3 = mkWP(
                        W3D,
                        tf,
                        [
                            {
                                arrayStride: 36,
                                attributes: [
                                    wAt(0, 0, f3x(3)),
                                    wAt(1, 12, f3x(3)),
                                    wAt(2, 24, f3x(2)),
                                    wAt(3, 32, "unorm8x4"),
                                ],
                            },
                        ],
                        undefined,
                        {
                            format: D2,
                            depthWriteEnabled: T,
                            depthCompare: "less",
                        },
                    );
                const u = new F32(48);
                u.set(vpM, 0);
                u.set(mdl, 16);
                u.set([...lD, 0, ...lC, 1, ...aC, 1, tO ? 1 : 0, 0, 0, 0], 32);
                rp.setPipeline(w3.pipe);
                rp.setBindGroup(0, wBg0(w3.bgl, wB(64, u), tO?.gpu));
                rp.setVertexBuffer(0, wB(32, vbB));
                rp.setIndexBuffer(wB(16, ibB), "uint32");
                rp.drawIndexed(ic);
                return 0;
            }
            gDraw(g3, tO);
            g.enable(g.DEPTH_TEST);
            g.depthFunc(g.LESS);
            g.disable(g.BLEND);
            gU(g3, "Matrix4fv", "vp", F, vpM);
            gU(g3, "Matrix4fv", "m", F, mdl);
            gU(g3, "3fv", "ld", lD);
            gU(g3, "3fv", "lc", lC);
            gU(g3, "3fv", "ac", aC);
            gBD(AB, vbo, vbB, SD);
            gBD(EB, ibo, ibB, SD);
            glA(
                [
                    [0, 3, FL, F, 0],
                    [1, 3, FL, F, 12],
                    [2, 2, FL, F, 24],
                    [3, 4, UB, T, 32],
                ],
                36,
            );
            g.drawElements(g.TRIANGLES, ic, g.UNSIGNED_INT, 0);
            return 0;
        },
        gpu_buf_create: (u, sz, p) => {
            if (lost || !be || !sz) return err("bad buf", 0);
            const init = p ? mem(p, sz) : null;
            if (p && !init) return err("bad ptr", 0);
            if (be === 1) {
                const gu =
                        12 |
                        (u & 1 ? 32 : 0) |
                        (u & 2 ? 16 : 0) |
                        (u & 4 ? 64 : 0) |
                        (u & 8 ? 128 : 0),
                    gb = wCB(Math.max(4, sz), gu);
                if (init) q.writeBuffer(gb, 0, init);
                return addO({ k: "buf", gpu: gb, sz, u });
            }
            const gb = g.createBuffer(),
                tg = u & 2 ? EB : AB;
            gBD(tg, gb, init || sz, g.DYNAMIC_DRAW);
            return addO({ k: "buf", gl: gb, tg, sz, u });
        },
        gpu_buf_update: (h, off, sz, p) => {
            const o = getO(h, "buf");
            if (!o) return -1;
            const b = mem(p, sz);
            if (!b) return err("bad ptr");
            if (be === 1) q.writeBuffer(o.gpu, off, b);
            else {
                gB(o.tg, o.gl);
                g.bufferSubData(o.tg, off, b);
            }
            return 0;
        },
        gpu_buf_destroy: (h) => delO(h, "buf"),
        gpu_tex_create: (w, h, tf, p) => {
            if (lost || !be || !w || !h) return err("bad tex", 0);
            const bpp = tf === 2 ? 16 : 4,
                d = p ? mem(p, w * h * bpp) : null;
            if (be === 1) {
                const gt = wCT(
                    [w, h],
                    tf === 1 ? "r32float" : tf === 2 ? "rgba32float" : W2,
                    23,
                );
                if (d) wQT(gt, d, w * bpp, [w, h]);
                return addO({ k: "tex", gpu: gt, w, h, tf, bpp });
            }
            const gt = g.createTexture();
            gT(gt);
            for (const k of [10241, 10240]) g.texParameteri(T2, k, 9728);
            g.texImage2D(T2, 0, g.RGBA8, w, h, 0, RG, UB, d);
            return addO({ k: "tex", gl: gt, w, h, tf, bpp });
        },
        gpu_tex_update: (h, x, y, w, hh, p) => {
            const o = getO(h, "tex");
            if (!o) return -1;
            const d = mem(p, w * hh * o.bpp);
            if (!d) return err("bad ptr");
            if (be === 1) wQT(o.gpu, d, w * o.bpp, [w, hh], [x, y]);
            else {
                gT(o.gl);
                g.texSubImage2D(T2, 0, x, y, w, hh, RG, UB, d);
            }
            return 0;
        },
        gpu_tex_destroy: (h) => delO(h, "tex"),
        gpu_shader_create: (st, p, l) => {
            if (!wO(0)) return 0;
            const b = mem(p, l);
            if (!b) return err("bad ptr", 0);
            const sm = wSM(dec(b));
            sm.getCompilationInfo?.().then((inf) => {
                for (const m of inf.messages || [])
                    if (m.type === "error")
                        err(`WGSL line ${m.lineNum}: ${m.message}`, 0);
            });
            return addO({ k: "shader", gpu: sm, st });
        },
        gpu_shader_destroy: (h) => delO(h, "shader"),
        gpu_pipeline_create: (vh, fh, str, ap, ac, pr, bl) => {
            if (!wO(0)) return 0;
            const vs = getO(vh, "shader"),
                fs = getO(fh, "shader");
            if (!vs || !fs) return 0;
            const at = [];
            if (ac > 0 && ap) {
                const ab = mem(ap, ac * 12),
                    dv = new DataView(ab.buffer, ab.byteOffset, ab.byteLength),
                    g4 = (o) => dv.getUint32(o, T),
                    fm = [f3x(2), f3x(3), f3x(4), "unorm8x4"];
                for (let i = 0; i < ac; ++i)
                    at.push(
                        wAt(
                            g4(i * 12),
                            g4(i * 12 + 4),
                            fm[g4(i * 12 + 8)] || f3x(4),
                        ),
                    );
            }
            return addO({
                k: "pipe",
                gpu: wRP(
                    "auto",
                    vs.gpu,
                    fs.gpu,
                    str ? [{ arrayStride: str, attributes: at }] : [],
                    fmt,
                    bl === 1 ? BL : undefined,
                    pr === 1 ? "line-list" : "triangle-list",
                ),
            });
        },
        gpu_pipeline_destroy: (h) => delO(h, "pipe"),
        gpu_bind_buffer: (sl, h, off) => {
            const o = getO(h, "buf");
            return o ? (bBuf.set(sl, { o, off }), 0) : -1;
        },
        gpu_bind_texture: (sl, h, fl, wr) => {
            const o = getO(h, "tex");
            return o ? (bTex.set(sl, { o, fl, wr }), 0) : -1;
        },
        gpu_draw: (ph, vc, ic, ih) => {
            if (!wO() || !inP || !chk()) return -1;
            const p = getO(ph, "pipe");
            if (!p) return -1;
            rp.setPipeline(p.gpu);
            setBg(rp, p.gpu, 1);
            if (ic && ih) {
                const ib = getO(ih, "buf");
                if (!ib) return -1;
                rp.setIndexBuffer(ib.gpu, "uint32");
                rp.drawIndexed(ic);
            } else rp.draw(vc);
            return 0;
        },
        gpu_compute_create: (p, l) => {
            if (!cO(0)) return 0;
            const b = mem(p, l);
            return b
                ? addO({
                      k: "comp",
                      gpu: DC("ComputePipeline", {
                          layout: "auto",
                          compute: { module: wSM(dec(b)), entryPoint: "main" },
                      }),
                  })
                : err("bad ptr", 0);
        },
        gpu_compute_destroy: (h) => (cO() ? delO(h, "comp") : -1),
        gpu_compute_dispatch: (h, gx, gy, gz) => {
            if (!cO()) return -1;
            const c = getO(h, "comp");
            if (!c) return -1;
            const ce = wCE(),
                cp = ce.beginComputePass();
            cp.setPipeline(c.gpu);
            setBg(cp, c.gpu, 0);
            cp.dispatchWorkgroups(gx, gy, gz);
            cp.end();
            wSub(ce);
            return 0;
        },
        gpu_readback_buf: (h, off, sz, dst, cb) => {
            if (!wO(0)) return 0;
            const o = getO(h, "buf");
            return o
                ? rbSub(
                      rbNew(),
                      dst,
                      cb,
                      sz,
                      (ce, st) => ce.copyBufferToBuffer(o.gpu, off, st, 0, sz),
                      (raw) => raw.slice(),
                  )
                : 0;
        },
        gpu_readback_tex: (h, x, y, w, hh, dst, cb) => {
            const o = getO(h, "tex");
            if (!o) return 0;
            const id = rbNew();
            if (be === 2) {
                const px = new U8(w * hh * 4);
                gFB(fbo);
                g.framebufferTexture2D(FB, CA, T2, o.gl, 0);
                g.readPixels(x, y, w, hh, RG, UB, px);
                gFB(null);
                Promise.resolve().then(() =>
                    doneQ.push({ id, dst, cb, data: px }),
                );
                return id;
            }
            const bpr = Math.ceil((w * o.bpp) / 256) * 256;
            return rbSub(
                id,
                dst,
                cb,
                bpr * hh,
                (ce, st) =>
                    ce.copyTextureToBuffer(
                        { texture: o.gpu, origin: [x, y] },
                        { buffer: st, bytesPerRow: bpr },
                        [w, hh],
                    ),
                (raw) => {
                    const out = new U8(w * hh * o.bpp);
                    for (let r = 0; r < hh; ++r)
                        out.set(
                            raw.subarray(r * bpr, r * bpr + w * o.bpp),
                            r * w * o.bpp,
                        );
                    return out;
                },
            );
        },
        gpu_readback_poll: (id) =>
            rbs.has(id >>> 0)
                ? rbs.get(id >>> 0).status
                : err("bad readback", -1),
    };
    return {
        init,
        beginFrame,
        releaseAll,
        imports,
        getBackend: () => be,
        getLastError: () => le,
    };
}
