// SKIP: a pill at the bottom right of a level.
//   - Intro: when the first note is 3 s or more into the chart, skip to 1.5 s before the first note (1.5.14: the
//     guess of when notes come onto the screen, from the lines' speed / move events, was sometimes too late to
//     react to).
//   - Ending: once the last note is done (no note objects left) and the song still has a while to go, jump the
//     music to its end; the game then ends the level its own way.
//   - Breaks (1.6.5): more than 5 s with no note in the middle of a song (from the latest end of everything before,
//     Hold tails included, to the next note): from 0.3 s into it, skip to 1.5 s before that next note. Every note
//     object of a level exists from its first frame, so this goes by the chart's times, not by what is on the field.
// Not in practice levels (the section editor owns the clock there), not during the resume replay or a pause.
#include "mod.h"
#include "practice.h"

using namespace il2cpp;
using namespace unity;

extern "C" {
double sin(double x);
double cos(double x);
}

static struct {
    int pcNow, pcOffset, pcAas, pcJc, pcPlaying, pcAudioTime;
    int pcLi, pcOver, pcBreak, liOver;  // the end of a level (fastResult)
    int aasTime, aasSrc;
    const MethodInfo *aasSeek, *aasLen;
    int jcSorted, jcLines, jcNum;
    int jlAbove, jlBelow, jlSpeed, jlMove, jlRot;
    int leS, leE, leA, leB, leA2, leB2;  // JudgeLineEvent: startTime endTime start end start2 end2
    int numLists[4];
    int noteTime, noteFloor, noteSpeed, noteType, noteRaw, noteX, noteHold, noteLine;
    Il2CppClass* SpeedEv;
    int evStart, evEnd, evFloor, evValue, evStride, evAdj;
    bool evValueType;
    int listItems = -1, listSize = -1;
    bool ok;
} K;

static Handle g_pc, g_root, g_btn;
static bool g_built = false, g_introDone = false, g_endDone = false, g_down = false;
static int g_introState = 0;  // 0 = not computed yet, 1 = there is an intro to skip, 2 = none
static float g_introTarget = 0, g_alpha = 0, g_endCheck = 0;
static bool g_endReady = false;
static float g_syncT = 0;  // seconds left to watch the music after a jump
static int g_syncFixes = 0;
static int g_mode = 0;  // what a tap does now: 1 = intro, 2 = ending, 3 = a break
static Vec2 g_pos, g_size{196, 64};
// breaks in the middle of the song: [from, next note) with nothing to hit, more than kBreak long
static const float kBreak = 5.f, kBreakLead = 1.5f, kBreakIn = 0.3f;
static const int kBreakMax = 64;
static float g_brFrom[kBreakMax], g_brTo[kBreakMax];  // to = the next note's time
static int g_brN = 0, g_brDone = -1;  // g_brDone: the last break skipped (or left behind)

static int listView(Obj* list, Obj*** out) {
    if (!list) return 0;
    if (K.listItems < 0) {
        Il2CppClass* k = il2cpp_object_get_class(list);
        K.listItems = fieldOffset(k, "_items");
        K.listSize = fieldOffset(k, "_size");
        if (K.listItems < 0 || K.listSize < 0) return 0;
    }
    Il2CppArray* items = fld<Il2CppArray*>(list, K.listItems);
    int n = fld<int>(list, K.listSize);
    if (!items || n <= 0 || (uintptr_t)n > items->max_length) return 0;
    *out = (Obj**)arrayData(items);
    return n;
}
// ---------------- breaks in the middle ----------------
// A note's end: its time, a Hold's plus its length. ChartNote.holdTime is in chart units like ChartNote.time, and
// realTime = time * (1.875 / the line's bpm): a line's seconds per unit come from its notes (realTime / time).
static void computeBreaks(Obj** sorted, int ns) {
    g_brN = 0;
    g_brDone = -1;
    if (K.noteRaw < 0 || K.noteHold < 0 || K.noteType < 0) {
        LOG("skip: breaks off (note fields missing)");
        return;
    }
    int maxLine = 0;
    for (int i = 0; i < ns; i++)
        if (sorted[i] && K.noteLine >= 0 && fld<int>(sorted[i], K.noteLine) > maxLine) maxLine = fld<int>(sorted[i], K.noteLine);
    if (maxLine > 100000) maxLine = 100000;
    float* unit = (float*)malloc(sizeof(float) * (maxLine + 1));  // seconds per chart unit, per line (0 = not known yet)
    if (unit) memset(unit, 0, sizeof(float) * (maxLine + 1));
    for (int i = 0; i < ns; i++) {  // first pass: each line's unit from any of its notes
        Obj* n = sorted[i];
        int raw = n ? fld<int>(n, K.noteRaw) : 0;
        int l = n && K.noteLine >= 0 ? fld<int>(n, K.noteLine) : 0;
        if (raw > 0 && unit && l >= 0 && l <= maxLine && unit[l] == 0) unit[l] = fld<float>(n, K.noteTime) / raw;
    }
    float anyUnit = 0, busy = -1e30f, longest = 0;
    for (int i = 0; i <= maxLine && unit && !anyUnit; i++) anyUnit = unit[i];
    for (int i = 0; i < ns; i++) {
        Obj* n = sorted[i];
        if (!n || noteIsFake(n)) continue;  // (假键 are never hit)
        float t = fld<float>(n, K.noteTime);
        if (busy > -1e29f && t - busy > kBreak) {
            if (t - busy > longest) longest = t - busy;
            if (g_brN < kBreakMax) {
                g_brFrom[g_brN] = busy;
                g_brTo[g_brN] = t;
                g_brN++;
            }
        }
        float end = t;
        if (fld<int>(n, K.noteType) == 3) {
            int l = K.noteLine >= 0 ? fld<int>(n, K.noteLine) : 0;
            float u = unit && l >= 0 && l <= maxLine && unit[l] > 0 ? unit[l] : anyUnit;
            end = t + fld<float>(n, K.noteHold) * u;
        }
        if (end > busy) busy = end;
    }
    free(unit);
    if (g_brN) {
        char b[160];
        int p = 0;
        for (int i = 0; i < g_brN && i < 6 && p < (int)sizeof(b) - 24; i++)
            p += snprintf(b + p, sizeof b - p, "%s%.1f-%.1f", i ? ", " : "", g_brFrom[i], g_brTo[i]);
        LOG("skip: %d break(s) over %.0f s in the song (longest %.1f s): %s", g_brN, kBreak, longest, b);
    } else {
        LOG("skip: no break over %.0f s in the song", kBreak);
    }
}

// the break now: its index when there is one to skip at `now`, else -1
static int breakAt(float now) {
    for (int i = 0; i < g_brN; i++) {
        if (i <= g_brDone) continue;
        if (now < g_brFrom[i] + kBreakIn) return -1;  // (in order: the later ones are later still)
        if (now < g_brTo[i] - kBreakLead - 0.25f) return i;
        g_brDone = i;  // left behind
    }
    return -1;
}

// ---------------- where the intro ends ----------------

static void computeIntro(Obj* pc) {
    Obj* jc = fld<Obj*>(pc, K.pcJc);
    Obj** sorted = nullptr;
    int ns = alive(jc) ? listView(fld<Obj*>(jc, K.jcSorted), &sorted) : 0;
    if (ns <= 0) return;  // chart not loaded yet: try again next frame
    computeBreaks(sorted, ns);
    float first = 1e30f;
    for (int i = 0; i < ns; i++)
        if (sorted[i] && !noteIsFake(sorted[i])) {
            first = fld<float>(sorted[i], K.noteTime);
            break;
        }
    if (first < 3.f || first > 1e29f) {
        g_introState = 2;
        LOG("skip: first note at %.2f s, no intro skip", first < 1e29f ? first : -1);
        return;
    }
    g_introState = 2;
    // 1.5.14: simply 1.5 s before the first judgement (the on-screen guess was sometimes too late to react to)
    float target = first - 1.5f, enter = first;
    const char* how = "1.5 s before the first note";
    if (target < 1.f) {
        LOG("skip: first note %.2f s, on screen from %.2f s: nothing worth skipping", first, enter);
        return;
    }
    g_introTarget = target;
    g_introState = 1;
    LOG("skip: intro skip to %.2f s (first note %.2f s, on screen from %.2f s, %s)", target, first, enter, how);
}

// ---------------- jumping ----------------
static float songLength(Obj* pc) {
    Obj* aas = fld<Obj*>(pc, K.pcAas);
    float len = 0;
    if (!alive(aas) || !K.aasLen || !invokeFloat(K.aasLen, aas, &len)) return -1;
    return len - fld<float>(pc, K.pcOffset);
}
static void jumpTo(Obj* pc, float t) {
    Obj* aas = fld<Obj*>(pc, K.pcAas);
    if (!alive(aas)) return;
    float clip = t + fld<float>(pc, K.pcOffset);
    if (clip < 0) clip = 0;
    void* args[] = {&clip};
    invokeSafe(K.aasSeek, aas, args);
    fld<float>(aas, K.aasTime) = clip;
    Obj* src = fld<Obj*>(aas, K.aasSrc);
    if (alive(src)) setAudioTime(src, clip);
    if (K.pcAudioTime >= 0) fld<float>(pc, K.pcAudioTime) = clip;
    fld<float>(pc, K.pcNow) = t;
    g_syncT = 1.5f;
    g_syncFixes = 0;
}

// A streamed song does not always land exactly where it was sent: for a moment after a jump, the game's clock (the
// wrapper's time) is put back on the music's real position whenever they drift apart.
static void resync(Obj* pc) {
    if (g_syncT <= 0) return;
    g_syncT -= unscaledDt();
    Obj* aas = fld<Obj*>(pc, K.pcAas);
    Obj* src = alive(aas) ? fld<Obj*>(aas, K.aasSrc) : nullptr;
    if (!alive(src) || !audioPlaying(src)) return;
    float real = audioTime(src), game = fld<float>(aas, K.aasTime), d = real - game;
    if ((d > 0.04f || d < -0.04f) && g_syncFixes < 5) {
        g_syncFixes++;
        void* args[] = {&real};
        invokeSafe(K.aasSeek, aas, args);
        fld<float>(aas, K.aasTime) = real;
        LOG("skip: music at %.3f, game clock at %.3f: clock moved to the music (%d)", real, game, g_syncFixes);
    }
}

// ---------------- the button ----------------
static void build() {
    Obj* root = overlayCanvas("PhiMeSkip", 30400);
    g_root.set(root);
    Vec2 s = screenSize();
    float H = canvasH(), W = s.y > 0 ? H * s.x / s.y : H * 16 / 9;
    float mx = 44, my = 40;
    g_pos = Vec2{W / 2 - mx - g_size.x / 2, -H / 2 + my + g_size.y / 2};
    Obj* border = image(root, "skip", SPR_ROUND, rgb(0xE8E6DC, 0.95f), Vec2{1, 0}, Vec2{-mx - g_size.x / 2, my + g_size.y / 2},
                        Vec2{g_size.x + 4, g_size.y + 4}, 32);
    Obj* fill = image(rt(border), "fill", SPR_ROUND, rgb(0xFAF9F5, 0.95f), Vec2{0.5f, 0.5f}, Vec2{0, 0}, g_size, 30);
    image(rt(fill), "clawd", SPR_CLAWD, rgb(0xFFFFFF), Vec2{0, 0.5f}, Vec2{38, 1}, Vec2{40, 23});
    text(rt(fill), "SKIP  ›", 26, rgb(0xD97757), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{18, 1},
         Vec2{140, 44});
    Obj* cg = addCanvasGroup(gameObject(border));
    setGroupAlpha(cg, 0);
    setActive(gameObject(border), false);
    g_btn.set(cg);
    g_alpha = 0;
    g_built = true;
}

static void showButton(bool on) {
    Obj* cg = (Obj*)g_btn.get();
    if (!alive(cg)) return;
    float target = on ? 1.f : 0.f;
    if (g_alpha != target) {
        float step = unscaledDt() * 5;
        g_alpha = g_alpha < target ? (g_alpha + step > target ? target : g_alpha + step)
                                   : (g_alpha - step < target ? target : g_alpha - step);
        setGroupAlpha(cg, g_alpha);
        setActive(gameObject(cg), g_alpha > 0.001f);
    }
}

// a tap on the pill (touches are read directly: the level has no EventSystem)
static int g_downId = -1;
static void resetDown(Obj* cg) {
    if (g_down && alive(cg)) setScale(goTransform(gameObject(cg)), 1);
    g_down = false;
    g_downId = -1;
}
static bool tapped() {
    Obj* cg = (Obj*)g_btn.get();
    if (!alive(cg) || g_alpha < 0.5f) {
        resetDown(cg);
        return false;
    }
    TouchInfo t[4];
    int n = touches(t, 4);
    if (g_down && n == 0) {
        resetDown(cg);
        return false;
    }
    for (int i = 0; i < n; i++) {
        Vec2 p = screenToCanvas(t[i].pos);
        float dx = p.x - g_pos.x, dy = p.y - g_pos.y;
        bool inside = dx > -g_size.x / 2 - 16 && dx < g_size.x / 2 + 16 && dy > -g_size.y / 2 - 16 && dy < g_size.y / 2 + 16;
        if (!g_down && t[i].phase == 0 && inside) {
            g_down = true;
            g_downId = t[i].id;
            setScale(goTransform(gameObject(cg)), 0.94f);
        } else if (g_down && t[i].id == g_downId && (t[i].phase == 3 || t[i].phase == 4)) {
            g_down = false;
            g_downId = -1;
            setScale(goTransform(gameObject(cg)), 1);
            if (inside && t[i].phase == 3) return true;
        }
    }
    return false;
}

// all notes done: the last one's time has passed and no note object is left on the field
static bool notesDone(Obj* pc, float now) {
    Obj* jc = fld<Obj*>(pc, K.pcJc);
    if (!alive(jc)) return false;
    Obj** sorted = nullptr;
    int ns = listView(fld<Obj*>(jc, K.jcSorted), &sorted) - fakeNoteCount();  // (fakes: at the end)
    if (ns <= 0 || !sorted[ns - 1] || now < fld<float>(sorted[ns - 1], K.noteTime) + 0.3f) return false;
    Obj* num = fld<Obj*>(jc, K.jcNum);
    if (!alive(num)) return false;
    for (int off : K.numLists) {
        Obj** e = nullptr;
        int n = listView(fld<Obj*>(num, off), &e);
        for (int i = 0; i < n; i++)
            if (alive(e[i])) return false;
    }
    return true;
}

// 打完直接结算. FACT (asm, ProgressControl.Update 4.0.1.2): once nowTime + min(_offset, 0) > _audioLength + 0.2 and
// LevelInformation.canLevelOver, the music is stopped and LevelInformation.levelOver set; from then _overTime +=
// deltaTime each frame: the UI Animator gets "Over" (clip LevelOver, 0.67 s), gameCanvas shrinks between 1.0 and
// 1.7 s (scale 0 after), and at 3.5 s StartCoroutine("LevelOver") (one end-of-frame screenshot + LoadScene
// "LevelOver"). Nothing moves from 1.7 to 3.5 s: that wait is cut by moving _overTime to 3.5 once it passes 1.75.
// levelBreak (the other branch: 1.2 s then TurnToNextScene) is left alone, as is the game's challenge mode.
static void fastResult(Obj* pc) {
    if (!g_cfg.fastResult || K.pcOver < 0 || K.liOver < 0 || courseClean() || practiceLevelNow()) return;
    Obj* li = fld<Obj*>(pc, K.pcLi);
    if (!li || !fld<bool>(li, K.liOver) || (K.pcBreak >= 0 && fld<bool>(pc, K.pcBreak))) return;
    float& t = fld<float>(pc, K.pcOver);
    if (t > 1.75f && t < 3.5f) {
        LOG("skip: level over, result screen now (the game's wait cut at %.2f of 3.5 s)", t);
        t = 3.5f;
    }
}

static void skipFrame(void*) {
    Obj* pc = (Obj*)g_pc.get();
    if (!pc) return;
    if (!alive(pc)) {
        g_pc.clear();
        return;
    }
    if (g_prac.st != PR_OFF) return;
    fastResult(pc);
    resync(pc);
    if (!g_built) build();
    float now = fld<float>(pc, K.pcNow);
    if (g_introState == 0) computeIntro(pc);
    Obj* aas = fld<Obj*>(pc, K.pcAas);
    Obj* src = alive(aas) ? fld<Obj*>(aas, K.aasSrc) : nullptr;
    bool running = fld<bool>(pc, K.pcPlaying) && audioPlaying(src) && !resumeActive();

    int mode = 0;
    if (running && g_introState == 1 && !g_introDone && now < g_introTarget - 0.25f) mode = 1;
    if (running && !g_endDone && g_introState != 0) {
        g_endCheck -= unscaledDt();
        if (g_endCheck <= 0) {
            g_endCheck = 0.25f;
            float len = songLength(pc);
            g_endReady = len > 0 && len - now > 1.5f && notesDone(pc, now);
        }
        if (g_endReady) mode = 2;
    }
    int br = running && !mode && g_introState != 0 ? breakAt(now) : -1;
    if (br >= 0) mode = 3;
    if (mode) g_mode = mode;
    showButton(mode != 0);
    if (!mode) {
        resetDown((Obj*)g_btn.get());
        return;
    }
    if (!tapped()) return;
    if (g_mode == 1) {
        g_introDone = true;
        LOG("skip: intro skipped %.2f -> %.2f s", now, g_introTarget);
        jumpTo(pc, g_introTarget);
    } else if (g_mode == 2) {
        g_endDone = true;
        float len = songLength(pc);
        LOG("skip: ending skipped at %.2f s (song %.2f s)", now, len);
        if (len > 0) jumpTo(pc, len - 0.02f);
    } else if (g_mode == 3 && br >= 0) {
        g_brDone = br;
        float to = g_brTo[br] - kBreakLead;
        LOG("skip: break %d skipped %.2f -> %.2f s (next note %.2f s)", br, now, to, g_brTo[br]);
        jumpTo(pc, to);
    }
    g_alpha = 0.99f;  // fade out from here
}

void skipLevelStart(Obj* pc) {
    if (!K.ok) return;
    g_pc.set(pc);
    g_root.clear();
    g_btn.clear();
    g_built = g_introDone = g_endDone = g_endReady = g_down = false;
    g_downId = -1;
    g_introState = 0;
    g_endCheck = 0;
    g_alpha = 0;
    g_mode = 0;
    g_syncT = 0;
    g_brN = 0;
    g_brDone = -1;
    static bool registered = false;
    if (!registered) {
        registered = true;
        onEveryFrame(skipFrame);
    }
}

bool skipInstall() {
    Il2CppClass* PC = findClass("", "ProgressControl");
    Il2CppClass* AAS = findClass("", "AddressableAudioSource");
    Il2CppClass* JC = findClass("", "JudgeControl");
    Il2CppClass* JL = findClass("", "JudgeLineControl");
    Il2CppClass* NUM = findClass("", "NoteUpdateManager");
    Il2CppClass* Note = findClass("", "ChartNote");
    if (!PC || !AAS || !JC || !JL || !NUM || !Note) return false;
    K.pcNow = fieldOffset(PC, "nowTime");
    K.pcOffset = fieldOffset(PC, "_offset");
    K.pcAas = fieldOffset(PC, "audioSource");
    K.pcJc = fieldOffset(PC, "judgeControl");
    K.pcPlaying = fieldOffset(PC, "isPlaying");
    K.pcAudioTime = fieldOffset(PC, "audioTime");
    K.pcLi = fieldOffset(PC, "levelInformation");
    K.pcOver = fieldOffset(PC, "_overTime");
    K.pcBreak = fieldOffset(PC, "levelBreak");
    Il2CppClass* LI = findClass("", "LevelInformation");
    K.liOver = LI ? fieldOffset(LI, "levelOver") : -1;
    if (K.pcLi < 0) K.liOver = -1;
    LOG("skip: quick result screen %s", K.pcOver >= 0 && K.liOver >= 0 ? "ready" : "off (fields missing)");
    K.aasTime = fieldOffset(AAS, "time");
    K.aasSrc = fieldOffset(AAS, "audioSource");
    K.aasSeek = findMethod(AAS, "Seek", 1);
    K.aasLen = findMethod(AAS, "get_ClipLength", 0);
    K.jcSorted = fieldOffset(JC, "chartNoteSortByTime");
    K.jcLines = fieldOffset(JC, "judgeLineControls");
    K.jcNum = fieldOffset(JC, "noteUpdateManager");
    K.jlAbove = fieldOffset(JL, "notesAbove");
    K.jlBelow = fieldOffset(JL, "notesBelow");
    K.jlSpeed = fieldOffset(JL, "speedEvents");
    const char* lists[4] = {"clickControls", "dragControls", "holdControls", "flickControls"};
    for (int i = 0; i < 4; i++) K.numLists[i] = fieldOffset(NUM, lists[i]);
    K.noteTime = fieldOffset(Note, "realTime");
    K.noteFloor = fieldOffset(Note, "floorPosition");
    K.noteSpeed = fieldOffset(Note, "speed");
    K.noteType = fieldOffset(Note, "type");
    K.noteRaw = fieldOffset(Note, "time");
    K.noteX = fieldOffset(Note, "positionX");
    K.noteHold = fieldOffset(Note, "holdTime");
    K.noteLine = fieldOffset(Note, "judgeLineIndex");
    K.jlMove = fieldOffset(JL, "judgeLineMoveEvents");
    K.jlRot = fieldOffset(JL, "judgeLineRotateEvents");
    K.leS = -1;
    if (Il2CppClass* LE = findClass("", "JudgeLineEvent")) {
        K.leS = fieldOffset(LE, "startTime");
        K.leE = fieldOffset(LE, "endTime");
        K.leA = fieldOffset(LE, "start");
        K.leB = fieldOffset(LE, "end");
        K.leA2 = fieldOffset(LE, "start2");
        K.leB2 = fieldOffset(LE, "end2");
        if (K.leE < 0 || K.leA < 0 || K.leB < 0 || K.leA2 < 0 || K.leB2 < 0 || il2cpp_class_is_valuetype(LE)) K.leS = -1;
    }
    LOG("skip: line events %s", K.leS >= 0 && K.jlMove >= 0 && K.jlRot >= 0 ? "found" : "MISSING (distance only)");
    K.SpeedEv = findClass("", "SpeedEvent");
    K.evStart = K.evEnd = K.evFloor = K.evValue = -1;
    if (K.SpeedEv) {
        K.evStart = fieldOffset(K.SpeedEv, "startTime");
        K.evEnd = fieldOffset(K.SpeedEv, "endTime");
        K.evFloor = fieldOffset(K.SpeedEv, "floorPosition");
        K.evValue = fieldOffset(K.SpeedEv, "value");
        K.evValueType = il2cpp_class_is_valuetype(K.SpeedEv);
        K.evAdj = K.evValueType ? (int)sizeof(Il2CppObject) : 0;
        K.evStride = K.evValueType ? il2cpp_class_instance_size(K.SpeedEv) - (int)sizeof(Il2CppObject) : 8;
        if (K.evStart < 0 || K.evEnd < 0 || K.evFloor < 0 || K.evValue < 0) K.evStart = -1;
    }
    bool core = K.pcNow >= 0 && K.pcOffset >= 0 && K.pcAas >= 0 && K.pcJc >= 0 && K.pcPlaying >= 0 && K.aasTime >= 0 &&
                K.aasSrc >= 0 && K.aasSeek && K.aasLen && K.jcSorted >= 0 && K.jcNum >= 0 && K.noteTime >= 0;
    for (int off : K.numLists) core = core && off >= 0;
    K.ok = core;
    LOG("skip: %s; intro from speed events %s (SpeedEvent %s, note speed %s, note time %s)", core ? "ready" : "off (fields missing)",
        K.evStart >= 0 && K.jlSpeed >= 0 && K.noteFloor >= 0 && K.jcLines >= 0 ? "on" : "off (fallback 1.5 s)",
        K.SpeedEv ? (K.evValueType ? "struct" : "class") : "missing", K.noteSpeed >= 0 ? "yes" : "no", K.noteRaw >= 0 ? "yes" : "no");
    return core;
}
