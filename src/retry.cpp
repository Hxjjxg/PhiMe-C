// 自动重开: the level starts over by itself once the goal can no longer be reached.
//   非FC  a Bad or Miss              非AP  a Good, Bad or Miss
//   ACC   the best accuracy still reachable (all the rest Perfect) drops under the player's limit
//   推分  ... drops under this song's best accuracy (nothing left to gain)
//   血量  the HP (1..999, g_cfg.retryHp) runs out; what a judgement costs depends on the rule (mod.h HP_*)
// A big, faint text in the middle of the screen: "FC" / "AP" in the FC / AP colour (a skin's colorGood /
// colorPerfect when one is on), or in ACC / 推分 the accuracy that can still be lost, white; in 血量 the HP left,
// white above 50 %, light red down to 20 %, deep red under that, with a little hop whenever it drops.
//
// Based on a contribution (retryNoFC / retryNoAP, 2026-11-07). No per-frame callback of ours: the check runs in
// ScoreControl.Update (hud.cpp's hook, which the game calls anyway), and only does work when a count changed.
// Normal play only: never with autoplay, practice, the hide bar preview, or the game's own course mode.
// A restart reloads the active scene; nothing is saved for the abandoned run.
#include "mod.h"
#include "record_lookup.h"

using namespace il2cpp;
using namespace unity;

extern "C" double sin(double x);

static struct {
    bool ok;
    int perfect, good, bad, miss, levelInfo, liNotes, scoreText;
    const MethodInfo *getActive, *sceneName, *getHandle, *loadByName, *getBI, *loadByIndex;
    bool viaIndex;
    Il2CppClass* GI;
    FieldInfo* giMain;
    int giLsi, lsiId, lsiLv, recA;
    const MethodInfo* getRec;
} R;

static bool g_on = false;      // this level is watched
static bool g_fired = false;   // the restart was asked for
static float g_best = -1;      // 推分: this song's best accuracy (percent), -1 unknown
static int g_key[5] = {-1, -1, -1, -1, -1};
static Handle g_sc, g_root, g_text;
static int g_under = 0;  // 1 = the text is under the chart, 2 = gave up; 0 = try again (notes not made yet)
static int g_hpShown = -1;     // 血量: the HP on screen
static float g_hopT = 9;       // time since the HP dropped (the hop)
static float g_textSize = 100;

const char* retryModeName(int m) {
    switch (m) {
    case RETRY_FC: return T("非 FC 重开", "Not FC");
    case RETRY_AP: return T("非 AP 重开", "Not AP");
    case RETRY_ACC: return T("ACC 门槛", "ACC limit");
    case RETRY_PUSH: return T("推分模式", "Push mode");
    case RETRY_HP: return T("血量模式", "HP mode");
    default: return T("关闭", "Off");
    }
}
static const char* hpRuleName(int r) {
    switch (r) {
    case HP_NORMAL: return T("一般", "Normal");
    case HP_COMBO: return T("连击", "Combo");
    default: return T("完美", "Perfect");
    }
}
// what the judgements so far cost (totals, so a late Critical count fixes itself on the next frame)
static int hpLost(int perfect, int crit, int good, int bad, int miss) {
    int small = perfect - (crit < 0 ? 0 : crit > perfect ? perfect : crit);
    switch (g_cfg.retryHpRule) {
    case HP_NORMAL: return good * 3 + (bad + miss) * 5;
    case HP_COMBO: return (bad + miss) * 5;
    default: return small + good * 5 + (bad + miss) * 10;
    }
}
static Color hpColor(int hp) {
    int max = g_cfg.retryHp > 0 ? g_cfg.retryHp : 1;
    if (hp * 2 >= max) return rgb(0xFFFFFF);
    if (hp * 5 >= max) return rgb(0xFF9C9C);  // light red
    return rgb(0xD62C3A);                      // deep red
}

// ---------------- the restart ----------------
static bool reloadActiveScene() {
    bool ok = false;
    Il2CppObject* box = invokeObj(R.getActive, nullptr, nullptr, &ok);
    if (!ok || !box) return false;
    Obj* scene = (Obj*)il2cpp_object_unbox(box);  // Scene { int handle; }
    if (!R.viaIndex) {
        int h = callm<int>(R.getHandle, scene);
        Il2CppString* nm = callm<Il2CppString*>(R.sceneName, h);
        if (!nm) return false;
        char b[96];
        utf8(nm, b, sizeof b);
        callm<void>(R.loadByName, nm);
        LOG("retry: scene '%s' loaded again", b);
    } else {
        int bi = callm<int>(R.getBI, scene);
        callm<void>(R.loadByIndex, bi);
        LOG("retry: scene %d loaded again", bi);
    }
    return true;
}

// ---------------- 推分: the best accuracy of the song being played ----------------
static float bestAcc() {
    Obj* gi = nullptr;
    if (R.giMain) il2cpp_field_static_get_value(R.giMain, &gi);
    Obj* lsi = gi && R.giLsi >= 0 ? fld<Obj*>(gi, R.giLsi) : nullptr;
    Il2CppString* id = lsi && R.lsiId >= 0 ? fld<Il2CppString*>(lsi, R.lsiId) : nullptr;
    Il2CppString* lv = lsi && R.lsiLv >= 0 ? fld<Il2CppString*>(lsi, R.lsiLv) : nullptr;
    if (!id || !lv) return -1;
    char a[160], b[16];
    if (utf8(id, a, sizeof a) <= 0 || utf8(lv, b, sizeof b) <= 0) return -1;
    float acc = 0;
    int src = REC_SRC_NONE;
    if (levelBestGet(a, b, courseLevelActive(), nullptr, &acc, &src)) {
        if (src == REC_SRC_APRILFOOL || src == REC_SRC_CUSTOM) {
            static bool logged = false;
            if (!logged) {
                logged = true;
                LOG("retry: 推分 using %s best accuracy %.4f%%", recordSourceName(src), acc);
            }
        }
        return acc;
    }
    if (!R.getRec || R.recA < 0) return -1;
    bool ok = false;
    void* args[2] = {id, lv};
    Obj* rec = invokeObj(R.getRec, gi, args, &ok);
    if (!ok) return -1;
    return rec ? fld<float>(rec, R.recA) : 0;
}

// ---------------- the big text ----------------
static Color hexColor(const char* h, Color def) {
    int v = 0;
    for (int i = 0; i < 6; i++) {
        char c = h[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return def;
        v = v * 16 + d;
    }
    return rgb(v);
}
static const float kHpAlpha = 0.16f;  // 血量: a little stronger than the others, so its colour reads
static Color modeColor() {
    char ap[8] = "FFECA0", fc[8] = "B4E1FF";  // the game's Perfect yellow / Good blue
    skinJudgeHex(ap, fc);                     // a skin's colorPerfect / colorGood
    if (g_cfg.retryMode == RETRY_AP) return hexColor(ap, rgb(0xFFECA0));
    if (g_cfg.retryMode == RETRY_FC) return hexColor(fc, rgb(0xB4E1FF));
    return rgb(0xFFFFFF);
}
// 1.5.15: the text goes under the chart. The canvas is sorted with the world by the main camera, on the notes'
// sorting layer (and object layer), one below the lowest of a note's and a judge line's sorting order.
// Returns 0 if notes are not created yet (try again), 1 once placed under the chart, 2 if it cannot be placed.
int retryPlaceUnderChart(Obj* root, const char* tag) {
    if (!alive(root)) return 0;
    static Il2CppClass *Canvas = findClass("UnityEngine", "Canvas"), *Cam = findClass("UnityEngine", "Camera"),
                       *Ren = findClass("UnityEngine", "Renderer"), *GO = findClass("UnityEngine", "GameObject");
    static const char* noteCls[] = {"ClickControl", "DragControl", "FlickControl"};
    if (!Canvas || !Cam || !Ren || !GO) return 2;
    static const MethodInfo *mode = findMethod(Canvas, "set_renderMode", 1), *cam = findMethod(Canvas, "set_worldCamera", 1),
                            *dist = findMethod(Canvas, "set_planeDistance", 1),
                            *layer = findMethod(Canvas, "set_sortingLayerID", 1), *order = findMethod(Canvas, "set_sortingOrder", 1),
                            *camMain = findMethod(Cam, "get_main", 0), *near = findMethod(Cam, "get_nearClipPlane", 0),
                            *far = findMethod(Cam, "get_farClipPlane", 0), *rLayer = findMethod(Ren, "get_sortingLayerID", 0),
                            *rOrder = findMethod(Ren, "get_sortingOrder", 0), *goLayer = findMethod(GO, "get_layer", 0),
                            *goSetLayer = findMethod(GO, "set_layer", 1);
    Obj* cv = getComponent(gameObject(root), Canvas);
    Obj* mc = camMain ? callm<Obj*>(camMain) : nullptr;
    if (!cv || !alive(mc) || !mode || !cam || !layer || !order || !rLayer || !rOrder) {
        LOG("%s: text stays on top (canvas %d camera %d methods %d)", tag, cv != nullptr, alive(mc),
            mode && cam && layer && order);
        return 2;
    }
    // note renderers (tap / drag / flick, hold head and body: 1.5.17, holds can sort lower) and a judge line renderer
    Obj* note = nullptr;
    Obj* holds[2] = {nullptr, nullptr};
    for (const char* n : noteCls) {
        Il2CppClass* k = findClass("", n);
        int off = k ? fieldOffset(k, "_spriteRenderer") : -1;
        Obj* c = off >= 0 ? findObjectOfType(k) : nullptr;
        if (c && alive(fld<Obj*>(c, off))) {
            note = fld<Obj*>(c, off);
            break;
        }
    }
    if (Il2CppClass* HC = findClass("", "HoldControl")) {
        int offs[2] = {fieldOffset(HC, "_holdHeadSpriteRenderer"), fieldOffset(HC, "_holdSpriteRenderer")};
        Obj* h = findObjectOfType(HC);
        for (int i = 0; h && i < 2; i++)
            if (offs[i] >= 0 && alive(fld<Obj*>(h, offs[i]))) holds[i] = fld<Obj*>(h, offs[i]);
    }
    if (!note) note = holds[0] ? holds[0] : holds[1];
    Il2CppClass* JL = findClass("", "JudgeLineControl");
    int jlOff = JL ? fieldOffset(JL, "_judgeLineSpriteRenderer") : -1;
    Obj* jl = jlOff >= 0 ? findObjectOfType(JL) : nullptr;
    Obj* line = jl && alive(fld<Obj*>(jl, jlOff)) ? fld<Obj*>(jl, jlOff) : nullptr;
    // wait for the notes (not just a judge line): none are made at the level start, caller tries again
    if (!note) return 0;
    Obj* ref = note;
    int sl = callm<int>(rLayer, ref);
    int o = 32767;
    if (note) o = callm<int>(rOrder, note);
    Obj* others[3] = {line, holds[0], holds[1]};
    for (Obj* r : others)
        if (r && callm<int>(rLayer, r) == sl) {
            int lo = callm<int>(rOrder, r);
            if (lo < o) o = lo;
        }
    callm<void>(mode, cv, 1);  // ScreenSpaceCamera
    callm<void>(cam, cv, mc);
    if (dist && near && far) callm<void>(dist, cv, (callm<float>(near, mc) + callm<float>(far, mc)) * 0.5f);
    callm<void>(layer, cv, sl);
    callm<void>(order, cv, o - 1);
    if (goLayer && goSetLayer) callm<void>(goSetLayer, gameObject(root), callm<int>(goLayer, gameObject(ref)));
    LOG("%s: text under the chart (sorting layer %d, order %d; note %s, line %s)", tag, sl, o - 1, note ? "yes" : "no",
        line ? "yes" : "no");
    return 1;
}
static void underChart(Obj* root) {
    if (g_under) return;
    g_under = retryPlaceUnderChart(root, "retry");
}

static void buildText(Obj* sc) {
    Obj* root = overlayCanvas("PhiMeRetry", 500);  // under our other overlays
    g_root.set(root);
    float h = canvasH();
    int size = (int)(h * 0.16f);
    Color c = modeColor();
    c.a = g_cfg.retryMode == RETRY_HP ? kHpAlpha : 0.10f;  // faint: the chart stays readable through it (1.5.18: 0.10)
    g_textSize = (float)size;
    g_hpShown = -1;
    g_hopT = 9;
    Obj* t = text(root, "", size, c, MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
                  Vec2{h * 2.2f, size * 1.4f});
    Obj* score = R.scoreText >= 0 ? fld<Obj*>(sc, R.scoreText) : nullptr;
    if (alive(score) && textFont(score)) setTextFont(t, textFont(score));  // the game's score font
    g_text.set(t);
    g_under = 0;
    underChart(root);
}

// ---------------- the check (ScoreControl.Update, after the game's own) ----------------
// 血量: the number hops up and settles back (~0.3 s) when the HP drops; it stays centred otherwise
static void hopTick() {
    if (g_hopT >= 1) return;
    Obj* t = (Obj*)g_text.get();
    if (!alive(t)) return;
    g_hopT += unscaledDt() / 0.3f;
    float u = g_hopT >= 1 ? 1 : g_hopT;
    float s = (float)sin(3.14159265 * u);
    setPos(rt(t), Vec2{0, g_textSize * 0.12f * s * (1 - 0.35f * u)});
    setScale(rt(t), 1 + 0.07f * s);
}

void retryScore(Obj* sc) {
    if (!g_on || g_fired) return;
    static int tick = 0;
    if (g_under == 0 && alive((Obj*)g_root.get()) && ++tick % 30 == 0) underChart((Obj*)g_root.get());
    int mode = g_cfg.retryMode;
    if (mode == RETRY_HP) hopTick();
    int g = fld<int>(sc, R.good), b = fld<int>(sc, R.bad), m = fld<int>(sc, R.miss);
    // 血量 完美 also counts small Perfects: the Perfect and Critical counts are part of the key then
    bool strict = mode == RETRY_HP && g_cfg.retryHpRule == HP_STRICT;
    int p = strict && R.perfect >= 0 ? fld<int>(sc, R.perfect) : 0, cr = strict ? critCount() : 0;
    if (sc == g_sc.get() && g == g_key[0] && b == g_key[1] && m == g_key[2] && p == g_key[3] && cr == g_key[4])
        return;  // nothing new
    g_key[0] = g, g_key[1] = b, g_key[2] = m, g_key[3] = p, g_key[4] = cr;
    if (sc != g_sc.get() || !alive((Obj*)g_text.get())) {
        g_sc.set(sc);
        buildText(sc);
    }
    bool trip = false;
    char shown[24];
    if (mode == RETRY_HP) {
        int hp = g_cfg.retryHp - hpLost(p, cr, g, b, m);
        trip = hp <= 0;
        if (hp < 0) hp = 0;
        snprintf(shown, sizeof shown, "%d", hp);
        Obj* t = (Obj*)g_text.get();
        if (hp != g_hpShown && alive(t)) {
            if (g_hpShown >= 0 && hp < g_hpShown) g_hopT = 0;  // (not on the first frame)
            Color c = hpColor(hp);
            c.a = kHpAlpha;
            setColor(t, c);
            g_hpShown = hp;
        }
    } else if (mode == RETRY_FC || mode == RETRY_AP) {
        trip = b + m > 0 || (mode == RETRY_AP && g > 0);
        snprintf(shown, sizeof shown, "%s", mode == RETRY_AP ? "AP" : "FC");
    } else {
        Obj* li = R.levelInfo >= 0 ? fld<Obj*>(sc, R.levelInfo) : nullptr;
        int notes = li ? fld<int>(li, R.liNotes) : 0;
        if (notes <= 0) return;
        double lost = 100.0 * (0.35 * g + b + m) / notes;  // what the judged notes already cost
        double limit = mode == RETRY_ACC ? g_cfg.retryAcc / 100.0 : g_best;
        double left = 100.0 - lost - limit;               // accuracy that can still be lost
        trip = limit > 0 && left < -1e-6;
        int k = left <= 0 ? 0 : (int)(left * 1000 + 1e-6);  // floor to 0.001 %
        snprintf(shown, sizeof shown, "%d.%03d%%", k / 1000, k % 1000);
    }
    Obj* t = (Obj*)g_text.get();
    if (alive(t)) setText(t, shown);
    if (!trip) return;
    g_fired = true;
    if (mode == RETRY_HP)
        LOG("retry: 血量 (%s, %d HP) ran out (perfect %d / critical %d, good %d, bad %d, miss %d) -> starting over",
            hpRuleName(g_cfg.retryHpRule), g_cfg.retryHp, p, cr, g, b, m);
    else LOG("retry: %s missed (good %d, bad %d, miss %d) -> starting over", retryModeName(mode), g, b, m);
    if (!reloadActiveScene()) LOG("retry: the scene could not be loaded again");
}

// ProgressControl.Start (after the original, normal levels only)
void retryLevelStart() {
    g_fired = false;
    g_sc.clear();
    g_text.clear();
    g_root.clear();
    for (int& k : g_key) k = -1;
    g_on = R.ok && g_cfg.retryMode != RETRY_OFF && !autoplayLevelActive() && !g_cfg.practice && !maskPreviewPending() &&
           !courseClean() && !replayLevelActive();
    g_best = -1;
    if (g_on && g_cfg.retryMode == RETRY_PUSH) {
        g_best = bestAcc();
        if (g_best <= 0) LOG("retry: 推分, no best accuracy for this song yet: never restarts");
    }
    if (g_on && g_cfg.retryMode == RETRY_HP)
        LOG("retry: watching (血量 %d HP, rule %s)", g_cfg.retryHp, hpRuleName(g_cfg.retryHpRule));
    else if (g_on) LOG("retry: watching (%s, limit %.2f%%)", retryModeName(g_cfg.retryMode),
                       g_cfg.retryMode == RETRY_ACC ? g_cfg.retryAcc / 100.0 : g_best);
}

// ---------------- the settings card (游玩 page: 自动重开 → 设置) ----------------
static const int C_CLAY = 0xD97757, C_IVORY = 0xFAF9F5, C_LINE = 0xE8E6DC, C_TEXT = 0x141413, C_MUTED = 0x87867F,
                 C_SEG = 0xF0EEE6;
static Handle g_pgRoot, g_pgCard, g_opt[6], g_optLabel[6], g_accVal, g_accGroup, g_desc;
static Handle g_hpGroup, g_hpVal, g_rule[3], g_ruleLabel[3], g_ruleDesc;
static Handle g_kb;            // the system keyboard typing the HP (TouchScreenKeyboard)
static char g_kbText[8] = "";  // what it holds now (digits only)

static Obj* button(Obj* parent, const char* label, Vec2 pos, float w, bool primary, NativeCallback cb, void* user,
                   float h = 56) {
    Obj* b = image(parent, "btn", SPR_ROUND, rgb(primary ? C_CLAY : C_LINE), Vec2{0.5f, 0.5f}, pos, Vec2{w, h}, 14, true);
    if (!primary)
        image(rt(b), "fill", SPR_ROUND, rgb(C_IVORY), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{w - 4, h - 4}, 12);
    text(rt(b), label, 22, rgb(primary ? 0xFFFFFF : C_TEXT), MiddleCenter, primary, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
         Vec2{0, 1}, Vec2{w, h});
    if (cb) onClick(gameObject(b), b, cb, user);
    return b;
}
static const char* modeDesc(int m) {
    switch (m) {
    case RETRY_FC: return T("出现 Bad 或 Miss 就立刻重开。屏幕中间显示 FC。", "Starts over on a Bad or Miss. Shows FC in the middle.");
    case RETRY_AP: return T("出现 Good、Bad 或 Miss 就立刻重开。屏幕中间显示 AP。", "Starts over on a Good, Bad or Miss. Shows AP in the middle.");
    case RETRY_ACC: return T("之后全打 Perfect 也到不了门槛时重开。屏幕中间显示还能丢多少 ACC。", "Starts over once the limit is out of reach even with all Perfects. The middle shows how much accuracy is left to lose.");
    case RETRY_PUSH: return T("之后全打 Perfect 也超不过这首歌的最好 ACC 时重开。屏幕中间显示还能丢多少 ACC。", "Starts over once your best accuracy on this song is out of reach. The middle shows how much is left to lose.");
    case RETRY_HP: return T("血量扣到 0 就重开。屏幕中间显示剩余血量：一半以上白色，20% 以上淡红，更少深红，扣血时数字会跳一下。", "Starts over when the HP runs out. The middle shows the HP left: white above half, light red above 20 %, deep red below, with a hop on each loss.");
    default: return T("不自动重开。", "Never starts over by itself.");
    }
}
static const char* ruleDesc(int r) {
    switch (r) {
    case HP_NORMAL: return T("大小 P 不扣血，Good −3，Bad / Miss −5", "Perfects cost nothing, Good −3, Bad / Miss −5");
    case HP_COMBO: return T("只有 Bad / Miss 扣血，每个 −5", "Only Bad / Miss cost HP, −5 each");
    default: return T("大 P 不扣血，小 P −1，Good −5，Bad / Miss −10", "Critical costs nothing, Perfect −1, Good −5, Bad / Miss −10");
    }
}
// The white thumbs glide under the chosen mode / rule, labels and the dimmed groups change over a moment
// (snap: the first paint). Before 1.5.53 they all switched at once.
static Handle g_modeThumb, g_ruleThumb;
static Vec2 g_modeAt[6], g_ruleAt[3];
static void paintPage(bool snap = false) {
    Obj* mt = (Obj*)g_modeThumb.get();
    if (alive(mt) && g_cfg.retryMode >= 0 && g_cfg.retryMode < 6) uiGlide(rt(mt), g_modeAt[g_cfg.retryMode]);
    Obj* rth = (Obj*)g_ruleThumb.get();
    if (alive(rth) && g_cfg.retryHpRule >= 0 && g_cfg.retryHpRule < 3) uiGlide(rt(rth), g_ruleAt[g_cfg.retryHpRule]);
    for (int i = 0; i < 6; i++) {
        Obj* l = (Obj*)g_optLabel[i].get();
        bool on = g_cfg.retryMode == i;
        if (alive(l)) uiTint(l, rgb(on ? C_TEXT : C_MUTED), snap);
    }
    Obj* v = (Obj*)g_accVal.get();
    if (alive(v)) {
        char b[24];
        snprintf(b, sizeof b, "%d.%02d%%", g_cfg.retryAcc / 100, g_cfg.retryAcc % 100);
        setText(v, b);
    }
    Obj* grp = (Obj*)g_accGroup.get();
    if (alive(grp)) uiFadeGroup(grp, g_cfg.retryMode == RETRY_ACC ? 1.f : 0.35f, snap);
    Obj* hv = (Obj*)g_hpVal.get();
    if (alive(hv)) {
        char b[16];
        if (g_kb.h) snprintf(b, sizeof b, "%s|", g_kbText);  // typing: what the keyboard holds, with a caret
        else snprintf(b, sizeof b, "%d", g_cfg.retryHp);
        setText(hv, b);
    }
    for (int i = 0; i < 3; i++) {
        Obj* l = (Obj*)g_ruleLabel[i].get();
        bool on = g_cfg.retryHpRule == i;
        if (alive(l)) uiTint(l, rgb(on ? C_TEXT : C_MUTED), snap);
    }
    Obj* rd = (Obj*)g_ruleDesc.get();
    if (alive(rd)) setText(rd, ruleDesc(g_cfg.retryHpRule));
    Obj* hg = (Obj*)g_hpGroup.get();
    if (alive(hg)) uiFadeGroup(hg, g_cfg.retryMode == RETRY_HP ? 1.f : 0.35f, snap);
    Obj* d = (Obj*)g_desc.get();
    if (alive(d)) setText(d, modeDesc(g_cfg.retryMode));
}
static void onMode(void* u) {
    g_cfg.retryMode = (int)(intptr_t)u;
    configSave();
    paintPage();
    LOG("config: auto restart %s", retryModeName(g_cfg.retryMode));
}
static void onAccStep(void* u) {
    int v = g_cfg.retryAcc + (int)(intptr_t)u;
    g_cfg.retryAcc = v < 0 ? 0 : v > 10000 ? 10000 : v;
    if (g_cfg.retryMode != RETRY_ACC) g_cfg.retryMode = RETRY_ACC;  // touching the limit picks the mode
    configSave();
    paintPage();
}
static void setHp(int v) {
    g_cfg.retryHp = v < 1 ? 1 : v > 999 ? 999 : v;
    g_cfg.retryMode = RETRY_HP;  // touching the HP picks the mode
    configSave();
    paintPage();
}
static void onHpStep(void* u) {
    if (g_kb.h) return;  // the keyboard is typing it
    setHp(g_cfg.retryHp + (int)(intptr_t)u);
}
static void onRule(void* u) {
    g_cfg.retryHpRule = (int)(intptr_t)u;
    g_cfg.retryMode = RETRY_HP;
    configSave();
    paintPage();
    LOG("config: 血量 rule %s", hpRuleName(g_cfg.retryHpRule));
}

// typing the HP: the system number pad (TouchScreenKeyboard), polled every frame while it is up
static struct {
    bool looked;
    const MethodInfo *open, *getText, *status, *setActive;
} KB;
static void kbLook() {
    if (KB.looked) return;
    KB.looked = true;
    Il2CppClass* k = findClass("UnityEngine", "TouchScreenKeyboard");
    KB.open = k ? findMethod(k, "Open", 5) : nullptr;
    KB.getText = k ? findMethod(k, "get_text", 0) : nullptr;
    KB.status = k ? findMethod(k, "get_status", 0) : nullptr;
    KB.setActive = k ? findMethod(k, "set_active", 1) : nullptr;
    LOG("retry: HP keyboard %s", KB.open && KB.getText && KB.status ? "ready" : "MISSING (the ± buttons still work)");
}
static void kbDigits(Il2CppString* s) {
    char u[64];
    utf8(s, u, sizeof u);
    int n = 0;
    for (const char* p = u; *p && n < 3; p++)
        if (*p >= '0' && *p <= '9' && !(n == 0 && *p == '0')) g_kbText[n++] = *p;  // no leading zeros
    g_kbText[n] = 0;
}
static void kbFrame(void*) {
    Obj* kb = (Obj*)g_kb.get();
    if (!kb) return;
    if (!retryPageOpen()) {  // the card closed under it
        if (KB.setActive) callm<void>(KB.setActive, kb, false);
        g_kb.clear();
        return;
    }
    char before[8];
    snprintf(before, sizeof before, "%s", g_kbText);
    kbDigits(callm<Il2CppString*>(KB.getText, kb));
    int st = callm<int>(KB.status, kb);  // 0 Visible, 1 Done, 2 Canceled, 3 LostFocus
    if (st == 0) {
        if (strcmp(before, g_kbText)) paintPage();
        return;
    }
    g_kb.clear();
    int v = 0;
    for (const char* p = g_kbText; *p; p++) v = v * 10 + (*p - '0');
    if (st != 2 && v >= 1) {
        setHp(v);
        LOG("config: 血量 typed %d", g_cfg.retryHp);
    } else {
        paintPage();
    }
}
static void onHpType(void*) {
    kbLook();
    if (!KB.open || !KB.getText || !KB.status || g_kb.h) return;
    char b[8];
    snprintf(b, sizeof b, "%d", g_cfg.retryHp);
    Obj* kb = callm<Obj*>(KB.open, str(b), 4 /* NumberPad */, false, false, false);
    if (!kb) {
        LOG("retry: the keyboard did not open");
        return;
    }
    g_kb.set(kb);
    snprintf(g_kbText, sizeof g_kbText, "%s", b);
    static bool registered = false;
    if (!registered) {
        registered = true;
        onEveryFrame(kbFrame);
    }
    paintPage();
}

static void closePage(void*) {
    Obj* r = (Obj*)g_pgRoot.get();
    bool was = alive(r);
    if (was) uiFadeAway(r, (Obj*)g_pgCard.get());
    g_pgRoot.clear(), g_pgCard.clear(), g_accVal.clear(), g_accGroup.clear(), g_desc.clear();
    g_hpGroup.clear(), g_hpVal.clear(), g_ruleDesc.clear(), g_modeThumb.clear(), g_ruleThumb.clear();
    for (int i = 0; i < 6; i++) g_opt[i].clear(), g_optLabel[i].clear();
    for (int i = 0; i < 3; i++) g_rule[i].clear(), g_ruleLabel[i].clear();
    if (was) panelRefresh();  // the 游玩 page's row says which mode is on
}
bool retryPageOpen() { return g_pgRoot.h && alive((Obj*)g_pgRoot.get()); }
void retryOpenPage() {
    configLoad();
    closePage(nullptr);
    const float W = 960, H = 700, pad = 44;
    Obj* root = overlayCanvas("PhiMeRetryPage", 32040, H + 120);  // above the settings panel
    g_pgRoot.set(root);
    Obj* dim = image(root, "dim", SPR_SOLID, Color{0.08f, 0.07f, 0.06f, 0.45f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
                     Vec2{100, 100}, 0, true);
    stretch(rt(dim), -20);
    onClick(gameObject(dim), nullptr, closePage, nullptr);
    Obj* card = newUI("card", root);
    place(card, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{W, H});
    g_pgCard.set(card);
    image(card, "border", SPR_ROUND, rgb(C_LINE), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{W + 4, H + 4}, 26);
    image(card, "bg", SPR_ROUND, rgb(C_IVORY), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{W, H}, 24, true);
    float y = H / 2 - 56;
    text(card, T("自动重开", "Auto restart"), 32, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{pad, y},
         Vec2{W - 2 * pad, 46});
    y -= 40;
    text(card, T("目标达不到了就自动重新开始这首歌，不用确认", "The song starts over by itself once the goal is out of reach"),
         20, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{pad, y}, Vec2{W - 2 * pad, 30});
    // the six modes, one segmented row
    y -= 64;
    const float ow = 144, oh = 50, total = 6 * ow + 8;
    Obj* seg = image(card, "seg", SPR_ROUND, rgb(C_SEG), Vec2{0.5f, 0.5f}, Vec2{0, y}, Vec2{total, oh + 8}, 16);
    for (int i = 0; i < 6; i++) g_modeAt[i] = Vec2{-total / 2 + 4 + ow * (i + 0.5f), 0};
    int m0 = g_cfg.retryMode >= 0 && g_cfg.retryMode < 6 ? g_cfg.retryMode : 0;
    g_modeThumb.set(image(rt(seg), "thumb", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, g_modeAt[m0], Vec2{ow, oh}, 12));
    for (int i = 0; i < 6; i++) {
        Obj* o = image(rt(seg), "opt", SPR_ROUND, rgb(C_SEG, 0), Vec2{0.5f, 0.5f}, g_modeAt[i], Vec2{ow, oh}, 12, true);
        Obj* l = text(rt(o), retryModeName(i), 21, rgb(C_MUTED), MiddleCenter, false, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
                      Vec2{0, 1}, Vec2{ow, oh});
        g_opt[i].set(o);
        g_optLabel[i].set(l);
        onClick(gameObject(o), o, onMode, (void*)(intptr_t)i);
    }
    // the ACC limit: [−1] [−0.1]  99.00%  [+0.1] [+1]
    const float bw = 76, cx = W / 2 - pad - 260;
    y -= 80;
    {
        Obj* acc = newUI("acc", card);
        stretch(acc, 0);
        g_accGroup.set(addCanvasGroup(gameObject(acc)));
        text(acc, T("ACC 门槛", "ACC limit"), 23, rgb(C_TEXT), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{pad, y},
             Vec2{240, 36});
        const char* lab[4] = {"−1", "−0.1", "+0.1", "+1"};
        const int step[4] = {-100, -10, 10, 100};
        const float bx[4] = {cx - 205, cx - 120, cx + 120, cx + 205};
        for (int i = 0; i < 4; i++) button(acc, lab[i], Vec2{bx[i], y}, bw, false, onAccStep, (void*)(intptr_t)step[i], 48);
        g_accVal.set(text(acc, "", 26, rgb(C_CLAY), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{cx, y},
                          Vec2{150, 40}));
    }
    // 血量: [−10] [−1]  100 (tap: the number pad)  [+1] [+10], then the rule
    {
        Obj* hp = newUI("hp", card);
        stretch(hp, 0);
        g_hpGroup.set(addCanvasGroup(gameObject(hp)));
        y -= 72;
        text(hp, T("血量（1–999）", "HP (1–999)"), 23, rgb(C_TEXT), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f},
             Vec2{pad, y}, Vec2{260, 36});
        const char* lab[4] = {"−10", "−1", "+1", "+10"};
        const int step[4] = {-10, -1, 1, 10};
        const float bx[4] = {cx - 205, cx - 120, cx + 120, cx + 205};
        for (int i = 0; i < 4; i++) button(hp, lab[i], Vec2{bx[i], y}, bw, false, onHpStep, (void*)(intptr_t)step[i], 48);
        // the number sits in a field: tap it to type
        Obj* field = image(hp, "field", SPR_ROUND, rgb(C_LINE), Vec2{0.5f, 0.5f}, Vec2{cx, y}, Vec2{140, 48}, 12, true);
        image(rt(field), "fill", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{136, 44}, 10);
        g_hpVal.set(text(rt(field), "", 26, rgb(C_CLAY), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
                         Vec2{0, 1}, Vec2{130, 40}));
        onClick(gameObject(field), field, onHpType, nullptr);
        y -= 68;
        text(hp, T("扣血规则", "Rule"), 23, rgb(C_TEXT), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{pad, y},
             Vec2{200, 36});
        const float rw = 150, rh = 46, rt3 = 3 * rw + 8;
        Obj* rs = image(hp, "rules", SPR_ROUND, rgb(C_SEG), Vec2{0.5f, 0.5f}, Vec2{cx, y}, Vec2{rt3, rh + 8}, 15);
        for (int i = 0; i < 3; i++) g_ruleAt[i] = Vec2{-rt3 / 2 + 4 + rw * (i + 0.5f), 0};
        int r0 = g_cfg.retryHpRule >= 0 && g_cfg.retryHpRule < 3 ? g_cfg.retryHpRule : 0;
        g_ruleThumb.set(image(rt(rs), "thumb", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, g_ruleAt[r0], Vec2{rw, rh}, 11));
        for (int i = 0; i < 3; i++) {
            Obj* o = image(rt(rs), "rule", SPR_ROUND, rgb(C_SEG, 0), Vec2{0.5f, 0.5f}, g_ruleAt[i], Vec2{rw, rh}, 11, true);
            Obj* l = text(rt(o), hpRuleName(i), 21, rgb(C_MUTED), MiddleCenter, false, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
                          Vec2{0, 1}, Vec2{rw, rh});
            g_rule[i].set(o);
            g_ruleLabel[i].set(l);
            onClick(gameObject(o), o, onRule, (void*)(intptr_t)i);
        }
        y -= 44;
        g_ruleDesc.set(text(hp, "", 19, rgb(C_MUTED), MiddleCenter, false, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
                            Vec2{cx, y}, Vec2{600, 30}));
    }
    // what the chosen mode does
    y -= 50;
    Obj* d = text(card, "", 20, rgb(C_TEXT, 0.75f), UpperLeft, false, Vec2{0, 0.5f}, Vec2{0, 1}, Vec2{pad, y + 16},
                  Vec2{W - 2 * pad, 64});
    setTextWrap(d, true);
    g_desc.set(d);
    text(card, T("只在普通游玩生效：自动游玩、练习和游戏自带的课题模式不会重开。", "Normal play only: never with autoplay, practice or the game's course mode."),
         17, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{pad, -H / 2 + 44}, Vec2{W - 2 * pad - 180, 30});
    button(card, T("完成", "Done"), Vec2{W / 2 - pad - 70, -H / 2 + 46}, 140, true, closePage, nullptr);
    paintPage(true);
}

bool retryInstall() {
    Il2CppClass* SC = findClass("", "ScoreControl");
    Il2CppClass* LI = findClass("", "LevelInformation");
    Il2CppClass* Scene = findClass("UnityEngine.SceneManagement", "Scene");
    Il2CppClass* SM = findClass("UnityEngine.SceneManagement", "SceneManager");
    if (!SC || !Scene || !SM) return false;
    R.perfect = fieldOffset(SC, "perfect");
    R.good = fieldOffset(SC, "good");
    R.bad = fieldOffset(SC, "bad");
    R.miss = fieldOffset(SC, "miss");
    R.levelInfo = fieldOffset(SC, "levelInformation");
    R.scoreText = fieldOffset(SC, "score");
    R.liNotes = LI ? fieldOffset(LI, "numOfNotes") : -1;
    R.getActive = findMethod(SM, "GetActiveScene", 0);
    R.sceneName = findMethod(SM, "name", 1, IL2CPP_TYPE_I4);  // 4.0.1.2 has no Scene.get_name
    R.getHandle = findMethod(Scene, "get_handle", 0);
    R.loadByName = findMethod(SM, "LoadScene", 1, IL2CPP_TYPE_STRING);
    R.getBI = findMethod(Scene, "get_buildIndex", 0);
    R.loadByIndex = findMethod(SM, "LoadScene", 1, IL2CPP_TYPE_I4);
    bool viaName = R.getActive && R.sceneName && R.getHandle && R.loadByName;
    R.viaIndex = !viaName && R.getActive && R.getBI && R.loadByIndex;
    R.GI = findClass("", "GameInformation");
    Il2CppClass* LSI = findClass("", "LevelStartInfo");
    Il2CppClass* Rec = findClass("", "LevelRecord");
    R.giMain = R.GI ? il2cpp_class_get_field_from_name(R.GI, "_main") : nullptr;
    R.giLsi = R.GI ? fieldOffset(R.GI, "levelStartInfo") : -1;
    R.lsiId = LSI ? fieldOffset(LSI, "songsId") : -1;
    R.lsiLv = LSI ? fieldOffset(LSI, "songsLevel") : -1;
    R.recA = Rec ? fieldOffset(Rec, "a") : -1;
    R.getRec = R.GI ? findMethod(R.GI, "GetSongRecord", 2) : nullptr;
    R.ok = R.good >= 0 && R.bad >= 0 && R.miss >= 0 && (viaName || R.viaIndex);
    LOG("retry: %s (counts %d/%d/%d, notes %d/%d, reload via %s, best record %s)", R.ok ? "ready" : "off", R.good, R.bad,
        R.miss, R.levelInfo, R.liNotes, R.viaIndex ? "build index" : viaName ? "scene name" : "NONE",
        R.getRec && R.lsiId >= 0 ? "ok" : "missing");
    return R.ok;
}
