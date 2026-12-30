// The game's own course (challenge) mode stays clean: no mod buttons, no mod level features.
// (1.5.5 removed the per-song mirror; it still crashed on the 2nd song, user report 2026-11-08.)
//
// How we know a course is on:
//   - song select: SongSelector.challengeSongSelectorControl is shown (the 1st / 2nd / 3rd bar). Read every frame;
//     it has to be off for 1.5 s before we count it as off (it may hide itself while the course starts)
//   - level start: a ChallengeModeControl exists, or ProgressControl._inChallengeMode is set (after its Start)
// courseClean() is then true until the next song select starts. Nothing is hooked here.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

static struct {
    bool ok;
    int ssCtrl;
    Il2CppClass* CMC;
} H;

static Handle g_ss;
static bool g_armed = false;  // song select shows (or just showed) the course bar
static bool g_level = false;  // the current level / result belongs to the game's course mode
static float g_offT = 0;

static Obj* control() {
    Obj* ss = (Obj*)g_ss.get();
    if (!alive(ss) || H.ssCtrl < 0) return nullptr;
    Obj* c = fld<Obj*>(ss, H.ssCtrl);
    return alive(c) ? c : nullptr;
}
bool challengeUiActive() {
    Obj* c = control();
    return c && activeInHierarchy(gameObject(c));
}
// before ProgressControl.Start: will this level be the game's course mode?
bool challengeRunning() {
    if (g_armed) return true;
    return H.CMC && findObjectOfType(H.CMC) != nullptr;
}
bool courseClean() { return g_armed || g_level; }
void courseCleanLevel(bool on) {
    if (on != g_level) LOG("course mode: %s", on ? "clean level (all mod features off)" : "normal level");
    g_level = on;
}

// per frame in song select (practice.cpp's tick)
void challengeSongSelectFrame() {
    if (!control()) return;
    bool on = challengeUiActive();
    if (on) {
        if (!g_armed) LOG("course mode: song select shows the course bar, mod off");
        g_armed = true;
        g_offT = 0;
    } else if (g_armed) {
        g_offT += unscaledDt();
        if (g_offT > 1.5f) {
            g_armed = false;
            LOG("course mode: course bar closed, mod on");
        }
    }
}

void challengeSongSelectStart(Obj* ss) {
    g_ss.set(ss);
    g_armed = false;
    g_level = false;
    g_offT = 0;
}

bool challengeInstall() {
    Il2CppClass* SS = findClass("", "SongSelector");
    H.CMC = findClass("Phigros2.ChallengeMode.Scripts", "ChallengeModeControl");
    H.ssCtrl = SS ? fieldOffset(SS, "challengeSongSelectorControl") : -1;
    H.ok = H.ssCtrl >= 0;
    LOG("course mode: clean-mode detection %s (song select bar %d, control class %s)", H.ok ? "ready" : "partial",
        H.ssCtrl, H.CMC ? "found" : "MISSING");
    return H.ok;
}
