import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";

function makeBmp4x4() {
    // 4x4 24-bit uncompressed BMP (bottom-up, row stride 12 bytes)
    const hdrSize = 54;
    const pixelSize = 4 * 12;
    const buf = Buffer.alloc(hdrSize + pixelSize);
    buf.write("BM", 0);
    buf.writeUInt32LE(hdrSize + pixelSize, 2);
    buf.writeUInt32LE(hdrSize, 10);
    buf.writeUInt32LE(40, 14);
    buf.writeInt32LE(4, 18);
    buf.writeInt32LE(4, 22);
    buf.writeUInt16LE(1, 26);
    buf.writeUInt16LE(24, 28);
    buf.writeUInt32LE(pixelSize, 34);
    for (let y = 0; y < 4; y++) {
        for (let x = 0; x < 4; x++) {
            const off = hdrSize + y * 12 + x * 3;
            buf[off + 0] = (x * 40 + 10) & 0xff; // B
            buf[off + 1] = (y * 50 + 20) & 0xff; // G
            buf[off + 2] = ((x + y) * 30 + 5) & 0xff; // R
        }
    }
    return buf;
}

function crc32(bytes) {
    let c = 0xffffffff;
    for (let i = 0; i < bytes.length; i++) {
        c ^= bytes[i];
        for (let k = 0; k < 8; k++) {
            c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
        }
    }
    return (c ^ 0xffffffff) >>> 0;
}

function adler32(bytes) {
    let a = 1, b = 0;
    for (let i = 0; i < bytes.length; i++) {
        a = (a + bytes[i]) % 65521;
        b = (b + a) % 65521;
    }
    return ((b << 16) | a) >>> 0;
}

function pngChunk(type, data) {
    const len = Buffer.alloc(4);
    len.writeUInt32BE(data.length, 0);
    const typeBuf = Buffer.from(type, "ascii");
    const crcBuf = Buffer.alloc(4);
    crcBuf.writeUInt32BE(crc32(Buffer.concat([typeBuf, data])), 0);
    return Buffer.concat([len, typeBuf, data, crcBuf]);
}

function makePng4x4() {
    const sig = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(4, 0);
    ihdr.writeUInt32BE(4, 4);
    ihdr[8] = 8; // bit depth
    ihdr[9] = 6; // RGBA
    const raw = Buffer.alloc(4 * (1 + 4 * 4));
    for (let y = 0; y < 4; y++) {
        const rowOff = y * 17;
        raw[rowOff] = 0; // filter None
        for (let x = 0; x < 4; x++) {
            const p = rowOff + 1 + x * 4;
            raw[p + 0] = (x * 60 + 15) & 0xff;
            raw[p + 1] = (y * 60 + 25) & 0xff;
            raw[p + 2] = 0x80;
            raw[p + 3] = 0xff;
        }
    }
    // Uncompressed zlib stream
    const zlibHdr = Buffer.from([0x78, 0x01, 0x01]);
    const lenLE = Buffer.alloc(4);
    lenLE.writeUInt16LE(raw.length, 0);
    lenLE.writeUInt16LE((~raw.length) & 0xffff, 2);
    const adl = Buffer.alloc(4);
    adl.writeUInt32BE(adler32(raw), 0);
    const idat = Buffer.concat([zlibHdr, lenLE, raw, adl]);
    return Buffer.concat([sig, pngChunk("IHDR", ihdr), pngChunk("IDAT", idat), pngChunk("IEND", Buffer.alloc(0))]);
}

function makeJpeg8x8() {
    // Minimal valid 8x8 grayscale baseline JPEG (SOI, APP0, DQT, SOF0, DHT DC, DHT AC, SOS, 1 zero MCU, EOI)
    return Buffer.from([
        0xff, 0xd8, // SOI
        0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, // APP0
        0xff, 0xdb, 0x00, 0x43, 0x00, // DQT
        ...Array(64).fill(16),
        0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x08, 0x00, 0x08, 0x01, 0x01, 0x11, 0x00, // SOF0 8x8 grayscale
        0xff, 0xc4, 0x00, 0x14, 0x00, // DHT DC table 0: 1 code of length 1 (sym 0)
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xff, 0xc4, 0x00, 0x14, 0x10, // DHT AC table 0: 1 code of length 1 (sym 0x00 = EOB)
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00, // SOS
        0x00, // DC=0 (bit 0) + AC EOB=0 (bit 0) + pad 1s -> 0x3f? 0x00 is 00000000 -> DC=0, EOB=0
        0xff, 0xd9 // EOI
    ]);
}

export async function runStbTests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const ROOT = process.cwd();
    const libcInc = path.join(ROOT, "runtime", "libc", "include");
    const fixInc = path.join(ROOT, "tests", "fixtures");
    const libcOutDir = path.join(OUT_DIR, "libc_tests");
    const outDir = path.join(OUT_DIR, "stb_tests");
    fs.mkdirSync(outDir, { recursive: true });

    const driverC = path.join(outDir, "stb_driver.c");
    fs.writeFileSync(driverC,
        "#include <stdint.h>\n" +
        "#include <stdlib.h>\n" +
        "#ifdef __WASMICC__\n" +
        "#include <wasmicc.h>\n" +
        "#else\n" +
        "#define WASMICC_EXPORT(name) __attribute__((export_name(name)))\n" +
        "#endif\n" +
        "#define STB_IMAGE_IMPLEMENTATION\n" +
        "#define STBI_NO_STDIO\n" +
        "#define STBI_NO_THREAD_LOCALS\n" +
        "#include \"stb_image.h\"\n" +
        "\n" +
        "WASMICC_EXPORT(\"alloc_buf\")\n" +
        "uint8_t *alloc_buf(int32_t n) { return (uint8_t *)malloc((size_t)n); }\n" +
        "\n" +
        "WASMICC_EXPORT(\"decode_img\")\n" +
        "uint32_t decode_img(const uint8_t *buf, int32_t len) {\n" +
        "    int w = 0, h = 0, c = 0;\n" +
        "    uint8_t *px = stbi_load_from_memory(buf, len, &w, &h, &c, 4);\n" +
        "    if (!px) return 0u;\n" +
        "    uint32_t sum = (uint32_t)(w * 1000 + h * 10 + c);\n" +
        "    int total = w * h * 4;\n" +
        "    for (int i = 0; i < total; i++) {\n" +
        "        sum = (sum * 33u) ^ (uint32_t)px[i];\n" +
        "    }\n" +
        "    stbi_image_free(px);\n" +
        "    return sum;\n" +
        "}\n"
    );

    const libcObjs = ["malloc", "string", "ctype", "stdlib", "math", "stdio", "misc"].map(
        (n) => path.join(libcOutDir, `${n}.o`)
    );
    const zigObjs = ["malloc", "string", "ctype", "stdlib", "math", "stdio", "misc"].map(
        (n) => path.join(libcOutDir, `${n}_zig.o`)
    );

    const wWasm = path.join(outDir, "stb_wasmicc.wasm");
    const rW = spawnSync(WASMICC, ["-I", libcInc, "-I", fixInc, driverC, ...libcObjs, "-o", wWasm], { encoding: "utf8" });
    if (rW.status !== 0) {
        fail(`stb_image wasmicc compile/link failed:\n${rW.stderr}`);
        return;
    }
    const vW = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, wWasm], { encoding: "utf8" });
    if (vW.status !== 0) {
        fail(`stb_image wasmicc validate failed:\n${vW.stderr}`);
        return;
    }

    const zWasm = path.join(outDir, "stb_zig.wasm");
    const rZ = spawnSync(
        "zig",
        [
            "cc", "--target=wasm32-freestanding", "-nostdlib", "-fno-sanitize=undefined",
            "-Wl,--no-entry", "-Wl,--export=alloc_buf", "-Wl,--export=decode_img",
            "-I", libcInc, "-I", fixInc, driverC, ...zigObjs, "-o", zWasm
        ],
        { encoding: "utf8" }
    );
    if (rZ.status !== 0) {
        fail(`stb_image zig cc compile/link failed:\n${rZ.stderr}`);
        return;
    }

    const runDecode = async (wasmPath, imgBytes) => {
        const { instance } = await WebAssembly.instantiate(fs.readFileSync(wasmPath), {
            env: { wasmicc_read_fd: () => 0, wasmicc_write_fd: (_fd, _p, len) => len },
        });
        const ptr = instance.exports.alloc_buf(imgBytes.length);
        new Uint8Array(instance.exports.memory.buffer, ptr, imgBytes.length).set(imgBytes);
        return instance.exports.decode_img(ptr, imgBytes.length) >>> 0;
    };

    const fixtures = [
        { name: "bmp", data: makeBmp4x4() },
        { name: "png", data: makePng4x4() },
        { name: "jpeg", data: makeJpeg8x8() },
    ];

    for (const fx of fixtures) {
        const gotW = await runDecode(wWasm, fx.data);
        const gotZ = await runDecode(zWasm, fx.data);
        if (gotW === 0 || gotW !== gotZ) {
            fail(`stb_image ${fx.name} mismatch: wasmicc=${gotW}, zig=${gotZ}`);
        }
    }
}
