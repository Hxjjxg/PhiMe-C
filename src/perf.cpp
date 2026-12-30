#include "perf.h"
#include "mod.h"
using namespace il2cpp;

struct TimeSpec {
    long sec, nsec;
};
static int (*g_clock)(int, TimeSpec*) = nullptr;
static bool g_clockTried = false;
#if defined(__APPLE__)
static const int kMonotonic = 6;  // CLOCK_MONOTONIC on Darwin
#else
static const int kMonotonic = 1;  // CLOCK_MONOTONIC on Linux / Android
#endif

uint64_t perfNow() {
    if (!g_clockTried) {
        g_clockTried = true;
        g_clock = (int (*)(int, TimeSpec*))dlsym(PM_RTLD_DEFAULT, "clock_gettime");  // no link stub needed
    }
    TimeSpec t{0, 0};
    if (!g_clock || g_clock(kMonotonic, &t) != 0) return 0;
    return (uint64_t)t.sec * 1000000000ull + (uint64_t)t.nsec;
}

// ---- the managed heap (big custom charts stutter: is it the garbage collector?) ----
// il2cpp_gc_get_used_size: bytes in use; a drop between two reads = a collection ran. GC.CollectionCount(0) counts
// them. Both read once per frame on the main thread (cheap); "alloc" = growth of the heap in use, per part.
static long long (*g_gcUsed)() = nullptr;
static const MethodInfo* g_gcCount = nullptr;
static bool g_gcInit = false;
static void gcInit() {
    if (g_gcInit) return;
    g_gcInit = true;
    g_gcUsed = (long long (*)())il2cpp::optionalApi("il2cpp_gc_get_used_size");
    long long (*heap)() = (long long (*)())il2cpp::optionalApi("il2cpp_gc_get_heap_size");
    Il2CppClass* GC = findClass("System", "GC");
    g_gcCount = GC ? findMethod(GC, "CollectionCount", 1) : nullptr;
    Il2CppClass* GCol = findClass("UnityEngine.Scripting", "GarbageCollector");
    const MethodInfo* inc = GCol ? findMethod(GCol, "get_isIncremental", 0) : nullptr;
    const MethodInfo* mode = GCol ? findMethod(GCol, "get_GCMode", 0) : nullptr;
    const MethodInfo* slice = GCol ? findMethod(GCol, "get_incrementalTimeSliceNanoseconds", 0) : nullptr;
    pm_log("perf: garbage collector: incremental %d (slice %.1f ms), mode %d, heap %.1f MB, in use %.1f MB%s%s",
           inc ? (int)callm<bool>(inc) : -1, slice ? callm<uint64_t>(slice) / 1e6 : -1.0, mode ? callm<int>(mode) : -1,
           heap ? heap() / 1048576.0 : -1.0, g_gcUsed ? g_gcUsed() / 1048576.0 : -1.0,
           g_gcCount ? "" : " (no GC.CollectionCount)", g_gcUsed ? "" : " (no used size)");
}
long long perfHeapUsed() { return g_gcUsed ? g_gcUsed() : 0; }
static int gcCount() { return g_gcCount ? callm<int>(g_gcCount, 0) : 0; }

static uint64_t g_cur[PF_COUNT], g_sum[PF_COUNT], g_max[PF_COUNT];
static long long g_allocCur[PF_COUNT], g_allocSum[PF_COUNT];
static const void* g_cbAddr[PF_CB_MAX];
static char g_cbName[PF_CB_MAX][40];
static bool g_cbHasName[PF_CB_MAX];
static uint64_t g_cbCur[PF_CB_MAX], g_cbSum[PF_CB_MAX], g_cbMax[PF_CB_MAX];
static int g_cbCalls[PF_CB_MAX];
static int g_cbCount = 0;
static int g_cbFrameMaxSlot = -1;
static uint64_t g_cbFrameMaxNs = 0;
static bool g_perfActive = false;
static uint64_t g_winStart = 0, g_lastFrame = 0, g_worst = 0;
static int g_frames = 0;
static int g_gcLast = -1, g_gcWin = 0, g_gcWithSlow = 0, g_slowWin = 0, g_slowLogged = 0;
static long long g_usedLast = -1, g_usedMax = 0, g_allocWin = 0;

struct PerfDlInfo { const char* fname; void* fbase; const char* sname; void* saddr; };
static int (*g_dladdr)(const void*, PerfDlInfo*) = nullptr;
static bool g_dladdrTried = false;

static void formatUnknownCb(char* dst, int cap, const void* addr) {
    if (!g_dladdrTried) {
        g_dladdrTried = true;
        g_dladdr = (int (*)(const void*, PerfDlInfo*))dlsym(PM_RTLD_DEFAULT, "dladdr");
    }
    PerfDlInfo d = {nullptr, nullptr, nullptr, nullptr};
    uintptr_t p = (uintptr_t)addr;
    if (g_dladdr && addr && g_dladdr(addr, &d) && d.fbase && p >= (uintptr_t)d.fbase)
        snprintf(dst, cap, "+0x%lx", (unsigned long)(p - (uintptr_t)d.fbase));
    else
        snprintf(dst, cap, "0x%lx", (unsigned long)p);
}

void perfCbRegister(int slot, const void* addr, const char* file, const char* expr) {
    if (slot < 0 || slot >= PF_CB_MAX) return;
    g_cbAddr[slot] = addr;
    if (!(g_cbHasName[slot] && (!expr || !*expr))) {
        char* dst = g_cbName[slot];
        const int cap = (int)sizeof(g_cbName[slot]);
        if (expr) {
            while (*expr == ' ' || *expr == '\t' || *expr == '&') expr++;
        }
        if (file && *file && expr && *expr) {
            const char* base = file;
            for (const char* q = file; *q; q++)
                if (*q == '/' || *q == '\\') base = q + 1;
            const char* dot = nullptr;
            for (const char* q = base; *q; q++)
                if (*q == '.') dot = q;
            int blen = dot ? (int)(dot - base) : (int)strlen(base);
            if (blen > 16) blen = 16;
            snprintf(dst, cap, "%.*s:%s", blen, base, expr);
            g_cbHasName[slot] = true;
        } else if (expr && *expr) {
            snprintf(dst, cap, "%s", expr);
            g_cbHasName[slot] = true;
        } else if (!g_cbHasName[slot]) {
            formatUnknownCb(dst, cap, addr);
        }
    }
    if (slot >= __atomic_load_n(&g_cbCount, __ATOMIC_RELAXED))
        __atomic_store_n(&g_cbCount, slot + 1, __ATOMIC_RELEASE);
}

void perfCbAdd(int slot, uint64_t ns) {
    if (slot < 0 || slot >= PF_CB_MAX || ns >= 10000000000ull) return;
    g_cbCur[slot] += ns;
    g_cbCalls[slot]++;
    if (g_cbCur[slot] > g_cbFrameMaxNs) {
        g_cbFrameMaxNs = g_cbCur[slot];
        g_cbFrameMaxSlot = slot;
    }
}

static void logCbTop(const char* label, bool byMax) {
    int cbCount = __atomic_load_n(&g_cbCount, __ATOMIC_ACQUIRE);
    int top[8];
    int nTop = 0;
    for (int k = 0; k < 8; k++) {
        int best = -1;
        uint64_t bestKey = 0, bestTie = 0;
        for (int i = 0; i < cbCount; i++) {
            if (g_cbCalls[i] <= 0) continue;
            bool used = false;
            for (int j = 0; j < nTop; j++)
                if (top[j] == i) {
                    used = true;
                    break;
                }
            if (used) continue;
            uint64_t key = byMax ? g_cbMax[i] : g_cbSum[i];
            uint64_t tie = byMax ? g_cbSum[i] : g_cbMax[i];
            if (best < 0 || key > bestKey || (key == bestKey && tie > bestTie)) {
                best = i;
                bestKey = key;
                bestTie = tie;
            }
        }
        if (best < 0) break;
        top[nTop++] = best;
    }
    if (nTop == 0) return;
    char b[700];
    int n = snprintf(b, sizeof b, "perf: cb %s (avg/max us, calls):", label);
    for (int k = 0; k < nTop && n < (int)sizeof b - 64; k++) {
        int i = top[k];
        const char* nm = g_cbName[i][0] ? g_cbName[i] : "?";
        int avgUs = (int)(g_cbSum[i] / (uint64_t)g_cbCalls[i] / 1000ull);
        int maxUs = (int)(g_cbMax[i] / 1000ull);
        n += snprintf(b + n, sizeof b - n, " %s %d/%d(%d)%s", nm, avgUs, maxUs, g_cbCalls[i], k + 1 < nTop ? "," : "");
    }
    pm_log("%s", b);
}

bool perfActive() { return g_perfActive; }

void perfAdd(int slot, uint64_t ns) {
    if (slot >= 0 && slot < PF_COUNT && ns < 10000000000ull) g_cur[slot] += ns;
}
void perfAlloc(int slot, long long usedBefore) {
    if (slot < 0 || slot >= PF_COUNT || !g_gcUsed || usedBefore <= 0) return;
    long long d = g_gcUsed() - usedBefore;
    if (d > 0) g_allocCur[slot] += d;  // (a collection inside: the drop is not counted)
}

void perfFrame() {
    uint64_t now = perfNow();
    if (!now) return;
    uint64_t frameNs = g_lastFrame ? now - g_lastFrame : 0;
    if (frameNs > g_worst) g_worst = frameNs;
    g_lastFrame = now;
    bool playing = g_cur[PF_GAME_NOTES] > 0;  // the game's note update ran in the frame that just ended
    g_perfActive = playing;
    if (playing) gcInit();
    if (g_gcInit) {
        int c = gcCount();
        long long used = perfHeapUsed();
        int dc = g_gcLast >= 0 && c >= g_gcLast ? c - g_gcLast : 0;
        if (used > 0 && g_usedLast > 0 && used > g_usedLast) g_allocWin += used - g_usedLast;
        if (used > g_usedMax) g_usedMax = used;
        if (playing) {
            g_gcWin += dc;
            // a long frame: did a collection run in it? (the logs showed single 50..90 ms note updates on big charts)
            if (frameNs > 30000000ull && frameNs < 5000000000ull) {
                bool gcRan = dc > 0 || (!g_gcCount && used > 0 && g_usedLast > 0 && used < g_usedLast);
                g_slowWin++;
                if (gcRan) g_gcWithSlow++;
                if (g_slowLogged < 40) {
                    g_slowLogged++;
                    const char* maxCb =
                        g_cbFrameMaxSlot >= 0 && g_cbName[g_cbFrameMaxSlot][0] ? g_cbName[g_cbFrameMaxSlot] : "none";
                    pm_log("perf: slow frame %.0f ms: collection %s, heap in use %.1f MB, game notes %.1f ms (+%.0f KB), "
                           "PhiMe callbacks %.1f ms (+%.0f KB), max cb %s %.2f ms",
                           frameNs / 1e6, gcRan ? "YES" : "no", used / 1048576.0, g_cur[PF_GAME_NOTES] / 1e6,
                           g_allocCur[PF_GAME_NOTES] / 1024.0, g_cur[PF_CALLBACKS] / 1e6,
                           g_allocCur[PF_CALLBACKS] / 1024.0, maxCb, g_cbFrameMaxNs / 1e6);
                }
            }
        }
        g_gcLast = c;
        g_usedLast = used;
    }
    for (int i = 0; i < PF_COUNT; i++) {
        g_sum[i] += g_cur[i];
        if (g_cur[i] > g_max[i]) g_max[i] = g_cur[i];
        g_cur[i] = 0;
        g_allocSum[i] += g_allocCur[i];
        g_allocCur[i] = 0;
    }
    int cbCount = __atomic_load_n(&g_cbCount, __ATOMIC_ACQUIRE);
    for (int i = 0; i < cbCount; i++) {
        g_cbSum[i] += g_cbCur[i];
        if (g_cbCur[i] > g_cbMax[i]) g_cbMax[i] = g_cbCur[i];
        g_cbCur[i] = 0;
    }
    g_cbFrameMaxSlot = -1;
    g_cbFrameMaxNs = 0;
    g_frames++;
    if (!g_winStart) g_winStart = now;
    if (now - g_winStart < 10000000000ull) return;
    // only while a song runs (the game's note update took time in this window)
    if (g_sum[PF_GAME_NOTES] > 0 && g_frames > 0) {
        static const char* const names[PF_COUNT] = {"game notes", "pass2", "critical", "skin scan", "hit fx",
                                                     "mask", "hud", "instantiate", "callbacks"};
        char b[800];
        double secs = (now - g_winStart) / 1e9;
        int n = snprintf(b, sizeof b, "perf: %.1f s, %d frames (%.1f fps, worst %.0f ms); avg/max us per frame:", secs,
                         g_frames, g_frames / secs, g_worst / 1e6);
        for (int i = 0; i < PF_COUNT && n < (int)sizeof b - 40; i++)
            n += snprintf(b + n, sizeof b - n, " %s %d/%d%s", names[i], (int)(g_sum[i] / g_frames / 1000),
                          (int)(g_max[i] / 1000), i + 1 < PF_COUNT ? "," : "");
        if (g_gcInit && n < (int)sizeof b - 200)
            snprintf(b + n, sizeof b - n,
                     "; GC %d collections, %d frames > 30 ms (%d with a collection), heap in use max %.1f MB, "
                     "allocated %.1f KB/frame (game notes %.1f, PhiMe callbacks %.1f)",
                     g_gcWin, g_slowWin, g_gcWithSlow, g_usedMax / 1048576.0, g_allocWin / 1024.0 / g_frames,
                     g_allocSum[PF_GAME_NOTES] / 1024.0 / g_frames, g_allocSum[PF_CALLBACKS] / 1024.0 / g_frames);
        pm_log("%s", b);
        logCbTop("top max", true);
        logCbTop("top total", false);
    }
    for (int i = 0; i < PF_COUNT; i++) g_sum[i] = g_max[i] = 0, g_allocSum[i] = 0;
    for (int i = 0; i < cbCount; i++) g_cbSum[i] = g_cbMax[i] = 0, g_cbCalls[i] = 0;
    g_frames = 0;
    g_worst = 0;
    g_winStart = now;
    g_gcWin = g_slowWin = g_gcWithSlow = 0;
    g_usedMax = 0;
    g_allocWin = 0;
}
