// A small code editor: a transparent <textarea> laid over syntax-highlighted text, with a gutter
// for line numbers and diagnostic markers. No dependencies.
import { highlight } from "../assets/highlight.mjs";

const LINE_HEIGHT = 24; // keep in step with .editor line-height in playground.css

/** Builds the editor inside root; onChange(text) runs after every edit. */
export function createEditor(root, { onChange = () => {}, onMarkerClick = () => {} } = {}) {
    root.innerHTML = `<div class="gutter" aria-hidden="true"><pre class="marks"></pre><pre class="nums"></pre></div>
<div class="area"><div class="linebgs"></div><pre class="hl"><code></code></pre>
<textarea spellcheck="false" autocapitalize="off" autocomplete="off" autocorrect="off" wrap="off" aria-label="Source code"></textarea></div>`;
    const ta = root.querySelector("textarea");
    const code = root.querySelector(".hl code");
    const nums = root.querySelector(".nums");
    const marks = root.querySelector(".marks");
    const linebgs = root.querySelector(".linebgs");
    let lang = "c";
    let markers = [];
    let pending = false;

    const render = () => {
        pending = false;
        const text = ta.value;
        // The trailing newline keeps the last line's height when it is empty.
        code.innerHTML = highlight(text, lang) + "\n";
        // Like the design, a final newline does not get a line number of its own.
        const count = Math.max(1, text.split("\n").length - (text.endsWith("\n") ? 1 : 0));
        let n = "";
        for (let i = 1; i <= count; i++) n += i + "\n";
        nums.textContent = n;
        renderMarkers(count);
    };

    const renderMarkers = (count = ta.value.split("\n").length) => {
        const byLine = new Map();
        for (const m of markers) {
            if (m.line < 1 || m.line > count) continue;
            const prev = byLine.get(m.line);
            if (!prev || (prev.severity !== "error" && m.severity === "error")) byLine.set(m.line, m);
        }
        let html = "";
        for (let i = 1; i <= count; i++) {
            const m = byLine.get(i);
            html += m ? `<span class="${m.severity === "error" ? "error" : "warning"}" data-line="${i}" title="${m.message.replace(/"/g, "&quot;")}">${m.severity === "error" ? "●" : "○"}</span>\n` : "\n";
        }
        marks.innerHTML = html;
        linebgs.innerHTML = [...byLine.values()].map((m) =>
            `<div class="linebg ${m.severity === "error" ? "error" : "warning"}" style="top:${(m.line - 1) * LINE_HEIGHT}px"></div>`).join("");
    };

    const schedule = () => {
        if (!pending) { pending = true; requestAnimationFrame(render); }
    };

    ta.addEventListener("input", () => { schedule(); onChange(ta.value); });

    // Tab indents, Enter keeps the current line's indentation.
    ta.addEventListener("keydown", (e) => {
        if (e.key === "Tab" && !e.ctrlKey && !e.metaKey && !e.altKey) {
            e.preventDefault();
            document.execCommand("insertText", false, "    ");
        } else if (e.key === "Enter" && !e.ctrlKey && !e.metaKey && !e.shiftKey) {
            const start = ta.selectionStart;
            const lineStart = ta.value.lastIndexOf("\n", start - 1) + 1;
            const indent = ta.value.slice(lineStart, start).match(/^[ \t]*/)[0];
            const extra = /\{\s*$/.test(ta.value.slice(lineStart, start)) ? "    " : "";
            e.preventDefault();
            document.execCommand("insertText", false, "\n" + indent + extra);
        }
    });

    marks.addEventListener("click", (e) => {
        const line = Number(e.target?.dataset?.line);
        if (line) onMarkerClick(line);
    });

    return {
        getValue: () => ta.value,
        /** Replaces the text; lang picks the highlighter ("c" for .c and .h files). */
        setValue(text, language = "c") {
            lang = language;
            ta.value = text;
            markers = [];
            ta.scrollTop = 0;
            root.scrollTop = 0;
            render();
        },
        /** Shows markers: [{ line, severity, message }]. */
        setMarkers(list) { markers = list; renderMarkers(); },
        /** Puts the cursor at line and column (1-based) and scrolls it into view. */
        goTo(line, col = 1) {
            const lines = ta.value.split("\n");
            let pos = 0;
            for (let i = 0; i < Math.min(line - 1, lines.length); i++) pos += lines[i].length + 1;
            pos += Math.max(0, Math.min(col - 1, (lines[line - 1] || "").length));
            ta.focus();
            ta.setSelectionRange(pos, pos);
            const top = (line - 1) * LINE_HEIGHT;
            if (top < root.scrollTop || top > root.scrollTop + root.clientHeight - 2 * LINE_HEIGHT) {
                root.scrollTop = Math.max(0, top - root.clientHeight / 3);
            }
        },
        focus: () => ta.focus(),
        textarea: ta,
    };
}
