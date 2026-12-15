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

    async writeFile(relPath, content) {
        const key = this.normalize(relPath);
        if (!key) throw new Error("empty path");
        const text = typeof content === "string" ? content : new TextDecoder().decode(content);
        this.files.set(key, text);
        if (this.rootDir) {
            const parts = key.split("/");
            let dir = this.rootDir;
            for (let i = 0; i < parts.length - 1; i++) {
                dir = await dir.getDirectoryHandle(parts[i], { create: true });
            }
            const fh = await dir.getFileHandle(parts[parts.length - 1], { create: true });
            const writable = await fh.createWritable();
            await writable.write(text);
            await writable.close();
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
            const parts = key.split("/");
            let dir = this.rootDir;
            try {
                for (let i = 0; i < parts.length - 1; i++) {
                    dir = await dir.getDirectoryHandle(parts[i], { create: false });
                }
                await dir.removeEntry(parts[parts.length - 1]);
            } catch (_) {
                // Ignore if already absent
            }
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
