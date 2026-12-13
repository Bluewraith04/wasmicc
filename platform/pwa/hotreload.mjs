export class wasmicc_hotreload_session {
    constructor(options = {}) {
        this.stateSize = options.stateSize || 4096;
        this.stateBuffer = new Uint8Array(this.stateSize);
        this.recording = [];
        this.frame = 0;
        this.lastCompileMs = 0;
        this.instance = null;
        this.stateBaseAddr = 0;
    }

    attachInstance(instance, stateBaseAddr = 0) {
        this.instance = instance;
        this.stateBaseAddr = stateBaseAddr >>> 0;
        if (this.instance?.exports?.memory && this.stateBaseAddr > 0) {
            const mem = new Uint8Array(this.instance.exports.memory.buffer);
            const len = Math.min(this.stateSize, mem.length - this.stateBaseAddr);
            if (len > 0) mem.set(this.stateBuffer.subarray(0, len), this.stateBaseAddr);
        }
    }

    captureState() {
        if (this.instance?.exports?.memory && this.stateBaseAddr > 0) {
            const mem = new Uint8Array(this.instance.exports.memory.buffer);
            const len = Math.min(this.stateSize, mem.length - this.stateBaseAddr);
            if (len > 0) this.stateBuffer.set(mem.subarray(this.stateBaseAddr, this.stateBaseAddr + len));
        }
        return this.stateBuffer.slice();
    }

    async hotReload(compileFn, instantiateFn, sourceText) {
        this.captureState();
        const t0 = performance.now();
        const wasmBytes = await compileFn(sourceText);
        this.lastCompileMs = performance.now() - t0;
        const { instance, stateBaseAddr } = await instantiateFn(wasmBytes);
        this.attachInstance(instance, stateBaseAddr);
        return {
            compileMs: this.lastCompileMs,
            instance,
        };
    }

    recordEvent(type, code, value) {
        const evt = {
            frame: this.frame,
            type: type | 0,
            code: code | 0,
            value: value | 0,
        };
        this.recording.push(evt);
        return evt;
    }

    stepFrame(host, tickFnName = "step") {
        this.frame++;
        if (this.instance?.exports?.[tickFnName]) {
            return this.instance.exports[tickFnName](this.frame);
        }
        return 0;
    }

    exportReplay() {
        return JSON.stringify({
            version: 1,
            frames: this.frame,
            events: this.recording,
        });
    }

    replayInto(host, instance, replayJson, tickFnName = "step") {
        const parsed = typeof replayJson === "string" ? JSON.parse(replayJson) : replayJson;
        const byFrame = new Map();
        for (const evt of parsed.events || []) {
            if (!byFrame.has(evt.frame)) byFrame.set(evt.frame, []);
            byFrame.get(evt.frame).push(evt);
        }
        let lastResult = 0;
        for (let f = 1; f <= (parsed.frames || 0); f++) {
            const evts = byFrame.get(f) || [];
            for (const e of evts) {
                if (host && typeof host.pushEvent === "function") {
                    host.pushEvent(e.type, e.code, e.value);
                }
            }
            if (instance?.exports?.[tickFnName]) {
                lastResult = instance.exports[tickFnName](f);
            }
        }
        return lastResult;
    }
}
