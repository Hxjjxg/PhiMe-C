// Pure, freestanding AArch64 ELF64 completeness checker and SHA-256 integrity trailer verifier.
// Shared by src/update.cpp, android/loader.cpp, and host unit tests.
//
// Trailer format appended by build_android.ps1 after llvm-strip (56 bytes at EOF):
//   [0..7]   "PHIMEEND" (8 bytes)
//   [8..15]  uint64_t little-endian payloadLen (= ELF bytes before this trailer)
//   [16..47] SHA-256 digest of bytes [0 .. payloadLen)
//   [48..55] "ENDPHIME" (8 bytes)
#pragma once
#if !defined(PM_RTLD_NOW)
#include <stddef.h>
#include <stdint.h>
#endif

namespace pmverify {

static constexpr size_t kTrailerSize = 56;
static constexpr char kTrailerMagicA[8] = {'P', 'H', 'I', 'M', 'E', 'E', 'N', 'D'};
static constexpr char kTrailerMagicB[8] = {'E', 'N', 'D', 'P', 'H', 'I', 'M', 'E'};

inline uint16_t rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline uint64_t rd64(const uint8_t* p) {
    return static_cast<uint64_t>(rd32(p)) | (static_cast<uint64_t>(rd32(p + 4)) << 32);
}

inline bool rangeWithin(uint64_t off, uint64_t sz, uint64_t limit) {
    return off <= limit && sz <= limit - off;
}

struct Sha256 {
    uint32_t s[8];
    uint64_t total;
    uint8_t buf[64];
    size_t len;

    void init() {
        s[0] = 0x6a09e667u; s[1] = 0xbb67ae85u; s[2] = 0x3c6ef372u; s[3] = 0xa54ff53au;
        s[4] = 0x510e527fu; s[5] = 0x9b05688cu; s[6] = 0x1f83d9abu; s[7] = 0x5be0cd19u;
        total = 0;
        len = 0;
    }

    static inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); }

    void compress(const uint8_t block[64]) {
        static const uint32_t K[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
                   (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = s[0], b = s[1], c = s[2], d = s[3], e = s[4], f = s[5], g = s[6], h = s[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = h + S1 + ch + K[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        s[0] += a; s[1] += b; s[2] += c; s[3] += d;
        s[4] += e; s[5] += f; s[6] += g; s[7] += h;
    }

    void update(const uint8_t* data, size_t n) {
        total += n;
        while (n > 0) {
            if (len == 0 && n >= 64) {
                compress(data);
                data += 64;
                n -= 64;
                continue;
            }
            size_t take = 64 - len;
            if (take > n) take = n;
            for (size_t i = 0; i < take; ++i) buf[len + i] = data[i];
            len += take;
            data += take;
            n -= take;
            if (len == 64) {
                compress(buf);
                len = 0;
            }
        }
    }

    void finish(uint8_t out[32]) {
        uint64_t bits = total * 8ull;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (len != 56) update(&zero, 1);
        uint8_t lenBe[8];
        for (int i = 0; i < 8; ++i) lenBe[7 - i] = static_cast<uint8_t>((bits >> (i * 8)) & 0xFFu);
        update(lenBe, 8);
        for (int i = 0; i < 8; ++i) {
            out[i * 4] = static_cast<uint8_t>((s[i] >> 24) & 0xFFu);
            out[i * 4 + 1] = static_cast<uint8_t>((s[i] >> 16) & 0xFFu);
            out[i * 4 + 2] = static_cast<uint8_t>((s[i] >> 8) & 0xFFu);
            out[i * 4 + 3] = static_cast<uint8_t>(s[i] & 0xFFu);
        }
    }
};

struct TrailerInfo {
    bool present = false;
    uint64_t payloadLen = 0;
    uint8_t sha256[32] = {};
};

inline bool parseTrailer(const uint8_t tail[kTrailerSize], TrailerInfo& out) {
    out = TrailerInfo{};
    for (int i = 0; i < 8; ++i) {
        if (tail[i] != static_cast<uint8_t>(kTrailerMagicA[i])) return false;
        if (tail[48 + i] != static_cast<uint8_t>(kTrailerMagicB[i])) return false;
    }
    out.present = true;
    out.payloadLen = rd64(tail + 8);
    for (int i = 0; i < 32; ++i) out.sha256[i] = tail[16 + i];
    return true;
}

inline bool digestsEqual(const uint8_t a[32], const uint8_t b[32]) {
    uint8_t diff = 0;
    for (int i = 0; i < 32; ++i) diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    return diff == 0;
}

enum VerifyStatus : uint8_t {
    VERIFY_OK = 0,
    VERIFY_NOT_ELF = 1,
    VERIFY_IO_ERR = 2,
    VERIFY_TRUNCATED_ELF = 3,
    VERIFY_BAD_TRAILER = 4,
    VERIFY_DIGEST_MISMATCH = 5,
    VERIFY_MISSING_TRAILER = 6,
};

struct VerifyResult {
    VerifyStatus status = VERIFY_IO_ERR;
    bool hasTrailer = false;
    uint64_t elfEnd = 0;
};

// Streaming matcher for the 18-byte marker "PhiMeModTrailer:v1" embedded in new-format .so payloads.
// Prefix and suffix are checked separately so this header never emits the contiguous 18-byte tag in .rodata.
struct TrailerTagScanner {
    size_t matched = 0;
    bool found = false;

    void feed(const uint8_t* data, size_t n) {
        static constexpr char kPrefix[16] = {
            'P', 'h', 'i', 'M', 'e', 'M', 'o', 'd', 'T', 'r', 'a', 'i', 'l', 'e', 'r', ':'
        };
        if (found) return;
        for (size_t i = 0; i < n; ++i) {
            uint8_t b = data[i];
            auto expectedAt = [&](size_t pos) -> uint8_t {
                if (pos < 16) return static_cast<uint8_t>(kPrefix[pos]);
                return pos == 16 ? static_cast<uint8_t>('v') : static_cast<uint8_t>('1');
            };
            if (b == expectedAt(matched)) {
                ++matched;
                if (matched == 18) {
                    found = true;
                    return;
                }
            } else {
                matched = (b == static_cast<uint8_t>(kPrefix[0])) ? 1 : 0;
            }
        }
    }
};

// Reader callback: returns true iff exactly `len` bytes were read from `offset` into `dst`.
typedef bool (*ReadAtFn)(void* ctx, uint64_t offset, uint8_t* dst, size_t len);

// Validate an AArch64 ELF64 shared object's structural completeness against `elfSize`.
// Checks header, program headers (PT_LOAD + PT_DYNAMIC + p_offset+p_filesz <= elfSize),
// and section headers (table + all non-SHT_NOBITS sections <= elfSize).
inline VerifyStatus verifyElf64Complete(uint64_t elfSize, ReadAtFn readAt, void* ctx, uint64_t* outElfEnd = nullptr) {
    if (outElfEnd) *outElfEnd = 0;
    if (elfSize < 64) return VERIFY_NOT_ELF;
    uint8_t eh[64];
    if (!readAt(ctx, 0, eh, 64)) return VERIFY_IO_ERR;
    // ELF64, little-endian, version 1, ET_DYN (3), EM_AARCH64 (183)
    if (eh[0] != 0x7F || eh[1] != 'E' || eh[2] != 'L' || eh[3] != 'F' ||
        eh[4] != 2 || eh[5] != 1 || eh[6] != 1 ||
        rd16(eh + 16) != 3 || rd16(eh + 18) != 183) {
        return VERIFY_NOT_ELF;
    }
    uint64_t phoff = rd64(eh + 32);
    uint64_t shoff = rd64(eh + 40);
    uint16_t ehsize = rd16(eh + 52);
    uint16_t phentsize = rd16(eh + 54);
    uint16_t phnum = rd16(eh + 56);
    uint16_t shentsize = rd16(eh + 58);
    uint16_t shnum = rd16(eh + 60);
    uint16_t shstrndx = rd16(eh + 62);

    if (ehsize < 64 || phentsize < 56 || phnum == 0 || phnum > 256 || phoff < 64) return VERIFY_TRUNCATED_ELF;
    uint64_t phTotal = static_cast<uint64_t>(phentsize) * static_cast<uint64_t>(phnum);
    if (!rangeWithin(phoff, phTotal, elfSize)) return VERIFY_TRUNCATED_ELF;

    uint64_t maxEnd = phoff + phTotal;
    bool hasLoad = false, hasDynamic = false;
    for (uint16_t i = 0; i < phnum; ++i) {
        uint8_t ph[56];
        if (!readAt(ctx, phoff + static_cast<uint64_t>(i) * phentsize, ph, 56)) return VERIFY_IO_ERR;
        uint32_t ptype = rd32(ph + 0);
        uint64_t poff = rd64(ph + 8);
        uint64_t pfilesz = rd64(ph + 32);
        if (ptype == 1u) hasLoad = true;     // PT_LOAD
        if (ptype == 2u) hasDynamic = true;  // PT_DYNAMIC
        if (pfilesz > 0) {
            if (!rangeWithin(poff, pfilesz, elfSize)) return VERIFY_TRUNCATED_ELF;
            if (poff + pfilesz > maxEnd) maxEnd = poff + pfilesz;
        }
    }
    if (!hasLoad || !hasDynamic) return VERIFY_TRUNCATED_ELF;

    if (shoff != 0 || shnum != 0) {
        if (shentsize < 64 || shnum == 0 || shnum > 4096) return VERIFY_TRUNCATED_ELF;
        if (shstrndx != 0 && shstrndx >= shnum) return VERIFY_TRUNCATED_ELF;
        uint64_t shTotal = static_cast<uint64_t>(shentsize) * static_cast<uint64_t>(shnum);
        if (!rangeWithin(shoff, shTotal, elfSize)) return VERIFY_TRUNCATED_ELF;
        if (shoff + shTotal > maxEnd) maxEnd = shoff + shTotal;
        for (uint16_t i = 0; i < shnum; ++i) {
            uint8_t sh[64];
            if (!readAt(ctx, shoff + static_cast<uint64_t>(i) * shentsize, sh, 64)) return VERIFY_IO_ERR;
            uint32_t shtype = rd32(sh + 4);
            uint64_t shOff = rd64(sh + 24);
            uint64_t shSz = rd64(sh + 32);
            if (shtype != 8u /* SHT_NOBITS */ && shSz > 0) {
                if (!rangeWithin(shOff, shSz, elfSize)) return VERIFY_TRUNCATED_ELF;
                if (shOff + shSz > maxEnd) maxEnd = shOff + shSz;
            }
        }
    }
    if (outElfEnd) *outElfEnd = maxEnd;
    return VERIFY_OK;
}

// Verify a complete .so file (ELF64 completeness + SHA-256 trailer).
// New-format builds carry "PhiMeModTrailer:v1" in the ELF and MUST have a valid trailer.
// Legacy pre-trailer builds are accepted only when no trailing/corrupted trailer bytes exist after elfEnd
// and `requireTrailer` is false.
inline VerifyResult verifySharedObject(uint64_t fileSize, ReadAtFn readAt, void* ctx,
                                       const uint8_t* precomputedDigest = nullptr,
                                       bool requireTrailer = false) {
    VerifyResult res{};
    if (fileSize < 64) {
        res.status = VERIFY_NOT_ELF;
        return res;
    }

    TrailerInfo tr{};
    if (fileSize >= 64 + kTrailerSize) {
        uint8_t tail[kTrailerSize];
        if (!readAt(ctx, fileSize - kTrailerSize, tail, kTrailerSize)) {
            res.status = VERIFY_IO_ERR;
            return res;
        }
        parseTrailer(tail, tr);
    }

    uint64_t elfSize = fileSize;
    if (tr.present) {
        res.hasTrailer = true;
        if (tr.payloadLen + kTrailerSize != fileSize) {
            res.status = VERIFY_BAD_TRAILER;
            return res;
        }
        elfSize = tr.payloadLen;
    }

    uint64_t elfEnd = 0;
    VerifyStatus es = verifyElf64Complete(elfSize, readAt, ctx, &elfEnd);
    res.elfEnd = elfEnd;
    if (es != VERIFY_OK) {
        res.status = es;
        return res;
    }

    if (!tr.present) {
        // Reject any trailing or corrupted trailer bytes appended after elfEnd (including a 56-byte trailer
        // whose trailing magic was damaged, a truncated trailer, or extra garbage).
        if (elfEnd > 0 && elfEnd < fileSize) {
            uint64_t rem = fileSize - elfEnd;
            if (rem >= 16) {
                res.status = VERIFY_BAD_TRAILER;
                return res;
            }
            uint8_t tailRem[16];
            size_t n = static_cast<size_t>(rem);
            if (!readAt(ctx, elfEnd, tailRem, n)) {
                res.status = VERIFY_IO_ERR;
                return res;
            }
            for (size_t i = 0; i < n; ++i) {
                if (tailRem[i] != 0) {
                    res.status = VERIFY_BAD_TRAILER;
                    return res;
                }
            }
        }
        if (requireTrailer) {
            res.status = VERIFY_MISSING_TRAILER;
            return res;
        }
        // Check if this ELF is a new-format release that mandates a SHA-256 trailer.
        TrailerTagScanner scanner;
        uint8_t buf[4096];
        uint64_t off = 0;
        while (off < elfSize && !scanner.found) {
            uint64_t left = elfSize - off;
            size_t chunk = left > sizeof(buf) ? sizeof(buf) : static_cast<size_t>(left);
            if (!readAt(ctx, off, buf, chunk)) {
                res.status = VERIFY_IO_ERR;
                return res;
            }
            scanner.feed(buf, chunk);
            off += chunk;
        }
        if (scanner.found) {
            res.status = VERIFY_MISSING_TRAILER;
            return res;
        }
    }

    if (tr.present) {
        uint8_t digest[32];
        if (precomputedDigest) {
            for (int i = 0; i < 32; ++i) digest[i] = precomputedDigest[i];
        } else {
            Sha256 h;
            h.init();
            uint8_t buf[4096];
            uint64_t off = 0;
            while (off < tr.payloadLen) {
                uint64_t left = tr.payloadLen - off;
                size_t chunk = left > sizeof(buf) ? sizeof(buf) : static_cast<size_t>(left);
                if (!readAt(ctx, off, buf, chunk)) {
                    res.status = VERIFY_IO_ERR;
                    return res;
                }
                h.update(buf, chunk);
                off += chunk;
            }
            h.finish(digest);
        }
        if (!digestsEqual(digest, tr.sha256)) {
            res.status = VERIFY_DIGEST_MISMATCH;
            return res;
        }
    }

    res.status = VERIFY_OK;
    return res;
}

}  // namespace pmverify
