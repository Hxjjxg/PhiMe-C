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
static uint64_t g_winStart = 0, g_lastFrame = 0, g_worst = 0;
static int g_frames = 0;
static int g_gcLast = -1, g_gcWin = 0, g_gcWithSlow = 0, g_slowWin = 0, g_slowLogged = 0;
static long long g_usedLast = -1, g_usedMax = 0, g_allocWin = 0;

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
                g_slowWin++;
                if (dc) g_gcWithSlow++;
                if (g_slowLogged < 40) {
                    g_slowLogged++;
                    pm_log("perf: slow frame %.0f ms: collection %s, heap in use %.1f MB, game notes %.1f ms (+%.0f KB), "
                           "PhiMe callbacks %.1f ms (+%.0f KB)",
                           frameNs / 1e6, dc ? "YES" : "no", used / 1048576.0, g_cur[PF_GAME_NOTES] / 1e6,
                           g_allocCur[PF_GAME_NOTES] / 1024.0, g_cur[PF_CALLBACKS] / 1e6, g_allocCur[PF_CALLBACKS] / 1024.0);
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
    }
    for (int i = 0; i < PF_COUNT; i++) g_sum[i] = g_max[i] = 0, g_allocSum[i] = 0;
    g_frames = 0;
    g_worst = 0;
    g_winStart = now;
    g_gcWin = g_slowWin = g_gcWithSlow = 0;
    g_usedMax = 0;
    g_allocWin = 0;
}
