// The project files: kept in the browser's private file system (OPFS) when available, else in memory.
export class wasmicc_vfs {
    constructor(options = {}) {
        this.files = new Map();
        this.rootDir = null;
        this.backend = "memory";
        this.preferOpfs = options.preferOpfs !== false;
    }

    async init() {
        if (this.preferOpfs && typeof navigator !== "undefined" &&
            navigator.storage && typeof navigator.storage.getDirectory === "function") {
            try {
                const root = await navigator.storage.getDirectory();
                this.rootDir = await root.getDirectoryHandle("wasmicc_project", { create: true });
                this.backend = "opfs";
                await this.syncFromOpfs();
            } catch (_) {
                this.rootDir = null;
                this.backend = "memory";
            }
        }
        return this.backend;
    }

    normalize(relPath) {
        const clean = String(relPath || "").replace(/\\/g, "/").replace(/^\/+/, "");
        const parts = [];
        for (const seg of clean.split("/")) {
            if (!seg || seg === ".") continue;
            if (seg === "..") {
                if (parts.length > 0) parts.pop();
            } else {
                parts.push(seg);
            }
        }
        return parts.join("/");
    }

    async syncFromOpfs() {
        if (!this.rootDir) return;
        const walk = async (dirHandle, prefix) => {
            for await (const [name, handle] of dirHandle.entries()) {
                const rel = prefix ? `${prefix}/${name}` : name;
                if (handle.kind === "directory") {
                    await walk(handle, rel);
                } else if (handle.kind === "file") {
                    const file = await handle.getFile();
                    const text = await file.text();
                    this.files.set(rel, text);
                }
            }
        };
        await walk(this.rootDir, "");
    }

    /** Runs fn after every earlier disk operation on key, so OPFS never has two writers on one file. */
    queue(key, fn) {
        this.ops ||= new Map();
        const next = (this.ops.get(key) || Promise.resolve()).then(fn).catch(() => { /* disk errors keep the memory copy */ });
        this.ops.set(key, next);
        return next;
    }

    /** Opens the OPFS folder holding key, creating folders when create is true. */
    async dirFor(key, create) {
        const parts = key.split("/");
        let dir = this.rootDir;
        for (let i = 0; i < parts.length - 1; i++) dir = await dir.getDirectoryHandle(parts[i], { create });
        return { dir, name: parts[parts.length - 1] };
    }

    async writeFile(relPath, content) {
        const key = this.normalize(relPath);
        if (!key) throw new Error("empty path");
        const text = typeof content === "string" ? content : new TextDecoder().decode(content);
        this.files.set(key, text);
        if (this.rootDir) {
            // Rapid edits queue up; each queued write saves whatever the file holds by then.
            this.dirty ||= new Set();
            if (!this.dirty.has(key)) {
                this.dirty.add(key);
                await this.queue(key, async () => {
                    this.dirty.delete(key);
                    if (!this.files.has(key)) return;
                    const { dir, name } = await this.dirFor(key, true);
                    const writable = await (await dir.getFileHandle(name, { create: true })).createWritable();
                    await writable.write(this.files.get(key));
                    await writable.close();
                });
            }
        }
        return key;
    }

    readFile(relPath) {
        const key = this.normalize(relPath);
        return this.files.has(key) ? this.files.get(key) : null;
    }

    async deleteFile(relPath) {
        const key = this.normalize(relPath);
        this.files.delete(key);
        if (this.rootDir) {
            await this.queue(key, async () => {
                if (this.files.has(key)) return; // written again since
                const { dir, name } = await this.dirFor(key, false);
                await dir.removeEntry(name);
            });
        }
    }

    listFiles() {
        return Array.from(this.files.keys()).sort();
    }

    toVirtualFilesMap(mountRoot = "/project") {
        const out = {};
        const prefix = mountRoot.replace(/\/+$/, "");
        for (const [k, v] of this.files.entries()) {
            out[`${prefix}/${k}`] = v;
        }
        return out;
    }

    /** Moves a file, or every file under a folder, from one path to another. Returns [[old, new], ...]. */
    async rename(from, to) {
        const src = this.normalize(from), dst = this.normalize(to);
        if (!src || !dst || src === dst) return [];
        const moves = [];
        for (const name of this.listFiles()) {
            if (name === src) moves.push([name, dst]);
            else if (name.startsWith(src + "/")) moves.push([name, dst + name.slice(src.length)]);
        }
        for (const [a, b] of moves) {
            if (this.files.has(b)) throw new Error(`${b} already exists`);
        }
        for (const [a, b] of moves) {
            const text = this.files.get(a);
            await this.deleteFile(a);
            await this.writeFile(b, text);
        }
        return moves;
    }

    /** Removes every file. */
    async clear() {
        for (const name of this.listFiles()) await this.deleteFile(name);
    }

    /** Copies the files of a local folder in; accept(path) picks which files. Returns the count. */
    async importDirectoryHandle(dirHandle, accept = () => true) {
        if (!dirHandle) return 0;
        let count = 0;
        const walk = async (dh, prefix) => {
            for await (const [name, handle] of dh.entries()) {
                const rel = prefix ? `${prefix}/${name}` : name;
                if (handle.kind === "directory") {
                    if (!name.startsWith(".")) await walk(handle, rel);
                } else if (handle.kind === "file" && accept(rel)) {
                    const file = await handle.getFile();
                    await this.writeFile(rel, await file.text());
                    count++;
                }
            }
        };
        await walk(dirHandle, "");
        return count;
    }
}
