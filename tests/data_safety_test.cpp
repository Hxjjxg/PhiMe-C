#define _CRT_SECURE_NO_WARNINGS
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "../android/save_import_logic.h"
#include "../src/update_verify.h"
#include "../src/record_logic.h"

static int g_pass = 0, g_fail = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) {                                                              \
            ++g_pass;                                                            \
        } else {                                                                 \
            ++g_fail;                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

// ---------------- Finding 01: save_import_logic.h ----------------
static void testSaveImport() {
    using namespace philoader;

    // 1. No candidates
    {
        FileStamp cand[kImportSlots] = {};
        ImportMarker m = {};
        ImportPlan p = planSaveImport(cand, m, true, false);
        CHECK(p.action == IMPORT_NONE);
        CHECK(p.chosenIndex == -1);
    }

    // 2. Single candidate, no dst
    {
        FileStamp cand[kImportSlots] = {};
        cand[0] = {true, 1024, 1700000000, 123};
        ImportMarker m = {};
        ImportPlan p = planSaveImport(cand, m, false, false);
        CHECK(p.action == IMPORT_COPY_NO_BACKUP);
        CHECK(p.chosenIndex == 0);
        CHECK(p.retire[0] && !p.retire[1]);
        CHECK(p.nextMarker.handled[0].matches(cand[0]));
        CHECK(!p.nextMarker.handled[1].exists);
    }

    // 3. Both candidates: newer wins, BOTH retired and recorded in marker
    {
        FileStamp cand[kImportSlots] = {};
        cand[0] = {true, 1000, 100, 0};
        cand[1] = {true, 1200, 200, 50};
        ImportMarker m = {};
        ImportPlan p = planSaveImport(cand, m, true, false);
        CHECK(p.action == IMPORT_BACKUP_AND_COPY);
        CHECK(p.chosenIndex == 1);
        CHECK(p.retire[0] && p.retire[1]);
        CHECK(p.nextMarker.handled[0].matches(cand[0]));
        CHECK(p.nextMarker.handled[1].matches(cand[1]));

        // Next launch: even if neither candidate could be renamed (read-only), both are skipped by marker!
        ImportPlan p2 = planSaveImport(cand, p.nextMarker, true, false);
        CHECK(p2.action == IMPORT_NONE);
        CHECK(p2.skippedByMarker[0] && p2.skippedByMarker[1]);
    }

    // 4. Identical dst skips copy and preserves backup, still retires candidates
    {
        FileStamp cand[kImportSlots] = {};
        cand[0] = {true, 500, 300, 1};
        ImportMarker m = {};
        ImportPlan p = planSaveImport(cand, m, true, true);
        CHECK(p.action == IMPORT_SKIP_IDENTICAL_DST);
        CHECK(p.chosenIndex == 0);
        CHECK(p.retire[0]);
        CHECK(p.nextMarker.handled[0].matches(cand[0]));
    }

    // 5. Updated file (new mtime or size) becomes eligible again
    {
        FileStamp oldC[kImportSlots] = {};
        oldC[0] = {true, 500, 300, 1};
        ImportPlan p1 = planSaveImport(oldC, ImportMarker{}, true, false);
        FileStamp newC[kImportSlots] = {};
        newC[0] = {true, 501, 300, 1};
        ImportPlan p2 = planSaveImport(newC, p1.nextMarker, true, false);
        CHECK(p2.action == IMPORT_BACKUP_AND_COPY);
        CHECK(p2.chosenIndex == 0);
    }

    // 6. Marker format / parse roundtrip
    {
        ImportMarker m = {};
        m.handled[0] = {true, 98765, 1700000010, 999999999};
        m.handled[1] = {false, 0, 0, 0};
        char buf[256];
        size_t len = formatImportMarker(m, buf, sizeof(buf));
        CHECK(len > 0);
        ImportMarker parsed = {};
        CHECK(parseImportMarker(buf, len, parsed));
        CHECK(parsed.handled[0].matches(m.handled[0]));
        CHECK(!parsed.handled[1].exists);

        // Corrupt header rejected
        ImportMarker bad = {};
        CHECK(!parseImportMarker("v2\n0 1 1 1 1\n", 14, bad));
        // Corrupt slot line rejected (R1)
        CHECK(!parseImportMarker("v1\n0 1 1 1 1\ngarbage\n", 21, bad));
    }

    // 7. R1: Pending marker format/parse roundtrip and recovery
    {
        ImportMarker m = {};
        m.handled[0] = {true, 500, 300, 1};
        m.pending = true;
        m.preDst = {true, 400, 200, 0};
        char buf[512];
        size_t len = formatImportMarker(m, buf, sizeof(buf));
        CHECK(len > 0);
        ImportMarker parsed = {};
        CHECK(parseImportMarker(buf, len, parsed));
        CHECK(parsed.pending);
        CHECK(parsed.handled[0].matches(m.handled[0]));
        CHECK(parsed.preDst.matches(m.preDst));

        // Case 7a: crash BEFORE dst was modified (dst still matches preDst) -> resume import
        ImportMarker eff = {};
        bool finalizeOnly = false;
        resolvePendingImport(parsed, m.preDst, false, eff, finalizeOnly);
        CHECK(!finalizeOnly);
        CHECK(!eff.handled[0].exists);

        // Case 7b: dst already changed (import ran + player played new scores) -> treat as completed!
        FileStamp newerDst = {true, 650, 500, 9};
        resolvePendingImport(parsed, newerDst, false, eff, finalizeOnly);
        CHECK(finalizeOnly);
        CHECK(!eff.pending);
        CHECK(eff.handled[0].matches(m.handled[0]));

        // Case 7c: dst equals pending candidate -> treat as completed!
        resolvePendingImport(parsed, m.preDst, true, eff, finalizeOnly);
        CHECK(finalizeOnly);
        CHECK(!eff.pending);
        CHECK(eff.handled[0].matches(m.handled[0]));

        // Case 7d: preDst did not exist; dst still absent -> resume; dst now exists -> completed
        ImportMarker mNoDst = m;
        mNoDst.preDst = FileStamp{};
        resolvePendingImport(mNoDst, FileStamp{}, false, eff, finalizeOnly);
        CHECK(!finalizeOnly);
        resolvePendingImport(mNoDst, newerDst, false, eff, finalizeOnly);
        CHECK(finalizeOnly);
        CHECK(eff.handled[0].matches(m.handled[0]));
    }
}

// ---------------- Finding 03: update_verify.h ----------------
static void put16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}
static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = (uint8_t)((v >> (i * 8)) & 0xFF);
}
static void put64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; ++i) p[i] = (uint8_t)((v >> (i * 8)) & 0xFF);
}

static std::vector<uint8_t> makeSyntheticElf64() {
    // Layout:
    //   0..63:    Elf64_Ehdr (64)
    //   64..175:  2 x Elf64_Phdr (56 each): PT_LOAD + PT_DYNAMIC
    //   176..431: 256 bytes of payload (.rodata / .dynamic)
    //   432..623: 3 x Elf64_Shdr (64 each): SHT_NULL, SHT_PROGBITS, SHT_NOBITS (outside file allowed!)
    std::vector<uint8_t> img(624, 0);
    // ELF header
    img[0] = 0x7F; img[1] = 'E'; img[2] = 'L'; img[3] = 'F';
    img[4] = 2; img[5] = 1; img[6] = 1;
    put16(&img[16], 3);    // ET_DYN
    put16(&img[18], 183);  // EM_AARCH64
    put32(&img[20], 1);    // EV_CURRENT
    put64(&img[32], 64);   // e_phoff
    put64(&img[40], 432);  // e_shoff
    put16(&img[52], 64);   // e_ehsize
    put16(&img[54], 56);   // e_phentsize
    put16(&img[56], 2);    // e_phnum
    put16(&img[58], 64);   // e_shentsize
    put16(&img[60], 3);    // e_shnum
    put16(&img[62], 0);    // e_shstrndx

    // Phdr 0: PT_LOAD covering [0..432)
    put32(&img[64 + 0], 1);     // PT_LOAD
    put64(&img[64 + 8], 0);     // p_offset
    put64(&img[64 + 32], 432);  // p_filesz

    // Phdr 1: PT_DYNAMIC covering [176..240)
    put32(&img[120 + 0], 2);    // PT_DYNAMIC
    put64(&img[120 + 8], 176);  // p_offset
    put64(&img[120 + 32], 64);  // p_filesz

    // Payload bytes
    for (size_t i = 176; i < 432; ++i) img[i] = (uint8_t)(i & 0xFF);

    // Shdr 0: SHT_NULL (all zeros)
    // Shdr 1: SHT_PROGBITS covering [176..432)
    put32(&img[432 + 64 + 4], 1);     // SHT_PROGBITS
    put64(&img[432 + 64 + 24], 176);  // sh_offset
    put64(&img[432 + 64 + 32], 256);  // sh_size

    // Shdr 2: SHT_NOBITS (.bss, sh_size does not occupy file bytes)
    put32(&img[432 + 128 + 4], 8);        // SHT_NOBITS
    put64(&img[432 + 128 + 24], 432);     // sh_offset
    put64(&img[432 + 128 + 32], 100000);  // sh_size

    return img;
}

static void appendTrailer(std::vector<uint8_t>& img) {
    uint64_t payloadLen = img.size();
    pmverify::Sha256 h;
    h.init();
    h.update(img.data(), img.size());
    uint8_t dig[32];
    h.finish(dig);
    size_t base = img.size();
    img.resize(base + pmverify::kTrailerSize);
    std::memcpy(&img[base + 0], pmverify::kTrailerMagicA, 8);
    put64(&img[base + 8], payloadLen);
    std::memcpy(&img[base + 16], dig, 32);
    std::memcpy(&img[base + 48], pmverify::kTrailerMagicB, 8);
}

static bool vecReadAt(void* ctx, uint64_t offset, uint8_t* dst, size_t len) {
    const auto* v = static_cast<const std::vector<uint8_t>*>(ctx);
    if (offset > v->size() || len > v->size() - offset) return false;
    std::memcpy(dst, v->data() + offset, len);
    return true;
}

static void testUpdateVerify() {
    using namespace pmverify;

    // 1. SHA-256 standard vectors
    {
        Sha256 h;
        uint8_t d[32];
        h.init();
        h.finish(d);
        const uint8_t expEmpty[32] = {
            0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
            0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55
        };
        CHECK(digestsEqual(d, expEmpty));

        h.init();
        h.update(reinterpret_cast<const uint8_t*>("abc"), 3);
        h.finish(d);
        const uint8_t expAbc[32] = {
            0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
            0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
        };
        CHECK(digestsEqual(d, expAbc));
    }

    // 2. Valid ELF without trailer (backwards-compatible with older .so)
    {
        auto img = makeSyntheticElf64();
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_OK);
        CHECK(!r.hasTrailer);
        CHECK(r.elfEnd == 624);
    }

    // 3. Truncated ELF (even 1 byte short of section header table!)
    {
        auto img = makeSyntheticElf64();
        img.pop_back();
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_TRUNCATED_ELF);
    }

    // 4. Truncated inside PT_LOAD
    {
        auto img = makeSyntheticElf64();
        img.resize(300);
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_TRUNCATED_ELF);
    }

    // 5. Wrong architecture (x86_64 = 62)
    {
        auto img = makeSyntheticElf64();
        put16(&img[18], 62);
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_NOT_ELF);
    }

    // 6. Valid ELF + valid SHA-256 trailer
    {
        auto img = makeSyntheticElf64();
        appendTrailer(img);
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_OK);
        CHECK(r.hasTrailer);
    }

    // 7. Bit flip in payload caught by SHA-256 trailer
    {
        auto img = makeSyntheticElf64();
        appendTrailer(img);
        img[200] ^= 0x01;
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_DIGEST_MISMATCH);
    }

    // 8. Truncated inside 56-byte trailer caught!
    {
        auto img = makeSyntheticElf64();
        appendTrailer(img);
        img.resize(img.size() - 10);
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_BAD_TRAILER);
    }

    // 9. Wrong payloadLen in trailer caught!
    {
        auto img = makeSyntheticElf64();
        appendTrailer(img);
        put64(&img[img.size() - kTrailerSize + 8], 123);
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_BAD_TRAILER);
    }

    // 10. R3: Corrupted trailing magic (ENDPHIME) on full 56-byte trailer MUST be rejected!
    {
        auto img = makeSyntheticElf64();
        appendTrailer(img);
        img[img.size() - 1] ^= 0x01;  // flip bit in ENDPHIME
        img[200] ^= 0xFF;             // also corrupt payload: must NOT skip digest check!
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_BAD_TRAILER);
    }

    // 11. R3: Corrupted leading magic (PHIMEEND) on full 56-byte trailer MUST be rejected!
    {
        auto img = makeSyntheticElf64();
        appendTrailer(img);
        img[img.size() - kTrailerSize] ^= 0x01;
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_BAD_TRAILER);
    }

    // 12. R3: Both magics corrupted (56 bytes of garbage after elfEnd) MUST be rejected!
    {
        auto img = makeSyntheticElf64();
        appendTrailer(img);
        img[img.size() - kTrailerSize] = 'X';
        img[img.size() - 1] = 'Y';
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(r.status == VERIFY_BAD_TRAILER);
    }

    // 13. R3: New-format ELF carrying PhiMeModTrailer:v1 WITHOUT trailer MUST be rejected!
    {
        auto img = makeSyntheticElf64();
        const char tag[] = "PhiMeModTrailer:v1";
        std::memcpy(&img[200], tag, 18);
        VerifyResult rNoTr = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(rNoTr.status == VERIFY_MISSING_TRAILER);

        // With valid trailer appended, the same new-format ELF passes!
        appendTrailer(img);
        VerifyResult rWithTr = verifySharedObject(img.size(), vecReadAt, &img);
        CHECK(rWithTr.status == VERIFY_OK);
        CHECK(rWithTr.hasTrailer);
    }

    // 14. R3: requireTrailer=true rejects even legacy ELF without trailer
    {
        auto img = makeSyntheticElf64();
        VerifyResult r = verifySharedObject(img.size(), vecReadAt, &img, nullptr, true);
        CHECK(r.status == VERIFY_MISSING_TRAILER);
    }
}

// ---------------- Findings 22, 26, 32: record_logic.h ----------------
static void testRecordLogic() {
    using namespace pmdata;

    // Finding 26: same ACC (95.0f), higher score MUST win!
    {
        // Confirm the old float bug: 95.0f - 1e-6f == 95.0f in IEEE-754 single precision.
        volatile float f95 = 95.0f;
        CHECK(!(f95 > f95 - 1e-6f));

        CHECK(afRecordBetter(95.0f, 950000, 95.0f, 940000));
        CHECK(!afRecordBetter(95.0f, 940000, 95.0f, 950000));
        CHECK(!afRecordBetter(95.0f, 950000, 95.0f, 950000));
        CHECK(afRecordBetter(100.0f, 1000000, 100.0f, 999999));
        CHECK(afRecordBetter(95.1235, 900000, 95.1234, 990000));
        CHECK(!afRecordBetter(95.1234, 990000, 95.1235, 900000));
        // Rounded to %.4f storage precision: 98.123497f -> 981235 == 98.1235 -> score decides
        CHECK(afRecordBetter(98.123497f, 985000, 98.1235, 980000));
    }

    // Finding 32: score & acc validation
    {
        CHECK(validScoreAndAcc(0, 0.0));
        CHECK(validScoreAndAcc(1000000, 100.0));
        CHECK(!validScoreAndAcc(1000001, 100.0));
        CHECK(!validScoreAndAcc(-1, 50.0));
        CHECK(!validScoreAndAcc(950000, 101.0));
        CHECK(!validScoreAndAcc(950000, -0.01));
        CHECK(!validScoreAndAcc(950000, std::nan("")));
        CHECK(!validScoreAndAcc(950000, HUGE_VAL));

        CHECK(validDetailCounts(950000, 98.5, 500, 10, 0, 0, 5, 5, 510, 480, 3, 1700000000));
        CHECK(validDetailCounts(950000, 98.5, 500, 10, 0, 0, 5, 5, 510, -1, 3, 1700000000));
        CHECK(!validDetailCounts(950000, 98.5, 500, 10, 0, 0, 5, 5, 510, 501, 3, 1700000000));
        CHECK(!validDetailCounts(950000, 98.5, 500, 10, 0, 0, 5, 5, 510, -2, 3, 1700000000));
        CHECK(!validDetailCounts(950000, 98.5, -1, 10, 0, 0, 5, 5, 510, -1, 3, 1700000000));
        CHECK(!validDetailCounts(950000, 101.0, 500, 10, 0, 0, 5, 5, 510, -1, 3, 1700000000));
    }

    // Finding 22: sandbox hook verification
    {
        SandboxHooks h{true, true, true, true, true, true};
        char msg[256];
        CHECK(h.ready());
        CHECK(formatMissingSandboxHooks(h, msg, sizeof(msg)) == 0);
        CHECK(msg[0] == '\0');

        h.setString = false;
        CHECK(!h.ready());
        CHECK(formatMissingSandboxHooks(h, msg, sizeof(msg)) == 1);
        CHECK(std::strstr(msg, "TrySetSetString") != nullptr);

        h.ascStart = false;
        CHECK(formatMissingSandboxHooks(h, msg, sizeof(msg)) == 2);
        CHECK(std::strstr(msg, "AutoSyncControl.Start") != nullptr);
    }

    // R6: Import commit reporting and retry retention
    {
        ImportCommitOutcome okAll = evaluateImportCommit(10, true, 5, true);
        CHECK(okAll.ok && okAll.persistedRecords == 10 && okAll.persistedCourse == 5 &&
              !okAll.retryRecords && !okAll.retryCourse);

        ImportCommitOutcome detFail = evaluateImportCommit(10, false, 5, true);
        CHECK(!detFail.ok && detFail.persistedRecords == 0 && detFail.persistedCourse == 5 &&
              detFail.retryRecords && !detFail.retryCourse);

        ImportCommitOutcome courseFail = evaluateImportCommit(10, true, 5, false);
        CHECK(!courseFail.ok && courseFail.persistedRecords == 10 && courseFail.persistedCourse == 0 &&
              !courseFail.retryRecords && courseFail.retryCourse);

        ImportCommitOutcome bothFail = evaluateImportCommit(10, false, 5, false);
        CHECK(!bothFail.ok && bothFail.persistedRecords == 0 && bothFail.persistedCourse == 0 &&
              bothFail.retryRecords && bothFail.retryCourse);

        ImportCommitOutcome emptyOk = evaluateImportCommit(0, false, 0, false);
        CHECK(emptyOk.ok && emptyOk.persistedRecords == 0 && emptyOk.persistedCourse == 0);
    }
}

struct FileCtx {
    FILE* f;
};
static bool fileReadAt(void* ctx, uint64_t offset, uint8_t* dst, size_t len) {
    FILE* f = static_cast<FileCtx*>(ctx)->f;
#if defined(_WIN32)
    if (_fseeki64(f, (long long)offset, SEEK_SET) != 0) return false;
#else
    if (std::fseek(f, (long)offset, SEEK_SET) != 0) return false;
#endif
    return std::fread(dst, 1, len, f) == len;
}

static void testRealSoIfGiven(const char* path) {
    FILE* f = std::fopen(path, "rb");
    CHECK(f != nullptr);
    if (!f) return;
#if defined(_WIN32)
    _fseeki64(f, 0, SEEK_END);
    uint64_t sz = (uint64_t)_ftelli64(f);
#else
    std::fseek(f, 0, SEEK_END);
    uint64_t sz = (uint64_t)std::ftell(f);
#endif
    FileCtx ctx{f};
    pmverify::VerifyResult r = pmverify::verifySharedObject(sz, fileReadAt, &ctx);
    CHECK(r.status == pmverify::VERIFY_OK);
    CHECK(r.hasTrailer);
    // Simulate a truncated download of the real built .so (e.g. 2 MiB of a ~125 MiB .so, or 10 bytes short)
    pmverify::VerifyResult rTrunc1 = pmverify::verifySharedObject(sz - 10, fileReadAt, &ctx);
    CHECK(rTrunc1.status != pmverify::VERIFY_OK);
    pmverify::VerifyResult rTrunc2 = pmverify::verifySharedObject(2 * 1024 * 1024, fileReadAt, &ctx);
    CHECK(rTrunc2.status == pmverify::VERIFY_TRUNCATED_ELF);
    std::fclose(f);
}

int main(int argc, char** argv) {
    testSaveImport();
    testUpdateVerify();
    testRecordLogic();
    if (argc > 1 && argv[1][0]) testRealSoIfGiven(argv[1]);
    std::printf("data_safety_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
