// The Memory tab: the size of linear memory, the stack pointer after the run, and a hex view.

const ROWS = 16, COLS = 16;

const hex = (n, w) => n.toString(16).padStart(w, "0");

/** Renders 16 rows of memory starting at addr as text lines; the byte at sp is marked. */
export function hexDump(bytes, addr, sp = -1) {
    const lines = [];
    const start = Math.max(0, Math.min(addr - (addr % COLS), Math.max(0, bytes.length - ROWS * COLS)));
    for (let r = 0; r < ROWS; r++) {
        const base = start + r * COLS;
        if (base >= bytes.length) break;
        let h = "", a = "";
        for (let c = 0; c < COLS; c++) {
            const i = base + c;
            if (i >= bytes.length) { h += "   "; continue; }
            const b = bytes[i];
            const cell = hex(b, 2);
            h += (i === sp ? `<span class="sp">${cell}</span>` : cell) + (c === 7 ? "  " : " ");
            a += b >= 32 && b < 127 ? String.fromCharCode(b).replace(/[&<>]/g, (x) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;" }[x])) : ".";
        }
        lines.push(`<span class="addr">${hex(base, 8)}</span>  ${h} ${a}`);
    }
    return lines.join("\n");
}

/** Fills container with the memory view for a snapshot { bytes, sp }; sp is -1 when unknown. */
export function renderMemoryView(container, { bytes, sp = -1 }) {
    if (!bytes) { container.textContent = "This program has no memory."; return; }
    container.innerHTML = `<p class="pg-mem-summary">${bytes.length.toLocaleString("en")} bytes (${bytes.length / 65536} pages of 64 KiB)` +
        (sp >= 0 ? ` · stack pointer 0x${hex(sp, 8)}. The stack grows down from 0x${hex(65536, 8)}; data and the heap sit above it.` : "") + `</p>
<div class="pg-mem-controls"><label for="mem-addr">Address</label><input id="mem-addr" spellcheck="false" value="0x${hex(sp >= 0 ? Math.max(0, sp - 64) : 0, 8)}">
<button type="button" data-go="sp">Stack</button><button type="button" data-go="data">Data</button></div>
<pre class="pg-hex"></pre>`;
    const input = container.querySelector("#mem-addr");
    const pre = container.querySelector(".pg-hex");
    const show = () => {
        const v = parseInt(input.value.replace(/^0x/i, ""), 16);
        pre.innerHTML = hexDump(bytes, Number.isFinite(v) ? v : 0, sp);
    };
    input.addEventListener("change", show);
    container.querySelectorAll("button[data-go]").forEach((b) => b.addEventListener("click", () => {
        input.value = "0x" + hex(b.dataset.go === "sp" ? Math.max(0, sp - 64) : 65536, 8);
        show();
    }));
    show();
}
