// The code editor: CodeMirror 6 (vendor/codemirror.mjs) with the classic C mode, the site's colours,
// one editor state per open file (so each file keeps its own undo history and cursor), and
// compiler diagnostics shown as underlines and gutter markers.
import {
    basicSetup, EditorState, Compartment, EditorView, keymap, indentWithTab, StreamLanguage, c,
    HighlightStyle, syntaxHighlighting, indentUnit, setDiagnostics, lintGutter, tags,
} from "./vendor/codemirror.mjs";

const cLanguage = StreamLanguage.define(c);

// Colours come from the site's CSS variables, so the editor follows the light/dark theme.
const highlightStyle = HighlightStyle.define([
    { tag: [tags.keyword, tags.controlKeyword, tags.modifier], color: "var(--syn-kw)", fontWeight: "600" },
    { tag: [tags.typeName, tags.standard(tags.variableName)], color: "var(--syn-type)" },
    { tag: [tags.string, tags.special(tags.string), tags.character], color: "var(--syn-str)" },
    { tag: [tags.number, tags.atom, tags.bool], color: "var(--syn-num)" },
    { tag: [tags.comment, tags.lineComment, tags.blockComment], color: "var(--syn-com)", fontStyle: "italic" },
    { tag: [tags.meta, tags.processingInstruction], color: "var(--syn-pp)" },
    { tag: [tags.definition(tags.variableName), tags.function(tags.variableName)], color: "var(--syn-fn)" },
    { tag: [tags.operator, tags.punctuation, tags.bracket], color: "var(--syn-p)" },
]);

const theme = EditorView.theme({
    "&": { height: "100%", backgroundColor: "var(--code)", color: "var(--fg)", fontSize: "14px" },
    ".cm-scroller": { fontFamily: "var(--mono)", lineHeight: "24px" },
    ".cm-content": { padding: "14px 0", caretColor: "var(--fg)" },
    ".cm-gutters": { backgroundColor: "var(--code)", color: "var(--faint)", border: "none" },
    ".cm-lineNumbers .cm-gutterElement": { padding: "0 10px 0 10px", minWidth: "36px" },
    ".cm-gutter-lint": { width: "14px" },
    ".cm-gutter-lint .cm-gutterElement": { padding: "0" },
    ".cm-activeLine": { backgroundColor: "color-mix(in srgb, var(--fg) 4%, transparent)" },
    ".cm-activeLineGutter": { backgroundColor: "transparent", color: "var(--fg)" },
    "&.cm-focused .cm-cursor": { borderLeftColor: "var(--fg)" },
    "&.cm-focused .cm-selectionBackground, .cm-selectionBackground, ::selection": {
        backgroundColor: "color-mix(in srgb, var(--syn-kw) 22%, transparent) !important",
    },
    ".cm-tooltip": { backgroundColor: "var(--bg)", color: "var(--fg)", border: "1px solid var(--line2)", borderRadius: "6px" },
    ".cm-tooltip-lint": { fontFamily: "var(--mono)", fontSize: "13px" },
    ".cm-panels": { backgroundColor: "var(--surface)", color: "var(--fg)" },
    ".cm-searchMatch": { backgroundColor: "color-mix(in srgb, var(--syn-num) 30%, transparent)" },
    ".cm-foldPlaceholder": { backgroundColor: "var(--surface)", border: "none", color: "var(--muted)" },
});

const isC = (path) => /\.(c|h)$/i.test(path);

/**
 * Builds the editor inside root. onChange(path, text) runs after every edit; onRun() on Ctrl+Enter.
 * Returns { open, close, rename, getValue, setDiagnostics, goTo, focus, view }.
 */
export function createEditor(root, { onChange = () => {}, onRun = () => {} } = {}) {
    const states = new Map(); // path -> EditorState of every file opened since the page loaded
    const diagsByPath = new Map();
    const language = new Compartment();
    let current = null;

    const extensions = (path) => [
        // Before basicSetup, so Ctrl+Enter runs instead of inserting a line.
        keymap.of([{ key: "Mod-Enter", run: () => { onRun(); return true; } }, { key: "Mod-s", run: () => true }, indentWithTab]),
        basicSetup,
        indentUnit.of("    "),
        EditorState.tabSize.of(4),
        language.of(isC(path) ? cLanguage : []),
        syntaxHighlighting(highlightStyle),
        lintGutter(),
        theme,
        EditorView.contentAttributes.of({ "aria-label": `Source code: ${path}` }),
        EditorView.updateListener.of((u) => { if (u.docChanged && current) onChange(current, u.state.doc.toString()); }),
    ];

    const view = new EditorView({ parent: root, state: EditorState.create({ doc: "", extensions: extensions("") }) });

    /** Turns compiler diagnostics (1-based line and column) into CodeMirror ranges. */
    const toCm = (doc, list) => list.filter((d) => d.line >= 1 && d.line <= doc.lines).map((d) => {
        const line = doc.line(d.line);
        const from = Math.min(line.to, line.from + Math.max(0, (d.col || 1) - 1));
        const word = /^[\w$]+/.exec(doc.sliceString(from, line.to));
        return {
            from, to: word ? from + word[0].length : Math.min(line.to, from + 1),
            severity: d.severity === "error" ? "error" : d.severity === "warning" ? "warning" : "info",
            message: d.fix ? `${d.message}\nfix: ${d.fix}` : d.message,
        };
    });

    return {
        view,
        /** Shows path, creating its editor state from text the first time. */
        open(path, text) {
            if (current) states.set(current, view.state);
            let state = states.get(path);
            if (!state || state.doc.toString() !== text) {
                state = EditorState.create({ doc: text, extensions: extensions(path) });
            }
            current = path;
            view.setState(state);
            view.dispatch(setDiagnostics(view.state, toCm(view.state.doc, diagsByPath.get(path) || [])));
        },
        /** Forgets a file's state (after it is deleted or replaced). */
        close(path) {
            states.delete(path);
            diagsByPath.delete(path);
            if (current === path) current = null;
        },
        /** Keeps a file's state when it is renamed. */
        rename(from, to) {
            if (current === from) { states.set(from, view.state); current = to; }
            if (states.has(from)) {
                const s = states.get(from);
                states.delete(from);
                states.set(to, s);
            }
            if (current === to) view.dispatch({ effects: language.reconfigure(isC(to) ? cLanguage : []) });
        },
        getValue: () => view.state.doc.toString(),
        /** Sets every file's diagnostics: Map or object of path -> [{ line, col, severity, message, fix }]. */
        setDiagnostics(byPath) {
            diagsByPath.clear();
            for (const [p, list] of Object.entries(byPath)) diagsByPath.set(p, list);
            if (current) view.dispatch(setDiagnostics(view.state, toCm(view.state.doc, diagsByPath.get(current) || [])));
        },
        /** Puts the cursor at line and column (1-based) and scrolls it into view. */
        goTo(line, col = 1) {
            const doc = view.state.doc;
            const l = doc.line(Math.max(1, Math.min(line, doc.lines)));
            const pos = Math.min(l.to, l.from + Math.max(0, col - 1));
            view.dispatch({ selection: { anchor: pos }, scrollIntoView: true });
            view.focus();
        },
        focus: () => view.focus(),
    };
}
