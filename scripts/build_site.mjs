// Builds the static site in build/site: docs.md rendered as one page per section, the playground,
// and the compiler files (the npm package's dist/ folder) under wasmicc/.
// Every URL in the site is relative, so it works at a domain root or under a sub-path such as
// https://<user>.github.io/wasmicc/.
//
// docs.md stays plain Markdown on GitHub. A few HTML comments, which GitHub does not show, ask
// for the site's components:
//   <!-- lead -->          the next paragraph is a large lead line
//   <!-- rows -->          the next table is shown as rows without a header
//   <!-- cards -->         the next list is shown as cards ("`name` (experimental) — text")
//   <!-- features -->      the next list is shown as a grid ("**Title.** text")
//   <!-- pipeline -->      the next code block ("a -> b -> c") is shown as boxes
//   <!-- experimental -->  the next code block gets a dashed border
//   <!-- site-html: ... --> raw HTML that only the site shows
import fs from "node:fs";
import path from "node:path";
import { pathToFileURL } from "node:url";
import { ROOT } from "./paths.mjs";
import { buildNpm } from "./build_npm.mjs";
import { highlight, escapeHtml } from "../platform/site/highlight.mjs";

const OUT = path.join(ROOT, "build", "site");
const SITE_SRC = path.join(ROOT, "platform", "site");
const PLAYGROUND_SRC = path.join(ROOT, "platform", "playground");

/** GitHub's heading anchor: lowercase, punctuation dropped, spaces to hyphens. */
function githubSlug(text) {
    return text.toLowerCase().replace(/<[^>]+>/g, "").replace(/[^\p{L}\p{N}\s_-]/gu, "").trim().replace(/\s/g, "-");
}

/** Renders inline Markdown: code spans, bold, links and the "(experimental)" badge. */
function inline(text, ctx) {
    return text.split(/(`+[^`]*?`+)/).map((part, i) => {
        if (i % 2 === 1) return `<code>${escapeHtml(part.replace(/^`+|`+$/g, ""))}</code>`;
        let s = escapeHtml(part);
        s = s.replace(/\*\*(.+?)\*\*/g, "<b>$1</b>");
        s = s.replace(/\[([^\]]+)\]\(([^)\s]+)\)/g, (m, label, href) => `<a href="${ctx.href(href)}">${label}</a>`);
        s = s.replace(/\(experimental\)/g, '<span class="badge">experimental</span>');
        return s;
    }).join("");
}

/** Splits docs.md into blocks: headings, paragraphs, lists, tables, code, quotes and directives. */
function parseBlocks(lines) {
    const blocks = [];
    let i = 0;
    const isBlockStart = (l) => /^(#{1,6} |```|\||> |\s*[-*] |\s*\d+\. |---\s*$|<!--)/.test(l);
    while (i < lines.length) {
        const line = lines[i];
        if (!line.trim()) { i++; continue; }
        let m;
        if ((m = line.match(/^<!--\s*site-html:\s*([\s\S]*?)\s*-->\s*$/))) {
            blocks.push({ type: "html", html: m[1] }); i++;
        } else if ((m = line.match(/^<!--\s*([\w-]+)\s*-->\s*$/))) {
            blocks.push({ type: "directive", name: m[1] }); i++;
        } else if ((m = line.match(/^(#{1,6}) (.*)$/))) {
            blocks.push({ type: "heading", level: m[1].length, text: m[2].trim() }); i++;
        } else if (line.startsWith("```")) {
            const lang = line.slice(3).trim();
            const body = [];
            i++;
            while (i < lines.length && !lines[i].startsWith("```")) body.push(lines[i++]);
            i++;
            blocks.push({ type: "code", lang, text: body.join("\n") });
        } else if (/^---\s*$/.test(line)) {
            i++;
        } else if (line.startsWith("|")) {
            const rows = [];
            while (i < lines.length && lines[i].startsWith("|")) rows.push(lines[i++]);
            const cells = (r) => r.trim().replace(/^\||\|$/g, "").split("|").map((c) => c.trim());
            blocks.push({ type: "table", head: cells(rows[0]), rows: rows.slice(2).map(cells) });
        } else if (line.startsWith(">")) {
            const body = [];
            while (i < lines.length && lines[i].startsWith(">")) body.push(lines[i++].replace(/^>\s?/, ""));
            blocks.push({ type: "quote", text: body.join(" ") });
        } else if (/^\s*([-*]|\d+\.) /.test(line)) {
            const items = [];
            // Items and their indented continuation lines; a blank line ends the list.
            while (i < lines.length && (/^\s*([-*]|\d+\.) /.test(lines[i]) || /^\s+\S/.test(lines[i]))) items.push(lines[i++]);
            blocks.push({ type: "list", ordered: /^\s*\d+\./.test(line), lines: items });
        } else {
            const body = [];
            while (i < lines.length && lines[i].trim() && !isBlockStart(lines[i])) body.push(lines[i++].trim());
            if (body.length === 0) body.push(lines[i++].trim());
            blocks.push({ type: "para", text: body.join(" ") });
        }
    }
    return blocks;
}

/** Turns list lines into a tree of items by indentation. */
function listItems(lines) {
    const items = [];
    let cur = null;
    for (const l of lines) {
        if (!l.trim()) continue;
        const m = l.match(/^(\s*)([-*]|\d+\.) (.*)$/);
        if (m && m[1].length === 0) {
            cur = { text: m[3], sub: [] };
            items.push(cur);
        } else if (m && cur) {
            cur.sub.push(l.slice(2));
        } else if (cur) {
            if (cur.sub.length) cur.sub.push(l.slice(2));
            else cur.text += " " + l.trim();
        }
    }
    return items;
}

function renderList(block, ctx) {
    const tag = block.ordered ? "ol" : "ul";
    const lis = listItems(block.lines).map((it) => {
        const sub = it.sub.length ? renderList({ ordered: /^\s*\d+\./.test(it.sub[0]), lines: it.sub }, ctx) : "";
        return `<li>${inline(it.text, ctx)}${sub}</li>`;
    });
    return `<${tag}>${lis.join("")}</${tag}>`;
}

function renderBlock(block, directive, ctx) {
    switch (block.type) {
        case "html": return block.html;
        case "para":
            return directive === "lead" ? `<p class="lead">${inline(block.text, ctx)}</p>` : `<p>${inline(block.text, ctx)}</p>`;
        case "quote": return `<blockquote class="callout"><p>${inline(block.text, ctx)}</p></blockquote>`;
        case "table":
            if (directive === "rows") {
                return `<ul class="rows">${block.rows.map((r) => `<li><b>${inline(r[0], ctx)}</b><span>${inline(r.slice(1).join(" "), ctx)}</span></li>`).join("")}</ul>`;
            }
            return `<div class="table-wrap"><table class="data"><thead><tr>${block.head.map((h) => `<th>${inline(h, ctx)}</th>`).join("")}</tr></thead><tbody>${
                block.rows.map((r) => `<tr>${r.map((c) => `<td>${inline(c, ctx)}</td>`).join("")}</tr>`).join("")}</tbody></table></div>`;
        case "list":
            if (directive === "cards") {
                return `<div class="cards">${listItems(block.lines).map((it) => {
                    const m = it.text.match(/^`([^`]+)`\s*(\(experimental\))?\s*—\s*([\s\S]*)$/);
                    if (!m) throw new Error(`cards item must look like "\`name\` — text": ${it.text}`);
                    const exp = Boolean(m[2]);
                    return `<div class="card${exp ? " experimental" : ""}"><div class="name"><code>${escapeHtml(m[1])}</code>${exp ? '<span class="badge">experimental</span>' : ""}</div><span>${inline(m[3], ctx)}</span></div>`;
                }).join("")}</div>`;
            }
            if (directive === "features") {
                return `<div class="features">${listItems(block.lines).map((it) => {
                    const m = it.text.match(/^\*\*(.+?)\.?\*\*\s*([\s\S]*)$/);
                    if (!m) throw new Error(`features item must start with **Title.**: ${it.text}`);
                    return `<div><h3>${inline(m[1], ctx)}</h3><p>${inline(m[2], ctx)}</p></div>`;
                }).join("")}</div>`;
            }
            return renderList(block, ctx);
        case "code":
            if (directive === "pipeline") {
                const parts = block.text.trim().split(/\s*->\s*/);
                return `<div class="pipeline">${parts.map((p, i) => {
                    const cls = i === 0 ? " first" : /\.wasm$/.test(p) ? " out" : i === parts.length - 1 ? " host" : "";
                    return `${i ? '<span class="arrow" aria-hidden="true">→</span>' : ""}<span class="box${cls}">${escapeHtml(p)}</span>`;
                }).join("")}</div>`;
            }
            return `<pre class="code${directive === "experimental" ? " experimental" : ""}"><code>${highlight(block.text, block.lang)}</code></pre>`;
        default: return "";
    }
}

const SUN = '<svg class="theme-sun" width="16" height="16" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.5" aria-hidden="true"><circle cx="8" cy="8" r="3.2"/><path d="M8 1v1.8M8 13.2V15M1 8h1.8M13.2 8H15M3 3l1.3 1.3M11.7 11.7L13 13M13 3l-1.3 1.3M4.3 11.7L3 13"/></svg>';
const MOON = '<svg class="theme-moon" width="16" height="16" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.5" aria-hidden="true"><path d="M13.5 10.2A5.8 5.8 0 0 1 5.8 2.5a5.8 5.8 0 1 0 7.7 7.7z"/></svg>';

/** The inline <head> script that applies the saved or system theme before first paint. */
export const THEME_BOOT = `<script>try{document.documentElement.dataset.theme=localStorage.getItem("wasmicc-theme")||(matchMedia("(prefers-color-scheme: dark)").matches?"dark":"light")}catch(e){}</script>`;

function pageHtml({ title, pages, page, body }) {
    const side = pages.map((p) => {
        const cur = p === page;
        const sub = cur && p.subs.length
            ? `<div class="sub">${p.subs.map((s) => `<a href="#${s.id}">${escapeHtml(s.title)}</a>`).join("")}</div>` : "";
        return `<a href="${p.file}"${cur ? ' class="current" aria-current="page"' : ""}>${escapeHtml(p.title)}</a>${sub}`;
    }).join("\n        ");
    const idx = pages.indexOf(page);
    const prev = pages[idx - 1], next = pages[idx + 1];
    return `<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>${escapeHtml(title)}</title>
  <meta name="description" content="wasmicc: a small C compiler that runs in the browser and compiles C to WebAssembly.">
  ${THEME_BOOT}
  <link rel="stylesheet" href="assets/site.css">
  <link rel="icon" href="assets/favicon.svg" type="image/svg+xml">
</head>
<body>
  <header class="site-header">
    <div class="inner">
      <a class="logo" href="index.html">wasmicc<span>_</span></a>
      <nav class="site-nav" aria-label="Site">
        <a href="index.html" aria-current="page">Docs</a>
        <a href="playground/">Playground</a>
        <button type="button" class="icon-btn" data-theme-toggle aria-label="Switch theme">${SUN}${MOON}</button>
      </nav>
    </div>
  </header>
  <div class="layout">
    <aside class="sidebar">
      <nav aria-label="Documentation">
        ${side}
      </nav>
    </aside>
    <main class="content">
${body}
      <nav class="page-nav" aria-label="Pages">
        <span>${prev ? `<a href="${prev.file}">← ${escapeHtml(prev.title)}</a>` : ""}</span>
        <span>${next ? `<a href="${next.file}">${escapeHtml(next.title)} →</a>` : ""}</span>
      </nav>
    </main>
  </div>
  <footer class="site-footer"><div class="inner">wasmicc is MIT licensed. These pages are generated from docs.md.</div></footer>
  <script src="assets/theme.js"></script>
</body>
</html>
`;
}

/** Renders docs.md into page objects { file, title, html }. */
export function renderDocs(markdown) {
    const all = parseBlocks(markdown.replace(/\r\n/g, "\n").split("\n"));
    const start = all.findIndex((b) => b.type === "heading" && b.level === 2);
    const blocks = all.slice(start);

    // Pages and heading ids, with GitHub's numbering of repeated anchors.
    const pages = [];
    const idPage = new Map();
    const seen = new Map();
    for (const b of blocks) {
        if (b.type !== "heading") continue;
        let id = githubSlug(b.text);
        const n = seen.get(id) || 0;
        seen.set(id, n + 1);
        if (n) id = `${id}-${n}`;
        b.id = id;
        if (b.level === 2) {
            const title = b.text.replace(/^\d+\.\s*/, "");
            const file = pages.length === 0 ? "index.html" : `${githubSlug(title)}.html`;
            pages.push({ file, title, heading: b, blocks: [], subs: [] });
        } else if (b.level === 3) {
            pages[pages.length - 1].subs.push({ id, title: b.text.replace(/\s*\(experimental\)/, "") });
        }
        idPage.set(id, pages[pages.length - 1]);
    }
    let cur = null;
    for (const b of blocks) {
        if (b.type === "heading" && b.level === 2) cur = pages.find((p) => p.heading === b);
        else cur.blocks.push(b);
    }

    for (const page of pages) {
        const ctx = {
            href(h) {
                if (!h.startsWith("#")) return escapeHtml(h);
                const id = h.slice(1);
                const target = idPage.get(id);
                if (!target) throw new Error(`docs.md links to #${id}, which is not a heading`);
                const same = target === page;
                if (target.heading.id === id) return same ? "#" : target.file;
                return same ? `#${id}` : `${target.file}#${id}`;
            },
        };
        const out = [];
        let section = [];
        let sectionOpen = null;
        const flush = () => {
            if (sectionOpen === null && section.length === 0) return;
            out.push(sectionOpen === null
                ? `<section class="intro">\n${section.join("\n")}\n</section>`
                : `<section id="${sectionOpen}">\n${section.join("\n")}\n</section>`);
            section = [];
        };
        let directive = null;
        let blocks = page.blocks;
        if (page.file === "index.html") {
            // The first paragraph is the tagline; the hero replaces the page title.
            const tag = blocks.findIndex((b) => b.type === "para");
            out.push(`<div class="hero">
        <h1>wasmicc</h1>
        <p>${inline(blocks[tag].text, ctx)}</p>
        <div class="actions"><a class="btn" href="playground/">Open the playground</a><a class="btn outline" href="#using-it">Use it in a page</a></div>
      </div>`);
            blocks = blocks.filter((_, i) => i !== tag);
        } else {
            section.push(`<h1 class="page-title" id="${page.heading.id}">${inline(page.title, ctx)}</h1>`);
        }
        for (const b of blocks) {
            if (b.type === "directive") { directive = b.name; continue; }
            if (b.type === "heading" && b.level === 3) {
                flush();
                sectionOpen = b.id;
                section.push(`<h2>${inline(b.text, ctx)}<a class="anchor" href="#${b.id}" aria-label="Link to this section">#</a></h2>`);
            } else if (b.type === "heading") {
                section.push(`<h3 id="${b.id}">${inline(b.text, ctx)}</h3>`);
            } else {
                section.push(renderBlock(b, directive, ctx));
            }
            directive = null;
        }
        flush();
        page.html = pageHtml({
            title: page.file === "index.html" ? "wasmicc — a small C compiler that runs in the browser" : `${page.title} — wasmicc`,
            pages, page, body: out.join("\n"),
        });
    }
    return pages;
}

function copyDir(src, dst, skip = () => false) {
    fs.mkdirSync(dst, { recursive: true });
    for (const ent of fs.readdirSync(src, { withFileTypes: true })) {
        if (skip(ent.name)) continue;
        const s = path.join(src, ent.name), d = path.join(dst, ent.name);
        if (ent.isDirectory()) copyDir(s, d, skip);
        else fs.copyFileSync(s, d);
    }
}

/** Builds build/site; needs build/dist from scripts/build_packs.mjs. */
export function buildSite() {
    const pages = renderDocs(fs.readFileSync(path.join(ROOT, "docs.md"), "utf8"));
    const { packageDir, version } = buildNpm({ pack: false });

    fs.rmSync(OUT, { recursive: true, force: true });
    fs.mkdirSync(path.join(OUT, "assets"), { recursive: true });
    for (const p of pages) fs.writeFileSync(path.join(OUT, p.file), p.html);
    for (const f of ["site.css", "theme.js", "highlight.mjs", "favicon.svg"]) fs.copyFileSync(path.join(SITE_SRC, f), path.join(OUT, "assets", f));
    copyDir(path.join(SITE_SRC, "fonts"), path.join(OUT, "assets", "fonts"));

    // The compiler, packs and host files: the same files the npm package ships.
    copyDir(path.join(packageDir, "dist"), path.join(OUT, "wasmicc"));
    copyDir(PLAYGROUND_SRC, path.join(OUT, "playground"));
    // The stb_image example includes the real header; it is fetched only when that example opens.
    fs.mkdirSync(path.join(OUT, "playground", "examples"), { recursive: true });
    fs.copyFileSync(path.join(ROOT, "tests", "fixtures", "stb_image.h"), path.join(OUT, "playground", "examples", "stb_image.h"));
    // GitHub Pages: serve files as they are (no Jekyll processing).
    fs.writeFileSync(path.join(OUT, ".nojekyll"), "");

    let bytes = 0, files = 0;
    const walk = (d) => { for (const e of fs.readdirSync(d, { withFileTypes: true })) { const p = path.join(d, e.name); if (e.isDirectory()) walk(p); else { bytes += fs.statSync(p).size; files++; } } };
    walk(OUT);
    console.log(`[build_site] ${pages.length} pages, ${files} files, ${(bytes / 1024).toFixed(0)} KB, compiler ${version} -> ${path.relative(ROOT, OUT)}`);
    return { out: OUT, pages: pages.map((p) => p.file) };
}

if (import.meta.url === pathToFileURL(process.argv[1] || "").href) buildSite();
