// Small syntax highlighter for C, JavaScript, HTML and shell, shared by the docs pages and the playground.
// It returns HTML with <span class="t-..."> tokens; the colours come from site.css.

const C_KEYWORDS = new Set((
    "auto break case char const continue default do double else enum extern float for goto if inline int long " +
    "register restrict return short signed sizeof static struct switch typedef union unsigned void volatile while " +
    "_Alignas _Alignof _Atomic _Bool _Generic _Noreturn _Static_assert _Thread_local bool true false nullptr " +
    "constexpr typeof static_assert alignas alignof thread_local uint8_t uint16_t uint32_t uint64_t int8_t int16_t " +
    "int32_t int64_t size_t intptr_t uintptr_t"
).split(" "));

const JS_KEYWORDS = new Set((
    "await async break case catch class const continue default do else export false finally for from function if " +
    "import in instanceof let new null of return switch this throw true try typeof undefined var void while"
).split(" "));

/** Escapes text for HTML. */
export function escapeHtml(text) {
    return String(text).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
}

const span = (cls, text) => (cls ? `<span class="t-${cls}">${escapeHtml(text)}</span>` : escapeHtml(text));

// One regex per language; group order decides the token class.
const C_RE = /(\/\/[^\n]*|\/\*[\s\S]*?(?:\*\/|$))|("(?:\\.|[^"\\\n])*"?|'(?:\\.|[^'\\\n])*'?)|(^[ \t]*#[ \t]*\w+)|(\b(?:0[xX][\da-fA-F']+|0[bB][01']+|\d[\d']*\.?\d*(?:[eE][+-]?\d+)?)[uUlLfF]*\b)|([A-Za-z_]\w*)(?=\s*\()|([A-Za-z_]\w*)|([{}()[\];,.<>=+\-*/%!&|^~?:])/gm;
const JS_RE = /(\/\/[^\n]*|\/\*[\s\S]*?(?:\*\/|$))|("(?:\\.|[^"\\\n])*"?|'(?:\\.|[^'\\\n])*'?|`(?:\\.|[^`\\])*`?)|(\b\d+(?:\.\d+)?\b)|([A-Za-z_$][\w$]*)(?=\s*\()|([A-Za-z_$][\w$]*)|([{}()[\];,.<>=+\-*/%!&|^~?:])/g;

function highlightWith(re, text, keywords, isC) {
    let out = "", last = 0;
    for (const m of text.matchAll(re)) {
        out += escapeHtml(text.slice(last, m.index));
        last = m.index + m[0].length;
        if (m[1]) out += span("com", m[0]);
        else if (m[2]) out += span("str", m[0]);
        else if (isC && m[3]) out += span("pp", m[0]);
        else if (isC ? m[4] : m[3]) out += span("num", m[0]);
        else if (isC ? m[5] : m[4]) out += span(keywords.has(m[0]) ? "kw" : "fn", m[0]);
        else if (isC ? m[6] : m[5]) out += span(keywords.has(m[0]) ? "kw" : "", m[0]);
        else out += span("p", m[0]);
    }
    return out + escapeHtml(text.slice(last));
}

/** Highlights a shell session: the command name is bold, flags are dimmed, comments are faint. */
function highlightShell(text) {
    return text.split("\n").map((line) => {
        const hash = line.search(/(^|\s)#/);
        const code = hash >= 0 ? line.slice(0, hash) : line;
        const comment = hash >= 0 ? line.slice(hash) : "";
        let first = true;
        const body = code.replace(/(\S+)|(\s+)/g, (w, word) => {
            if (!word) return w;
            if (first) { first = false; return span("kw", word); }
            return span(word.startsWith("-") ? "str" : "", word);
        });
        return body + (comment ? span("com", comment) : "");
    }).join("\n");
}

/** Highlights HTML, with any <script> body highlighted as JavaScript. */
function highlightHtml(text) {
    let out = "", last = 0;
    for (const m of text.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)) {
        out += highlightTags(text.slice(last, m.index));
        const open = m[0].slice(0, m[0].indexOf(">") + 1);
        out += highlightTags(open) + highlightWith(JS_RE, m[1], JS_KEYWORDS, false) + highlightTags("</script>");
        last = m.index + m[0].length;
    }
    return out + highlightTags(text.slice(last));
}

function highlightTags(text) {
    return text.replace(/(<\/?)([\w-]+)([^>]*)(>)|([^<]+)/g, (all, open, name, attrs, close, plain) => {
        if (plain !== undefined) return escapeHtml(plain);
        const a = attrs.replace(/("[^"]*")|([^"]+)/g, (x, str, rest) => (str ? span("str", str) : escapeHtml(rest)));
        return span("p", open) + escapeHtml(name) + a + span("p", close);
    });
}

/** Highlights source text; lang is "c", "js", "html" or "sh" (anything else is returned escaped). */
export function highlight(text, lang = "c") {
    if (lang === "c" || lang === "h" || lang === "cpp") return highlightWith(C_RE, text, C_KEYWORDS, true);
    if (lang === "js" || lang === "mjs" || lang === "javascript") return highlightWith(JS_RE, text, JS_KEYWORDS, false);
    if (lang === "html") return highlightHtml(text);
    if (lang === "sh" || lang === "bash" || lang === "shell") return highlightShell(text);
    return escapeHtml(text);
}
