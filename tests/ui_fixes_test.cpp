#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define PM_HOST_TEST 1
#include "../src/record_lookup.h"
#include "../src/delegate_cache.h"
#include "../src/replay_score.h"
#include "../src/skin_retire.h"

namespace {
int failures = 0, cases = 0;

void check(bool ok, const char* name) {
    ++cases;
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

bool nearf(float a, float b, float eps = 1e-4f) { return fabsf(a - b) <= eps; }

// ---- Finding 17 tests: record source selection & pre-play snapshot ----
struct MockRecords {
    bool isAf = false;
    int afScore = 0;
    float afAcc = 0;
    int courseScore = 0;
    float courseAcc = 0;
    bool isCustom = false;
    int customScore = 0;
    float customAcc = 0;
    bool gameOk = true;
    int gameScore = 0;
    float gameAcc = 0;
};

bool mockAf(const char*, const char*, int* s, float* a, void* u) {
    auto* m = (MockRecords*)u;
    if (!m->isAf) return false;
    *s = m->afScore;
    *a = m->afAcc;
    return true;
}
void mockCourse(const char*, const char*, int* s, float* a, void* u) {
    auto* m = (MockRecords*)u;
    *s = m->courseScore;
    *a = m->courseAcc;
}
bool mockCustom(const char*, const char*, int* s, float* a, void* u) {
    auto* m = (MockRecords*)u;
    if (!m->isCustom) return false;
    *s = m->customScore;
    *a = m->customAcc;
    return true;
}
bool mockGame(const char*, const char*, int* s, float* a, void* u) {
    auto* m = (MockRecords*)u;
    if (!m->gameOk) return false;
    *s = m->gameScore;
    *a = m->gameAcc;
    return true;
}

void testRecordLookup() {
    MockRecords m;
    RecordLookupOps ops{mockAf, mockCourse, mockCustom, mockGame, &m};

    // 1. Official song normal mode
    m = MockRecords{};
    m.gameScore = 985000;
    m.gameAcc = 99.12f;
    LevelBest b = resolveLevelBest("Glaciaxion.SunsetRay.0", "IN", false, ops);
    check(b.valid && b.source == REC_SRC_GAME && b.score == 985000 && nearf(b.acc, 99.12f),
          "rec17: official normal uses game record");

    // 2. Official song course mode
    m.courseScore = 940000;
    m.courseAcc = 96.50f;
    b = resolveLevelBest("Glaciaxion.SunsetRay.0", "IN", true, ops);
    check(b.valid && b.source == REC_SRC_COURSE && b.score == 940000 && nearf(b.acc, 96.50f),
          "rec17: official course uses course record");

    // 3. April Fools / Removed song normal mode (must NOT read game record)
    m = MockRecords{};
    m.isAf = true;
    m.afScore = 991234;
    m.afAcc = 99.4567f;
    m.gameScore = 111111;
    m.gameAcc = 50.0f;
    b = resolveLevelBest("AF2023Yukifuri", "SP", false, ops);
    check(b.valid && b.source == REC_SRC_APRILFOOL && b.score == 991234 && nearf(b.acc, 99.4567f),
          "rec17: aprilfool normal uses aprilfool record");

    // 4. April Fools / Removed song even with courseMode=true still uses aprilfool record
    m.courseScore = 800000;
    m.courseAcc = 80.0f;
    b = resolveLevelBest("RM_OldSong", "IN", true, ops);
    check(b.valid && b.source == REC_SRC_APRILFOOL && b.score == 991234 && nearf(b.acc, 99.4567f),
          "rec17: aprilfool/removed ignores course mode");

    // 5. April Fools unplayed (0 score / 0 acc) still owned by aprilfool (valid=true, 0)
    m.afScore = 0;
    m.afAcc = 0;
    b = resolveLevelBest("AF2026Oblivion", "SP", false, ops);
    check(b.valid && b.source == REC_SRC_APRILFOOL && b.score == 0 && nearf(b.acc, 0.f),
          "rec17: unplayed aprilfool returns valid 0 instead of game record");

    // 6. Custom chart normal mode -> custom hook
    m = MockRecords{};
    m.isCustom = true;
    m.customScore = 975000;
    m.customAcc = 98.75f;
    m.gameScore = 0;
    m.gameAcc = 0;
    b = resolveLevelBest("CustomSong.0", "IN", false, ops);
    check(b.valid && b.source == REC_SRC_CUSTOM && b.score == 975000 && nearf(b.acc, 98.75f),
          "rec17: custom normal uses custom hook");

    // 7. Custom chart in course mode -> course record (not custom!)
    m.courseScore = 920000;
    m.courseAcc = 94.25f;
    b = resolveLevelBest("CustomSong.0", "IN", true, ops);
    check(b.valid && b.source == REC_SRC_COURSE && b.score == 920000 && nearf(b.acc, 94.25f),
          "rec17: custom in course mode uses course record");

    // 8. Empty id/level rejected
    b = resolveLevelBest("", "IN", false, ops);
    check(!b.valid && b.source == REC_SRC_NONE, "rec17: empty id returns invalid");

    // 9. Pre-play snapshot matches exact (id, lv, course) and survives live updates
    RecordSnapshot snap;
    m = MockRecords{};
    m.isAf = true;
    m.afScore = 950000;
    m.afAcc = 97.25f;
    LevelBest before = resolveLevelBest("AF2023Yukifuri", "SP", false, ops);
    recordSnapshotSet(&snap, "AF2023Yukifuri", "SP", false, before);
    check(recordSnapshotMatches(snap, "AF2023Yukifuri", "SP", false), "rec17: snapshot matches same song/lv/mode");
    check(!recordSnapshotMatches(snap, "AF2023Yukifuri", "IN", false), "rec17: snapshot rejects different level");
    check(!recordSnapshotMatches(snap, "AF2023Yukifuri", "SP", true), "rec17: snapshot rejects different mode");
    check(!recordSnapshotMatches(snap, "OtherSong", "SP", false), "rec17: snapshot rejects different song");
    m.afScore = 999999;
    m.afAcc = 99.99f;
    check(snap.best.score == 950000 && nearf(snap.best.acc, 97.25f), "rec17: snapshot keeps pre-play best");
}

// ---- Finding 19 tests: delegate cache reuse and OOM handling ----
void* failCalloc(size_t, size_t) { return nullptr; }
int g_freedBindings = 0;
void countFree(void* p) {
    if (p) {
        g_freedBindings++;
        free(p);
    }
}

void testDelegateCache() {
    DelegateCache c;
    int fnA = 1, fnB = 2;
    void* b1 = malloc(32);
    void* b2 = malloc(32);
    void* b3 = malloc(32);
    check(c.find(&fnA, nullptr) == nullptr, "del19: empty cache returns null");
    check(c.insert(&fnA, nullptr, b1), "del19: insert (fnA, null)");
    check(c.insert(&fnA, (void*)1, b2), "del19: insert (fnA, 1)");
    check(c.insert(&fnB, nullptr, b3), "del19: insert (fnB, null)");
    check(c.count == 3, "del19: count is 3");
    check(c.find(&fnA, nullptr) == b1, "del19: reuse (fnA, null)");
    check(c.find(&fnA, (void*)1) == b2, "del19: reuse (fnA, 1)");
    check(c.find(&fnB, nullptr) == b3, "del19: reuse (fnB, null)");
    check(c.reuses == 3, "del19: reuse counter tracks hits");

    // Grow past initial capacity (64) with 300 distinct entries
    bool allIns = true;
    for (int i = 0; i < 300; i++) {
        void* p = malloc(16);
        if (!c.insert(&fnB, (void*)(intptr_t)(i + 10), p)) {
            free(p);
            allIns = false;
        }
    }
    check(allIns && c.count == 303 && c.cap >= 512, "del19: table grows cleanly to 303 entries");
    bool allFound = true;
    for (int i = 0; i < 300; i++) {
        if (!c.find(&fnB, (void*)(intptr_t)(i + 10))) allFound = false;
    }
    check(allFound && c.find(&fnA, nullptr) == b1, "del19: all entries survive resize");

    // OOM on empty cache
    DelegateCache oom;
    void* tmp = malloc(16);
    check(!oom.insert(&fnA, nullptr, tmp, failCalloc), "del19: OOM on first alloc fails safely");
    check(oom.count == 0 && oom.table == nullptr, "del19: OOM leaves cache empty");
    free(tmp);

    // OOM during resize keeps existing entries intact
    DelegateCache oomGrow;
    bool initOk = true;
    for (int i = 0; i < 44; i++) {
        if (!oomGrow.insert(&fnA, (void*)(intptr_t)i, malloc(8))) initOk = false;
    }
    void* extra = malloc(8);
    check(initOk && !oomGrow.insert(&fnA, (void*)(intptr_t)999, extra, failCalloc),
          "del19: OOM during resize fails safely");
    free(extra);
    check(oomGrow.count == 44 && oomGrow.find(&fnA, (void*)(intptr_t)0) != nullptr &&
              oomGrow.find(&fnA, (void*)(intptr_t)43) != nullptr,
          "del19: existing entries intact after resize OOM");

    g_freedBindings = 0;
    c.clear(countFree);
    check(g_freedBindings == 303 && c.count == 0 && c.table == nullptr, "del19: clear frees all 303 bindings");
    g_freedBindings = 0;
    oomGrow.clear(countFree);
    check(g_freedBindings == 44, "del19: clear frees all 44 bindings");
}

// ---- Finding 24 tests: replay event-time score & ongoing hold state ----
void testReplayScore() {
    // Notes:
    //   #0: Tap at 5.0s, hit early (+0.02s -> ev 4.98s), CRIT
    //   #1: Hold at 10.0s, len 5.0s, hit at 10.0s (off 0), BROKE at 13.5s (jtime 13.5s, grade MISS)
    //   #2: Tap at 11.0s, hit on time (off 0 -> ev 11.0s), CRIT
    //   #3: Tap at 12.0s, hit LATE (off -0.10s -> ev 12.10s), GOOD (late)
    //   #4: Tap at 13.0s, hit EARLY (off +0.10s -> ev 12.90s), GOOD (early)
    //   #5: Hold at 14.0s, len 3.0s, hit at 14.0s (off +0.01s), completed at 16.8s (jtime 16.8s, grade CRIT)
    //   #6: Tap at 15.0s, hit on time (ev 15.0s), CRIT
    //   #7: Hold at 18.0s, len 2.0s, head NOT hit (grade MISS, hit 0, brk -1 -> misses at 18.16s)
    const int N = 8;
    float time[N]    = {5.0f,  10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 18.0f};
    float off[N]     = {0.02f, 0.0f,  0.0f, -0.10f, 0.10f, 0.01f, 0.0f,  0.0f};
    float brk[N]     = {-1.f,  13.5f, -1.f,  -1.f,  -1.f,  -1.f,  -1.f,  -1.f};
    float jtime[N]   = {4.98f, 13.5f, 11.0f, 12.10f, 12.90f, 16.8f, 15.0f, -1e9f};
    float holdLen[N] = {0.f,   5.0f,  0.f,   0.f,   0.f,   3.0f,  0.f,   2.0f};
    uint8_t grade[N] = {RG_CRIT, RG_MISS, RG_CRIT, RG_GOOD, RG_GOOD, RG_CRIT, RG_CRIT, RG_MISS};
    uint8_t hit[N]   = {1,     1,     1,     1,     1,     1,     1,     0};
    uint8_t type[N]  = {1,     3,     1,     1,     1,     3,     1,     3};

    ReplayPlayView v{N, time, off, brk, jtime, holdLen, grade, hit, type, {0.04f, 0.08f, 0.16f, 0.22f}};

    // Seek to 11.5s: #0 (4.98) and #2 (11.0) scored; Hold #1 (breaks at 13.5) MUST NOT be a premature Miss!
    ReplayScoreState st;
    check(replayComputeScoreAt(v, 11.5f, &st), "rep24: scoreAt 11.5 succeeds");
    check(st.combo == 2 && st.maxCombo == 2 && st.perfect == 2 && st.miss == 0 && st.isAllPerfect && st.isFullCombo,
          "rep24: mid-broken-hold has no premature Miss and keeps combo");
    check(replayHoldOngoingAt(v, 1, 11.5f) && replayNotePendingAt(v, 1, 11.5f),
          "rep24: broken hold is ongoing & pending before its break");

    // Seek to 12.05s: between late Tap #3's chart time (12.0) and hit time (12.10)
    check(replayComputeScoreAt(v, 12.05f, &st), "rep24: scoreAt 12.05 succeeds");
    check(st.combo == 2 && st.good == 0 && replayNotePendingAt(v, 3, 12.05f),
          "rep24: late tap not scored prematurely before actual hit time");

    // Seek to 12.15s: after late Tap #3 hit (12.10)
    check(replayComputeScoreAt(v, 12.15f, &st), "rep24: scoreAt 12.15 succeeds");
    check(st.combo == 3 && st.good == 1 && st.late == 1 && st.early == 0 && !replayNotePendingAt(v, 3, 12.15f),
          "rep24: late tap counted after hit time as late Good");

    // Seek to 12.95s: between early Tap #4's hit time (12.90) and chart time (13.0)
    check(replayComputeScoreAt(v, 12.95f, &st), "rep24: scoreAt 12.95 succeeds");
    check(st.combo == 4 && st.good == 2 && st.early == 1 && st.late == 1 && !replayNotePendingAt(v, 4, 12.95f),
          "rep24: early tap already scored and not pending (no double count)");

    // Seek to 13.6s: right after Hold #1 broke at 13.5s (after #0,#2,#3,#4 had built combo 4!)
    check(replayComputeScoreAt(v, 13.6f, &st), "rep24: scoreAt 13.6 succeeds");
    check(st.combo == 0 && st.maxCombo == 4 && st.miss == 1 && !st.isFullCombo && !replayHoldOngoingAt(v, 1, 13.6f) &&
              !replayNotePendingAt(v, 1, 13.6f),
          "rep24: after break, combo reset at break time with maxCombo=4 preserved");

    // Seek to 15.5s: Tap #6 (15.0) scored -> combo 1; Hold #5 (14.0..16.8) is ongoing, NOT scored yet!
    check(replayComputeScoreAt(v, 15.5f, &st), "rep24: scoreAt 15.5 succeeds");
    check(st.combo == 1 && st.maxCombo == 4 && st.perfect == 3 && st.miss == 1 && replayHoldOngoingAt(v, 5, 15.5f),
          "rep24: completed hold stays ongoing mid-hold and combo reflects chronological break");

    // Seek to 17.0s: after Hold #5 completed at 16.8s -> combo 2, crit/perfect += 1
    check(replayComputeScoreAt(v, 17.0f, &st), "rep24: scoreAt 17.0 succeeds");
    check(st.combo == 2 && st.maxCombo == 4 && st.crit == 4 && st.perfect == 4 && !replayHoldOngoingAt(v, 5, 17.0f),
          "rep24: completed hold counted after end time");

    // Seek to 18.10s (unhit Hold #7 has not missed yet until 18.16s, and is NOT ongoing)
    check(replayComputeScoreAt(v, 18.10f, &st), "rep24: scoreAt 18.10 succeeds");
    check(st.miss == 1 && !replayHoldOngoingAt(v, 7, 18.10f) && replayNotePendingAt(v, 7, 18.10f),
          "rep24: unhit hold is not ongoing and does not miss before good window");

    // Seek to 18.20s (unhit Hold #7 missed at 18.16s)
    check(replayComputeScoreAt(v, 18.20f, &st), "rep24: scoreAt 18.20 succeeds");
    check(st.miss == 2 && st.combo == 0 && !replayNotePendingAt(v, 7, 18.20f),
          "rep24: unhit hold misses after good window");
}

// ---- Finding 33 tests: hide-bar preview target matching ----
void testMaskTarget() {
    check(maskPreviewIsTargetChart("Rrharil.TeamGrimoire.0", "AT"), "mask33: matches Rrhar'il AT");
    check(!maskPreviewIsTargetChart("Rrharil.TeamGrimoire.0", "IN"), "mask33: rejects Rrhar'il IN");
    check(!maskPreviewIsTargetChart("Rrharil.TeamGrimoire.0", "HD"), "mask33: rejects Rrhar'il HD");
    check(!maskPreviewIsTargetChart("Glaciaxion.SunsetRay.0", "AT"), "mask33: rejects other song AT");
    check(!maskPreviewIsTargetChart("Rrharil", "AT"), "mask33: rejects truncated id without dot");
    check(!maskPreviewIsTargetChart("", "AT"), "mask33: rejects empty id");
    check(!maskPreviewIsTargetChart(nullptr, "AT"), "mask33: rejects null id");
    check(!maskPreviewIsTargetChart("Rrharil.TeamGrimoire.0", nullptr), "mask33: rejects null level");
}

// ---- R4, C2, C3 tests: skin library guard & deferred audio/asset retirement ----
void testSkinRetire() {
    using namespace pmskin;

    // R4: index mutation guard
    check(!libCanMutate(false), "r4: refuses library mutation before index loaded");
    check(libCanMutate(true), "r4: allows library mutation once index loaded");

    // C2: deferred sound release
    // Never release while referenced in SEPlayer table, even outside level or many generations later
    check(!soundCanRelease(10, 2, false, 1, 1, false, true), "c2: never release while referenced in SEPlayer table");
    // Same scene in active level: must defer
    check(!soundCanRelease(5, 10, true, 5, 10, true, false), "c2: defer while same level running");
    // Immediate retry (gen+1, still in level): must defer until gen+2 or level exit
    check(!soundCanRelease(6, 11, true, 5, 10, true, false), "c2: defer across immediate retry (gen+1)");
    // Two level starts later (gen+2): safe to release
    check(soundCanRelease(7, 12, true, 5, 10, true, false), "c2: release at gen+2 (generation before previous)");
    // Left level to menu (no level running, different scene): safe to release
    check(soundCanRelease(6, 11, false, 5, 10, true, false), "c2: release when no level running in new scene");
    // Retired in menu, still same scene and same gen: defer until scene/gen advances
    check(!soundCanRelease(5, 10, false, 5, 10, false, false), "c2: defer in same scene before next transition");

    // C3: deferred skin pack destruction
    check(!packMustDeferDestroy(false, false, false, false, true), "c3: immediate destroy only when unused & proven safe");
    check(packMustDeferDestroy(true, false, false, false, true), "c3: defer when pack used in current scene");
    check(packMustDeferDestroy(false, true, false, false, true), "c3: defer when level is alive");
    check(packMustDeferDestroy(false, false, true, false, true), "c3: defer when setting preview is alive");
    check(packMustDeferDestroy(false, false, false, true, true), "c3: defer when shared preview active");
    check(packMustDeferDestroy(false, false, false, false, false), "c3: defer when holders not proven restored");
    check(!retiredAssetCanFlush(10, 10), "c3: do not flush retired skin assets in same scene");
    check(retiredAssetCanFlush(11, 10), "c3: flush retired skin assets after scene change");
}

}  // namespace

int main() {
    testRecordLookup();
    testDelegateCache();
    testReplayScore();
    testMaskTarget();
    testSkinRetire();
    printf("%d/%d passed\n", cases - failures, cases);
    return failures;
}
