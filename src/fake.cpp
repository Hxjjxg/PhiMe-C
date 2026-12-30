// 假键 (fake notes): notes that are drawn and move like any other, but are never judged and never count.
//
// The official chart format has none, so a converted chart keeps them in a file of its own (chartconv: fake_<slot>.json)
// whose judge lines (hidden copies of the lines the fakes were on) custom.cpp appends to the chart it serves. Every
// note on a line from customFakeFirstLine() on is a fake. The game handles them like normal notes (its lists, its
// note objects, practice / resume / sketch all keep working); only judging is kept away from them:
//   - their ChartNote.isJudged / isJudgedForFlick stay on, so a touch never picks one;
//   - they are moved to the end of chartNoteSortByTime (see partition);
//   - during NoteUpdateManager.Update their realTime is moved far away: the update only calls a note's Judge()
//     within 2 s of its realTime, so it never does for a fake, and the chord check (realTime within 1 ms of the
//     neighbours in chartNoteSortByTime) leaves them out; it still moves them by floorPosition. realTime is put back
//     right after (from the values saved at level start, so an exception inside the update cannot lose them);
//   - after the update a passed fake is taken away (a Hold when its end passes: until then it is moved like a held
//     Hold, its body shrinking on the line);
//   - levelInformation.numOfNotes loses the fakes (score and accuracy count the real notes only).
#include "mod.h"

using namespace il2cpp;
using namespace unity;

static struct {
    bool ok;
    int numLI, numPC, numJC, jcSorted, numLists[4], ctlNote[4], ctlVisible[4];
    int pcNow;
    int liLoaded, liSorted, liNotes, liLines, liFloors;
    Il2CppClass* single;
    int noteTime, noteHold, noteLine, noteJudged, noteFlick;
    const MethodInfo* holdMove;
    int listItems = -1, listSize = -1;
} F;

// a private build serves fake lines with its custom charts (custom.cpp); everything else has none
__attribute__((weak)) int customFakeFirstLine() { return -1; }

static Handle g_li;  // the LevelInformation the fakes below belong to
static int g_first = -1;
static Obj** g_note = nullptr;  // the fake ChartNotes (kept alive by the chart's own lists)
static float* g_time = nullptr;  // their realTime
static int g_n = 0, g_cap = 0;
static bool g_moved = false;  // realTime moved away right now
static int g_gone = 0;        // diagnostics: fake note objects taken away

static int listView(Obj* list, Obj*** out) {
    if (!list) return 0;
    if (F.listItems < 0) {
        Il2CppClass* k = il2cpp_object_get_class(list);
        F.listItems = fieldOffset(k, "_items");
        F.listSize = fieldOffset(k, "_size");
        if (F.listItems < 0 || F.listSize < 0) return 0;
    }
    Il2CppArray* items = fld<Il2CppArray*>(list, F.listItems);
    int n = fld<int>(list, F.listSize);
    if (!items || n <= 0 || (uintptr_t)n > items->max_length) return 0;
    *out = (Obj**)arrayData(items);
    return n;
}

int fakeNoteCount() { return g_first >= 0 ? g_n : 0; }

// (also before the first update has set things up: the level's fake lines are known from its start)
bool noteIsFake(Obj* note) {
    int first = customFakeFirstLine();
    return first >= 0 && note && F.ok && fld<int>(note, F.noteLine) / 2 >= first;
}

static void restore() {
    if (!g_moved) return;
    for (int i = 0; i < g_n; i++) fld<float>(g_note[i], F.noteTime) = g_time[i];
    g_moved = false;
}

// The fakes go to the end of a chartNoteSortByTime list (real notes keep their order): a new note's chord check
// compares it with its neighbours in that list, so a fake between two notes of a chord would break the chord's
// highlight. (Moving references inside the same array: every note stays referenced by its line's lists anyway.)
static int partition(Obj* list) {
    Obj** e = nullptr;
    int n = listView(list, &e);
    if (n <= 0) return 0;
    Obj** tmp = (Obj**)malloc(sizeof(Obj*) * n);
    if (!tmp) return 0;
    int r = 0, f = 0;
    for (int i = 0; i < n; i++)
        if (!(e[i] && fld<int>(e[i], F.noteLine) / 2 >= g_first)) e[r++] = e[i];
        else tmp[f++] = e[i];
    for (int i = 0; i < f; i++) e[r + i] = tmp[i];
    free(tmp);
    return f;
}

// first update with the chart in place (a new LevelInformation: a new level, or a retry over the same chart)
static void setup(Obj* li, Obj* num) {
    g_li.set(li);
    g_n = 0, g_moved = false, g_gone = 0;
    g_first = customFakeFirstLine();
    if (g_first < 0) return;
    Obj** lines = nullptr;
    int nl = listView(fld<Obj*>(li, F.liLines), &lines);
    if (g_first >= nl) {
        LOG("fake: fake lines from %d, but the chart has %d lines: no fake notes", g_first, nl);
        g_first = -1;
        return;
    }
    Obj** e = nullptr;
    int n = listView(fld<Obj*>(li, F.liSorted), &e);
    if (n > g_cap) {
        free(g_note), free(g_time);
        g_note = (Obj**)malloc(sizeof(Obj*) * n);
        g_time = (float*)malloc(sizeof(float) * n);
        g_cap = g_note && g_time ? n : 0;
        if (!g_cap) {
            LOG("fake: no memory for %d notes", n);
            g_first = -1;
            return;
        }
    }
    for (int i = 0; i < n; i++)
        if (e[i] && fld<int>(e[i], F.noteLine) / 2 >= g_first) {
            g_note[g_n] = e[i];
            g_time[g_n++] = fld<float>(e[i], F.noteTime);
        }
    Obj* sorted = fld<Obj*>(li, F.liSorted);
    int moved = partition(sorted);
    Obj* jc = fld<Obj*>(num, F.numJC);
    Obj* jcSorted = alive(jc) ? fld<Obj*>(jc, F.jcSorted) : nullptr;
    int movedJc = jcSorted && jcSorted != sorted ? partition(jcSorted) : -1;
    int before = fld<int>(li, F.liNotes);
    if (before - g_n > 0) fld<int>(li, F.liNotes) = before - g_n;
    LOG("fake: %d fake notes on lines %d..%d of %d; notes counted %d -> %d; moved to the list end %d (judge list %s %d)",
        g_n, g_first, nl - 1, nl, before, fld<int>(li, F.liNotes), moved, movedJc < 0 ? "same," : "own,",
        movedJc < 0 ? moved : movedJc);
    if (!g_n) g_first = -1;
}

// LevelInformation's constructor makes floorPositions (each line's floor now, written by JudgeLineControl.UpdateInfo)
// a float[100]: a chart with more lines (big RPE charts, hidden line copies, fake lines) would throw on line 100 in
// every note update. A bigger array, before the first update.
static void growFloors(Obj* li) {
    Obj** lines = nullptr;
    int nl = listView(fld<Obj*>(li, F.liLines), &lines);
    Il2CppArray* a = fld<Il2CppArray*>(li, F.liFloors);
    if (!a || (uintptr_t)nl <= a->max_length) return;
    if (!F.single) F.single = findClass("System", "Single");
    Il2CppArray* b = F.single ? newArray(F.single, (uintptr_t)nl) : nullptr;
    if (!b) {
        LOG("fake: %d judge lines, the game has room for %d: could not make room", nl, (int)a->max_length);
        return;
    }
    float* src = (float*)((char*)a + sizeof(Il2CppArray));
    float* dst = (float*)((char*)b + sizeof(Il2CppArray));
    for (uintptr_t i = 0; i < a->max_length; i++) dst[i] = src[i];
    fld<Il2CppArray*>(li, F.liFloors) = b;
    LOG("fake: %d judge lines, more than the game's %d: room made", nl, (int)a->max_length);
}

void fakeBeforeNotes(Obj* num) {
    if (!F.ok || !alive(num)) return;
    Obj* li = fld<Obj*>(num, F.numLI);
    if (!alive(li) || !fld<bool>(li, F.liLoaded)) return;
    if (li != (Obj*)g_li.get()) {
        if (F.liFloors >= 0) growFloors(li);
        setup(li, num);
    }
    if (g_first < 0) return;
    restore();  // (an update that never came back)
    for (int i = 0; i < g_n; i++) {
        Obj* n = g_note[i];
        fld<bool>(n, F.noteJudged) = true;  // (a practice seek / resume replay clears them)
        fld<bool>(n, F.noteFlick) = true;
        fld<float>(n, F.noteTime) = 1e6f + 2.f * i;  // (1 s or more apart: no chord between two fakes either)
    }
    g_moved = true;
}

void fakeAfterNotes(Obj* num) {
    if (g_first < 0 || !g_moved) return;
    restore();
    Obj* pc = fld<Obj*>(num, F.numPC);
    if (!alive(pc)) return;
    float now = fld<float>(pc, F.pcNow);
    for (int k = 0; k < 4; k++) {
        Obj* list = fld<Obj*>(num, F.numLists[k]);
        Obj** e = nullptr;
        int n = listView(list, &e);
        for (int i = n - 1; i >= 0; i--) {
            Obj* c = e[i];
            if (!c) continue;
            // (the managed fields stay readable on a destroyed control; only the fakes with work to do pay for an engine call)
            Obj* note = fld<Obj*>(c, F.ctlNote[k]);
            if (!note || fld<int>(note, F.noteLine) / 2 < g_first) continue;
            float t = fld<float>(note, F.noteTime), end = k == 2 ? t + fld<float>(note, F.noteHold) : t;
            if (!(now >= end) && !(k == 2 && now >= t && F.holdMove)) continue;
            if (!alive(c)) continue;
            if (now >= end) {
                static const MethodInfo* removeAt[4];
                if (!removeAt[k]) removeAt[k] = findMethod(il2cpp_object_get_class(list), "RemoveAt", 1);
                int idx = i;
                void* args[] = {&idx};
                if (removeAt[k] && invokeSafe(removeAt[k], list, args)) {
                    destroy(gameObject(c));
                    if (g_gone++ < 3) LOG("fake: fake %s at %.3f s taken away at %.3f s", k == 2 ? "hold" : "note", t, now);
                }
                n = listView(list, &e);  // (the list changed; the ones still to look at are below i)
                continue;
            }
            // a Hold past its head: moved like a held one (the update saw it far ahead, below the line)
            if (k == 2 && now >= t && F.holdMove) {
                fld<bool>(c, F.ctlVisible[2]) = true;
                invokeSafe(F.holdMove, c);
            }
        }
    }
}

bool fakeInstall() {
    Il2CppClass* NUM = findClass("", "NoteUpdateManager");
    Il2CppClass* PC = findClass("", "ProgressControl");
    Il2CppClass* LI = findClass("", "LevelInformation");
    Il2CppClass* Note = findClass("", "ChartNote");
    static const char* const ctl[4] = {"ClickControl", "DragControl", "HoldControl", "FlickControl"};
    static const char* const lists[4] = {"clickControls", "dragControls", "holdControls", "flickControls"};
    if (!NUM || !PC || !LI || !Note) return false;
    bool ok = true;
    F.numLI = fieldOffset(NUM, "levelInformation");
    F.numPC = fieldOffset(NUM, "progressControl");
    F.numJC = fieldOffset(NUM, "judgeControl");
    Il2CppClass* JC = findClass("", "JudgeControl");
    F.jcSorted = JC ? fieldOffset(JC, "chartNoteSortByTime") : -1;
    Il2CppClass* hold = nullptr;
    for (int k = 0; k < 4; k++) {
        Il2CppClass* c = findClass("", ctl[k]);
        if (k == 2) hold = c;
        F.numLists[k] = fieldOffset(NUM, lists[k]);
        F.ctlNote[k] = c ? fieldOffset(c, "noteInfor") : -1;
        F.ctlVisible[k] = c ? fieldOffset(c, "isVisible") : -1;
        ok = ok && F.numLists[k] >= 0 && F.ctlNote[k] >= 0 && F.ctlVisible[k] >= 0;
    }
    F.pcNow = fieldOffset(PC, "nowTime");
    F.liLoaded = fieldOffset(LI, "chartLoaded");
    F.liSorted = fieldOffset(LI, "chartNoteSortByTime");
    F.liNotes = fieldOffset(LI, "numOfNotes");
    F.liLines = fieldOffset(LI, "judgeLineList");
    F.liFloors = fieldOffset(LI, "floorPositions");
    F.noteTime = fieldOffset(Note, "realTime");
    F.noteHold = fieldOffset(Note, "holdTime");
    F.noteLine = fieldOffset(Note, "judgeLineIndex");
    F.noteJudged = fieldOffset(Note, "isJudged");
    F.noteFlick = fieldOffset(Note, "isJudgedForFlick");
    F.holdMove = hold ? findMethod(hold, "NoteMove", 0) : nullptr;
    const int must[] = {F.numLI, F.numPC, F.numJC, F.jcSorted, F.pcNow, F.liLoaded, F.liSorted, F.liNotes, F.liLines,
                        F.noteTime, F.noteHold, F.noteLine, F.noteJudged, F.noteFlick};
    for (int v : must) ok = ok && v >= 0;
    F.ok = ok;
    LOG("fake: %s (hold move %s)", ok ? "ready" : "OFF (fields missing)", F.holdMove ? "on" : "MISSING");
    return ok;
}
