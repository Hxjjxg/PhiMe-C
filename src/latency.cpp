// 延迟分析 (latency check): every tap / hold head offset of the last 20 plays, and from them a suggestion for the
// game's 音频延迟 setting.
//
// Offsets come from critical.cpp (through hudOffsetHit), the same numbers the timing bar shows: note time - judge
// time, in chart seconds, + = early. Drags and flicks have no timing. Not recorded: autoplay, practice mode, the
// hide bar preview, the game's own course mode (mod features off), the resume replay (critical.cpp does not count
// it). A play is kept when it has at least kMinHits hits.
//
// The setting: GameInformation.offset (seconds; the settings screen shows it x1000 as "+5ms", in 5 ms steps).
// The game runs the chart at nowTime = music time - (chart offsets + this delay), so a hit at a constant c seconds
// after the music's beat reads offset = delay - c, and the delay that centres the hits is delay - median(offset).
// The plays only make sense for the delay they were played with: when the setting differs from the one the history
// was recorded at (checked at every level start and whenever the panel shows it) the history is cleared.
//
// File: <PhiMeMod folder>/latency.txt (text: "delay <ms>", then "play <unix time> <n>" + n offsets in 0.1 ms).
#include "mod.h"

using namespace il2cpp;
using namespace unity;

static const int kPlays = 20;       // plays kept
static const int kMaxHits = 6000;   // per play
static const int kMinHits = 30;     // a shorter play (quit at once) is not kept
static const int kRange = 2500;     // offsets kept: +-250 ms, in 0.1 ms
static const int kNoDelay = -999999;

struct Play {
    long time;
    int n;
    short* v;  // 0.1 ms, + = early
};
static Play g_plays[kPlays];  // oldest first
static int g_playN = 0;
static int g_delayMs = kNoDelay;  // the setting the history was recorded at
static bool g_loaded = false;

// the play in progress
static short g_cur[kMaxHits];
static int g_curN = 0;
static bool g_curOn = false;
static Handle g_pc;
static Obj* g_recent[64];  // a judged tap can be reported on two frames
static int g_recentI = 0;
static bool g_frameOn = false;

static struct {
    Il2CppClass* GI;
    FieldInfo* main;
    int offset = -1;
} L;

// the game's 音频延迟 setting in ms (kNoDelay when unknown)
static int settingMs() {
    if (!L.GI) {
        L.GI = findClass("", "GameInformation");
        if (!L.GI) return kNoDelay;
        L.main = il2cpp_class_get_field_from_name(L.GI, "_main");
        L.offset = fieldOffset(L.GI, "offset");
    }
    Obj* gi = nullptr;
    if (L.main) il2cpp_field_static_get_value(L.main, &gi);
    if (!gi || L.offset < 0) return kNoDelay;
    float d = fld<float>(gi, L.offset);
    if (!(d > -5 && d < 5)) return kNoDelay;
    return (int)(d * 1000 + (d < 0 ? -0.5f : 0.5f));
}

// ---- file ----
static bool filePath(char* out, int cap) {
    const char* dir = modFolderPath();
    if (!dir || !dir[0]) return false;
    snprintf(out, cap, "%s/latency.txt", dir);
    return true;
}

static void freePlays() {
    for (int i = 0; i < g_playN; i++) free(g_plays[i].v);
    g_playN = 0;
}

static bool num(const char*& p, const char* end, long* out) {
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
    bool neg = false;
    if (p < end && (*p == '-' || *p == '+')) neg = *p++ == '-';
    if (p >= end || *p < '0' || *p > '9') return false;
    long v = 0;
    while (p < end && *p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    *out = neg ? -v : v;
    return true;
}
static bool word(const char*& p, const char* end, const char* w) {
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
    int n = (int)strlen(w);
    if (end - p < n || memcmp(p, w, n) != 0) return false;
    p += n;
    return true;
}

static void load() {
    if (g_loaded) return;
    g_loaded = true;
    char path[512];
    if (!filePath(path, sizeof path)) return;
    int fd = open(path, 0);
    if (fd < 0) return;
    long size = lseek(fd, 0, 2);
    lseek(fd, 0, 0);
    if (size <= 0 || size > 8 * 1024 * 1024) {
        close(fd);
        return;
    }
    char* buf = (char*)malloc(size);
    long got = buf ? read(fd, buf, size) : -1;
    close(fd);
    if (got != size) {
        free(buf);
        return;
    }
    const char *p = buf, *end = buf + size;
    long v;
    if (word(p, end, "delay") && num(p, end, &v)) {
        g_delayMs = (int)v;
        while (g_playN < kPlays && word(p, end, "play")) {
            long t, n;
            if (!num(p, end, &t) || !num(p, end, &n) || n < 0 || n > kMaxHits) break;
            short* vals = (short*)malloc(sizeof(short) * (n ? n : 1));
            if (!vals) break;
            int k = 0;
            for (; k < n && num(p, end, &v); k++) vals[k] = (short)(v < -kRange ? -kRange : v > kRange ? kRange : v);
            if (k < n) {
                free(vals);
                break;
            }
            g_plays[g_playN++] = Play{t, (int)n, vals};
        }
    }
    free(buf);
    LOG("latency: %d play(s) loaded, recorded at delay %+d ms", g_playN, g_delayMs);
}

static void save() {
    char path[512], tmp[520];
    if (!filePath(path, sizeof path)) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int total = 0;
    for (int i = 0; i < g_playN; i++) total += g_plays[i].n;
    int cap = 64 + g_playN * 48 + total * 7;
    char* b = (char*)malloc(cap);
    if (!b) return;
    int n = snprintf(b, cap, "delay %d\n", g_delayMs == kNoDelay ? 0 : g_delayMs);
    for (int i = 0; i < g_playN && n < cap; i++) {
        n += snprintf(b + n, cap - n, "play %ld %d\n", g_plays[i].time, g_plays[i].n);
        for (int k = 0; k < g_plays[i].n && n < cap; k++)
            n += snprintf(b + n, cap - n, (k % 32 == 31 || k == g_plays[i].n - 1) ? "%d\n" : "%d ", g_plays[i].v[k]);
    }
    if (n > cap) n = cap;
    int fd = open(tmp, PM_O_REPLACE, 0644);
    bool ok = fd >= 0 && write(fd, b, n) == n;
    if (fd >= 0) close(fd);
    free(b);
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) LOG("latency: could not write %s", path);
}

static void resetTo(int delayMs, const char* why) {
    if (g_playN) LOG("latency: %d play(s) cleared (%s)", g_playN, why);
    freePlays();
    g_delayMs = delayMs;
    save();
}

// the setting moved away from the one the history was recorded at: start over
static void checkSetting() {
    load();
    int now = settingMs();
    if (now == kNoDelay) return;
    if (g_delayMs == kNoDelay) {
        g_delayMs = now;
        return;
    }
    if (now != g_delayMs) {
        char why[96];
        snprintf(why, sizeof why, "delay setting %+d -> %+d ms", g_delayMs, now);
        resetTo(now, why);
    }
}

// ---- recording ----
static void finishPlay(const char* how) {
    if (!g_curOn) return;
    g_curOn = false;
    g_pc.clear();
    if (g_curN < kMinHits) {
        LOG("latency: play %s with %d hit(s), not kept", how, g_curN);
        g_curN = 0;
        return;
    }
    short* v = (short*)malloc(sizeof(short) * g_curN);
    if (!v) return;
    memcpy(v, g_cur, sizeof(short) * g_curN);
    if (g_playN == kPlays) {
        free(g_plays[0].v);
        for (int i = 1; i < kPlays; i++) g_plays[i - 1] = g_plays[i];
        g_playN--;
    }
    g_plays[g_playN++] = Play{time(nullptr), g_curN, v};
    long sum = 0;
    for (int i = 0; i < g_curN; i++) sum += g_cur[i];
    LOG("latency: play %s, %d hits, mean %+.1f ms (+ = early), %d play(s) kept", how, g_curN,
        sum / 10.0 / g_curN, g_playN);
    g_curN = 0;
    save();
}

static void latFrame(void*) {
    if (!g_curOn) return;
    Obj* pc = (Obj*)g_pc.get();
    if (!pc || !alive(pc)) finishPlay("ended");
}

void latencyLevelStart(Obj* pc) {
    finishPlay("restarted");  // a retry starts the next level before the old one is gone
    checkSetting();
    g_curN = 0;
    g_recentI = 0;
    for (Obj*& r : g_recent) r = nullptr;
    const char* skip = autoplayLevelActive() ? "autoplay"
                       : replayLevelActive() ? "replay"
                       : g_cfg.practice      ? "practice mode"
                       : maskPreviewPending() || maskPreviewActive() ? "hide bar preview"
                                             : nullptr;
    if (skip) {
        LOG("latency: not recorded (%s)", skip);
        return;
    }
    g_curOn = true;
    g_pc.set(pc);
    if (!g_frameOn) {
        g_frameOn = true;
        onEveryFrame(latFrame);
    }
}

void latencyHit(Obj* note, float offset) {
    if (!g_curOn || g_curN >= kMaxHits) return;
    for (Obj* r : g_recent)
        if (r == note) return;
    g_recent[g_recentI++ & 63] = note;
    float t = offset * 10000;
    if (!(t > -kRange && t < kRange)) return;  // (also NaN)
    g_cur[g_curN++] = (short)(t + (t < 0 ? -0.5f : 0.5f));
}

// ---- analysis ----
struct Stats {
    int plays, n;
    float median, mean, sd, p10, p90;  // ms, + = early (mean and sd over the middle 80 %)
    float last[5];                     // median of each of the last plays, newest last
    int lastN;
};
static int g_hist[2 * kRange + 1];

static float histQuantile(int n, float q) {  // value at the q-quantile, ms
    long want = (long)(q * (n - 1));
    long seen = 0;
    for (int i = 0; i <= 2 * kRange; i++) {
        seen += g_hist[i];
        if (seen > want) return (i - kRange) / 10.f;
    }
    return 0;
}

static float playMedian(const Play& p) {
    for (int& h : g_hist) h = 0;
    for (int k = 0; k < p.n; k++) g_hist[p.v[k] + kRange]++;
    return histQuantile(p.n, 0.5f);
}

static bool analyse(Stats* s) {
    *s = Stats{};
    s->plays = g_playN;
    for (int i = 0; i < g_playN; i++) s->n += g_plays[i].n;
    if (!s->n) return false;
    s->lastN = g_playN < 5 ? g_playN : 5;
    for (int i = 0; i < s->lastN; i++) s->last[i] = playMedian(g_plays[g_playN - s->lastN + i]);
    for (int& h : g_hist) h = 0;
    for (int i = 0; i < g_playN; i++)
        for (int k = 0; k < g_plays[i].n; k++) g_hist[g_plays[i].v[k] + kRange]++;
    s->median = histQuantile(s->n, 0.5f);
    s->p10 = histQuantile(s->n, 0.1f);
    s->p90 = histQuantile(s->n, 0.9f);
    // mean / spread of the middle 80 % (a stray Bad or a mis-tap does not pull it)
    double sum = 0, sq = 0;
    long cnt = 0;
    for (int i = 0; i <= 2 * kRange; i++) {
        float ms = (i - kRange) / 10.f;
        if (!g_hist[i] || ms < s->p10 || ms > s->p90) continue;
        sum += (double)ms * g_hist[i];
        sq += (double)ms * ms * g_hist[i];
        cnt += g_hist[i];
    }
    if (cnt) {
        s->mean = (float)(sum / cnt);
        double var = sq / cnt - (sum / cnt) * (sum / cnt);
        s->sd = var > 0 ? __builtin_sqrtf((float)var) : 0;
    }
    return true;
}

static int roundi(float v) { return (int)(v + (v < 0 ? -0.5f : 0.5f)); }
static int round5(float v) { return roundi(v / 5) * 5; }

// "偏早 12.4 ms" / "偏晚 3.0 ms" / "准 0.0 ms"
static void side(char* out, int cap, float ms) {
    float a = ms < 0 ? -ms : ms;
    if (a < 0.05f) snprintf(out, cap, "%s", T("正好 0.0 ms", "on time, 0.0 ms"));
    else snprintf(out, cap, ms > 0 ? T("偏早 %.1f ms", "%.1f ms early") : T("偏晚 %.1f ms", "%.1f ms late"), a);
}

static const int kEnoughPlays = 3, kEnoughHits = 300;
static const float kOkMs = 2.5f;  // closer than this: leave the setting as it is

const char* latencySummary() {
    static char s[160];
    checkSetting();
    Stats st;
    if (!analyse(&st)) return T("正常游玩就会自动记录每个音符的偏移", "Records every hit's timing as you play");
    int cur = g_delayMs == kNoDelay ? 0 : g_delayMs;
    char sd[48];
    side(sd, sizeof sd, st.median);
    float a = st.median < 0 ? -st.median : st.median;
    if (st.plays < kEnoughPlays || st.n < kEnoughHits)
        snprintf(s, sizeof s, T("%d 局：%s，再玩几局更准", "%d play(s): %s, play a few more"), st.plays, sd);
    else if (a < kOkMs)
        snprintf(s, sizeof s, T("%d 局：%s，不用改", "%d plays: %s, keep it"), st.plays, sd);
    else
        snprintf(s, sizeof s, T("%d 局：%s，建议改为 %+d ms", "%d plays: %s, try %+d ms"), st.plays, sd,
                 round5(cur - st.median));
    return s;
}

static void onReset() {
    int now = settingMs();
    resetTo(now == kNoDelay ? g_delayMs : now, "reset from the panel");
    panelRefresh();
}

void latencyOpen() {
    static char b[1400];
    checkSetting();
    Stats st;
    int cur = g_delayMs == kNoDelay ? 0 : g_delayMs;
    int n = 0;
    if (!analyse(&st)) {
        snprintf(b, sizeof b,
                 T("还没有记录。\n\n正常游玩时，PhiMe 会记下每个 Tap 和 Hold 头的打击偏移（精确到 0.1 ms），保留最近 20 局，"
                   "打完几局后在这里给出音频延迟的建议。\n\n现在的音频延迟：%+d ms",
                   "Nothing recorded yet.\n\nWhile you play, PhiMe records the timing of every Tap and Hold head (to 0.1 ms) "
                   "over your last 20 plays, and suggests an audio latency here after a few plays.\n\nAudio latency now: %+d ms"),
                 cur);
        saveMessage(T("延迟分析", "Latency check"), b);
        return;
    }
    char med[48], mean[48], lo[48], hi[48];
    side(med, sizeof med, st.median);
    side(mean, sizeof mean, st.mean);
    side(lo, sizeof lo, st.p90);  // (+ = early: p90 is the earliest end)
    side(hi, sizeof hi, st.p10);
    n += snprintf(b + n, sizeof b - n, T("最近 %d 局，共 %d 次击打；现在的音频延迟 %+d ms\n\n",
                                         "Last %d play(s), %d hits; audio latency now %+d ms\n\n"),
                  st.plays, st.n, cur);
    n += snprintf(b + n, sizeof b - n, T("中位偏移：%s\n平均（去掉两头各 10%%）：%s\n", "Median: %s\nMean (middle 80%%): %s\n"),
                  med, mean);
    n += snprintf(b + n, sizeof b - n, T("离散 ±%.1f ms；80%% 的击打在 %s 到 %s 之间\n", "Spread ±%.1f ms; 80%% of hits between %s and %s\n"),
                  st.sd, lo, hi);
    n += snprintf(b + n, sizeof b - n, "%s", T("最近几局的中位（+ 为偏早）：", "Recent plays' medians (+ = early): "));
    for (int i = 0; i < st.lastN; i++)
        n += snprintf(b + n, sizeof b - n, i ? " / %+.1f" : "%+.1f", st.last[i]);
    n += snprintf(b + n, sizeof b - n, " ms\n\n");
    float a = st.median < 0 ? -st.median : st.median;
    int exact = roundi(cur - st.median), step = round5(cur - st.median);
    if (st.plays < kEnoughPlays || st.n < kEnoughHits)
        n += snprintf(b + n, sizeof b - n,
                      T("数据还不够（至少 %d 局、%d 次击打）。目前看建议是 %+d ms，再玩几局会更可靠。\n",
                        "Not enough yet (at least %d plays, %d hits). So far it points to %+d ms; a few more plays make it reliable.\n"),
                      kEnoughPlays, kEnoughHits, exact);
    else if (a < kOkMs)
        n += snprintf(b + n, sizeof b - n, T("建议：不用改，现在的 %+d ms 已经很准。\n", "Suggestion: keep %+d ms, it is right on.\n"), cur);
    else
        n += snprintf(b + n, sizeof b - n,
                      T("建议：把音频延迟从 %+d ms 改为 %+d ms（设置里每格 5 ms，最接近的是 %+d ms）。\n",
                        "Suggestion: change the audio latency from %+d ms to %+d ms (the setting moves in 5 ms steps: %+d ms).\n"),
                      cur, exact, step);
    snprintf(b + n, sizeof b - n, "%s",
             T("\n改了音频延迟后，这里的记录会清空重新统计。只算 Tap 和 Hold 头；自动游玩、练习模式不计。"
               "偏移里也包含你自己的打击习惯。",
               "\nChanging the audio latency clears this and starts over. Taps and Hold heads only; autoplay and practice "
               "are not counted. Your own timing habits are part of the offsets."));
    SaveDialog d = {};
    d.title = T("延迟分析", "Latency check");
    d.body = b;
    d.ok = T("好", "OK");
    d.extra = T("清空记录", "Clear");  // (left edge; not "cancel": tapping outside the card cancels)
    d.onExtra = onReset;
    d.height = 560;
    saveDialog(d);
    LOG("latency: shown: %d plays, %d hits, median %+.1f ms, mean %+.1f, sd %.1f, setting %+d -> %+d ms", st.plays, st.n,
        st.median, st.mean, st.sd, cur, exact);
}
