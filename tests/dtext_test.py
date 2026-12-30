"""Run the production dtext pixel expansion and buffer in a native Windows host fixture."""

import ctypes
from pathlib import Path
import subprocess


root = Path(__file__).resolve().parents[1]
out = root / "out" / "dtext-tests"
out.mkdir(parents=True, exist_ok=True)
source = (root / "src" / "unity.cpp").read_text(encoding="utf-8")
buffer = source[source.index("struct DtRgbaBuffer {"):source.index("static DtRgbaBuffer g_dtRgba;")]
expand = source[source.index("static void dtExpandAlphaToColor32FlipY("):source.index("static void dtRender(DText& e) {")]

fixture = r'''
using size_t = __SIZE_TYPE__;
using uint32_t = __UINT32_TYPE__;

static unsigned char blocks[4];
static int allocated;
static int freed;
static void* lastFreed;
static size_t lastSize;
static bool failAlloc;
static void* malloc(size_t bytes) {
    lastSize = bytes;
    if (failAlloc || allocated == sizeof(blocks)) return nullptr;
    return &blocks[allocated++];
}
static void free(void* ptr) {
    if (ptr) {
        freed++;
        lastFreed = ptr;
    }
}
'''

checks = r'''
static uint32_t randomState = 0x17a29b83;
static uint32_t randomWord() {
    randomState = randomState * 1664525u + 1013904223u;
    return randomState;
}

static bool equalPixels(int width, int height) {
    static unsigned char alpha[4096 * 7];
    static unsigned char rgba[sizeof(alpha) * 4];
    static unsigned char expected[sizeof(rgba)];
    static unsigned char actual[sizeof(rgba)];
    int count = width * height;
    for (int pixel = 0; pixel < count; pixel++) {
        alpha[pixel] = pixel == 0 ? 0 : pixel == count - 1 ? 255 : randomWord() >> 24;
        rgba[pixel * 4] = rgba[pixel * 4 + 1] = rgba[pixel * 4 + 2] = 255;
        rgba[pixel * 4 + 3] = alpha[pixel];
    }
    int stride = width * 4;
    for (int row = 0; row < height; row++)
        for (int byte = 0; byte < stride; byte++)
            expected[row * stride + byte] = rgba[(height - 1 - row) * stride + byte];
    for (int byte = 0; byte < count * 4; byte++) actual[byte] = expected[byte] ^ 255;
    dtExpandAlphaToColor32FlipY(actual, alpha, width, height);
    for (int byte = 0; byte < count * 4; byte++)
        if (actual[byte] != expected[byte]) return false;
    return true;
}

extern "C" __declspec(dllexport) int pixelChecks() {
    if (!equalPixels(1, 1) || !equalPixels(7, 1) || !equalPixels(1, 8)) return 1;
    if (!equalPixels(3, 2) || !equalPixels(3, 5) || !equalPixels(4, 6) || !equalPixels(4, 5)) return 2;
    if (!equalPixels(4096, 7) || !equalPixels(4096, 1)) return 3;
    for (int trial = 0; trial < 64; trial++) {
        int width = 1 + (randomWord() >> 24);
        int height = 1 + (randomWord() >> 25);
        if (width * height > 4096 * 7) height /= 2;
        if (!equalPixels(width, height)) return 4;
    }
    return 0;
}

extern "C" __declspec(dllexport) int bufferChecks() {
    DtRgbaBuffer buffer;
    constexpr size_t limit = 4 * 1024 * 1024;
    if (buffer.acquire(0) || allocated) return 1;
    if (buffer.acquire(32) != &blocks[0] || lastSize != 32 || buffer.capacity != 32) return 2;
    if (buffer.acquire(16) != &blocks[0] || buffer.acquire(32) != &blocks[0] || allocated != 1 || freed) return 3;
    failAlloc = true;
    if (buffer.acquire(64) || buffer.data != &blocks[0] || buffer.capacity != 32 || freed) return 4;
    failAlloc = false;
    if (buffer.acquire(limit) != &blocks[1] || lastSize != limit || lastFreed != &blocks[0]) return 5;
    buffer.releaseOversized();
    if (buffer.capacity != limit || buffer.data != &blocks[1] || freed != 1) return 6;
    if (buffer.acquire(limit + 4) != &blocks[2] || lastSize != limit + 4 || lastFreed != &blocks[1]) return 7;
    buffer.releaseOversized();
    if (buffer.capacity || buffer.data || freed != 3 || lastFreed != &blocks[2]) return 8;
    if (buffer.acquire(16) != &blocks[3] || buffer.capacity != 16 || lastSize != 16) return 9;
    return 0;
}
'''

cpp = out / "dtext_fixture.cpp"
dll = out / "dtext_fixture.dll"
cpp.write_text(fixture + buffer + expand + checks, encoding="utf-8")
subprocess.run([
    r"C:\Program Files\LLVM\bin\clang++.exe", "--target=x86_64-pc-windows-msvc",
    "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-shared", "-nostdlib",
    "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-fuse-ld=lld", str(cpp),
    "-Wl,/noentry", "-o", str(dll),
], check=True)
lib = ctypes.CDLL(str(dll))
for name in ("pixelChecks", "bufferChecks"):
    result = getattr(lib, name)()
    if result:
        raise SystemExit(f"FAIL: {name}, case {result}")
    print(f"PASS: {name}")
