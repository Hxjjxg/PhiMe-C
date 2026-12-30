// 回放 (replay): the last full play, played again by the game itself from what was recorded.
//
// Recording (every normal level: not autoplay / practice / the hide bar preview / the game's course mode). Notes are
// keyed by their index in JudgeControl.chartNoteSortByTime (the same chart gives the same list, also after a
// retry, which keeps the very same chart objects):
//   - taps / hold heads: the offset the game judged them with (critical.cpp -> hudOffsetHit -> replayHit);
//   - drags / flicks: hit or not (their touch flags, seen before each note update);
//   - holds: the time the hold broke (HoldControl.missed turning on), if it did.
// The record of the play is kept once its result screen opens; that screen gets a 回放 button, which runs the
// result screen's own Retry (the Level scene again) as a replay level.
//
// Replaying: touch judging is off (only the pause button), and right before each note update the recorded hits are
// handed to the game: a tap / hold head gets its touch flag when the chart reaches its recorded hit time, and for
// that update its ChartNote.realTime is moved so that realTime - now is exactly the recorded offset (the game then
// scores the same Perfect / Good / Bad, Critical included; realTime is put back right after the update). Holds are
// kept held (_safeFrame) until their recorded break, drags / flicks hit get their flags in time, missed notes are
// left alone. Score, combo, effects and sounds all come from the game.
// Seek / speed / pause run on the practice machinery (practice.cpp: reseed, seekAudio, pitch); after a seek the
// score is set from the record (counts of the notes before that time; ScoreControl.Update makes the score from them).
#include "practice.h"
#include "replay_score.h"

using namespace il2cpp;
using namespace unity;

static struct {
    bool ok;
    int numPC, numLists[4], ctlNote[4];
    Il2CppClass* ctlClass[4];
    int pcNow, pcJc, pcScore, pcPlaying, pcAas;
    int jcSorted, jcNum;
    int noteTime, noteHold, noteJudged, noteFlick, noteType;
    int dragJudged, holdIsJudged, holdJudged, holdSafe, holdMissed, holdOver, holdPerfect, holdJudgeTime;
    int scInts[8];  // _combo maxcombo perfect good bad miss early late
    int scFlags[2];  // isAllPerfect isFullCombo
    int aasKey;
    const MethodInfo* locRetry;
    int listItems = -1, listSize = -1;
} X;

enum { G_CRIT = RG_CRIT, G_PERFECT = RG_PERFECT, G_GOOD = RG_GOOD, G_BAD = RG_BAD, G_MISS = RG_MISS };

// ---- one recorded play ----
struct Play {
    int n = 0, cap = 0;
    float *time = nullptr, *off = nullptr, *brk = nullptr, *jtime = nullptr, *holdLen = nullptr;
    uint8_t *grade = nullptr, *hit = nullptr, *type = nullptr;
    float win[4] = {0.04f, 0.08f, 0.16f, 0.22f};
    uint32_t sum = 0;
    char key[128] = {0};
    bool course = false;  // played with 课题模式判定 (course.cpp): its replay is judged that way too
    bool alloc(int k) {
        if (k > cap) {
            free(time), free(off), free(brk), free(jtime), free(holdLen), free(grade), free(hit), free(type);
            time = (float*)malloc(sizeof(float) * k);
            off = (float*)malloc(sizeof(float) * k);
            brk = (float*)malloc(sizeof(float) * k);
            jtime = (float*)malloc(sizeof(float) * k);
            holdLen = (float*)malloc(sizeof(float) * k);
            grade = (uint8_t*)malloc(k);
            hit = (uint8_t*)malloc(k);
            type = (uint8_t*)malloc(k);
            cap = time && off && brk && jtime && holdLen && grade && hit && type ? k : 0;
            if (!cap) {
                free(time), free(off), free(brk), free(jtime), free(holdLen), free(grade), free(hit), free(type);
                time = off = brk = jtime = holdLen = nullptr;
                grade = hit = type = nullptr;
                return false;
            }
        }
        n = k;
        return true;
    }
};
static ReplayPlayView playView(const Play& p) {
    ReplayPlayView v;
    v.n = p.n;
    v.time = p.time;
    v.off = p.off;
    v.brk = p.brk;
    v.jtime = p.jtime;
    v.holdLen = p.holdLen;
    v.grade = p.grade;
    v.hit = p.hit;
    v.type = p.type;
    for (int i = 0; i < 4; i++) v.win[i] = p.win[i];
    return v;
}
static Play g_pa, g_pb;
static Play* g_cur = &g_pa;   // being recorded
static Play* g_last = &g_pb;  // the last finished play (what a replay plays)
static bool g_lastOk = false;

// ---- ChartNote -> index (open addressing) ----
static void** g_mk = nullptr;
static int* g_mv = nullptr;
static int g_mcap = 0;
static unsigned mhash(void* p) {
    uintptr_t x = (uintptr_t)p >> 3;
    x ^= x >> 15;
    return (unsigned)(x * 2654435761u);
}
static bool mapBuild(Obj** e, int n) {
    int cap = 4096;
    while (cap < n * 2) cap <<= 1;
    if (cap != g_mcap) {
        free(g_mk), free(g_mv);
        g_mk = (void**)malloc(sizeof(void*) * cap);
        g_mv = (int*)malloc(sizeof(int) * cap);
        g_mcap = g_mk && g_mv ? cap : 0;
        if (!g_mcap) return false;
    }
    memset(g_mk, 0, sizeof(void*) * g_mcap);
    for (int i = 0; i < n; i++) {
        if (!e[i]) continue;
        for (unsigned j = mhash(e[i]) & (g_mcap - 1);; j = (j + 1) & (g_mcap - 1)) {
            if (g_mk[j] == e[i]) break;
            if (!g_mk[j]) {
                g_mk[j] = e[i];
                g_mv[j] = i;
                break;
            }
        }
    }
    return true;
}
static int mapGet(void* p) {
    if (!p || !g_mcap) return -1;
    for (unsigned j = mhash(p) & (g_mcap - 1);; j = (j + 1) & (g_mcap - 1)) {
        if (g_mk[j] == p) return g_mv[j];
        if (!g_mk[j]) return -1;
    }
}

static int listView(Obj* list, Obj*** out) {
    if (!list) return 0;
    if (X.listItems < 0) {
        Il2CppClass* k = il2cpp_object_get_class(list);
        X.listItems = fieldOffset(k, "_items");
        X.listSize = fieldOffset(k, "_size");
        if (X.listItems < 0 || X.listSize < 0) return 0;
    }
    Il2CppArray* items = fld<Il2CppArray*>(list, X.listItems);
    int n = fld<int>(list, X.listSize);
    if (!items || n <= 0 || (uintptr_t)n > items->max_length) return 0;
    *out = (Obj**)arrayData(items);
    return n;
}

// ---- level state ----
static bool g_pending = false;  // the 回放 button was tapped: the next level is a replay
static bool g_sticky = false;   // the pause menu's 重开 inside a replay stays a replay (until song select)
static bool g_level = false;    // this level is a replay
static bool g_recording = false;
static bool g_ready = false;     // the chart was seen: arrays / map set up
static bool g_mismatch = false;  // the replay's chart is not the recorded one
static bool g_fresh = false;     // a play was just kept (its result screen shows the button)
static Handle g_pcH;
static float g_prevNow = -1e9f, g_dt = 1.f / 60;
static float g_maxOff = 0, g_timeSlack = 0;  // replay bounds from setup(): max early offset and max |noteTime - r.time|
static int g_dragCaught = 0;  // diagnostics: drags whose hit was seen only after the update (recording)
static int g_driven = 0, g_drivenK[4];  // diagnostics: hits handed to the game in this replay (per list)
static int g_nudged = 0;  // diagnostics: offsets moved into their grade's band in this replay (gradedOffset)

bool replayLevelActive() { return g_level; }
// the play this replay level replays was a course mode run (course.cpp follows it instead of the 普通 | 课题 switch)
bool replayPlayCourse() { return g_level && g_lastOk && g_last->course; }

bool replayLevelBegin() {
    g_level = (g_pending || g_sticky) && g_lastOk && X.ok && sandboxReady();
    g_pending = false;
    g_sticky = g_level;
    g_recording = false;
    g_ready = false;
    g_mismatch = false;
    g_maxOff = 0;
    g_timeSlack = 0;
    g_driven = 0;
    g_nudged = 0;
    for (int& d : g_drivenK) d = 0;
    return g_level;
}

void replaySongSelect() {
    g_sticky = false;
    g_pending = false;
}

static float classifyWin[4];
static int classify(float off) {
    float t = off < 0 ? -off : off;
    return t <= classifyWin[0] ? G_CRIT : t < classifyWin[1] ? G_PERFECT : t < classifyWin[2] ? G_GOOD : G_BAD;
}

static void replayFrame(void*);

void replayLevelStart(Obj* pc) {
    g_pcH.set(pc);
    g_prevNow = -1e9f;
    if (g_level) {
        LOG("replay: this level replays the last play (%d notes)", g_last->n);
        onEveryFrame(replayFrame);
        return;
    }
    g_recording = X.ok && !autoplayLevelActive() && !g_cfg.practice && !maskPreviewPending() && !maskPreviewActive() &&
                  !gameChallengeLevel() && !courseClean();
}

// first note update with the chart in place: the index map, and the record arrays (recording) or the check (replay)
static bool setup(Obj* pc) {
    Obj* jc = fld<Obj*>(pc, X.pcJc);
    Obj** e = nullptr;
    int n = alive(jc) ? listView(fld<Obj*>(jc, X.jcSorted), &e) - fakeNoteCount() : 0;  // (fakes: at the end)
    if (n <= 0) return false;
    if (!mapBuild(e, n)) return false;
    uint32_t sum = (uint32_t)n;
    for (int i = 0; i < n; i++) sum = sum * 31u + (uint32_t)(int)((e[i] ? fld<float>(e[i], X.noteTime) : 0) * 1000);
    if (g_recording) {
        if (!g_cur->alloc(n)) {
            g_recording = false;
            LOG("replay: no memory for %d notes, not recording", n);
            return false;
        }
        for (int i = 0; i < n; i++) {
            g_cur->time[i] = e[i] ? fld<float>(e[i], X.noteTime) : 0;
            g_cur->off[i] = 0;
            g_cur->brk[i] = -1;
            g_cur->jtime[i] = -1e9f;
            g_cur->holdLen[i] = e[i] && X.noteHold >= 0 ? fld<float>(e[i], X.noteHold) : 0;
            g_cur->grade[i] = G_MISS;
            g_cur->hit[i] = 0;
            g_cur->type[i] = (uint8_t)(e[i] && X.noteType >= 0 ? fld<int>(e[i], X.noteType) : 0);
        }
        g_cur->sum = sum;
        g_cur->key[0] = 0;
        g_dragCaught = 0;
        Obj* aas = fld<Obj*>(pc, X.pcAas);
        if (alive(aas) && X.aasKey >= 0) utf8(fld<Il2CppString*>(aas, X.aasKey), g_cur->key, sizeof g_cur->key);
        critWindows(&classifyWin[0], &classifyWin[1], &classifyWin[2], &classifyWin[3]);
        for (int i = 0; i < 4; i++) g_cur->win[i] = classifyWin[i];
        g_cur->course = courseLevelActive();
        LOG("replay: recording this play (%d notes, %s%s)", n, g_cur->key, g_cur->course ? ", course mode" : "");
    } else {
        g_mismatch = n != g_last->n || sum != g_last->sum;
        g_maxOff = 0;
        g_timeSlack = 0;
        if (!g_mismatch) {
            Play& r = *g_last;
            for (int i = 0; i < n; i++) {
                float nt = e[i] ? fld<float>(e[i], X.noteTime) : 0;
                float diff = nt - r.time[i];
                if (diff < 0) diff = -diff;
                if (!(diff >= 0)) g_timeSlack = 1e30f;
                else if (diff > g_timeSlack) g_timeSlack = diff;
                if (r.hit[i]) {
                    float o = r.off[i];
                    if (!(o <= 1e30f)) g_maxOff = 1e30f;
                    else if (o > g_maxOff) g_maxOff = o;
                }
            }
        }
        LOG("replay: chart %d notes, record %d notes -> %s", n, g_last->n,
            g_mismatch ? "NOT the recorded chart, nothing is replayed" : "same chart");
    }
    g_ready = true;
    return true;
}

static Obj* noteOf(Obj* ctl, int k) { return ctl ? fld<Obj*>(ctl, X.ctlNote[k]) : nullptr; }

void replayHit(Obj* ctl, float offset) {
    if (!g_recording || !g_ready || !ctl) return;
    Il2CppClass* k = il2cpp_object_get_class(ctl);
    int kind = k == X.ctlClass[0] ? 0 : k == X.ctlClass[2] ? 2 : -1;
    if (kind < 0) return;
    int i = mapGet(noteOf(ctl, kind));
    if (i < 0 || g_cur->hit[i]) return;
    // the windows the game judges this very update with (course mode moves them with the frame time)
    critWindows(&classifyWin[0], &classifyWin[1], &classifyWin[2], &classifyWin[3]);
    int g = classify(offset);
    if (kind == 2 && g == G_BAD) return;  // HoldControl.Judge ignores heads at >= goodRange (they become Miss)
    g_cur->hit[i] = 1;
    g_cur->off[i] = offset;
    g_cur->grade[i] = (uint8_t)g;
    if (kind == 0) g_cur->jtime[i] = g_cur->time[i] - offset;  // tap takes effect at actual hit time
}

// notes whose realTime this update moved (put back after it)
static const int kShiftMax = 256;
static Obj* g_shifted[kShiftMax];
static float g_shiftT[kShiftMax];
static int g_shiftN = 0;
// holds being held while recording (to see them break)
static const int kHoldMax = 512;
static Obj* g_holds[kHoldMax];
static int g_holdIdx[kHoldMax];
static int g_holdN = 0;
// drags near their time, not flagged yet while recording: DragControl.Judge reads the fingers itself, so a drag the
// finger reaches in the frame of its time is flagged (DragControl.isJudged), scored Perfect and destroyed inside one
// update (before the update its flag was still false). Note: ChartNote.isJudged can already be set by JudgeControl
// on nearby taps, so we must NOT filter by !noteJudged and instead check DragControl.isJudged directly after the update.
static const int kDragMax = 512;
static Obj* g_dragCtl[kDragMax];
static int g_dragIdx[kDragMax];
static int g_dragN = 0;

static void shift(Obj* note, float t) {
    if (g_shiftN >= kShiftMax) return;
    g_shifted[g_shiftN] = note;
    g_shiftT[g_shiftN] = fld<float>(note, X.noteTime);
    g_shiftN++;
    fld<float>(note, X.noteTime) = t;
}

static float g_scrubT = -1;  // the seek bar's time while a finger drags it (-1: not dragging)

// The offset handed to the game for a recorded tap / hold head: the recorded one, moved just inside the band of the
// recorded grade when the windows of this update would judge it otherwise. The game judges |offset| against the
// windows of the moment (course mode: 40 / 90 / 140 ms + half the average frame time, which differs between the play
// and its replay; 1.6.4 replays of course plays came out all Perfect).
static float g_liveWin[4];
static float gradedOffset(const Play& r, int i) {
    float off = r.off[i], t = off < 0 ? -off : off, s = off < 0 ? -1.f : 1.f;
    const float c = g_liveWin[0], p = g_liveWin[1], g = g_liveWin[2], b = g_liveWin[3], m = 0.0005f;
    float lo = 0, hi = 1e9f;  // the grade's band: lo <= t < hi
    switch (r.grade[i]) {
        case G_CRIT: hi = c; break;
        case G_PERFECT: lo = c + m, hi = p; break;
        case G_GOOD: lo = p, hi = g; break;
        case G_BAD: lo = g, hi = b; break;
        default: return off;
    }
    if (t >= lo && t < hi - m) return off;
    float u = t < lo ? lo + m : hi - m;
    if (u < lo) u = lo;  // (a band narrower than the margin)
    if (g_nudged++ < 4)
        LOG("replay: note %d recorded %+.1f ms (grade %d), handed over as %+.1f ms (windows %.1f / %.1f / %.1f / %.1f)",
            i, off * 1000, r.grade[i], s * u * 1000, c * 1000, p * 1000, g * 1000, b * 1000);
    return s * u;
}

static void drive(Obj* num, float now) {
    Play& r = *g_last;
    const float lead = g_dt * 0.5f;  // the hit lands in the frame nearest its time
    critWindows(&g_liveWin[0], &g_liveWin[1], &g_liveWin[2], &g_liveWin[3]);
    // Cheap bounds on ChartNote.realTime before mapGet (with rounding slack); NaN / huge bounds fall through to mapGet.
    const float tapLimit = now + g_maxOff + lead + g_timeSlack + 0.05f;
    const float dragWin = 0.08f + g_timeSlack + 0.01f;
    const float flickLimit = now + 0.08f + g_timeSlack + 0.01f;

    Obj** e = nullptr;
    int n = listView(fld<Obj*>(num, X.numLists[0]), &e);
    for (int j = 0; j < n; j++) {  // tap
        if (j + 8 < n && e[j + 8]) __builtin_prefetch((char*)e[j + 8] + X.ctlNote[0]);
        Obj* note = noteOf(e[j], 0);
        if (!note || fld<bool>(note, X.noteJudged) || fld<float>(note, X.noteTime) > tapLimit) continue;
        int i = mapGet(note);
        if (i < 0 || !r.hit[i] || now < r.time[i] - r.off[i] - lead) continue;
        fld<bool>(note, X.noteJudged) = true;
        shift(note, now + gradedOffset(r, i));  // the game judges realTime - now = the recorded offset (its grade)
        g_driven++, g_drivenK[0]++;
    }

    n = listView(fld<Obj*>(num, X.numLists[1]), &e);
    for (int j = 0; j < n; j++) {  // drag
        if (j + 8 < n && e[j + 8]) __builtin_prefetch((char*)e[j + 8] + X.dragJudged);
        Obj* c = e[j];
        if (!c || fld<bool>(c, X.dragJudged)) continue;
        Obj* note = fld<Obj*>(c, X.ctlNote[1]);
        if (!note) continue;
        float d = fld<float>(note, X.noteTime) - now;
        if (d > dragWin || d < -dragWin) continue;
        int i = mapGet(note);
        if (i < 0 || !r.hit[i]) continue;
        float dt = r.time[i] - now;
        if (dt <= 0.08f && dt >= -0.08f) {
            fld<bool>(c, X.dragJudged) = true;
            g_driven++, g_drivenK[1]++;
        }
    }

    n = listView(fld<Obj*>(num, X.numLists[2]), &e);
    for (int j = 0; j < n; j++) {  // hold head, then the body
        if (j + 8 < n && e[j + 8]) __builtin_prefetch((char*)e[j + 8] + X.holdJudged);
        Obj* c = e[j];
        if (!c) continue;
        if (fld<bool>(c, X.holdJudged)) {
            Obj* note = fld<Obj*>(c, X.ctlNote[2]);
            int i = note ? mapGet(note) : -1;
            if (i >= 0 && r.hit[i] && (r.brk[i] < 0 || now < r.brk[i] - 3 * g_dt)) fld<int>(c, X.holdSafe) = 3;
            continue;
        }
        Obj* note = fld<Obj*>(c, X.ctlNote[2]);
        if (!note || fld<bool>(note, X.noteJudged) || fld<float>(note, X.noteTime) > tapLimit) continue;
        int i = mapGet(note);
        if (i < 0 || !r.hit[i] || now < r.time[i] - r.off[i] - lead) continue;
        fld<bool>(note, X.noteJudged) = true;
        shift(note, now + gradedOffset(r, i));  // the game judges realTime - now = the recorded offset (its grade)
        g_driven++, g_drivenK[2]++;
    }

    n = listView(fld<Obj*>(num, X.numLists[3]), &e);
    for (int j = 0; j < n; j++) {  // flick
        if (j + 8 < n && e[j + 8]) __builtin_prefetch((char*)e[j + 8] + X.ctlNote[3]);
        Obj* note = noteOf(e[j], 3);
        if (!note || fld<bool>(note, X.noteFlick) || fld<float>(note, X.noteTime) > flickLimit) continue;
        int i = mapGet(note);
        if (i < 0 || !r.hit[i]) continue;
        if (r.time[i] - now <= 0.08f) {
            fld<bool>(note, X.noteFlick) = true;
            g_driven++, g_drivenK[3]++;
        }
    }
}

static void recordFlags(Obj* num, float now) {
    Play& r = *g_cur;
    g_holdN = 0;
    g_dragN = 0;

    Obj** e = nullptr;
    int n = listView(fld<Obj*>(num, X.numLists[1]), &e);
    for (int j = 0; j < n; j++) {  // drag: flag set (any time), or within +-0.15 s to re-check after update
        if (j + 8 < n && e[j + 8]) __builtin_prefetch((char*)e[j + 8] + X.dragJudged);
        Obj* c = e[j];
        if (!c) continue;
        if (fld<bool>(c, X.dragJudged)) {
            Obj* note = fld<Obj*>(c, X.ctlNote[1]);
            int i = note ? mapGet(note) : -1;
            if (i >= 0 && !r.hit[i]) {
                r.hit[i] = 1;
                r.grade[i] = G_CRIT;  // drags / flicks: always Perfect (counted as Critical)
                r.jtime[i] = r.time[i];
            }
            continue;
        }
        if (g_dragN >= kDragMax) continue;
        Obj* note = fld<Obj*>(c, X.ctlNote[1]);
        if (!note) continue;
        float d = fld<float>(note, X.noteTime) - now;
        if (!(d <= 0.15f && d >= -0.15f)) continue;
        int i = mapGet(note);
        if (i < 0 || r.hit[i]) continue;
        g_dragCtl[g_dragN] = c;
        g_dragIdx[g_dragN++] = i;
    }

    n = listView(fld<Obj*>(num, X.numLists[2]), &e);
    for (int j = 0; j < n && g_holdN < kHoldMax; j++) {  // holds held right now: watched for a break in this update
        if (j + 8 < n && e[j + 8]) __builtin_prefetch((char*)e[j + 8] + X.holdJudged);
        Obj* c = e[j];
        if (!c || !fld<bool>(c, X.holdJudged) || fld<bool>(c, X.holdMissed) || fld<bool>(c, X.holdOver)) continue;
        Obj* note = fld<Obj*>(c, X.ctlNote[2]);
        int i = note ? mapGet(note) : -1;
        if (i < 0) continue;
        g_holds[g_holdN] = c;
        g_holdIdx[g_holdN++] = i;
    }

    n = listView(fld<Obj*>(num, X.numLists[3]), &e);
    for (int j = 0; j < n; j++) {  // flick: flag set (any time)
        if (j + 8 < n && e[j + 8]) __builtin_prefetch((char*)e[j + 8] + X.ctlNote[3]);
        Obj* note = noteOf(e[j], 3);
        if (!note || !fld<bool>(note, X.noteFlick)) continue;
        int i = mapGet(note);
        if (i >= 0 && !r.hit[i]) {
            r.hit[i] = 1;
            r.grade[i] = G_CRIT;  // drags / flicks: always Perfect (counted as Critical)
            r.jtime[i] = r.time[i];
        }
    }
}

bool replayBeforeNotes(Obj* num, bool resumeReplay) {
    g_shiftN = 0;
    g_holdN = 0;
    g_dragN = 0;
    if (!X.ok || (!g_level && !g_recording)) return false;
    Obj* pc = fld<Obj*>(num, X.numPC);
    if (!pc || pc != g_pcH.get()) return false;
    float now = fld<float>(pc, X.pcNow);
    float d = now - g_prevNow;
    if (d > 0.001f && d < 0.1f) g_dt = d;
    g_prevNow = now;
    if (!g_ready && !setup(pc)) return g_level;
    if (resumeReplay) return g_level;  // the resume preview's own copies: not part of the play
    if (g_level) {
        // only while the replay runs: a preview while the bar is dragged (or paused) puts the notes from the drag point
        // on the field with the clock standing there, and driving them scored them again and again (combo went up with
        // every drag back and forth). The score of the dragged point comes from the record instead (scoreAt).
        if (!g_mismatch && g_scrubT < 0 && fld<bool>(pc, X.pcPlaying)) drive(num, now);
        return true;
    }
    recordFlags(num, now);
    return false;
}

void replayAfterNotes(Obj* num) {
    for (int i = 0; i < g_shiftN; i++) fld<float>(g_shifted[i], X.noteTime) = g_shiftT[i];
    g_shiftN = 0;
    if (g_recording && g_ready && g_dragN) {
        for (int j = 0; j < g_dragN; j++) {
            int i = g_dragIdx[j];
            if (g_cur->hit[i] || !fld<bool>(g_dragCtl[j], X.dragJudged)) continue;
            g_cur->hit[i] = 1;
            g_cur->grade[i] = G_CRIT;
            g_cur->jtime[i] = g_cur->time[i];
            g_dragCaught++;
        }
    }
    for (int j = 0; j < g_dragN; j++) g_dragCtl[j] = nullptr;
    g_dragN = 0;
    if (g_recording && g_ready && g_holdN) {
        Obj* pc = fld<Obj*>(num, X.numPC);
        float now = pc ? fld<float>(pc, X.pcNow) : 0;
        for (int j = 0; j < g_holdN; j++) {
            int i = g_holdIdx[j];
            if (fld<bool>(g_holds[j], X.holdMissed) && g_cur->brk[i] < 0) {
                g_cur->brk[i] = now;
                g_cur->jtime[i] = now;
                g_cur->grade[i] = G_MISS;
            } else if (fld<bool>(g_holds[j], X.holdOver) && g_cur->jtime[i] < -1e8f) {
                g_cur->jtime[i] = now;
            }
        }
    }
    g_holdN = 0;
}

// ---------------- result screen: keep the play, 回放 button ----------------
static Handle g_loc, g_btnRoot;
static void onReplayBtn(void*) {
    Obj* loc = (Obj*)g_loc.get();
    if (!alive(loc) || !g_lastOk || g_pending) return;
    if (!sandboxReady()) {
        LOG("replay: start refused: save sandbox unavailable (%s)", sandboxMissingHooks());
        sandboxRefuseDialog(T("回放", "Replay"));
        return;
    }
    g_pending = true;
    LOG("replay: 回放 tapped, the level starts again as a replay");
    if (!invokeSafe(X.locRetry, loc)) {
        g_pending = false;
        LOG("replay: LevelOverControl.Retry failed");
        return;
    }
    Obj* root = (Obj*)g_btnRoot.get();
    if (alive(root)) uiFadeAway(root);
    g_btnRoot.clear();
}

// The game's collectible / data bar (LevelOverControl.collectedTip = Canvas/Canvas/collection, 620x84, anchored at
// the bottom centre, slid in from x 2500 by the result Animator) sat right under the 回放 pill: its anchor and pivot
// go to the bottom left (the Animator moves only the anchored position, which then ends at the left edge + 40).
static Handle g_resultLoc;  // the result screen now shown (its bar is put left again every frame: an animation
                            // that also wrote the anchors would undo it once)
static void collectionToLeft(Obj* loc) {
    static Il2CppClass* LOC = findClass("", "LevelOverControl");
    static int off = LOC ? fieldOffset(LOC, "collectedTip") : -1;
    Obj* go = alive(loc) && off >= 0 ? fld<Obj*>(loc, off) : nullptr;
    Obj* r = alive(go) ? rt(go) : nullptr;
    if (!alive(r)) {
        PM_ONCE("replay: result screen: no collectedTip to move");
        return;
    }
    setAnchorPivot(r, Vec2{0, 0}, Vec2{-40.f / 620.f, 0.5f});
    PM_ONCE("replay: result screen: the collectible / data bar moved to the bottom left");
}

void replayResultStart(Obj* loc) {
    g_sticky = false;
    g_fresh = false;
    g_resultLoc.clear();
    if (g_recording && g_ready && g_cur->n > 0) {
        Play* t = g_last;
        g_last = g_cur;
        g_cur = t;
        g_lastOk = true;
        g_fresh = true;
        int c[5] = {0, 0, 0, 0, 0}, brk = 0;
        for (int i = 0; i < g_last->n; i++) {
            c[g_last->grade[i]]++;
            if (g_last->brk[i] >= 0) brk++;
        }
        LOG("replay: play kept: %d notes, Critical %d Perfect %d Good %d Bad %d Miss %d (%d holds broke, %d drags hit "
            "inside an update)", g_last->n, c[0], c[1], c[2], c[3], c[4], brk, g_dragCaught);
        if (c[G_MISS] > 0) {
            int mt[6] = {0, 0, 0, 0, 0, 0};
            char first[160] = {0};
            int pos = 0, shown = 0;
            for (int i = 0; i < g_last->n; i++) {
                if (g_last->grade[i] != G_MISS) continue;
                int t = g_last->type[i];
                mt[t >= 1 && t <= 4 ? t : 5]++;
                if (shown < 6 && pos < (int)sizeof(first) - 24) {
                    pos += snprintf(first + pos, sizeof(first) - pos, "%s#%d(t%d@%.2f%s)",
                                    shown ? " " : "", i, t, g_last->time[i], g_last->brk[i] >= 0 ? ",brk" : "");
                    shown++;
                }
            }
            LOG("replay: missed by type (1=tap 2=drag 3=hold 4=flick): tap %d drag %d hold %d flick %d other %d [%s]",
                mt[1], mt[2], mt[3], mt[4], mt[5], first);
        }
    }
    g_recording = false;
    g_level = false;
    if (!g_fresh || !X.locRetry) {
        PM_ONCE("replay: result screen has no replay button, collectedTip kept in place");
        return;
    }
    // a quiet ivory pill, bottom centre — built before moving collectedTip
    Obj* root = overlayCanvas("PhiMeReplayButton", 31000);
    if (!root) {
        PM_ONCE("replay: replay button failed to build, collectedTip kept in place");
        return;
    }
    Vec2 pos{0, -canvasH() / 2 + 52};
    Obj* border = image(root, "replayBtn", SPR_ROUND, rgb(0xE8E6DC, 0.95f), Vec2{0.5f, 0.5f}, pos, Vec2{196, 60}, 30, true);
    if (!border) {
        destroy(gameObject(root));
        PM_ONCE("replay: replay button failed to build, collectedTip kept in place");
        return;
    }
    Obj* fill = image(rt(border), "fill", SPR_ROUND, rgb(0xFAF9F5, 0.95f), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{192, 56}, 28);
    image(rt(fill), "dot", SPR_CIRCLE, rgb(0xD97757), Vec2{0.5f, 0.5f}, Vec2{-58, 0}, Vec2{14, 14});
    text(rt(fill), T("回放", "Replay"), 24, rgb(0x141413), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
         Vec2{10, 0}, Vec2{140, 44});
    ensureEventSystem();
    onClick(gameObject(border), border, onReplayBtn, nullptr);
    g_loc.set(loc);
    g_btnRoot.set(root);
    g_resultLoc.set(loc);
    collectionToLeft(loc);
    onEveryFrame(replayFrame);  // (keeps the bar left while the replay button is up)
}

// ---------------- the replay bar ----------------
// Hidden at first (shown for 3 s at the start); a tap anywhere shows it, another tap outside it hides it. Paused or at
// the end it stays. [暂停 / 播放] time   [0.5x 0.75x 1x 1.5x 2x]   and the seek bar with the Good / Bad / Miss marks.
static const float kSpeeds[5] = {0.5f, 0.75f, 1.f, 1.5f, 2.f};
static const Color kGlass{0.07f, 0.07f, 0.09f, 0.70f}, kHair{1, 1, 1, 0.16f};
static const int kClay = 0xD97757, kIvory = 0xFAF9F5, kInk = 0x141413;
static Handle g_ui, g_group, g_playLbl, g_time, g_fill, g_knob, g_marks;
static Handle g_spdFill[5], g_spdLbl[5];
static Pixels g_markPx;
static float g_panelW = 0, g_trackW = 0, g_y0 = 0, g_wc = 0;
static float g_alpha = 0, g_target = 1, g_hideAt = 0;
static int g_speedSel = 2;
static bool g_ended = false;
static int g_lastSec = -1, g_lastPlaying = -1;
// touch
static int g_finger = -1;
static int g_downOn = 0;  // 0 nothing, 1 bar, 2 play, 3.. speed buttons, -1 outside (toggle)
static Vec2 g_downPos;
static bool g_scrubWasPlaying = false;

static const float kPanelH = 132, kRow1 = 30, kRow2 = -32, kPlayW = 116, kSpdW = 78, kSpdGap = 8;
static float playX() { return -g_panelW / 2 + 24 + kPlayW / 2; }
static float spdX(int i) { return g_panelW / 2 - 24 - (4 - i) * (kSpdW + kSpdGap) - kSpdW / 2; }

static void drawMarks() {
    Obj* raw = (Obj*)g_marks.get();
    if (!alive(raw) || g_prac.songLen < 1) return;
    const int W = 720, H = 2;
    uint8_t* px = pixelsBegin(g_markPx, W, H);
    if (!px) return;
    static int cnt[W][3];
    memset(cnt, 0, sizeof cnt);
    Play& r = *g_last;
    ReplayPlayView v = playView(r);
    int marks = 0;
    for (int i = 0; i < r.n; i++) {
        int g = r.grade[i];
        if (g < G_GOOD) continue;
        int x = (int)(replayEventTime(v, i) / g_prac.songLen * W);
        if (x < 0) x = 0;
        if (x >= W) x = W - 1;
        cnt[x][g - G_GOOD]++;
        marks++;
    }
    // one mark: light (alpha 0.5) but clear; overlapping marks build up (1 - 0.5^n)
    const Color col[3] = {rgb(0x5AA9F2), rgb(0xEF5B4C), rgb(0xA8A49A)};
    for (int x = 0; x < W; x++) {
        int t = cnt[x][0] + cnt[x][1] + cnt[x][2];
        uint8_t c[4] = {0, 0, 0, 0};
        if (t) {
            float r_ = 0, g_ = 0, b_ = 0;
            for (int k = 0; k < 3; k++) {
                r_ += col[k].r * cnt[x][k];
                g_ += col[k].g * cnt[x][k];
                b_ += col[k].b * cnt[x][k];
            }
            float a = 1;
            for (int k = 0; k < t && k < 8; k++) a *= 0.5f;
            c[0] = (uint8_t)(r_ / t * 255), c[1] = (uint8_t)(g_ / t * 255), c[2] = (uint8_t)(b_ / t * 255);
            c[3] = (uint8_t)((1 - a) * 255);
        }
        for (int y = 0; y < H; y++) memcpy(px + (y * W + x) * 4, c, 4);
    }
    pixelsEnd(g_markPx, raw);
    LOG("replay: bar marks drawn (%d Good / Bad / Miss)", marks);
}

static void paintSpeeds() {
    for (int i = 0; i < 5; i++) {
        Obj* f = (Obj*)g_spdFill[i].get();
        Obj* l = (Obj*)g_spdLbl[i].get();
        bool on = i == g_speedSel;
        if (alive(f)) setColor(f, on ? rgb(kClay) : Color{1, 1, 1, 0.06f});
        if (alive(l)) setColor(l, on ? rgb(0xFFFFFF) : rgb(kIvory, 0.72f));
    }
}

// '<' in the top left (where the game's pause button was): leaves the replay. The game's pause button is hidden and
// not checked in a replay (its menu's 继续 / 重开 mean nothing here, and it could not be pressed while paused).
static bool g_leavingReplay = false;
static void onBack(void*) {
    if (g_leavingReplay) return;
    g_leavingReplay = true;
    LOG("replay: < tapped, leaving the replay");
    practiceReplayPlay(false);
    if (!practiceLeaveLevel()) g_leavingReplay = false;
}
static Handle g_gamePause;
static void hideGamePause() {
    Obj* go = (Obj*)g_gamePause.get();
    if (!alive(go)) {
        static Il2CppClass* UIC = findClass("", "LevelUICont");
        static int off = UIC ? fieldOffset(UIC, "pause") : -1;
        Obj* ui = UIC && off >= 0 ? findObjectOfType(UIC) : nullptr;
        go = alive(ui) ? fld<Obj*>(ui, off) : nullptr;
        if (!alive(go)) return;
        g_gamePause.set(go);
        LOG("replay: the game's pause button hidden, '<' leaves the replay");
    }
    if (activeSelf(go)) setActive(go, false);
}

static void buildUi() {
    Obj* root = overlayCanvas("PhiMeReplay", 30400);
    g_ui.set(root);
    float H = canvasH();
    Vec2 ss = screenSize();
    g_wc = ss.y > 0 ? H * ss.x / ss.y : H * 1.5f;
    g_leavingReplay = false;
    {
        Vec2 at{-g_wc / 2 + 72, H / 2 - 72};
        Obj* hit = image(root, "backBtn", SPR_SOLID, Color{1, 1, 1, 0}, Vec2{0.5f, 0.5f}, at, Vec2{132, 132}, 0, true);
        practiceBackIcon(rt(hit), Vec2{0, 0}, 60);
        ensureEventSystem();
        onClick(gameObject(hit), hit, onBack, nullptr);
    }
    g_panelW = g_wc - 96 > 1640 ? 1640 : g_wc - 96;
    g_trackW = g_panelW - 64;
    g_y0 = -H / 2 + 24 + kPanelH / 2;
    Obj* panel = newUI("panel", root);
    place(panel, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, g_y0}, Vec2{g_panelW, kPanelH});
    g_group.set(addCanvasGroup(gameObject(panel)));
    Obj* border = image(panel, "border", SPR_ROUND, kHair, Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_panelW + 2, kPanelH + 2}, 27);
    Obj* bg = image(rt(border), "bg", SPR_ROUND, kGlass, Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_panelW, kPanelH}, 26);
    Obj* p = rt(bg);
    // play / pause
    Obj* pb = image(p, "play", SPR_ROUND, rgb(kIvory, 0.95f), Vec2{0.5f, 0.5f}, Vec2{playX(), kRow1}, Vec2{kPlayW, 48}, 24);
    g_playLbl.set(text(rt(pb), T("暂停", "Pause"), 23, rgb(kInk), MiddleCenter, true, Vec2{0.5f, 0.5f},
                       Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{kPlayW, 44}));
    // time
    g_time.set(text(p, "0:00 / 0:00", 23, rgb(kIvory, 0.85f), MiddleLeft, false, Vec2{0.5f, 0.5f}, Vec2{0, 0.5f},
                    Vec2{playX() + kPlayW / 2 + 22, kRow1}, Vec2{320, 40}));
    // speeds
    static const char* const names[5] = {"0.5x", "0.75x", "1x", "1.5x", "2x"};
    for (int i = 0; i < 5; i++) {
        Obj* f = image(p, "speed", SPR_ROUND, Color{1, 1, 1, 0.06f}, Vec2{0.5f, 0.5f}, Vec2{spdX(i), kRow1},
                       Vec2{kSpdW, 44}, 22);
        g_spdFill[i].set(f);
        g_spdLbl[i].set(text(rt(f), names[i], 21, rgb(kIvory, 0.72f), MiddleCenter, true, Vec2{0.5f, 0.5f},
                             Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{kSpdW, 40}));
    }
    paintSpeeds();
    // seek bar: track, played part, marks, knob
    image(p, "track", SPR_ROUND, rgb(kIvory, 0.22f), Vec2{0.5f, 0.5f}, Vec2{0, kRow2}, Vec2{g_trackW, 8}, 4);
    g_fill.set(image(p, "played", SPR_ROUND, rgb(kClay, 0.95f), Vec2{0.5f, 0.5f}, Vec2{-g_trackW / 2, kRow2},
                     Vec2{0, 8}, 4));
    Obj* raw = rawImage(p, "marks", Vec2{0.5f, 0.5f}, Vec2{0, kRow2}, Vec2{g_trackW, 26});
    g_marks.set(raw);
    g_knob.set(image(p, "knob", SPR_CIRCLE, rgb(kIvory), Vec2{0.5f, 0.5f}, Vec2{-g_trackW / 2, kRow2}, Vec2{26, 26}));
    drawMarks();
    g_alpha = 0;
    g_target = 1;
    g_hideAt = timeSinceLevelLoad() + 3.f;  // shown for a moment at the start, so it is known to be there
    g_lastSec = -1;
    g_lastPlaying = -1;
    if (g_mismatch) setText((Obj*)g_time.get(), T("回放与谱面不符", "Replay does not match the chart"));
}

static void uiClear() {
    g_gamePause.clear();
    g_ui.clear(), g_group.clear(), g_playLbl.clear(), g_time.clear(), g_fill.clear(), g_knob.clear(), g_marks.clear();
    for (int i = 0; i < 5; i++) g_spdFill[i].clear(), g_spdLbl[i].clear();
    pixelsFree(g_markPx);
    g_finger = -1;
    g_scrubT = -1;
    g_ended = false;
    g_speedSel = 2;
}

int replayNotePending(Obj* chartNote, float t) {
    if (!g_level || !g_ready || g_mismatch || !chartNote) return -1;
    int i = mapGet(chartNote);
    if (i < 0) return -1;
    return replayNotePendingAt(playView(*g_last), i, t) ? 1 : 0;
}

// Holds whose head was already accepted before t and whose break/completion is still at/after t:
// restore their active held state right after reseed so they stay held until their recorded break or end.
static void restoreOngoingHolds(Obj* pc, float t) {
    if (g_mismatch || !alive(pc) || X.jcNum < 0) return;
    Obj* jc = fld<Obj*>(pc, X.pcJc);
    Obj* num = alive(jc) ? fld<Obj*>(jc, X.jcNum) : nullptr;
    if (!alive(num)) return;
    Obj** e = nullptr;
    int n = listView(fld<Obj*>(num, X.numLists[2]), &e);
    if (n <= 0) return;
    Play& r = *g_last;
    ReplayPlayView v = playView(r);
    int restored = 0;
    for (int j = 0; j < n; j++) {
        Obj* c = e[j];
        if (!alive(c)) continue;
        Obj* note = fld<Obj*>(c, X.ctlNote[2]);
        int i = note ? mapGet(note) : -1;
        if (i < 0 || !replayHoldOngoingAt(v, i, t)) continue;
        fld<bool>(note, X.noteJudged) = true;
        if (X.holdIsJudged >= 0) fld<bool>(c, X.holdIsJudged) = true;
        fld<bool>(c, X.holdJudged) = true;
        fld<bool>(c, X.holdMissed) = false;
        fld<bool>(c, X.holdOver) = false;
        fld<int>(c, X.holdSafe) = 3;
        if (X.holdPerfect >= 0) {
            float a = r.off[i] < 0 ? -r.off[i] : r.off[i];
            fld<bool>(c, X.holdPerfect) = a < r.win[1];
        }
        if (X.holdJudgeTime >= 0) fld<float>(c, X.holdJudgeTime) = r.off[i];
        restored++;
    }
    if (restored > 0) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG("replay: restored %d ongoing hold(s) after seek to %.2f", restored, t);
        }
    }
}

// the score as it stood right before chart time t (ordered by actual judgement-effective time)
static void scoreAt(Obj* pc, float t) {
    Obj* sc = fld<Obj*>(pc, X.pcScore);
    if (!alive(sc) || g_mismatch) return;
    ReplayScoreState st;
    if (!replayComputeScoreAt(playView(*g_last), t, &st)) {
        PM_ONCE("replay: scoreAt out of memory");
        return;
    }
    int v[8] = {st.combo, st.maxCombo, st.perfect, st.good, st.bad, st.miss, st.early, st.late};
    for (int i = 0; i < 8; i++)
        if (X.scInts[i] >= 0) fld<int>(sc, X.scInts[i]) = v[i];
    if (X.scFlags[0] >= 0) fld<bool>(sc, X.scFlags[0]) = st.isAllPerfect;
    if (X.scFlags[1] >= 0) fld<bool>(sc, X.scFlags[1]) = st.isFullCombo;
    critSetCount(st.crit, st.perfect);
}

static void seekTo(Obj* pc, float t) {
    practiceReplaySeek(t);
    restoreOngoingHolds(pc, t);
    scoreAt(pc, t);
    g_ended = false;
    LOG("replay: seek to %.2f", t);
}

void replayReachedEnd() {
    if (g_ended) return;
    g_ended = true;
    practiceReplayPlay(false);
    g_target = 1;
    LOG("replay: the end of the song (%d hits replayed: tap %d drag %d hold %d flick %d; %d offsets moved into their "
        "grade's band)", g_driven, g_drivenK[0], g_drivenK[1], g_drivenK[2], g_drivenK[3], g_nudged);
}

static void fmt(char* b, int cap, float t) {
    int s = t < 0 ? 0 : (int)t;
    snprintf(b, cap, "%d:%02d", s / 60, s % 60);
}

static float trackFrac(float x) {
    float f = (x + g_trackW / 2) / g_trackW;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

static int hitTest(Vec2 p) {  // canvas units relative to the panel centre
    if (p.y > kRow2 - 34 && p.y < kRow2 + 26 && p.x > -g_trackW / 2 - 24 && p.x < g_trackW / 2 + 24) return 1;
    if (p.y > kRow1 - 30 && p.y < kRow1 + 30) {
        if (p.x > playX() - kPlayW / 2 - 8 && p.x < playX() + kPlayW / 2 + 8) return 2;
        for (int i = 0; i < 5; i++)
            if (p.x > spdX(i) - kSpdW / 2 - 4 && p.x < spdX(i) + kSpdW / 2 + 4) return 3 + i;
    }
    if (p.x > -g_panelW / 2 && p.x < g_panelW / 2 && p.y > -kPanelH / 2 && p.y < kPanelH / 2) return 0;
    return -1;
}

static void touchTick(Obj* pc, bool playing) {
    TouchInfo t[4];
    int n = touches(t, 4);
    float H = canvasH();
    bool shown = g_target > 0.5f;
    for (int i = 0; i < n; i++) {
        Vec2 c = screenToCanvas(t[i].pos);
        Vec2 p{c.x, c.y - g_y0};
        if (t[i].phase == 0 && g_finger < 0) {
            // the game's pause button corner stays the game's
            if (c.x < -g_wc / 2 + g_wc * 0.16f && c.y > H / 2 - H * 0.2f) continue;
            g_finger = t[i].id;
            g_downOn = shown ? hitTest(p) : -1;
            g_downPos = c;
            if (g_downOn == 1 && g_prac.songLen >= 1) {  // seek: paused while the finger is down
                g_scrubWasPlaying = playing && !g_ended;
                if (playing) practiceReplayPlay(false);
                g_scrubT = trackFrac(p.x) * g_prac.songLen;
                practicePreview(g_scrubT);
                restoreOngoingHolds(pc, g_scrubT);
                scoreAt(pc, g_scrubT);  // the play's real score at the dragged point, every preview
            }
            continue;
        }
        if (t[i].id != g_finger) continue;
        if (t[i].phase == 1 || t[i].phase == 2) {
            if (g_downOn == 1 && g_scrubT >= 0) {
                float s = trackFrac(p.x) * g_prac.songLen;
                if (s < g_scrubT - 0.01f || s > g_scrubT + 0.01f) {
                    g_scrubT = s;
                    practicePreview(s);
                    restoreOngoingHolds(pc, s);
                    scoreAt(pc, s);
                }
            }
            continue;
        }
        // ended / cancelled
        int on = g_downOn;
        g_finger = -1;
        g_hideAt = 0;  // touched: no more auto hiding
        float dx = c.x - g_downPos.x, dy = c.y - g_downPos.y;
        bool tap = t[i].phase == 3 && dx * dx + dy * dy < 40 * 40;
        if (on == 1 && g_scrubT >= 0) {
            float s = g_scrubT;
            g_scrubT = -1;
            seekTo(pc, s);
            if (g_scrubWasPlaying) practiceReplayPlay(true);
        } else if (on == 2 && tap) {
            if (playing) {
                practiceReplayPlay(false);
            } else {
                float now = fld<float>(pc, X.pcNow);
                if (g_ended || now >= g_prac.songLen - 0.35f) seekTo(pc, 0);
                g_ended = false;
                practiceReplayPlay(true);
            }
        } else if (on >= 3 && tap) {
            g_speedSel = on - 3;
            practiceReplaySpeed(kSpeeds[g_speedSel]);
            paintSpeeds();
            LOG("replay: speed x%.2f", kSpeeds[g_speedSel]);
        } else if (on == -1 && tap) {
            g_target = shown ? 0.f : 1.f;  // a tap outside the bar: show / hide it
        }
    }
}

static void replayFrame(void*) {
    static int lastFrame = -1;
    int f = frameCount();
    if (f == lastFrame) return;
    lastFrame = f;
    Obj* rl = (Obj*)g_resultLoc.get();
    if (rl) {
        if (alive(rl) && alive((Obj*)g_btnRoot.get())) collectionToLeft(rl);
        else g_resultLoc.clear();
    }
    Obj* pc = (Obj*)g_pcH.get();
    if (!g_level || !alive(pc)) {
        if (g_ui.h) uiClear();
        return;
    }
    if (!alive((Obj*)g_ui.get())) {
        if (g_ui.h) uiClear();
        if (g_prac.songLen < 1 || !g_ready) return;  // the song's length and the chart first
        buildUi();
    }
    hideGamePause();
    bool playing = fld<bool>(pc, X.pcPlaying);
    touchTick(pc, playing);
    playing = fld<bool>(pc, X.pcPlaying);
    // paused / at the end: the bar stays
    if (!playing && g_finger < 0) g_target = 1;
    if (g_hideAt > 0 && timeSinceLevelLoad() > g_hideAt) {
        g_hideAt = 0;
        if (playing) g_target = 0;
    }
    float dt = unscaledDt();
    g_alpha += (g_target - g_alpha) * (dt * 10 > 1 ? 1 : dt * 10);
    Obj* grp = (Obj*)g_group.get();
    if (alive(grp)) setGroupAlpha(grp, g_alpha);
    if (g_alpha < 0.01f && g_target < 0.5f) return;

    float len = g_prac.songLen;
    float now = g_scrubT >= 0 ? g_scrubT : fld<float>(pc, X.pcNow);
    float fr = len > 0 ? now / len : 0;
    fr = fr < 0 ? 0 : fr > 1 ? 1 : fr;
    Obj* fill = (Obj*)g_fill.get();
    if (alive(fill)) {
        setPos(rt(fill), Vec2{-g_trackW / 2 + g_trackW * fr / 2, kRow2});
        setSize(rt(fill), Vec2{g_trackW * fr, 8});
    }
    Obj* knob = (Obj*)g_knob.get();
    if (alive(knob)) setPos(rt(knob), Vec2{-g_trackW / 2 + g_trackW * fr, kRow2});
    int sec = (int)now;
    if (sec != g_lastSec && !g_mismatch) {
        g_lastSec = sec;
        char a[16], b[16], s[40];
        fmt(a, sizeof a, now);
        fmt(b, sizeof b, len);
        snprintf(s, sizeof s, "%s / %s", a, b);
        Obj* tt = (Obj*)g_time.get();
        if (alive(tt)) setText(tt, s);
    }
    bool showPlaying = playing && g_scrubT < 0;
    if ((int)showPlaying != g_lastPlaying) {
        g_lastPlaying = showPlaying;
        Obj* l = (Obj*)g_playLbl.get();
        if (alive(l)) setText(l, showPlaying ? T("暂停", "Pause") : T("播放", "Play"));
    }
}

bool replayInstall() {
    Il2CppClass* NUM = findClass("", "NoteUpdateManager");
    Il2CppClass* PC = findClass("", "ProgressControl");
    Il2CppClass* JC = findClass("", "JudgeControl");
    Il2CppClass* Note = findClass("", "ChartNote");
    Il2CppClass* Score = findClass("", "ScoreControl");
    Il2CppClass* AAS = findClass("", "AddressableAudioSource");
    Il2CppClass* LOC = findClass("", "LevelOverControl");
    static const char* const ctl[4] = {"ClickControl", "DragControl", "HoldControl", "FlickControl"};
    static const char* const lists[4] = {"clickControls", "dragControls", "holdControls", "flickControls"};
    if (!NUM || !PC || !JC || !Note || !Score) return false;
    bool ok = true;
    X.numPC = fieldOffset(NUM, "progressControl");
    for (int k = 0; k < 4; k++) {
        X.ctlClass[k] = findClass("", ctl[k]);
        X.numLists[k] = fieldOffset(NUM, lists[k]);
        X.ctlNote[k] = X.ctlClass[k] ? fieldOffset(X.ctlClass[k], "noteInfor") : -1;
        ok = ok && X.ctlClass[k] && X.numLists[k] >= 0 && X.ctlNote[k] >= 0;
    }
    X.pcNow = fieldOffset(PC, "nowTime");
    X.pcJc = fieldOffset(PC, "judgeControl");
    X.pcScore = fieldOffset(PC, "scoreControl");
    X.pcPlaying = fieldOffset(PC, "isPlaying");
    X.pcAas = fieldOffset(PC, "audioSource");
    X.jcSorted = fieldOffset(JC, "chartNoteSortByTime");
    X.jcNum = fieldOffset(JC, "noteUpdateManager");
    X.noteTime = fieldOffset(Note, "realTime");
    X.noteHold = fieldOffset(Note, "holdTime");
    X.noteJudged = fieldOffset(Note, "isJudged");
    X.noteFlick = fieldOffset(Note, "isJudgedForFlick");
    X.noteType = fieldOffset(Note, "type");
    X.dragJudged = X.ctlClass[1] ? fieldOffset(X.ctlClass[1], "isJudged") : -1;
    X.holdIsJudged = X.ctlClass[2] ? fieldOffset(X.ctlClass[2], "isJudged") : -1;
    X.holdJudged = X.ctlClass[2] ? fieldOffset(X.ctlClass[2], "judged") : -1;
    X.holdSafe = X.ctlClass[2] ? fieldOffset(X.ctlClass[2], "_safeFrame") : -1;
    X.holdMissed = X.ctlClass[2] ? fieldOffset(X.ctlClass[2], "missed") : -1;
    X.holdOver = X.ctlClass[2] ? fieldOffset(X.ctlClass[2], "judgeOver") : -1;
    X.holdPerfect = X.ctlClass[2] ? fieldOffset(X.ctlClass[2], "isPerfect") : -1;
    X.holdJudgeTime = X.ctlClass[2] ? fieldOffset(X.ctlClass[2], "_judgeTime") : -1;
    static const char* const in[8] = {"_combo", "maxcombo", "perfect", "good", "bad", "miss", "early", "late"};
    for (int i = 0; i < 8; i++) X.scInts[i] = fieldOffset(Score, in[i]);
    X.scFlags[0] = fieldOffset(Score, "isAllPerfect");
    X.scFlags[1] = fieldOffset(Score, "isFullCombo");
    X.aasKey = AAS ? fieldOffset(AAS, "clipKey") : -1;
    X.locRetry = LOC ? findMethod(LOC, "Retry", 0) : nullptr;
    const int must[] = {X.numPC, X.pcNow, X.pcJc, X.pcScore, X.pcPlaying, X.pcAas, X.jcSorted, X.noteTime,
                        X.noteJudged, X.noteFlick, X.dragJudged, X.holdJudged, X.holdSafe, X.holdMissed, X.holdOver};
    for (int v : must) ok = ok && v >= 0;
    X.ok = ok;
    LOG("replay: %s (result button %s)", ok ? "ready" : "OFF (fields missing)", X.locRetry ? "on" : "MISSING");
    return ok;
}
