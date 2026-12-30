#include "zip.h"

namespace {
static uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | (uint16_t(p[1]) << 8)); }
static uint32_t le32(const uint8_t* p) { return le16(p) | (uint32_t(le16(p + 2)) << 16); }
static bool fits(uint32_t pos, uint32_t n, uint32_t end) { return pos <= end && n <= end - pos; }
static uint32_t crc32(const uint8_t* p, uint32_t n) {
    uint32_t table[256];
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t v = i;
        for (int j = 0; j < 8; ++j) v = (v >> 1) ^ ((0u - (v & 1)) & 0xedb88320u);
        table[i] = v;
    }
    uint32_t v = ~0u;
    for (uint32_t i = 0; i < n; ++i) v = table[(v ^ p[i]) & 255] ^ (v >> 8);
    return ~v;
}

struct Bits {
    const uint8_t* p;
    uint32_t size, pos, value;
    int count;
    bool ok;
    uint32_t get(int n) {
        while (count < n) {
            if (pos == size) { ok = false; return 0; }
            value |= uint32_t(p[pos++]) << count;
            count += 8;
        }
        uint32_t v = value & ((1u << n) - 1);
        value >>= n;
        count -= n;
        return v;
    }
};
struct Huffman {
    uint16_t count[16], symbols[288];
    bool build(const uint8_t* lengths, int n, bool codeTree = false) {
        memset(count, 0, sizeof(count));
        for (int i = 0; i < n; ++i) {
            if (lengths[i] > 15) return false;
            ++count[lengths[i]];
        }
        int left = 1;
        for (int i = 1; i <= 15; ++i) {
            left = left * 2 - count[i];
            if (left < 0) return false;
        }
        // Only a single one-bit symbol (or an unused distance tree) may be incomplete.
        if (left && (codeTree || n - count[0] > 1 || (count[1] != 1 && count[0] != n))) return false;
        uint16_t offsets[16] = {};
        for (int i = 1; i < 15; ++i) offsets[i + 1] = offsets[i] + count[i];
        for (int i = 0; i < n; ++i) if (lengths[i]) symbols[offsets[lengths[i]]++] = uint16_t(i);
        return true;
    }
    int decode(Bits& b) const {
        unsigned code = 0, first = 0, index = 0;
        for (int len = 1; len <= 15; ++len) {
            code |= b.get(1);
            if (!b.ok) return -1;
            if (code >= first && code - first < count[len]) return symbols[index + code - first];
            index += count[len];
            first = (first + count[len]) << 1;
            code <<= 1;
        }
        return -1;
    }
};

static bool inflate(const uint8_t* src, uint32_t size, uint8_t* dst, uint32_t cap) {
    Bits b = {src, size, 0, 0, 0, true};
    uint32_t used = 0;
    bool final;
    do {
        final = b.get(1) != 0;
        unsigned type = b.get(2);
        if (!b.ok || type == 3) return false;
        if (type == 0) {
            b.get(b.count & 7);
            uint32_t n = b.get(16), inv = b.get(16);
            if (!b.ok || (n ^ inv) != 65535 || n > cap - used || !fits(b.pos, n, size)) return false;
            memcpy(dst + used, src + b.pos, n);
            b.pos += n;
            used += n;
            continue;
        }
        Huffman lit, dist;
        uint8_t lengths[320] = {};
        if (type == 1) {
            for (int i = 0; i < 288; ++i) lengths[i] = uint8_t(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
            if (!lit.build(lengths, 288)) return false;
            for (int i = 0; i < 32; ++i) lengths[i] = 5;
            if (!dist.build(lengths, 32)) return false;
        } else {
            int nl = int(b.get(5)) + 257, nd = int(b.get(5)) + 1, nc = int(b.get(4)) + 4;
            if (!b.ok || nl > 286) return false;
            static const uint8_t order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            uint8_t codes[19] = {};
            for (int i = 0; i < nc; ++i) codes[order[i]] = uint8_t(b.get(3));
            Huffman tree;
            if (!b.ok || !tree.build(codes, 19, true)) return false;
            int i = 0;
            while (i < nl + nd) {
                int c = tree.decode(b), repeat = 1;
                uint8_t value;
                if (c < 0) return false;
                if (c <= 15) value = uint8_t(c);
                else {
                    if (c == 16 && i == 0) return false;
                    value = c == 16 ? lengths[i - 1] : 0;
                    repeat = c == 16 ? int(b.get(2)) + 3 : c == 17 ? int(b.get(3)) + 3 : int(b.get(7)) + 11;
                }
                if (!b.ok || repeat > nl + nd - i) return false;
                while (repeat--) lengths[i++] = value;
            }
            if (!lengths[256] || !lit.build(lengths, nl) || !dist.build(lengths + nl, nd)) return false;
        }
        static const uint16_t bases[29] = {
            3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
        };
        static const uint8_t extras[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
        static const uint16_t db[30] = {
            1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
        };
        for (;;) {
            int c = lit.decode(b);
            if (c < 0 || c > 285) return false;
            if (c == 256) break;
            if (c < 256) {
                if (used == cap) return false;
                dst[used++] = uint8_t(c);
            } else {
                uint32_t len = bases[c - 257] + b.get(extras[c - 257]);
                int d = dist.decode(b);
                if (d < 0 || d >= 30) return false;
                int ex = d < 4 ? 0 : d / 2 - 1;
                uint32_t distance = db[d] + b.get(ex);
                if (!b.ok || distance > used || len > cap - used) return false;
                for (uint32_t j = 0; j < len; ++j) { dst[used] = dst[used - distance]; ++used; }
            }
        }
    } while (!final);
    return b.ok && used == cap && b.pos == size;
}

static bool fail(char* err, int cap, const char* text) {
    if (err && cap > 0) snprintf(err, size_t(cap), "%s", text);
    return false;
}
static bool small64(const uint8_t* p, uint32_t& v, char* err, int cap) {
    if (le32(p + 4)) return fail(err, cap, "too big: ZIP64 value exceeds 32 bits");
    v = le32(p);
    return true;
}
// Read only the ZIP64 values represented by sentinel fields, in their prescribed order.
static bool extra(const uint8_t* p, uint32_t n, uint32_t& usize, uint32_t& csize,
                  uint32_t* offset, bool disk64, char* err, int cap) {
    bool needU = usize == ~0u, needC = csize == ~0u, needO = offset && *offset == ~0u;
    bool found = false;
    while (n) {
        if (n < 4 || le16(p + 2) > n - 4) return fail(err, cap, "corrupt: ZIP extra field truncated");
        uint32_t len = le16(p + 2);
        if (le16(p) == 1 && (needU || needC || needO || disk64)) {
            if (found) return fail(err, cap, "corrupt: duplicate ZIP64 extra field");
            found = true;
            const uint8_t* v = p + 4;
            uint32_t left = len;
            uint32_t* values[3] = {needU ? &usize : nullptr, needC ? &csize : nullptr, needO ? offset : nullptr};
            for (int i = 0; i < 3; ++i) if (values[i]) {
                if (left < 8) return fail(err, cap, "corrupt: ZIP64 extra field truncated");
                if (!small64(v, *values[i], err, cap)) return false;
                v += 8; left -= 8;
            }
            if (disk64 && (left < 4 || le32(v))) return fail(err, cap, "unsupported: split ZIP64");
        }
        p += 4 + len; n -= 4 + len;
    }
    if ((needU || needC || needO || disk64) && !found)
        return fail(err, cap, "unsupported: ZIP64 marker without extra field");
    return true;
}
static bool directory(const uint8_t* data, uint32_t size, ZipArchive* z, char* err, int cap) {
    if (!data || size < 4) return fail(err, cap, "not zip: signature missing");
    uint32_t end = size >= 22 ? size - 22 : 0, start = size > 65557 ? size - 65557 : 0;
    bool found = false;
    if (size >= 22) for (uint32_t i = end;; --i) {
        if (le32(data + i) == 0x06054b50 && le16(data + i + 20) == size - i - 22) {
            end = i; found = true; break;
        }
        if (i == start) break;
    }
    if (!found) {
        uint32_t sig = le32(data);
        return fail(err, cap, sig == 0x04034b50 || sig == 0x06054b50 || sig == 0x02014b50 || sig == 0x06064b50
                    ? "corrupt: ZIP end of central directory missing" : "not zip: end of central directory missing");
    }
    const uint8_t* e = data + end;
    uint32_t count = le16(e + 10), cd = le32(e + 16), len = le32(e + 12), cdEnd = end;
    if (le16(e + 4) || le16(e + 6) || le16(e + 8) != count)
        return fail(err, cap, "unsupported: multi-disk ZIP");
    bool locator = end >= 20 && le32(e - 20) == 0x07064b50;
    if (locator) {
        const uint8_t* l = e - 20;
        uint32_t pos;
        if (le32(l + 4) || le32(l + 16) != 1) return fail(err, cap, "unsupported: multi-disk ZIP64");
        if (!small64(l + 8, pos, err, cap)) return false;
        if (!fits(pos, 56, end - 20) || le32(data + pos) != 0x06064b50)
            return fail(err, cap, "corrupt: ZIP64 directory record");
        const uint8_t* r = data + pos;
        uint32_t record, diskCount, total, length, offset;
        if (!small64(r + 4, record, err, cap) || !small64(r + 24, diskCount, err, cap) ||
            !small64(r + 32, total, err, cap) || !small64(r + 40, length, err, cap) ||
            !small64(r + 48, offset, err, cap)) return false;
        if (record < 44 || !fits(pos + 12, record, end - 20) || pos + 12 + record != end - 20)
            return fail(err, cap, "corrupt: ZIP64 directory record bounds");
        if (le32(r + 16) || le32(r + 20) || diskCount != total)
            return fail(err, cap, "unsupported: multi-disk ZIP64");
        if ((count != 65535 && count != total) || (cd != ~0u && cd != offset) || (len != ~0u && len != length))
            return fail(err, cap, "corrupt: ZIP64 directory mismatch");
        count = total; cd = offset; len = length; cdEnd = pos;
    } else if (count == 65535 || cd == ~0u || len == ~0u) {
        return fail(err, cap, "unsupported: ZIP64 directory locator missing");
    }
    if (count > 4096) return fail(err, cap, "too big: ZIP has more than 4096 entries");
    if (!fits(cd, len, cdEnd) || cd + len != cdEnd) return fail(err, cap, "corrupt: ZIP directory bounds");
    z->entries = static_cast<ZipEntry*>(malloc(sizeof(ZipEntry) * size_t(count ? count : 1)));
    if (!z->entries) return fail(err, cap, "no memory: ZIP directory");
    z->data = data; z->size = size; z->count = int(count);
    uint32_t pos = cd;
    for (int i = 0; i < z->count; ++i) {
        if (!fits(pos, 46, cdEnd) || le32(data + pos) != 0x02014b50)
            return fail(err, cap, "corrupt: ZIP central header");
        const uint8_t* p = data + pos;
        ZipEntry& a = z->entries[i];
        uint32_t flags = le16(p + 8), disk = le16(p + 34);
        a.method = le16(p + 10); a.crc = le32(p + 16); a.csize = le32(p + 20); a.usize = le32(p + 24);
        a.nameLen = le16(p + 28); a.name = reinterpret_cast<const char*>(p + 46);
        a.localOffset = le32(p + 42); a.utf8 = (flags & 2048) != 0;
        uint32_t es = le16(p + 30), comment = le16(p + 32);
        if (!fits(pos + 46, a.nameLen + es + comment, cdEnd)) return fail(err, cap, "corrupt: ZIP central name/extra bounds");
        if ((flags & (1 | 64)) || (a.method != 0 && a.method != 8) || (disk && disk != 65535))
            return fail(err, cap, "unsupported: ZIP encrypted, split or unsupported method");
        if (!extra(p + 46 + a.nameLen, es, a.usize, a.csize, &a.localOffset, disk == 65535, err, cap)) return false;
        pos += 46 + a.nameLen + es + comment;
    }
    return pos == cdEnd || fail(err, cap, "corrupt: ZIP directory size mismatch");
}
static bool extract(const ZipArchive* z, int index, uint8_t** out, uint32_t* outSize, char* err, int cap) {
    if (!z || !z->data || !z->entries || index < 0 || index >= z->count)
        return fail(err, cap, "corrupt: ZIP entry index");
    const uint8_t* data = z->data;
    const ZipEntry& a = z->entries[index];
    uint32_t cd = uint32_t(reinterpret_cast<const uint8_t*>(z->entries[0].name) - data) - 46;
    if (!fits(a.localOffset, 30, cd) || le32(data + a.localOffset) != 0x04034b50)
        return fail(err, cap, "corrupt: ZIP local header");
    const uint8_t* p = data + a.localOffset;
    uint32_t flags = le16(p + 6), method = le16(p + 8), ns = le16(p + 26), es = le16(p + 28);
    if ((flags & (1 | 64)) || (method != 0 && method != 8)) return fail(err, cap, "unsupported: ZIP local encryption/method");
    uint32_t pos = a.localOffset + 30, usize = le32(p + 22), csize = le32(p + 18);
    const uint8_t* central = reinterpret_cast<const uint8_t*>(a.name) - 46;
    if (!fits(pos, ns + es, cd) || ns != a.nameLen || memcmp(p + 30, a.name, ns) ||
        flags != le16(central + 8) || method != a.method) return fail(err, cap, "corrupt: ZIP local name/flags/method mismatch");
    if (!extra(p + 30 + ns, es, usize, csize, nullptr, false, err, cap)) return false;
    pos += ns + es;
    if (!fits(pos, a.csize, cd) || (method == 0 && a.csize != a.usize) ||
        (!(flags & 8) && (le32(p + 14) != a.crc || csize != a.csize || usize != a.usize)))
        return fail(err, cap, "corrupt: ZIP local size/CRC mismatch");
    if (flags & 8) {
        uint32_t dp = pos + a.csize;
        bool good = false;
        // A signature is optional; the CRC itself can equal the signature.
        for (int sig = 0; sig <= 1; ++sig) {
            if (sig && (!fits(dp, 4, cd) || le32(data + dp) != 0x08074b50)) continue;
            uint32_t at = dp + uint32_t(sig) * 4;
            bool small = fits(at, 12, cd) && le32(data + at) == a.crc && le32(data + at + 4) == a.csize && le32(data + at + 8) == a.usize;
            bool big = fits(at, 20, cd) && le32(data + at) == a.crc && le32(data + at + 4) == a.csize && !le32(data + at + 8) &&
                       le32(data + at + 12) == a.usize && !le32(data + at + 16);
            good = good || small || big;
        }
        if (!good) return fail(err, cap, "corrupt: ZIP data descriptor");
    }
    if (a.usize > 256u * 1024 * 1024) return fail(err, cap, "too big: ZIP file exceeds 256 MiB");
    uint8_t* bytes = static_cast<uint8_t*>(malloc(a.usize ? a.usize : 1));
    if (!bytes) return fail(err, cap, "no memory: ZIP content");
    bool ok = true;
    if (method == 0) memcpy(bytes, data + pos, a.usize);
    else ok = inflate(data + pos, a.csize, bytes, a.usize);
    if (ok) ok = crc32(bytes, a.usize) == a.crc;
    if (!ok) { free(bytes); return fail(err, cap, "corrupt: ZIP inflate/CRC mismatch"); }
    *out = bytes; *outSize = a.usize;
    return true;
}
} // namespace

bool zipOpen(const uint8_t* data, uint32_t size, ZipArchive* z, char* err, int cap) {
    if (err && cap > 0) err[0] = 0;
    if (!z) return fail(err, cap, "corrupt: null ZIP output");
    memset(z, 0, sizeof(*z));
    if (directory(data, size, z, err, cap)) return true;
    zipClose(z);
    return false;
}
bool zipExtract(const ZipArchive* z, int index, uint8_t** out, uint32_t* outSize, char* err, int cap) {
    if (err && cap > 0) err[0] = 0;
    if (out) *out = nullptr;
    if (outSize) *outSize = 0;
    if (!out || !outSize) return fail(err, cap, "corrupt: null ZIP extraction output");
    return extract(z, index, out, outSize, err, cap);
}
void zipClose(ZipArchive* z) {
    if (!z) return;
    free(z->entries);
    memset(z, 0, sizeof(*z));
}
