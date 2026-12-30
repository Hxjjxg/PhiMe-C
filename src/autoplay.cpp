// Autoplay: every note gets the game's own Perfect judgement.
//
// How the game judges (Phigros 4.0.x):
//   Click / Hold head : JudgeControl sets ChartNote.isJudged on touch; XxxControl.Judge() then scores
//                       |realTime - nowTime| against JudgeControl.PerfectTimeRange.
//   Hold body         : HoldControl.Judge() looks for a finger near the note every frame; when none is
//                       found `_safeFrame` counts down and the hold breaks.
//   Drag              : DragControl.isJudged is set by a nearby finger, Perfect when the time arrives.
//   Flick             : ChartNote.isJudgedForFlick, Perfect when the time arrives.
// We flip those flags right before NoteUpdateManager.Update runs the per-note Judge() calls, so scoring,
// hit sounds, effects and combo all come from the game itself.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

ModConfig g_cfg;

void configLoad() {
    if (g_cfg.loaded) return;
    g_cfg.autoplay = prefGetInt("PhiMeMod.autoplay", 0) != 0;
    g_cfg.practice = prefGetInt("PhiMeMod.practice", 0) != 0;
    g_cfg.practiceSpeed = prefGetInt("PhiMeMod.practiceSpeed", 100);
    if (g_cfg.practiceSpeed < 5 || g_cfg.practiceSpeed > 200) g_cfg.practiceSpeed = 100;
    g_cfg.practiceLoop = prefGetInt("PhiMeMod.practiceLoop", 0) != 0;
    g_cfg.practiceKeepPitch = prefGetInt("PhiMeMod.practiceKeepPitch", 1) != 0;
    g_cfg.resumePreview = prefGetInt("PhiMeMod.resumePreview", 1) != 0;
    g_cfg.resumePreviewTenths = prefGetInt("PhiMeMod.resumePreviewTenths", 30);
    if (g_cfg.resumePreviewTenths < 0 || g_cfg.resumePreviewTenths > 30) g_cfg.resumePreviewTenths = 30;
    g_cfg.accShow = prefGetInt("PhiMeMod.accShow", 0) != 0;
    g_cfg.accMode = prefGetInt("PhiMeMod.accMode", 0) == 1 ? 1 : 0;
    g_cfg.accSwap = prefGetInt("PhiMeMod.accSwap", 0) != 0;
    g_cfg.judgeShow = prefGetInt("PhiMeMod.judgeShow", 0) != 0;
    g_cfg.hideScore = prefGetInt("PhiMeMod.hideScore", 0) != 0;
    g_cfg.offsetBar = prefGetInt("PhiMeMod.offsetBar", 0) != 0;
    {
        int s = prefGetInt("PhiMeMod.offsetSize", 100);
        g_cfg.offsetSize = s < 50 ? 50 : s > 200 ? 200 : s;
    }
    g_cfg.offsetTrail = prefGetInt("PhiMeMod.offsetTrail", 1) != 0;
    g_cfg.earlyLate = prefGetInt("PhiMeMod.earlyLate", 0) != 0;
    g_cfg.earlyLatePerfect = prefGetInt("PhiMeMod.earlyLatePerfect", 0) != 0;
    {
        int f = prefGetInt("PhiMeMod.practiceFlow", 100);
        g_cfg.practiceFlow = f < 50 ? 50 : f > 2000 ? 2000 : f;
    }
    g_cfg.fastLoad = prefGetInt("PhiMeMod.fastLoad", 1) != 0;
    g_cfg.fastResult = prefGetInt("PhiMeMod.fastResult", 1) != 0;
    g_cfg.critical = prefGetInt("PhiMeMod.critical", 0) != 0;
    g_cfg.course = prefGetInt("PhiMeMod.course", 0) != 0;
    g_cfg.lang = prefGetInt("PhiMeMod.lang", 0) == 1 ? 1 : 0;
    g_cfg.resultAccBig = prefGetInt("PhiMeMod.resultAccBig", 0) != 0;
    g_cfg.correctSound = prefGetInt("PhiMeMod.correctSound", 0) != 0;
    g_cfg.skin = prefGetInt("PhiMeMod.skin", 0) != 0;
    g_cfg.skinId = prefGetInt("PhiMeMod.skinId", 0);
    g_cfg.maskOn = prefGetInt("PhiMeMod.maskOn", 0) != 0;
    g_cfg.maskPause = prefGetInt("PhiMeMod.maskPause", 0) != 0;
    g_cfg.sketchNoise = prefGetInt("PhiMeMod.sketchNoise", 0) != 0;
    {
        int m = prefGetInt("PhiMeMod.maskPct", 25);
        g_cfg.maskPct = m < 0 ? 0 : m > 50 ? 50 : m;
    }
    {
        int r = prefGetInt("PhiMeMod.retryMode", 0);
        g_cfg.retryMode = r < RETRY_OFF || r > RETRY_HP ? RETRY_OFF : r;
        int a = prefGetInt("PhiMeMod.retryAcc", 9900);
        g_cfg.retryAcc = a < 0 ? 0 : a > 10000 ? 10000 : a;
        int hp = prefGetInt("PhiMeMod.retryHp", 100);
        g_cfg.retryHp = hp < 1 ? 1 : hp > 999 ? 999 : hp;
        int rule = prefGetInt("PhiMeMod.retryHpRule", HP_STRICT);
        g_cfg.retryHpRule = rule < HP_STRICT || rule > HP_COMBO ? HP_STRICT : rule;
    }
    int* vols[3] = {&g_cfg.volTap, &g_cfg.volDrag, &g_cfg.volFlick};
    const char* volKeys[3] = {"PhiMeMod.volTap", "PhiMeMod.volDrag", "PhiMeMod.volFlick"};
    for (int i = 0; i < 3; i++) {
        int v = prefGetInt(volKeys[i], 100);
        *vols[i] = v < 0 ? 0 : v > 200 ? 200 : v;
    }
    g_cfg.devMode = prefGetInt("PhiMeMod.devMode", 0) != 0;
    g_cfg.devFps = prefGetInt("PhiMeMod.devFps", 0) != 0;
    g_cfg.devRec = prefGetInt("PhiMeMod.devRec", 0) != 0;
    g_cfg.devBgFps = prefGetInt("PhiMeMod.devBgFps", 1) != 0;
    {
        int a = prefGetInt("PhiMeMod.devBgAlpha", 55);
        g_cfg.devBgAlpha = (a == 30 || a == 55 || a == 80) ? a : 55;
    }
    g_cfg.devStutter = prefGetInt("PhiMeMod.devStutter", 1) != 0;
    {
        int s = prefGetInt("PhiMeMod.devStutterMs", 0);
        g_cfg.devStutterMs = (s == 0 || s == 20 || s == 33 || s == 50 || s == 100) ? s : 0;
    }
    g_cfg.cloudVersionBypass = prefGetInt("PhiMeMod.cloudVersionBypass", 0) != 0;
    g_cfg.cloudCustomVer = prefGetInt("PhiMeMod.cloudCustomVer", 0) != 0;
    {
        int gv = prefGetInt("PhiMeMod.cloudUploadGv", 4010);
        g_cfg.cloudUploadGv = gv < 1 ? 1 : gv > 999999 ? 999999 : gv;
        int sv = prefGetInt("PhiMeMod.cloudUploadSv", 0);
        g_cfg.cloudUploadSv = sv < 0 ? 0 : sv > 255 ? 255 : sv;
    }
    if (g_cfg.skin) g_cfg.critical = false;  // skins have no Critical Perfect
    if (!sandboxReady() && (g_cfg.autoplay || g_cfg.practice || g_cfg.course)) {
        LOG("sandbox: disabled saved isolated mode(s) (autoplay=%d practice=%d course=%d): save protection unavailable (%s)",
            g_cfg.autoplay, g_cfg.practice, g_cfg.course, sandboxMissingHooks());
        g_cfg.autoplay = false;
        g_cfg.practice = false;
        g_cfg.course = false;
    }
    setFontLanguage(g_cfg.lang == 1);
    g_cfg.loaded = true;
    gameLangConfigured();  // gameLang / gameSerif (the game's language needs the device's, gamelang.cpp)
    devmodeConfigured();   // registers its frame callback only when devMode is unlocked
}

void configSave() {
    if (sandboxActive()) PM_ONCE("config: saved PhiMe settings past the save sandbox");
    prefSetIntRaw("PhiMeMod.autoplay", g_cfg.autoplay ? 1 : 0);
    prefSetIntRaw("PhiMeMod.practice", g_cfg.practice ? 1 : 0);
    prefSetIntRaw("PhiMeMod.practiceSpeed", g_cfg.practiceSpeed);
    prefSetIntRaw("PhiMeMod.practiceLoop", g_cfg.practiceLoop ? 1 : 0);
    prefSetIntRaw("PhiMeMod.practiceKeepPitch", g_cfg.practiceKeepPitch ? 1 : 0);
    prefSetIntRaw("PhiMeMod.resumePreview", g_cfg.resumePreview ? 1 : 0);
    prefSetIntRaw("PhiMeMod.resumePreviewTenths", g_cfg.resumePreviewTenths);
    prefSetIntRaw("PhiMeMod.accShow", g_cfg.accShow ? 1 : 0);
    prefSetIntRaw("PhiMeMod.accMode", g_cfg.accMode);
    prefSetIntRaw("PhiMeMod.accSwap", g_cfg.accSwap ? 1 : 0);
    prefSetIntRaw("PhiMeMod.judgeShow", g_cfg.judgeShow ? 1 : 0);
    prefSetIntRaw("PhiMeMod.hideScore", g_cfg.hideScore ? 1 : 0);
    prefSetIntRaw("PhiMeMod.offsetBar", g_cfg.offsetBar ? 1 : 0);
    prefSetIntRaw("PhiMeMod.offsetSize", g_cfg.offsetSize);
    prefSetIntRaw("PhiMeMod.offsetTrail", g_cfg.offsetTrail ? 1 : 0);
    prefSetIntRaw("PhiMeMod.earlyLate", g_cfg.earlyLate ? 1 : 0);
    prefSetIntRaw("PhiMeMod.earlyLatePerfect", g_cfg.earlyLatePerfect ? 1 : 0);
    prefSetIntRaw("PhiMeMod.practiceFlow", g_cfg.practiceFlow);
    prefSetIntRaw("PhiMeMod.fastLoad", g_cfg.fastLoad ? 1 : 0);
    prefSetIntRaw("PhiMeMod.fastResult", g_cfg.fastResult ? 1 : 0);
    prefSetIntRaw("PhiMeMod.critical", g_cfg.critical ? 1 : 0);
    prefSetIntRaw("PhiMeMod.course", g_cfg.course ? 1 : 0);
    prefSetIntRaw("PhiMeMod.lang", g_cfg.lang);
    prefSetIntRaw("PhiMeMod.gameLang", g_cfg.gameLang ? 1 : 0);
    prefSetIntRaw("PhiMeMod.gameSerif", g_cfg.gameSerif ? 1 : 0);
    prefSetIntRaw("PhiMeMod.resultAccBig", g_cfg.resultAccBig ? 1 : 0);
    prefSetIntRaw("PhiMeMod.correctSound", g_cfg.correctSound ? 1 : 0);
    prefSetIntRaw("PhiMeMod.skin", g_cfg.skin ? 1 : 0);
    prefSetIntRaw("PhiMeMod.skinId", g_cfg.skinId);
    prefSetIntRaw("PhiMeMod.maskOn", g_cfg.maskOn ? 1 : 0);
    prefSetIntRaw("PhiMeMod.maskPause", g_cfg.maskPause ? 1 : 0);
    prefSetIntRaw("PhiMeMod.sketchNoise", g_cfg.sketchNoise ? 1 : 0);
    prefSetIntRaw("PhiMeMod.maskPct", g_cfg.maskPct);
    prefSetIntRaw("PhiMeMod.retryMode", g_cfg.retryMode);
    prefSetIntRaw("PhiMeMod.retryAcc", g_cfg.retryAcc);
    prefSetIntRaw("PhiMeMod.retryHp", g_cfg.retryHp);
    prefSetIntRaw("PhiMeMod.retryHpRule", g_cfg.retryHpRule);
    prefSetIntRaw("PhiMeMod.volTap", g_cfg.volTap);
    prefSetIntRaw("PhiMeMod.volDrag", g_cfg.volDrag);
    prefSetIntRaw("PhiMeMod.volFlick", g_cfg.volFlick);
    prefSetIntRaw("PhiMeMod.devMode", g_cfg.devMode ? 1 : 0);
    prefSetIntRaw("PhiMeMod.devFps", g_cfg.devFps ? 1 : 0);
    prefSetIntRaw("PhiMeMod.devRec", g_cfg.devRec ? 1 : 0);
    prefSetIntRaw("PhiMeMod.devBgFps", g_cfg.devBgFps ? 1 : 0);
    prefSetIntRaw("PhiMeMod.devBgAlpha", g_cfg.devBgAlpha);
    prefSetIntRaw("PhiMeMod.devStutter", g_cfg.devStutter ? 1 : 0);
    prefSetIntRaw("PhiMeMod.devStutterMs", g_cfg.devStutterMs);
    prefSetIntRaw("PhiMeMod.cloudVersionBypass", g_cfg.cloudVersionBypass ? 1 : 0);
    prefSetIntRaw("PhiMeMod.cloudCustomVer", g_cfg.cloudCustomVer ? 1 : 0);
    prefSetIntRaw("PhiMeMod.cloudUploadGv", g_cfg.cloudUploadGv);
    prefSetIntRaw("PhiMeMod.cloudUploadSv", g_cfg.cloudUploadSv);
    setFontLanguage(g_cfg.lang == 1);
    prefSave();
}

static struct {
    int numPC, numClick, numDrag, numHold, numFlick;
    int pcNow;
    int clickNote, dragNote, dragJudged, flickNote, holdNote, holdJudged, holdSafe;
    int noteJudged, noteFlick, noteTime;
    int listItems = -1, listSize = -1;
    // human-judge blocking
    int jcFingers, jcPC, jcStop, fmList, fPhase, fFlick, pcLevelInfo, liCanPause;
    const MethodInfo* checkPause;
} O;

typedef void (*VoidFn)(Obj*, const MethodInfo*);
static VoidFn orig_NUM_Update, orig_PC_Start, orig_JC_Update;

static bool g_levelAuto = false;  // autoplay was on when this level started
static float g_prevNow = -1e9f;

bool autoplayLevelActive() { return g_levelAuto; }
static Handle g_badge;

// View into a System.Collections.Generic.List<T> of reference types. Returns the element count.
static int listView(Obj* list, Obj*** out) {
    if (!list) return 0;
    if (O.listItems < 0) {
        Il2CppClass* k = il2cpp_object_get_class(list);
        O.listItems = fieldOffset(k, "_items");
        O.listSize = fieldOffset(k, "_size");
        if (O.listItems < 0 || O.listSize < 0) return 0;
    }
    Il2CppArray* items = fld<Il2CppArray*>(list, O.listItems);
    int n = fld<int>(list, O.listSize);
    if (!items || n <= 0 || (uintptr_t)n > items->max_length) return 0;
    *out = (Obj**)arrayData(items);
    return n;
}

// ---- block human judging while autoplay runs ----
// JudgeControl.Update walks the fingers twice: fingers that just touched down (phase == Began) go to
// CheckPause, then to CheckNote; flicking fingers go to CheckFlick. Real touches would therefore produce
// Good/Bad on top of autoplay. We call CheckPause ourselves (so the pause button keeps working), then hide
// "just touched" / "flicking" from the original Update and restore the real values right after it.
static void hk_JC_Update(Obj* self, const MethodInfo* m) {
    // resume preview and 回放 levels: only the pause button, no note judging by touch at all
    bool replay = !courseClean() && (resumeActive() || replayLevelActive());
    if (courseClean() || (!g_levelAuto && !replay)) {
        orig_JC_Update(self, m);
        return;
    }
    Obj* fm = fld<Obj*>(self, O.jcFingers);
    Obj** fingers = nullptr;
    int n = fm ? listView(fld<Obj*>(fm, O.fmList), &fingers) : 0;
    if (n > 32) n = 32;

    Obj* pc = fld<Obj*>(self, O.jcPC);
    Obj* li = pc ? fld<Obj*>(pc, O.pcLevelInfo) : nullptr;
    bool judging = pc && fld<float>(pc, O.pcNow) >= 0 && (replay || !fld<bool>(self, O.jcStop));
    // (a replay level has no game pause button: its own '<' leaves, its bar pauses - replay.cpp)
    if (judging && li && fld<bool>(li, O.liCanPause) && O.checkPause && !replayLevelActive()) {
        for (int i = 0; i < n; i++)
            if (fingers[i] && fld<int>(fingers[i], O.fPhase) == 0) callm<void>(O.checkPause, self, i);
    }
    if (replay) return;

    int savedPhase[32];
    bool savedFlick[32];
    for (int i = 0; i < n; i++) {
        if (!fingers[i]) continue;
        savedPhase[i] = fld<int>(fingers[i], O.fPhase);
        savedFlick[i] = fld<bool>(fingers[i], O.fFlick);
        if (savedPhase[i] == 0) fld<int>(fingers[i], O.fPhase) = 1;  // Began -> Moved
        fld<bool>(fingers[i], O.fFlick) = false;
    }
    orig_JC_Update(self, m);
    for (int i = 0; i < n; i++) {
        if (!fingers[i]) continue;
        fld<int>(fingers[i], O.fPhase) = savedPhase[i];
        fld<bool>(fingers[i], O.fFlick) = savedFlick[i];
    }
}

static void autoplayTick(Obj* num) {
    Obj* pc = fld<Obj*>(num, O.numPC);
    if (!pc) return;
    float now = fld<float>(pc, O.pcNow);
    float dt = now - g_prevNow;
    if (dt < 0 || dt > 0.1f) dt = 1.f / 60;
    g_prevNow = now;
    const float lead = dt * 0.5f;  // centre the hit inside the frame

    Obj** e = nullptr;
    int cnt = listView(fld<Obj*>(num, O.numClick), &e);
    for (int i = 0; i < cnt; i++) {
        if (i + 8 < cnt && e[i + 8]) __builtin_prefetch((char*)e[i + 8] + O.clickNote);
        if (i + 4 < cnt && e[i + 4]) {
            Obj* pn = fld<Obj*>(e[i + 4], O.clickNote);
            if (pn) __builtin_prefetch((char*)pn + O.noteTime);
        }
        Obj* c = e[i];
        if (!c) continue;
        Obj* n = fld<Obj*>(c, O.clickNote);
        if (n && fld<float>(n, O.noteTime) - now <= lead && !fld<bool>(n, O.noteJudged)) fld<bool>(n, O.noteJudged) = true;
    }

    cnt = listView(fld<Obj*>(num, O.numHold), &e);
    for (int i = 0; i < cnt; i++) {
        if (i + 8 < cnt && e[i + 8]) {
            __builtin_prefetch((char*)e[i + 8] + O.holdNote);
            __builtin_prefetch((char*)e[i + 8] + O.holdJudged);
        }
        if (i + 4 < cnt && e[i + 4]) {
            Obj* pn = fld<Obj*>(e[i + 4], O.holdNote);
            if (pn) __builtin_prefetch((char*)pn + O.noteTime);
        }
        Obj* h = e[i];
        if (!h) continue;
        if (fld<bool>(h, O.holdJudged)) fld<int>(h, O.holdSafe) = 3;  // a "finger" never leaves the hold
        Obj* n = fld<Obj*>(h, O.holdNote);
        if (n && fld<float>(n, O.noteTime) - now <= lead && !fld<bool>(n, O.noteJudged)) fld<bool>(n, O.noteJudged) = true;
    }

    cnt = listView(fld<Obj*>(num, O.numDrag), &e);
    for (int i = 0; i < cnt; i++) {
        if (i + 8 < cnt && e[i + 8]) {
            __builtin_prefetch((char*)e[i + 8] + O.dragJudged);
            __builtin_prefetch((char*)e[i + 8] + O.dragNote);
        }
        if (i + 4 < cnt && e[i + 4] && !fld<bool>(e[i + 4], O.dragJudged)) {
            Obj* pn = fld<Obj*>(e[i + 4], O.dragNote);
            if (pn) __builtin_prefetch((char*)pn + O.noteTime);
        }
        Obj* d = e[i];
        if (!d || fld<bool>(d, O.dragJudged)) continue;
        Obj* n = fld<Obj*>(d, O.dragNote);
        if (!n) continue;
        float dlt = fld<float>(n, O.noteTime) - now;
        if (dlt <= 0.08f && dlt >= -0.08f) fld<bool>(d, O.dragJudged) = true;
    }

    cnt = listView(fld<Obj*>(num, O.numFlick), &e);
    for (int i = 0; i < cnt; i++) {
        if (i + 8 < cnt && e[i + 8]) __builtin_prefetch((char*)e[i + 8] + O.flickNote);
        if (i + 4 < cnt && e[i + 4]) {
            Obj* pn = fld<Obj*>(e[i + 4], O.flickNote);
            if (pn) __builtin_prefetch((char*)pn + O.noteTime);
        }
        Obj* f = e[i];
        if (!f) continue;
        Obj* n = fld<Obj*>(f, O.flickNote);
        if (n && fld<float>(n, O.noteTime) - now <= 0.08f && !fld<bool>(n, O.noteFlick)) fld<bool>(n, O.noteFlick) = true;
    }
}

// "CLAWD PLAYING…" badge at the bottom centre, with a little hopping Clawd
static Handle g_badgeClawd;
static float g_badgeT = 0;

static void badgeTick() {
    Obj* c = (Obj*)g_badgeClawd.get();
    if (!c) return;
    if (!alive(c)) {
        g_badgeClawd.clear();
        return;
    }
    g_badgeT += unscaledDt();
    setPos(rt(c), Vec2{34, 1 + clawdHop(g_badgeT, 6)});
}

static void hk_NUM_Update(Obj* self, const MethodInfo* m) {
    PM_ONCE("hook alive: NoteUpdateManager.Update");
    sketchBeforeNotes();
    if (courseClean()) {  // the game's course mode: the game's own notes only
        orig_NUM_Update(self, m);
        return;
    }
    fakeBeforeNotes(self);  // 假键: kept away from judging during the update (before anything reads the note list)
    bool replay = resumeBeforeNotes(self);  // resume preview judges its own replay notes
    bool replayed = replayBeforeNotes(self, replay);  // 回放: the recorded hits (records a normal play too)
    if (g_levelAuto) {
        if (!replay && !replayed) autoplayTick(self);
        badgeTick();
    }
    // Critical mode runs the original itself (after autoplay set its flags), in one or two passes
    if (!critRunNotes(self, orig_NUM_Update, m, !replay)) {
        { PerfScope ps(PF_GAME_NOTES); orig_NUM_Update(self, m); }
        fakeAfterNotes(self);
        sketchAfterNotes(self);
    } else fakeAfterNotes(self);
    replayAfterNotes(self);  // (before the resume restore: it reads what this update did)
    if (replay) resumeAfterNotes();
    practiceTickFromUpdate();
}

static void showBadge() {
    Obj* root = overlayCanvas("PhiMeAutoBadge", 600);
    g_badge.set(root);
    // ivory pill with a hairline border, Clawd + muted label: quiet enough not to distract from the chart
    Obj* border = image(root, "pill", SPR_ROUND, rgb(0xE8E6DC, 0.9f), Vec2{0.5f, 0}, Vec2{0, 36}, Vec2{284, 44}, 22);
    Obj* pill = image(rt(border), "fill", SPR_ROUND, rgb(0xFAF9F5, 0.9f), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{280, 40},
                      20);
    Obj* prt = rt(pill);
    Obj* clawd = image(prt, "clawd", SPR_CLAWD, rgb(0xFFFFFF), Vec2{0, 0.5f}, Vec2{34, 1}, Vec2{40, 22});
    g_badgeClawd.set(clawd);
    g_badgeT = 0;
    text(prt, "CLAWD PLAYING…", 19, rgb(0xD97757), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
         Vec2{22, 0}, Vec2{220, 36});
}

static void hk_PC_Start(Obj* self, const MethodInfo* m) {
    configLoad();
    sketchLevelStart(self);  // the frame callback handles the previous camera and the new level clock
    bool sbOk = sandboxReady();
    bool replayLvl = sbOk && replayLevelBegin();  // 回放 (from the result screen): never autoplay, never saved
    // The game's own course mode is left completely alone: no sandbox, no autoplay, none of our level features
    // (1.5.6: it crashed on the 2nd song with the mod's level features on)
    bool challenge = challengeRunning();
    bool maskPrev = false;
    if (replayLvl || challenge) maskPreviewDisarm(replayLvl ? "replay level" : "game challenge mode");
    else if (!sbOk) maskPreviewDisarm("save protection unavailable");
    else maskPrev = maskPreviewLevelBegin();  // only consumes an armed preview when this level is Rrhar'il AT
    bool wantAuto = !replayLvl && !challenge && (g_cfg.autoplay || maskPrev);
    if (!sbOk && (g_cfg.autoplay || g_cfg.practice || g_cfg.course || aprilfoolLevelActive())) {
        PM_ONCE("sandbox: blocked isolated mode at level start because save protection is unavailable");
        LOG("sandbox: refusing isolated mode(s) at level start (auto=%d prac=%d course=%d af=%d, missing: %s)",
            (int)g_cfg.autoplay, g_cfg.practice, g_cfg.course, aprilfoolLevelActive(), sandboxMissingHooks());
    }
    g_levelAuto = sbOk && wantAuto;  // the hide bar preview plays itself
    g_prevNow = -1e9f;
    LOG("level start, autoplay=%d", g_levelAuto);
    touchDiagLevel(self);
    // autoplay and practice runs never save (sandbox set before the original Start, which may save). The game's own
    // course mode is never a practice level (1.3.2 and older: with 练习 on, its levels opened the section editor and
    // blocked the result screen, so the course could not go on, and its results were dropped)
    courseCleanLevel(challenge);
    // 愚人节曲包 levels never reach the game's save either (their results go to aprilfool_records.txt)
    if (!sbOk && aprilfoolLevelActive()) {
        LOG("ERROR: aprilfool/removed level blocked before ProgressControl.Start: save sandbox unavailable (%s)",
            sandboxMissingHooks());
        practiceLeaveLevelWith(self);
        return;
    }
    sandboxBegin(sbOk && !challenge &&
                 (g_levelAuto || g_cfg.practice || maskPrev || replayLvl || aprilfoolLevelActive()));
    orig_PC_Start(self, m);
    courseLevelStart(self);  // after the original: it knows by then whether this is the game's own challenge
    if (!challenge && gameChallengeLevel()) {
        g_levelAuto = false;
        maskPrev = false;
        maskPreviewDisarm("game challenge mode (after Start)");
        sandboxBegin(false);  // its flag says challenge after all: its results are kept
        courseCleanLevel(true);
        LOG("level start: the game's course mode (seen after Start), sandbox off");
    }
    if (courseClean()) {
        skinSoundsApply(false);  // the game's own hit sounds
        LOG("level start: the game's course mode, mod features off");
        return;
    }
    levelBestSnapshot();  // pre-play best record snapshot (official / course / aprilfool / custom)
    if (g_levelAuto && !maskPrev) showBadge();  // (not on the hide bar preview)
    replayLevelStart(self);  // before practice: a replay level runs on its seek / speed machinery
    practiceLevelStart(self);
    hitsoundLevelStart(self);
    latencyLevelStart(self);
    skipLevelStart(self);
    skinLevelStart(self);
    eggLevelStart();  // (after the skin: its sounds are in SEPlayer's tables by then)
    maskLevelStart(self);
    retryLevelStart();
    devmodeLevelStart(self);
}

bool autoplayInstall() {
    Il2CppClass* NUM = findClass("", "NoteUpdateManager");
    Il2CppClass* PC = findClass("", "ProgressControl");
    Il2CppClass* Click = findClass("", "ClickControl");
    Il2CppClass* Drag = findClass("", "DragControl");
    Il2CppClass* Hold = findClass("", "HoldControl");
    Il2CppClass* Flick = findClass("", "FlickControl");
    Il2CppClass* Note = findClass("", "ChartNote");
    if (!NUM || !PC || !Click || !Drag || !Hold || !Flick || !Note) return false;

    O.numPC = fieldOffset(NUM, "progressControl");
    O.numClick = fieldOffset(NUM, "clickControls");
    O.numDrag = fieldOffset(NUM, "dragControls");
    O.numHold = fieldOffset(NUM, "holdControls");
    O.numFlick = fieldOffset(NUM, "flickControls");
    O.pcNow = fieldOffset(PC, "nowTime");
    O.clickNote = fieldOffset(Click, "noteInfor");
    O.dragNote = fieldOffset(Drag, "noteInfor");
    O.dragJudged = fieldOffset(Drag, "isJudged");
    O.flickNote = fieldOffset(Flick, "noteInfor");
    O.holdNote = fieldOffset(Hold, "noteInfor");
    O.holdJudged = fieldOffset(Hold, "judged");
    O.holdSafe = fieldOffset(Hold, "_safeFrame");
    O.noteJudged = fieldOffset(Note, "isJudged");
    O.noteFlick = fieldOffset(Note, "isJudgedForFlick");
    O.noteTime = fieldOffset(Note, "realTime");
    const int all[] = {O.numPC, O.numClick, O.numDrag, O.numHold, O.numFlick, O.pcNow, O.clickNote, O.dragNote,
                       O.dragJudged, O.flickNote, O.holdNote, O.holdJudged, O.holdSafe, O.noteJudged,
                       O.noteFlick, O.noteTime};
    for (int v : all)
        if (v < 0) return false;

    // human-judge blocking (optional: autoplay still works without it, touches just aren't ignored)
    Il2CppClass* JC = findClass("", "JudgeControl");
    Il2CppClass* FM = findClass("", "FingerManagement");
    Il2CppClass* Fingers = findClass("", "Fingers");
    Il2CppClass* LI = findClass("", "LevelInformation");
    const MethodInfo* jcUpdate = nullptr;
    if (JC && FM && Fingers && LI) {
        O.jcFingers = fieldOffset(JC, "fingerManagement");
        O.jcPC = fieldOffset(JC, "progressControl");
        O.jcStop = fieldOffset(JC, "stopJudge");
        O.fmList = fieldOffset(FM, "fingers");
        O.fPhase = fieldOffset(Fingers, "phase");
        O.fFlick = fieldOffset(Fingers, "isNewFlick");
        O.pcLevelInfo = fieldOffset(PC, "levelInformation");
        O.liCanPause = fieldOffset(LI, "canPause");
        O.checkPause = findMethod(JC, "CheckPause", 1);
        const int jc[] = {O.jcFingers, O.jcPC, O.jcStop, O.fmList, O.fPhase, O.fFlick, O.pcLevelInfo, O.liCanPause};
        bool ok = O.checkPause != nullptr;
        for (int v : jc) ok = ok && v >= 0;
        if (ok) jcUpdate = findMethod(JC, "Update", 0);
    }
    if (!jcUpdate) LOG("warning: touch blocking unavailable");

    const MethodInfo* numUpdate = findMethod(NUM, "Update", 0);
    const MethodInfo* pcStart = findMethod(PC, "Start", 0);
    if (!numUpdate || !pcStart) return false;

    hookMethod(numUpdate, (void*)hk_NUM_Update, &orig_NUM_Update);
    hookMethod(pcStart, (void*)hk_PC_Start, &orig_PC_Start);
    if (jcUpdate) hookMethod(jcUpdate, (void*)hk_JC_Update, &orig_JC_Update);
    return true;
}
