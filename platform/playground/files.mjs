// The project side of the playground: the file tree, the editor tabs, and moving files in and out
// (new, rename, delete, import of files, folders and .zip projects, download of a file or the project).
import { createZip, readZip } from "./zip.mjs";

const CPP_RE = /\.(cpp|cc|cxx|hpp|hh|hxx)$/i;
const SKIP_DIRS = new Set(["node_modules", "build", ".git"]);
const MAX_FILE = 2 << 20; // files over 2 MiB are not imported

const basename = (p) => p.slice(p.lastIndexOf("/") + 1);
const dirname = (p) => (p.includes("/") ? p.slice(0, p.lastIndexOf("/")) : "");

/** True if the bytes look like text (no NUL in the first 8 KB). */
function isText(bytes) {
    const n = Math.min(bytes.length, 8192);
    for (let i = 0; i < n; i++) if (bytes[i] === 0) return false;
    return true;
}

/** Starting text for a new file: an include guard for headers, stdio for C files. */
function starterText(path) {
    if (/\.h$/i.test(path)) {
        const guard = basename(path).toUpperCase().replace(/[^A-Z0-9]/g, "_");
        return `#ifndef ${guard}\n#define ${guard}\n\n#endif\n`;
    }
    return /\.c$/i.test(path) ? "#include <stdio.h>\n\n" : "";
}

/** Saves bytes or text as a download named name. */
export function downloadBlob(name, data, type = "application/octet-stream") {
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([data], { type }));
    a.download = name;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}

/**
 * Wires the file tree and tabs. ctx: { vfs, editor, settings, save, status(text), projectName(),
 * isDirty(), onReplaced(files) }. Returns the functions app.mjs uses.
 */
export function createFilesUi(ctx) {
    const { vfs, editor, settings } = ctx;
    const $ = (id) => document.getElementById(id);
    settings.tabs ||= [];
    settings.folders ||= [];
    settings.collapsed ||= [];
    let problems = new Map(); // path -> "error" | "warning"

    // ---- Tabs and the open file ------------------------------------------------------------

    function openFile(path) {
        if (!path || vfs.readFile(path) === null) return;
        if (!settings.tabs.includes(path)) settings.tabs.push(path);
        settings.active = path;
        // Opening a file shows its folder.
        settings.collapsed = settings.collapsed.filter((f) => !path.startsWith(f + "/"));
        ctx.save();
        $("editor").hidden = false;
        $("editor-empty").hidden = true;
        editor.open(path, vfs.readFile(path));
        render();
    }

    function closeTab(path) {
        const i = settings.tabs.indexOf(path);
        if (i < 0) return;
        settings.tabs.splice(i, 1);
        if (settings.active === path) {
            const next = settings.tabs[Math.min(i, settings.tabs.length - 1)];
            if (next) { openFile(next); return; }
            settings.active = "";
            editor.open("", "");
            $("editor").hidden = true;
            $("editor-empty").hidden = false;
        }
        ctx.save();
        render();
    }

    function renderTabs() {
        settings.tabs = settings.tabs.filter((p) => vfs.readFile(p) !== null);
        $("editor-tabs").replaceChildren(...settings.tabs.map((path) => {
            const tab = document.createElement("div");
            tab.className = "pg-etab" + (path === settings.active ? " active" : "");
            const open = document.createElement("button");
            open.type = "button";
            open.setAttribute("role", "tab");
            open.setAttribute("aria-selected", String(path === settings.active));
            open.textContent = basename(path);
            open.title = path;
            if (problems.has(path)) open.dataset.problem = problems.get(path);
            open.onclick = () => openFile(path);
            open.onauxclick = (e) => { if (e.button === 1) closeTab(path); };
            const close = document.createElement("button");
            close.type = "button";
            close.className = "close";
            close.textContent = "×";
            close.setAttribute("aria-label", `Close ${path}`);
            close.onclick = () => closeTab(path);
            tab.append(open, close);
            return tab;
        }));
    }

    // ---- The tree ----------------------------------------------------------------------------

    /** Folders and files as a tree; empty folders the user made are kept in settings.folders. */
    function buildTree() {
        const root = { path: "", folders: new Map(), files: [] };
        const folderAt = (path) => {
            let node = root;
            if (!path) return node;
            let acc = "";
            for (const seg of path.split("/")) {
                acc = acc ? `${acc}/${seg}` : seg;
                if (!node.folders.has(seg)) node.folders.set(seg, { path: acc, folders: new Map(), files: [] });
                node = node.folders.get(seg);
            }
            return node;
        };
        for (const f of settings.folders) folderAt(f);
        for (const f of vfs.listFiles()) folderAt(dirname(f)).files.push(f);
        return root;
    }

    const action = (glyph, label, fn) => {
        const b = document.createElement("button");
        b.type = "button";
        b.className = "act";
        b.textContent = glyph;
        b.title = label;
        b.setAttribute("aria-label", label);
        b.onclick = (e) => { e.stopPropagation(); fn(); };
        return b;
    };

    function renderTree() {
        const rows = [];
        const walk = (node, depth) => {
            for (const [name, folder] of [...node.folders].sort((a, b) => a[0].localeCompare(b[0]))) {
                const collapsed = settings.collapsed.includes(folder.path);
                const row = document.createElement("div");
                row.className = "item folder";
                row.setAttribute("role", "treeitem");
                row.setAttribute("aria-expanded", String(!collapsed));
                row.style.setProperty("--depth", depth);
                const open = document.createElement("button");
                open.type = "button";
                open.innerHTML = `<span class="pg-caret" aria-hidden="true">▶</span><span class="name"></span>`;
                open.querySelector(".name").textContent = name;
                open.title = folder.path;
                open.onclick = () => {
                    settings.collapsed = collapsed ? settings.collapsed.filter((f) => f !== folder.path) : [...settings.collapsed, folder.path];
                    ctx.save();
                    renderTree();
                };
                row.append(open,
                    action("+", `New file in ${folder.path}`, () => newFile(folder.path)),
                    action("✎", `Rename or move ${folder.path}`, () => renamePath(folder.path, true)),
                    action("×", `Delete ${folder.path}`, () => deletePath(folder.path, true)));
                rows.push(row);
                if (!collapsed) walk(folder, depth + 1);
            }
            for (const path of node.files.sort()) {
                const row = document.createElement("div");
                row.className = "item file" + (path === settings.active ? " active" : "");
                row.setAttribute("role", "treeitem");
                row.style.setProperty("--depth", depth);
                const open = document.createElement("button");
                open.type = "button";
                open.textContent = basename(path);
                open.title = path;
                if (problems.has(path)) open.dataset.problem = problems.get(path);
                open.onclick = () => openFile(path);
                row.append(open,
                    action("↓", `Download ${path}`, () => downloadBlob(basename(path), vfs.readFile(path), "text/plain")),
                    action("✎", `Rename or move ${path}`, () => renamePath(path, false)),
                    action("×", `Delete ${path}`, () => deletePath(path, false)));
                rows.push(row);
            }
        };
        walk(buildTree(), 0);
        $("file-list").replaceChildren(...rows);
    }

    function render() { renderTree(); renderTabs(); }

    // ---- New, rename, delete -----------------------------------------------------------------

    async function newFile(folder = "") {
        const name = prompt(folder ? `New file in ${folder}/` : "New file (a path like lib/util.c makes folders):", "util.h");
        if (!name) return;
        const path = vfs.normalize(folder ? `${folder}/${name}` : name);
        if (!path) return;
        if (CPP_RE.test(path)) { ctx.status("the playground is C only; wasmicc++ is experimental and command-line only"); return; }
        if (vfs.readFile(path) !== null) { openFile(path); return; }
        await vfs.writeFile(path, starterText(path));
        settings.folders = settings.folders.filter((f) => !path.startsWith(f + "/"));
        openFile(path);
    }

    function newFolder(parent = "") {
        const name = prompt("New folder name:", "lib");
        if (!name) return;
        const path = vfs.normalize(parent ? `${parent}/${name}` : name);
        if (!path) return;
        if (!settings.folders.includes(path)) settings.folders.push(path);
        ctx.save();
        renderTree();
    }

    async function renamePath(path, isFolder) {
        const to = vfs.normalize(prompt(`Rename or move ${path} to:`, path) || "");
        if (!to || to === path) return;
        try {
            const moves = await vfs.rename(path, to);
            for (const [a, b] of moves) {
                editor.rename(a, b);
                settings.tabs = settings.tabs.map((t) => (t === a ? b : t));
                if (settings.active === a) settings.active = b;
            }
        } catch (err) {
            ctx.status(`could not rename: ${err.message}`);
            return;
        }
        if (isFolder) {
            const move = (f) => (f === path ? to : f.startsWith(path + "/") ? to + f.slice(path.length) : f);
            settings.folders = settings.folders.map(move);
            settings.collapsed = settings.collapsed.map(move);
            if (!vfs.listFiles().some((f) => f.startsWith(to + "/")) && !settings.folders.includes(to)) settings.folders.push(to);
        }
        ctx.save();
        if (settings.active) openFile(settings.active); else render();
    }

    async function deletePath(path, isFolder) {
        const inside = isFolder ? vfs.listFiles().filter((f) => f.startsWith(path + "/")) : [path];
        const what = isFolder ? `the folder ${path}${inside.length ? ` and its ${inside.length} file${inside.length === 1 ? "" : "s"}` : ""}` : path;
        if (!confirm(`Delete ${what}?`)) return;
        for (const f of inside) {
            await vfs.deleteFile(f);
            editor.close(f);
            settings.tabs = settings.tabs.filter((t) => t !== f);
        }
        if (isFolder) settings.folders = settings.folders.filter((f) => f !== path && !f.startsWith(path + "/"));
        if (inside.includes(settings.active)) {
            const next = settings.tabs[0] || vfs.listFiles().find((f) => f.endsWith(".c"));
            if (next) { openFile(next); return; }
            settings.active = "";
            editor.open("", "");
        }
        ctx.save();
        render();
        if (!settings.active) { $("editor").hidden = true; $("editor-empty").hidden = false; }
    }

    // ---- Replacing, importing and downloading ------------------------------------------------

    /** Replaces the whole project with files ({ path: text }) and opens main.c or the first C file. */
    async function setProject(files, { open } = {}) {
        for (const f of vfs.listFiles()) editor.close(f);
        await vfs.clear();
        for (const [name, text] of Object.entries(files)) await vfs.writeFile(name, text);
        settings.tabs = [];
        settings.folders = [];
        settings.collapsed = [];
        problems = new Map();
        const names = vfs.listFiles();
        const first = open && names.includes(open) ? open
            : names.find((f) => basename(f) === "main.c") || names.find((f) => f.endsWith(".c")) || names[0];
        if (first) openFile(first); else { settings.active = ""; render(); }
        ctx.onReplaced?.(files);
    }

    /** Turns [{ path, bytes }] into text files; drops binaries, big files and a shared top folder. */
    function toTextFiles(entries) {
        const dec = new TextDecoder();
        const files = {};
        let skipped = 0;
        for (const { path, bytes } of entries) {
            const clean = vfs.normalize(path);
            if (!clean || clean.split("/").some((s) => s.startsWith(".") || SKIP_DIRS.has(s))) continue;
            if (bytes.length > MAX_FILE || !isText(bytes)) { skipped++; continue; }
            files[clean] = dec.decode(bytes);
        }
        // A zip of a folder usually has that folder at the top; drop it.
        const names = Object.keys(files);
        const top = names[0]?.split("/")[0];
        if (names.length && names.every((n) => n.includes("/") && n.split("/")[0] === top)) {
            for (const n of names) { files[n.slice(top.length + 1)] = files[n]; delete files[n]; }
        }
        return { files, skipped };
    }

    /**
     * Imports [{ path, bytes }]: a .zip replaces the project, other files are added (into folder).
     * replaceAll makes a set of plain files (an opened or dropped folder) replace the project too.
     */
    async function importEntries(entries, { folder = "", replaceAll = false, label = "" } = {}) {
        const zips = entries.filter((e) => /\.zip$/i.test(e.path));
        if (zips.length > 1) { ctx.status("import one .zip at a time"); return; }
        if (zips.length === 1 || replaceAll) {
            let list = entries;
            if (zips.length === 1) {
                try {
                    const unzipped = await readZip(zips[0].bytes);
                    list = Object.entries(unzipped).map(([path, bytes]) => ({ path, bytes }));
                } catch (err) { ctx.status(`could not read ${zips[0].path}: ${err.message}`); return; }
            }
            const { files, skipped } = toTextFiles(list);
            const n = Object.keys(files).length;
            if (!n) { ctx.status("nothing to import: no text files found"); return; }
            const what = label || basename(zips[0]?.path || "the folder");
            if (ctx.isDirty() && !confirm(`Replace the files in your project with ${what} (${n} file${n === 1 ? "" : "s"})?`)) return;
            settings.example = "";
            await setProject(files);
            ctx.status(`imported ${n} file${n === 1 ? "" : "s"} from ${what}${skipped ? `; skipped ${skipped} binary or large file${skipped === 1 ? "" : "s"}` : ""}`);
            return;
        }
        let added = 0, skipped = 0, last = "";
        for (const { path, bytes } of entries) {
            if (bytes.length > MAX_FILE || !isText(bytes)) { skipped++; continue; }
            const dest = vfs.normalize(folder ? `${folder}/${path}` : path);
            if (vfs.readFile(dest) !== null && !confirm(`Replace ${dest}?`)) continue;
            await vfs.writeFile(dest, new TextDecoder().decode(bytes));
            editor.close(dest);
            added++;
            last = dest;
        }
        if (last) openFile(last); else render();
        ctx.status(`added ${added} file${added === 1 ? "" : "s"}${skipped ? `; skipped ${skipped} binary or large file${skipped === 1 ? "" : "s"}` : ""}`);
    }

    async function fromFileList(list) {
        return Promise.all([...list].map(async (f) => ({ path: f.webkitRelativePath || f.name, bytes: new Uint8Array(await f.arrayBuffer()) })));
    }

    /** Reads dropped items, walking into dropped folders. */
    async function fromDataTransfer(dt) {
        const entries = [...dt.items].map((i) => i.webkitGetAsEntry?.()).filter(Boolean);
        if (!entries.length) return { list: await fromFileList(dt.files), hasFolder: false };
        const out = [];
        const readFile = (entry) => new Promise((res, rej) => entry.file(res, rej));
        const readDir = (dir) => new Promise((res, rej) => {
            const reader = dir.createReader(), all = [];
            const next = () => reader.readEntries((batch) => (batch.length ? (all.push(...batch), next()) : res(all)), rej);
            next();
        });
        const walk = async (entry, prefix) => {
            const path = prefix ? `${prefix}/${entry.name}` : entry.name;
            if (entry.isDirectory) {
                if (entry.name.startsWith(".") || SKIP_DIRS.has(entry.name)) return;
                for (const child of await readDir(entry)) await walk(child, path);
            } else {
                const f = await readFile(entry);
                out.push({ path, bytes: new Uint8Array(await f.arrayBuffer()) });
            }
        };
        for (const e of entries) await walk(e, "");
        return { list: out, hasFolder: entries.some((e) => e.isDirectory) };
    }

    async function openFolder() {
        if (typeof window.showDirectoryPicker !== "function") { ctx.status("opening a folder needs a Chromium-based browser; drop the folder on the file list instead"); return; }
        let dir;
        try { dir = await window.showDirectoryPicker(); } catch { return; }
        const list = [];
        const walk = async (dh, prefix) => {
            for await (const [name, handle] of dh.entries()) {
                const path = prefix ? `${prefix}/${name}` : name;
                if (handle.kind === "directory") {
                    if (!name.startsWith(".") && !SKIP_DIRS.has(name)) await walk(handle, path);
                } else {
                    const f = await handle.getFile();
                    if (f.size <= MAX_FILE) list.push({ path, bytes: new Uint8Array(await f.arrayBuffer()) });
                }
            }
        };
        await walk(dir, "");
        await importEntries(list, { replaceAll: true, label: dir.name });
    }

    async function downloadProject() {
        const files = Object.fromEntries(vfs.listFiles().map((f) => [f, vfs.readFile(f)]));
        const name = `${ctx.projectName()}.zip`;
        downloadBlob(name, await createZip(files), "application/zip");
        ctx.status(`downloaded ${name} (${Object.keys(files).length} files)`);
    }

    // ---- Wiring ------------------------------------------------------------------------------

    $("btn-new-file").onclick = () => newFile();
    $("btn-new-folder").onclick = () => newFolder();
    $("btn-open-dir").onclick = openFolder;
    $("btn-download").onclick = downloadProject;
    $("btn-import").onclick = () => $("import-input").click();
    $("import-input").onchange = async (e) => {
        const list = await fromFileList(e.target.files);
        e.target.value = "";
        await importEntries(list);
    };
    // Drop files, folders or a .zip on the file list or the editor.
    for (const zone of [document.querySelector(".pg-files"), document.querySelector(".pg-editor")]) {
        zone.addEventListener("dragover", (e) => {
            if (![...e.dataTransfer.types].includes("Files")) return;
            e.preventDefault();
            zone.classList.add("drop");
        });
        zone.addEventListener("dragleave", () => zone.classList.remove("drop"));
        zone.addEventListener("drop", async (e) => {
            e.preventDefault();
            zone.classList.remove("drop");
            const { list, hasFolder } = await fromDataTransfer(e.dataTransfer);
            await importEntries(list, { replaceAll: hasFolder && list.length > 0, label: "the dropped folder" });
        });
    }

    return {
        openFile, render, setProject, importEntries, downloadProject,
        /** Marks files with problems: { path: "error" | "warning" }. */
        setProblems(byPath) { problems = new Map(Object.entries(byPath)); render(); },
    };
}
