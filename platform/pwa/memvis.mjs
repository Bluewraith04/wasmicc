export function inspectWasmMemory(instance, metadata = {}) {
    const memory = instance?.exports?.memory;
    if (!memory) {
        return {
            stackPointer: 0,
            stackBytes: 0,
            totalBytes: 0,
            globals: [],
            stackSlots: [],
            heapBlocks: [],
            pointers: [],
        };
    }

    const u8 = new Uint8Array(memory.buffer);
    const dv = new DataView(memory.buffer);
    const totalBytes = u8.byteLength;
    const spGlobal = instance.exports.__stack_pointer;
    const stackPointer = spGlobal ? (spGlobal.value >>> 0) : 65536;
    const stackTop = metadata.stackTop || 65536;
    const stackBytes = stackTop > stackPointer ? (stackTop - stackPointer) : 0;

    const globals = [];
    for (const sym of metadata.globals || []) {
        const addr = sym.addr >>> 0;
        const size = sym.size || 4;
        let value = 0;
        if (addr + 4 <= totalBytes) {
            value = size === 1 ? u8[addr] : dv.getInt32(addr, true);
        }
        const isPointer = Boolean(sym.isPointer) ||
            (value >= 1024 && value < totalBytes && (value & 3) === 0);
        globals.push({
            name: sym.name,
            type: sym.type || "i32",
            addr,
            value,
            isPointer,
        });
    }

    const stackSlots = [];
    const scanStart = Math.max(0, stackPointer);
    const scanEnd = Math.min(totalBytes, scanStart + Math.min(stackBytes || 64, 128));
    for (let addr = scanStart; addr + 4 <= scanEnd; addr += 4) {
        const val = dv.getInt32(addr, true);
        const uval = val >>> 0;
        const pointsToMem = uval >= 1024 && uval < totalBytes && (uval & 3) === 0;
        stackSlots.push({
            addr,
            offset: addr - scanStart,
            value: val,
            uvalue: uval,
            pointsToMem,
        });
    }

    const heapBlocks = (metadata.heapBlocks || []).map((blk) => ({
        addr: blk.addr >>> 0,
        size: blk.size >>> 0,
        freed: Boolean(blk.freed),
        label: blk.label || `heap@0x${(blk.addr >>> 0).toString(16)}`,
    }));

    const pointers = [];
    for (const g of globals) {
        if (g.isPointer && (g.value >>> 0) > 0 && (g.value >>> 0) < totalBytes) {
            pointers.push({
                fromKind: "global",
                fromLabel: g.name,
                fromAddr: g.addr,
                toAddr: g.value >>> 0,
            });
        }
    }
    for (const s of stackSlots) {
        if (s.pointsToMem) {
            pointers.push({
                fromKind: "stack",
                fromLabel: `sp+${s.offset}`,
                fromAddr: s.addr,
                toAddr: s.uvalue,
            });
        }
    }

    return {
        stackPointer,
        stackBytes,
        totalBytes,
        globals,
        stackSlots,
        heapBlocks,
        pointers,
    };
}

export function renderMemoryVisualizerSvg(snapshot) {
    const width = 620;
    const rows = Math.max(
        1,
        snapshot.globals.length,
        Math.min(8, snapshot.stackSlots.length),
        snapshot.heapBlocks.length
    );
    const height = Math.max(180, 60 + rows * 26);
    const lines = [
        `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${width} ${height}" width="${width}" height="${height}" data-wasmicc-memvis="1">`,
        `<rect x="0" y="0" width="${width}" height="${height}" fill="#0f172a" rx="6"/>`,
        `<text x="16" y="24" fill="#38bdf8" font-size="13" font-family="monospace">Globals (${snapshot.globals.length})</text>`,
        `<text x="220" y="24" fill="#a78bfa" font-size="13" font-family="monospace">Shadow Stack sp=0x${snapshot.stackPointer.toString(16)}</text>`,
        `<text x="430" y="24" fill="#34d399" font-size="13" font-family="monospace">Heap (${snapshot.heapBlocks.length})</text>`,
    ];

    snapshot.globals.slice(0, 8).forEach((g, idx) => {
        const y = 44 + idx * 24;
        lines.push(`<rect x="16" y="${y}" width="180" height="20" fill="#1e293b" stroke="#334155" rx="3"/>`);
        lines.push(`<text x="22" y="${y + 14}" fill="#e2e8f0" font-size="11" font-family="monospace">${g.name}: ${g.value}</text>`);
    });

    snapshot.stackSlots.slice(0, 8).forEach((s, idx) => {
        const y = 44 + idx * 24;
        lines.push(`<rect x="220" y="${y}" width="185" height="20" fill="#1e293b" stroke="#4c1d95" rx="3"/>`);
        lines.push(`<text x="226" y="${y + 14}" fill="#e2e8f0" font-size="11" font-family="monospace">0x${s.addr.toString(16)}: 0x${s.uvalue.toString(16)}</text>`);
    });

    snapshot.heapBlocks.slice(0, 8).forEach((h, idx) => {
        const y = 44 + idx * 24;
        lines.push(`<rect x="430" y="${y}" width="174" height="20" fill="#1e293b" stroke="${h.freed ? "#ef4444" : "#10b981"}" rx="3"/>`);
        lines.push(`<text x="436" y="${y + 14}" fill="#e2e8f0" font-size="11" font-family="monospace">${h.label} (${h.size}B)</text>`);
    });

    snapshot.pointers.slice(0, 8).forEach((p, idx) => {
        const y = 54 + idx * 24;
        const x1 = p.fromKind === "global" ? 196 : 405;
        const x2 = p.fromKind === "global" ? 220 : 430;
        lines.push(`<line x1="${x1}" y1="${y}" x2="${x2}" y2="${y}" stroke="#f59e0b" stroke-width="2" data-ptr-target="0x${p.toAddr.toString(16)}"/>`);
    });

    lines.push("</svg>");
    return lines.join("\n");
}
