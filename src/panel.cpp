// "PhiMe 小助手": the entry in the game's settings list + the mod's own settings panel.
//
// Layout (1.5.52): one wide card sized to the screen (any aspect ratio, phones included: their canvas is 1.3x):
// the categories in a sidebar on the left (完成 at its foot), the chosen category's page on the right, scrolling.
// A page is a title plus sections. A section is a framed block on a pale tint of its own colour: a header strip
// (coloured dot, title, a short hint, the fold arrow) and its rows (switches, steppers, segmented choices, buttons)
// with hairlines between them. Tapping a header folds the section (remembered in PhiMeMod.uiFold); the options under
// a switch show only while it is on (the page is built again, keeping its scroll position).
// Style after the Claude desktop app: ivory card, hairlines, Claude orange accents, Clawd on the card's top edge.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

typedef void (*VoidFn)(Obj*, const MethodInfo*);
static VoidFn orig_Setting_Start, orig_Setting_Update;

static struct {
    int settingItemsManager;
    Il2CppClass *MLTS, *UnityAction;
    const MethodInfo *addButton, *refreshItems, *mltsCtor, *mltsSet;
    bool listenersIsArray;
} P;

// private builds (custom.cpp) replace these: the 自制谱 row, the fair-play paragraph of 关于
__attribute__((weak)) bool customPanelRow(const char**, const char**, const char**) { return false; }
__attribute__((weak)) void customPanelClick() {}
__attribute__((weak)) const char* customFairText() { return nullptr; }

// ---- palette (Claude desktop light theme) ----
static const int C_CLAY = 0xD97757,  // accent
    C_IVORY = 0xFAF9F5,               // card
    C_SIDE = 0xF2F0E8,                // sidebar
    C_LINE = 0xE8E6DC,                // borders / dividers
    C_TEXT = 0x141413,                // primary text
    C_MUTED = 0x87867F,               // secondary text
    C_BODY = 0x3D3D3A,                // paragraphs
    C_TRACK_OFF = 0xDCD9CF,           // a switch that is off
    C_SEG_BG = 0xECE9E0;              // segmented control groove
// sections: one calm card style (white on the ivory card, hairline frame, ink title); a hue is only the small dot
// before the title (1.5.56: tinted blocks in six colours looked busy)
struct Hue {
    int bg, line, deep;
};
enum { H_CLAY, H_BLUE, H_SAGE, H_VIOLET, H_GOLD, H_TEAL, H_ROSE, H_STONE };
static const int C_SEC_BG = 0xFFFFFF, C_SEC_LINE = 0xE9E6DD;
static const Hue kHue[] = {
    {C_SEC_BG, C_SEC_LINE, 0xC96F50},  // clay
    {C_SEC_BG, C_SEC_LINE, 0x6A88A8},  // blue
    {C_SEC_BG, C_SEC_LINE, 0x7C9673},  // sage
    {C_SEC_BG, C_SEC_LINE, 0x8C7DAA},  // violet
    {C_SEC_BG, C_SEC_LINE, 0xB4924C},  // gold
    {C_SEC_BG, C_SEC_LINE, 0x5E918B},  // teal
    {C_SEC_BG, C_SEC_LINE, 0xB27586},  // rose
    {C_SEC_BG, C_SEC_LINE, 0x96948B},  // stone
};

// ---- layout (canvas units: 1080 tall on tablets, 1080 / 1.3 on phones) ----
static const float kMaxCardW = 1400;  // the card never gets wider (21:9 phones)
static const float kSideW = 290;      // the category sidebar
static const float kSecMaxW = 980;    // sections
static const float kRowPad = 26;      // inside a section, left and right
static const float kIndent = 34;      // an option under a switch
static float g_cardW = 1200, g_cardH = 900, g_secW = 900, g_secX = 40, g_viewH = 800;
static Vec2 clawdPos() { return Vec2{g_cardW / 2 - 120, g_cardH / 2 + 2 + 34}; }  // feet on the top border

// ---- categories ----
enum { CAT_PLAY, CAT_HUD, CAT_SKIN, CAT_GENERAL, CAT_ABOUT, CAT_DEV, CAT_N };
static int g_cat = 0;  // the page shown (kept while the game runs)
static int catCount() { return g_cfg.devMode ? CAT_N : CAT_DEV; }
static const char* catName(int c) {
    switch (c) {
    case CAT_PLAY: return T("游玩", "Play");
    case CAT_HUD: return T("界面", "HUD");
    case CAT_SKIN: return T("皮肤与音效", "Skins & sound");
    case CAT_GENERAL: return T("通用", "General");
    case CAT_DEV: return T("开发者", "Developer");
    default: return T("关于", "About");
    }
}
static const char* catDesc(int c) {
    switch (c) {
    case CAT_PLAY: return T("辅助模式、成绩工具，以及暂停后的继续", "Assist modes, score tools and resuming");
    case CAT_HUD: return T("打歌时屏幕上显示什么", "What the screen shows while you play");
    case CAT_SKIN: return T("音符、打击特效和打击音", "Notes, hit effects and hit sounds");
    case CAT_GENERAL: return T("语言、账号和帮助", "Language, account and help");
    case CAT_DEV: return T("帧率监控、PhiOpt 开关与录制工具", "FPS monitor, PhiOpt switches and recording tools");
    default: return T("协议、版权和致谢", "License, copyright and credits");
    }
}

// ---- sections that fold (bit i of PhiMeMod.uiFold) ----
enum {
    SEC_MODES, SEC_RECORDS, SEC_RESUME, SEC_TIPS, SEC_ACC, SEC_JUDGE, SEC_COVER, SEC_PREVIEW, SEC_LIBRARY, SEC_SOUND,
    SEC_EXPERIMENT, SEC_GENERAL, SEC_ACCOUNT, SEC_LOGIN_HELP, SEC_HELP, SEC_LICENSE, SEC_COPYRIGHT, SEC_FAIR, SEC_THANKS,
    SEC_LANG, SEC_EGG, SEC_DEV_FPS, SEC_DEV_PHIOPT, SEC_DEV_REC, SEC_CLOUDVER  // (new sections go last: the fold bits of the old ones stay)
};
static const int kFoldDefault = 1 << SEC_TIPS | 1 << SEC_LOGIN_HELP | 1 << SEC_THANKS;  // folded at first
static int g_fold = -1;
static bool folded(int s) {
    if (g_fold < 0) g_fold = prefGetInt("PhiMeMod.uiFold", kFoldDefault);
    return (g_fold >> s) & 1;
}

// ---- objects of the open panel ----
static Handle g_root, g_card, g_dim, g_clawd, g_view, g_content, g_pageGroup, g_sideSel;
static Handle g_catLabel[CAT_N];
static Vec2 g_catPos[CAT_N];
static float g_openT = -1;  // opening animation progress, -1 = idle
static float g_pageT = -1;  // a new category's page fading in
static float g_clawdT = 0;
static void buildPage(bool keepScroll);
static float scrolledY();
static void buildCard(bool inPlace);
static void openPanel(void*);
static void stageClear();
static void stageTick(float dt);

static float easeOutCubic(float t) {
    float u = 1 - t;
    return 1 - u * u * u;
}

// an Image placed by its top-left corner (x right, y DOWN from the parent's top-left)
static Obj* box(Obj* parent, const char* name, SpriteKind k, Color c, float x, float y, float w, float h, float r = 0,
                bool ray = false) {
    Obj* img = image(parent, name, k, c, Vec2{0, 1}, Vec2{0, 0}, Vec2{w, h}, r, ray);
    place(rt(img), Vec2{0, 1}, Vec2{0, 1}, Vec2{x, -y}, Vec2{w, h});
    return img;
}
static Obj* label(Obj* parent, const char* s, int size, Color c, int align, bool bold, float x, float y, float w,
                  float h) {
    return text(parent, s, size, c, align, bold, Vec2{0, 1}, Vec2{0, 1}, Vec2{x, -y}, Vec2{w, h});
}
// a wrapped text block with its top-left at x, y; returns its height
static float wrapped(Obj* parent, const char* s, int size, Color c, bool bold, float x, float y, float w) {
    float h = textHeight(s, size, bold, w);
    Obj* t = label(parent, s, size, c, UpperLeft, bold, x, y, w, h + 6);
    setTextWrap(t, true);
    return h;
}

// ======================= controls =======================
// ---- switches ----
struct ToggleRow {
    bool* value;
    Handle track, knob;
    float knobX;
    bool rebuild;  // options under it come and go with it
};
static const int kMaxRows = 24;
static ToggleRow g_rows[kMaxRows];
static int g_rowCount = 0;
static float knobTarget(const ToggleRow& r) { return *r.value ? 18.f : -18.f; }
static Color mix(int a, int b, float t) {
    Color x = rgb(a), y = rgb(b);
    return Color{x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, 1};
}

// the track's colour follows the knob: grey to Claude orange as it slides over
static void paintRow(ToggleRow& r, bool snap) {
    Obj* track = (Obj*)r.track.get();
    Obj* knob = (Obj*)r.knob.get();
    if (!alive(track) || !alive(knob)) return;
    if (snap) r.knobX = knobTarget(r);
    float p = (r.knobX + 18) / 36;
    setColor(track, mix(C_TRACK_OFF, C_CLAY, p < 0 ? 0 : p > 1 ? 1 : p));
    setPos(rt(knob), Vec2{r.knobX, 0});
}

// ---- opening / closing: a section's body, or the options under a switch, grows or shrinks into place ----
// Every such box is registered while the page is built (key: 1000 + section, or the switch's bool*). Opening: the page
// is built with it open, then it starts at height 0 and grows (clipped) while everything under it slides down.
// Closing: it shrinks first, then the page is built without it (the same layout: no jump).
// Since 1.6.4 a section's body is built even while folded (inactive, 0 high): a fold opens / closes it in place, the
// page is never built again for it (the rebuilt page swapped in under the old one flashed white on the iPhone).
// natH = its open height; rule / hintOpen / hintFold = the header parts that differ between the two states.
struct FoldBox {
    intptr_t key;
    Handle box, chev, rule, hintOpen, hintFold, group, mask;
    float natH;
    bool inPlace;
};
static FoldBox g_boxes[24];
static int g_boxN = 0;
static FoldBox* boxRegister(intptr_t key, Obj* box, Obj* chev) {
    if (g_boxN >= 24) return nullptr;
    FoldBox& b = g_boxes[g_boxN++];
    b.key = key;
    b.box.set(box);
    b.chev.set(chev);
    b.rule.clear(), b.hintOpen.clear(), b.hintFold.clear(), b.group.clear(), b.mask.clear();
    b.natH = 0;
    b.inPlace = false;
    return &b;
}
static FoldBox* boxFind(intptr_t key) {
    for (int i = 0; i < g_boxN; i++)
        if (g_boxes[i].key == key && alive((Obj*)g_boxes[i].box.get())) return &g_boxes[i];
    return nullptr;
}
static const int kMoveMax = 160;
static struct {
    bool on, closing;
    float t, H, boxW, contentH, contentW;
    float base;     // the box's height when the layout below was read (H, or 0 for a folded body opening in place)
    int fb;         // the in-place fold's g_boxes index, -1 = none (old way: the page is built again)
    int guard;      // ticks the opening body stays transparent (rows just activated: clipped from the next frame)
    Handle box, mask, chev;
    Handle mv[kMoveMax];  // what lies under it (at every level up to the page): slides
    Vec2 mvPos[kMoveMax];
    int mvN;
    Handle gr[4];  // the boxes around it (options -> section body -> section): grow
    Vec2 grSize[4];
    int grN;
} A;
static void animClear() {
    A.on = false;
    A.fb = -1;
    A.guard = 0;
    A.box.clear(), A.mask.clear(), A.chev.clear();
    for (int i = 0; i < A.mvN; i++) A.mv[i].clear();
    for (int i = 0; i < A.grN; i++) A.gr[i].clear();
    A.mvN = A.grN = 0;
}
static void animApply(float v) {  // v = the box's visible height
    float d = v - A.base;
    Obj* b = (Obj*)A.box.get();
    // (never 0 high: a RectMask2D with an empty rect stops clipping, and the rows flashed for a frame)
    if (alive(b)) setSize(b, Vec2{A.boxW, v < 1 ? 1 : v});
    for (int i = 0; i < A.mvN; i++) {
        Obj* o = (Obj*)A.mv[i].get();
        if (alive(o)) setPos(o, Vec2{A.mvPos[i].x, A.mvPos[i].y - d});
    }
    for (int i = 0; i < A.grN; i++) {
        Obj* o = (Obj*)A.gr[i].get();
        if (alive(o)) setSize(o, Vec2{A.grSize[i].x, A.grSize[i].y + d});
    }
    Obj* c = (Obj*)g_content.get();
    if (alive(c)) setSize(c, Vec2{A.contentW, A.contentH + d});
    Obj* ch = (Obj*)A.chev.get();
    if (alive(ch)) setEuler(ch, Vec3{0, 0, 90 * (1 - (A.H > 0 ? v / A.H : 1))});
}
// A fold near the page's end leaves the page scrolled too far: the header stays put during the fold, then the page
// glides back to its end.
static struct {
    bool on;
    float t, from, to;
} g_settle;
static void settleStop() {
    if (!g_settle.on) return;
    g_settle.on = false;
    Obj* c = (Obj*)g_content.get();
    if (alive(c)) {
        setPos(c, Vec2{0, g_settle.to});
        scrollAreaHold(c, false);
    }
}
static void settleTick(float dt) {
    g_settle.t += dt / 0.2f;
    if (g_settle.t >= 1) {
        settleStop();
        return;
    }
    Obj* c = (Obj*)g_content.get();
    if (alive(c)) setPos(c, Vec2{0, g_settle.to + (g_settle.from - g_settle.to) * (1 - easeOutCubic(g_settle.t))});
}
// A page built again is not clipped by its viewport in its first frame (it showed above the card as a white block):
// it stays invisible for that frame while the old page, with the same layout, is still drawn.
static Handle g_swapOld, g_swapGroup;
static int g_swapWait = 0;
static void swapFinish() {
    Obj* old = (Obj*)g_swapOld.get();
    if (alive(old)) destroy(gameObject(old));
    g_swapOld.clear();
    Obj* grp = (Obj*)g_swapGroup.get();
    if (alive(grp)) destroy(grp);
    g_swapGroup.clear();
    g_swapWait = 0;
}
static void animFinish() {
    settleStop();
    if (!A.on) return;
    bool closing = A.closing;
    if (A.fb >= 0) {  // in place: the end state is the layout (nothing is built again)
        FoldBox& b = g_boxes[A.fb];
        Obj* grp = (Obj*)b.group.get();
        if (alive(grp)) setGroupAlpha(grp, 1);
        animApply(closing ? 0 : A.H);
        Obj* m = (Obj*)A.mask.get();
        if (alive(m)) setEnabled(m, false);  // (the clip is only for the motion)
        float newH = A.contentH + ((closing ? 0 : A.H) - A.base);
        animClear();
        Obj* box = (Obj*)b.box.get();
        if (closing && alive(box)) {
            setActive(gameObject(box), false);
            setSize(box, Vec2{A.boxW, 0});
            Obj* o;
            if (alive(o = (Obj*)b.rule.get())) setActive(gameObject(o), false);
            if (alive(o = (Obj*)b.hintOpen.get())) setActive(gameObject(o), false);
            if (alive(o = (Obj*)b.hintFold.get())) setActive(gameObject(o), true);
        }
        Obj* c = (Obj*)g_content.get();
        float y = scrolledY(), to = newH - g_viewH;
        if (to < 0) to = 0;
        if (y > to + 0.5f && alive(c)) {  // folded near the page's end: glide back to it
            g_settle.on = true, g_settle.t = 0, g_settle.from = y, g_settle.to = to;
        } else {
            scrollAreaHold(c, false);
        }
        return;
    }
    if (!closing) {
        animApply(A.H);
        Obj* m = (Obj*)A.mask.get();
        if (alive(m)) destroy(m);  // (the clip was only for the motion)
        scrollAreaHold((Obj*)g_content.get(), false);
    }
    animClear();
    if (closing) {  // the closed layout for good
        float y = scrolledY();
        buildPage(true);
        float to = scrolledY();
        Obj* c = (Obj*)g_content.get();
        if (y > to + 0.5f && alive(c)) {
            setPos(c, Vec2{0, y});
            scrollAreaHold(c, true);
            g_settle.on = true, g_settle.t = 0, g_settle.from = y, g_settle.to = to;
        }
    }
}
// fb >= 0: g_boxes[fb] opens / closes in place (its body is there, folded = inactive and 0 high)
static void animStart(Obj* box, Obj* chev, bool closing, int fb = -1) {
    animClear();
    RectInfo bi;
    Obj* page = parentOf((Obj*)g_content.get()) ? childAt((Obj*)g_content.get(), 0) : nullptr;
    FoldBox* f = fb >= 0 ? &g_boxes[fb] : nullptr;
    if (!alive(box) || !rectInfo(box, &bi) || (f ? f->natH < 1 : bi.size.y < 1) || !page) {
        if (closing) buildPage(true);
        else if (f) buildPage(true);  // (cannot happen: then the page as it is built now)
        return;
    }
    A.H = f ? f->natH : bi.size.y;
    A.base = f && !closing ? 0 : A.H;
    A.boxW = bi.size.x;
    RectInfo ci;
    if (rectInfo((Obj*)g_content.get(), &ci)) A.contentH = ci.size.y, A.contentW = ci.size.x;
    A.box.set(box);
    A.chev.set(chev);
    if (f) {
        Obj* m = (Obj*)f->mask.get();
        if (!alive(m)) m = clipChildren(box), f->mask.set(m);
        if (alive(m)) setEnabled(m, true);
        A.mask.set(m);
        if (!closing) {  // the body comes back: rule + its own hint on, transparent until its clip applies
            Obj* o;
            if (alive(o = (Obj*)f->rule.get())) setActive(gameObject(o), true);
            if (alive(o = (Obj*)f->hintFold.get())) setActive(gameObject(o), false);
            if (alive(o = (Obj*)f->hintOpen.get())) setActive(gameObject(o), true);
            Obj* grp = (Obj*)f->group.get();
            if (!alive(grp)) grp = addCanvasGroup(gameObject(box)), f->group.set(grp);
            if (alive(grp)) setGroupAlpha(grp, 0), A.guard = 2;
            setSize(box, Vec2{A.boxW, 1});
            setActive(gameObject(box), true);
        }
    } else {
        A.mask.set(clipChildren(box));
    }
    // walk up from the box to the page: what lies below it at each level moves, the boxes around it grow
    Obj* node = box;
    for (int depth = 0; depth < 6 && alive(node); depth++) {
        Obj* parent = parentOf(node);
        RectInfo ni;
        if (!alive(parent) || !rectInfo(node, &ni)) break;
        float bottom = -ni.pos.y + ni.size.y;
        int n = childCount(parent);
        for (int i = 0; i < n && A.mvN < kMoveMax; i++) {
            Obj* c = childAt(parent, i);
            RectInfo r;
            if (c == node || !rectInfo(c, &r)) continue;
            if (r.anchorMin.x != r.anchorMax.x || r.anchorMin.y != r.anchorMax.y) continue;  // stretched: the tint, frame
            if (-r.pos.y < bottom - 3) continue;                                             // above it or beside it
            if (-r.pos.y < -ni.pos.y + 0.5f) continue;  // (a 0-high body: the header rule just above its top stays)
            A.mv[A.mvN].set(c);
            A.mvPos[A.mvN++] = r.pos;
        }
        if (parent == page || A.grN >= 4) break;
        RectInfo pi;
        if (!rectInfo(parent, &pi)) break;
        A.gr[A.grN].set(parent);
        A.grSize[A.grN++] = pi.size;
        node = parent;
    }
    A.closing = closing;
    A.fb = fb;
    A.t = 0;
    A.on = true;
    scrollAreaHold((Obj*)g_content.get(), true);
    animApply(closing ? A.H : 0);
}
static void animStep(float dt) {
    if (g_swapOld.get() && g_swapWait-- <= 0) swapFinish();
    if (g_settle.on) settleTick(dt);
    if (!A.on) return;
    if (!alive((Obj*)A.box.get())) {
        animClear();
        return;
    }
    if (A.guard > 0) {  // (the motion waits for it: a slow frame must not show an open, empty box)
        if (--A.guard > 0) return;
        Obj* grp = A.fb >= 0 ? (Obj*)g_boxes[A.fb].group.get() : nullptr;
        if (alive(grp)) setGroupAlpha(grp, 1);
    }
    A.t += dt / 0.26f;
    float t = A.t >= 1 ? 1 : A.t;
    float e = t < 0.5f ? 4 * t * t * t : 1 - (2 - 2 * t) * (2 - 2 * t) * (2 - 2 * t) / 2;  // ease in-out
    animApply(A.H * (A.closing ? 1 - e : e));
    if (A.t >= 1) animFinish();
}
// Sizes changed inside willRenderCanvases (our frame callback, maybe after the UI's own rebuild) need the meshes
// rebuilt in this frame too, else drawn one frame stale. Kept for the Setting.Update tick as well: 1.7.3P (forcing in
// both) is the build the iPhone showed right, and which of the two drove that panel is not known.
static void animTick(float dt, bool inRender) {
    (void)inRender;
    bool moving = A.on || g_settle.on || g_swapOld.get();
    animStep(dt);
    if (moving || A.on || g_settle.on || g_swapOld.get()) canvasForceUpdate();
}

// a switch built again by the page it opened keeps sliding from where its old knob was
static bool* g_carryValue = nullptr;
static float g_carryKnob = 0;

static void onRowClick(void* user) {
    animFinish();  // (one motion at a time)
    ToggleRow* r = (ToggleRow*)user;
    if ((r->value == &g_cfg.autoplay || r->value == &g_cfg.practice) && !*r->value && !sandboxReady()) {
        const char* name = r->value == &g_cfg.autoplay ? T("自动游玩", "Autoplay") : T("练习模式", "Practice mode");
        LOG("panel: refused enabling %s: save sandbox unavailable (%s)",
            r->value == &g_cfg.autoplay ? "autoplay" : "practice", sandboxMissingHooks());
        sandboxRefuseDialog(name);
        return;
    }
    *r->value = !*r->value;
    // a skin has no Critical Perfect: turning it on leaves the skin
    if (r->value == &g_cfg.critical && g_cfg.critical && g_cfg.skin) g_cfg.skin = false;
    configSave();
    if (r->value == &g_cfg.gameLang || r->value == &g_cfg.gameSerif) gameLangApply();
    LOG("config: autoplay=%d practice=%d resumePreview=%d acc=%d/%d swap=%d judge=%d critical=%d fastLoad=%d bar=%d "
        "el=%d/%d hide=%d mask=%d sound=%d sketch=%d",
        g_cfg.autoplay, g_cfg.practice, g_cfg.resumePreview, g_cfg.accShow, g_cfg.accMode, g_cfg.accSwap,
        g_cfg.judgeShow, g_cfg.critical, g_cfg.fastLoad, g_cfg.offsetBar, g_cfg.earlyLate, g_cfg.earlyLatePerfect,
        g_cfg.hideScore, g_cfg.maskOn, g_cfg.correctSound, g_cfg.sketchNoise);
    if (!r->rebuild) {
        paintRow(*r, false);  // the knob slides (panelTick)
        return;
    }
    if (*r->value) {  // its options open: the page with them, they grow in, the knob slides on
        g_carryValue = r->value;
        g_carryKnob = r->knobX;
        bool* key = r->value;
        buildPage(true);
        g_carryValue = nullptr;  // (used by its row, if the page still has it)
        FoldBox* b = boxFind((intptr_t)key);
        if (b) animStart((Obj*)b->box.get(), nullptr, false);
    } else {  // they shrink away while the knob slides off; then the page without them
        FoldBox* b = boxFind((intptr_t)r->value);
        if (b) animStart((Obj*)b->box.get(), nullptr, true);
        else buildPage(true);
    }
}

// ---- segmented control ----
struct Seg {
    int* value;
    int n;
    void (*changed)();
    Handle label[6];
    Handle thumb;  // the white capsule under the chosen option: it glides to a new choice
    Vec2 at[6];
};
struct SegOpt {
    Seg* seg;
    int i;
};
static Seg g_segs[4];  // 0 = accuracy mode, 1 = language, 2 = devBgAlpha, 3 = devStutterMs
static SegOpt g_segOpts[4][6];

static int g_segCarry = -1, g_segCarryFrom = 0;  // a control built again by its own change: glides from the old option

static void paintSeg(Seg& s, bool snap = false) {
    for (int i = 0; i < s.n; i++) {
        Obj* l = (Obj*)s.label[i].get();
        if (alive(l)) uiTint(l, rgb(*s.value == i ? C_TEXT : C_MUTED), snap);
    }
    Obj* th = (Obj*)s.thumb.get();
    if (alive(th) && *s.value >= 0 && *s.value < s.n) uiGlide(rt(th), s.at[*s.value]);
}
static void onSeg(void* user) {
    SegOpt* o = (SegOpt*)user;
    if (*o->seg->value == o->i) return;
    int from = *o->seg->value;
    *o->seg->value = o->i;
    paintSeg(*o->seg);
    if (o->seg->changed) {
        g_segCarry = (int)(o->seg - g_segs);
        g_segCarryFrom = from;
        o->seg->changed();
        g_segCarry = -1;
    }
}
static void clearSeg(Seg& s) {
    for (Handle& h : s.label) h.clear();
    s.thumb.clear();
}
// n options of w x h, the control's right edge at the parent's right edge
static void segmented(int slot, Obj* parent, float w, float h, const char* const* labels, int n, int* value,
                      void (*changed)()) {
    Seg& s = g_segs[slot];
    clearSeg(s);
    s.value = value;
    s.n = n;
    s.changed = changed;
    float total = n * w + 8;
    Obj* bg = image(parent, "seg", SPR_ROUND, rgb(C_SEG_BG), Vec2{1, 0.5f}, Vec2{-total / 2, 0}, Vec2{total, h + 8}, 14);
    for (int i = 0; i < n; i++) s.at[i] = Vec2{-total / 2 + 4 + w * (i + 0.5f), 0};
    int v0 = *value >= 0 && *value < n ? *value : 0;
    bool carry = g_segCarry == slot && g_segCarryFrom >= 0 && g_segCarryFrom < n;
    Obj* th = image(rt(bg), "thumb", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, s.at[v0], Vec2{w, h}, 11);
    shadow(th, Color{0, 0, 0, 0.06f}, Vec2{0, -1});
    s.thumb.set(th);
    if (carry) uiGlide(rt(th), s.at[g_segCarryFrom]);  // (the first glide call puts it there: then paintSeg glides on)
    for (int i = 0; i < n; i++) {
        Obj* pill = image(rt(bg), "opt", SPR_ROUND, rgb(0xFFFFFF, 0), Vec2{0.5f, 0.5f}, s.at[i], Vec2{w, h}, 11, true);
        s.label[i].set(text(rt(pill), labels[i], 21, rgb(C_MUTED), MiddleCenter, false, Vec2{0.5f, 0.5f},
                            Vec2{0.5f, 0.5f}, Vec2{0, 1}, Vec2{w - 8, h}));
        g_segOpts[slot][i] = SegOpt{&s, i};
        onClick(gameObject(pill), pill, onSeg, &g_segOpts[slot][i]);
    }
    paintSeg(s, true);
}

// ---- steppers:  [ − ]  value  [ + ] ----
struct Stepper {
    int* value;
    int lo, hi, step;
    void (*fmt)(char*, int, int);
    const char* what;  // for the log
    Handle text;
};
static Stepper g_steps[8];
static int g_stepN = 0;
static const float kStepperW = 56 + 96 + 56;

static void fmtTenths(char* b, int cap, int v) { snprintf(b, cap, T("%d.%d 秒", "%d.%d s"), v / 10, v % 10); }
static void fmtPct(char* b, int cap, int v) { snprintf(b, cap, "%d%%", v); }
static void fmtCloudSv(char* b, int cap, int v) {
    if (v <= 0) snprintf(b, cap, "%s", T("原值", "Orig"));
    else snprintf(b, cap, "%d", v);
}

static Handle g_gvValText;
static void paintGvVal() {
    Obj* t = (Obj*)g_gvValText.get();
    if (!alive(t)) return;
    char b[24];
    snprintf(b, sizeof b, "%d", g_cfg.cloudUploadGv);
    setText(t, b);
}
static void onGvDelta(void* user) {
    int delta = (int)(intptr_t)user;
    int v = g_cfg.cloudUploadGv + delta;
    g_cfg.cloudUploadGv = v < 1 ? 1 : v > 999999 ? 999999 : v;
    configSave();
    paintGvVal();
    LOG("config: cloudUploadGv %d", g_cfg.cloudUploadGv);
}
static void gvBtn(Obj* parent, float right, float w, const char* lbl, int delta) {
    Obj* b = image(parent, "gv", SPR_ROUND, rgb(C_LINE), Vec2{1, 0.5f}, Vec2{-right - w / 2, 0}, Vec2{w, 44}, 12, true);
    Obj* f = image(rt(b), "fill", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{w - 4, 40}, 10);
    text(rt(f), lbl, 19, rgb(C_TEXT), MiddleCenter, false, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 1}, Vec2{w - 4, 40});
    onClick(gameObject(b), b, onGvDelta, (void*)(intptr_t)delta);
}

static void paintStep(Stepper& s) {
    Obj* t = (Obj*)s.text.get();
    if (!alive(t)) return;
    char b[32];
    s.fmt(b, sizeof b, *s.value);
    setText(t, b);
}
static void onStep(void* user) {
    int u = (int)(intptr_t)user;
    Stepper& s = g_steps[u >> 1];
    int v = *s.value + ((u & 1) ? s.step : -s.step);
    *s.value = v < s.lo ? s.lo : v > s.hi ? s.hi : v;
    configSave();
    paintStep(s);
    LOG("config: %s %d", s.what, *s.value);
}
static void stepButton(Obj* parent, float right, const char* glyph, int user) {
    Obj* b = image(parent, "step", SPR_ROUND, rgb(C_LINE), Vec2{1, 0.5f}, Vec2{-right - 28, 0}, Vec2{56, 46}, 13, true);
    Obj* f = image(rt(b), "fill", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{52, 42}, 11);
    text(rt(f), glyph, 27, rgb(C_TEXT), MiddleCenter, false, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 1},
         Vec2{52, 42});
    onClick(gameObject(b), b, onStep, (void*)(intptr_t)user);
}
static void stepper(Obj* r, int* value, int lo, int hi, int step, void (*fmt)(char*, int, int), const char* what) {
    if (g_stepN >= 8) return;
    int i = g_stepN++;
    Stepper& s = g_steps[i];
    s.value = value, s.lo = lo, s.hi = hi, s.step = step, s.fmt = fmt, s.what = what;
    stepButton(r, 0, "+", i * 2 + 1);
    s.text.set(text(r, "", 22, rgb(C_CLAY), MiddleCenter, true, Vec2{1, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{-56 - 48, 0},
                    Vec2{96, 40}));
    paintStep(s);
    stepButton(r, 56 + 96, "−", i * 2);
}

// ---- buttons: 0 outlined, 1 Claude orange, 2 a quiet "current" chip (no action) ----
static float pillW(const char* s) {
    float w = textWidth(s, 21, true) + 44;
    return w < 96 ? 96 : w;
}
static Obj* pill(Obj* parent, float right, const char* s, int kind, NativeCallback cb, void* user) {
    float w = pillW(s), h = 46;
    Obj* b = image(parent, "btn", SPR_ROUND, rgb(kind == 1 ? C_CLAY : C_LINE), Vec2{1, 0.5f}, Vec2{-right - w / 2, 0},
                   Vec2{w, h}, 13, kind != 2);
    if (kind != 1)
        image(rt(b), "fill", SPR_ROUND, rgb(kind == 2 ? 0xF4E4DC : 0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0},
              Vec2{w - 4, h - 4}, 11);
    text(rt(b), s, 21, rgb(kind == 1 ? 0xFFFFFF : kind == 2 ? C_CLAY : C_TEXT), MiddleCenter, kind != 0,
         Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 1}, Vec2{w, h});
    if (kind != 2 && cb) onClick(gameObject(b), b, cb, user);
    return b;
}
static void onSaveButton(void* user) { saveAction((int)(intptr_t)user); }

// ======================= page building =======================
static Obj* g_page = nullptr;  // the scroll content being filled
static float g_y = 0;          // its next free y (down from the top)
// the section being filled
static Obj* g_sec = nullptr;
static float g_sy = 0;  // next free y inside it
static int g_secHue = 0, g_secRows = 0;
static bool g_secOpen = false;  // its rows are being built (open, or folded in place)
static bool g_secShut = false;  // folded in place: built, then hidden at secEnd
static FoldBox* g_secBox = nullptr;

// rows go into g_cur (a section's body, or the options under a switch); g_curTop = its top in section coordinates
static Obj* g_cur = nullptr;
static float g_curTop = 0;
static Obj* g_subParent = nullptr;  // the body, while the options of a switch are being filled
static float g_subParentTop = 0;
static float ly() { return g_sy - g_curTop; }  // the next free y inside g_cur

static void onFold(void* u) {
    animFinish();  // (one motion at a time)
    int id = (int)(intptr_t)u;
    bool opening = folded(id);
    g_fold ^= 1 << id;
    prefSetInt("PhiMeMod.uiFold", g_fold);
    prefSave();
    FoldBox* fb = boxFind(1000 + id);
    if (fb && fb->inPlace) {  // its body is on the page already: it opens / closes where it is
        animStart((Obj*)fb->box.get(), (Obj*)fb->chev.get(), !opening, (int)(fb - g_boxes));
        return;
    }
    if (opening) {  // the page with it open, then its body grows in and the arrow turns down
        buildPage(true);
        FoldBox* b = boxFind(1000 + id);
        if (b) animStart((Obj*)b->box.get(), (Obj*)b->chev.get(), false);
    } else {  // its body shrinks away and the arrow turns right; then the page with it folded
        FoldBox* b = boxFind(1000 + id);
        if (b) animStart((Obj*)b->box.get(), (Obj*)b->chev.get(), true);
        else buildPage(true);
    }
}

static void pageTitle(const char* title, const char* sub) {
    label(g_page, title, 34, rgb(C_TEXT), MiddleLeft, true, g_secX + 4, g_y + 32, g_secW - 8, 48);
    label(g_page, sub, 19, rgb(C_MUTED), MiddleLeft, false, g_secX + 4, g_y + 76, g_secW - 8, 30);
    g_y += 116;
}

// A section: header strip (the fold button), then its rows; false = folded (add no rows). Always end with secEnd().
static Obj* g_secTitle = nullptr;  // the last section's title text (the egg's garbled one flickers)
static bool secBegin(int id, int hue, const char* title, const char* hint = nullptr, bool foldable = true) {
    const Hue& H = kHue[hue];
    g_secHue = hue;
    g_secRows = 0;
    // the preview stays the old way (folded = nothing decoded, the page is built again when it opens)
    bool inPlace = foldable && id != SEC_PREVIEW;
    bool shut = foldable && folded(id);
    g_secOpen = !shut || inPlace;  // (= its rows are built)
    g_secShut = shut && inPlace;
    g_secBox = nullptr;
    g_sec = newUI("section", g_page);
    place(g_sec, Vec2{0, 1}, Vec2{0, 1}, Vec2{g_secX, -g_y}, Vec2{g_secW, 64});
    const float hh = 64;
    Obj* head = box(g_sec, "head", SPR_SOLID, Color{1, 1, 1, 0}, 0, 0, g_secW, hh, 0, foldable);
    image(rt(head), "dot", SPR_CIRCLE, rgb(H.deep), Vec2{0, 0.5f}, Vec2{kRowPad + 5, 0}, Vec2{10, 10});
    g_secTitle = text(rt(head), title, 23, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 0.5f}, Vec2{0, 0.5f},
                      Vec2{kRowPad + 24, 0}, Vec2{g_secW * 0.55f, 36});
    float right = kRowPad;
    Obj* chev = nullptr;
    if (foldable) {
        // a chevron drawn from two bars (the fonts have no ▾ / ▸): pointing down when open, right when folded
        chev = newUI("chevron", rt(head));
        place(chev, Vec2{1, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{-kRowPad - 12, -1.f}, Vec2{20, 20});
        for (int s = -1; s <= 1; s += 2) {
            Obj* bar = image(chev, "stroke", SPR_ROUND, rgb(C_MUTED), Vec2{0.5f, 0.5f}, Vec2{s * 3.9f, 0}, Vec2{12, 3}, 1.5f);
            setEuler(rt(bar), Vec3{0, 0, s * 45.f});
        }
        if (shut) setEuler(chev, Vec3{0, 0, 90});
        right += 34;
        onClick(gameObject(head), nullptr, onFold, (void*)(intptr_t)id);
    }
    Obj *hintOpen = nullptr, *hintFold = nullptr;
    auto hintText = [&](const char* s) -> Obj* {
        return text(rt(head), s, 17, rgb(C_MUTED), MiddleRight, false, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-right, 0},
                    Vec2{g_secW * 0.4f, 30});
    };
    if (hint && hint[0] && (!shut || inPlace)) hintOpen = hintText(hint);
    if (shut || inPlace) hintFold = hintText(T("已折叠，点一下展开", "Folded: tap to show"));
    if (hintOpen && shut) setActive(gameObject(hintOpen), false);
    if (hintFold && !shut) setActive(gameObject(hintFold), false);
    g_sy = hh;
    g_cur = nullptr;
    g_subParent = nullptr;
    if (g_secOpen) {
        Obj* rule = box(g_sec, "rule", SPR_SOLID, rgb(H.line), 2, hh - 1, g_secW - 4, 2);  // inside the frame (it stuck out)
        if (shut && rule) setActive(gameObject(rule), false);
        // the rows' box (it opens and closes as one)
        g_cur = newUI("body", g_sec);
        place(g_cur, Vec2{0, 1}, Vec2{0, 1}, Vec2{0, -hh}, Vec2{g_secW, 0});
        g_curTop = hh;
        if (foldable) {
            FoldBox* b = boxRegister(1000 + id, g_cur, chev);
            if (b && inPlace) {
                b->inPlace = true;
                b->rule.set(rule), b->hintOpen.set(hintOpen), b->hintFold.set(hintFold);
                g_secBox = b;
            }
        }
    }
    return g_secOpen;
}
static void secEnd() {
    if (!g_sec) return;
    const Hue& H = kHue[g_secHue];
    float h = g_sy + (g_secOpen ? 8 : 0);
    if (g_secOpen && g_cur) setSize(g_cur, Vec2{g_secW, h - g_curTop});  // (with the bottom margin)
    if (g_secBox) g_secBox->natH = h - g_curTop;
    if (g_secShut && g_cur) {  // folded: the body waits hidden, the section is its header
        setSize(g_cur, Vec2{g_secW, 0});
        setActive(gameObject(g_cur), false);
        h = g_curTop;
    }
    g_secShut = false;
    g_secBox = nullptr;
    g_cur = nullptr;
    setSize(g_sec, Vec2{g_secW, h});
    // the frame and the tint, behind everything of the section
    Obj* fill = image(g_sec, "tint", SPR_ROUND, rgb(H.bg), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{10, 10}, 16);
    stretch(rt(fill), 2);
    Obj* frame = image(g_sec, "frame", SPR_ROUND, rgb(H.line), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{10, 10}, 18);
    stretch(rt(frame), 0);
    setSiblingIndex(rt(fill), 0);
    setSiblingIndex(rt(frame), 0);
    g_y += h + 22;
    g_sec = nullptr;
}

static Obj *g_rowLabel = nullptr, *g_rowDesc = nullptr;  // the texts of the last row() (the egg rewrites them)
// A row of the open section: label (+ wrapped description) on the left, ctrlW kept free on the right for its
// control (anchored at the row's right edge, centred vertically). indent: an option of the switch above it.
static Obj* row(const char* lbl, const char* desc, float ctrlW, bool indent = false, float* outH = nullptr) {
    const Hue& H = kHue[g_secHue];
    float x = kRowPad + (indent ? kIndent : 0), w = g_secW - x - kRowPad;
    float tw = w - (ctrlW > 0 ? ctrlW + 24 : 0);
    const float lh = 34;
    float dh = desc && desc[0] ? textHeight(desc, 18, false, tw) : 0;
    float body = lh + (dh > 0 ? 2 + dh : 0);
    float h = body + 36;
    if (h < (indent ? 72 : 80)) h = indent ? 72 : 80;
    if (g_secRows > 0) box(g_cur, "hair", SPR_SOLID, rgb(H.line), x, ly() - 1, g_secW - x - kRowPad, 2);
    if (indent)  // a guide line on the left: this belongs to the switch above
        box(g_cur, "guide", SPR_ROUND, rgb(H.line), kRowPad + 12, ly() + 12, 4, h - 24, 2);
    Obj* r = newUI("row", g_cur);
    place(r, Vec2{0, 1}, Vec2{0, 1}, Vec2{x, -ly()}, Vec2{w, h});
    float ty = (h - body) / 2;
    g_rowLabel = label(r, lbl, indent ? 23 : 25, rgb(C_TEXT), MiddleLeft, false, 0, ty, tw, lh);
    g_rowDesc = nullptr;
    if (dh > 0) {
        Obj* d = label(r, desc, 18, rgb(C_MUTED), UpperLeft, false, 0, ty + lh + 2, tw, dh + 6);
        setTextWrap(d, true);
        g_rowDesc = d;
    }
    g_sy += h;
    g_secRows++;
    if (outH) *outH = h;
    return r;
}
// the whole row as one button (under the controls added after it)
static Obj* rowHit(Obj* r, NativeCallback cb, void* user) {
    Obj* hit = image(r, "hit", SPR_SOLID, Color{1, 1, 1, 0}, Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{10, 10}, 0, true);
    stretch(rt(hit), 0);
    setSiblingIndex(rt(hit), 0);
    onClick(gameObject(hit), nullptr, cb, user);
    return hit;
}

static void toggleRow(const char* lbl, const char* desc, bool* value, bool rebuild = false, bool indent = false) {
    if (!g_secOpen || g_rowCount >= kMaxRows) return;
    ToggleRow& tr = g_rows[g_rowCount++];
    tr.value = value;
    tr.rebuild = rebuild;
    Obj* r = row(lbl, desc, 84, indent);
    rowHit(r, onRowClick, &tr);
    Obj* track = image(r, "track", SPR_ROUND, rgb(C_TRACK_OFF), Vec2{1, 0.5f}, Vec2{-42, 0}, Vec2{84, 48}, 24);
    Obj* knob = image(rt(track), "knob", SPR_CIRCLE, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{40, 40});
    shadow(knob, Color{0, 0, 0, 0.12f}, Vec2{0, -1.5f});
    tr.track.set(track);
    tr.knob.set(knob);
    if (g_carryValue == value) {  // the page was built again because of this switch: its knob keeps sliding
        g_carryValue = nullptr;
        tr.knobX = g_carryKnob;
        paintRow(tr, false);
    } else {
        paintRow(tr, true);
    }
}
// The options under a switch (key: its value): only while it is on, in a box of their own so they can grow in and
// shrink away. Use as  if (subBegin(&g_cfg.x)) { rows; subEnd(); }
static bool subBegin(bool* key) {
    if (!g_secOpen || !g_cur || g_subParent || !*key) return false;
    Obj* sub = newUI("options", g_cur);
    place(sub, Vec2{0, 1}, Vec2{0, 1}, Vec2{0, -ly()}, Vec2{g_secW, 0});
    g_subParent = g_cur;
    g_subParentTop = g_curTop;
    g_cur = sub;
    g_curTop = g_sy;
    boxRegister((intptr_t)key, sub, nullptr);
    return true;
}
static void subEnd() {
    if (!g_subParent) return;
    setSize(g_cur, Vec2{g_secW, g_sy - g_curTop});
    g_cur = g_subParent;
    g_curTop = g_subParentTop;
    g_subParent = nullptr;
}
static Obj* buttonRow(const char* lbl, const char* desc, const char* btn, NativeCallback cb, void* user,
                      bool primary = true, bool indent = false) {
    if (!g_secOpen) return nullptr;
    Obj* r = row(lbl, desc, pillW(btn), indent);
    pill(r, 0, btn, primary ? 1 : 0, cb, user);
    return r;
}
static void actionRow(const char* lbl, const char* desc, const char* btn, int action, bool primary = true,
                      bool indent = false) {
    buttonRow(lbl, desc, btn, onSaveButton, (void*)(intptr_t)action, primary, indent);
}
static void stepRow(const char* lbl, const char* desc, int* v, int lo, int hi, int step, void (*fmt)(char*, int, int),
                    const char* what, bool indent = false) {
    if (!g_secOpen) return;
    Obj* r = row(lbl, desc, kStepperW, indent);
    stepper(r, v, lo, hi, step, fmt, what);
}
static void segRow(int slot, const char* lbl, const char* desc, const char* const* opts, int n, int* v,
                   void (*changed)(), float optW, bool indent = false) {
    if (!g_secOpen) return;
    Obj* r = row(lbl, desc, n * optW + 8, indent);
    segmented(slot, r, optW, 40, opts, n, v, changed);
}
static void infoRow(const char* lbl, const char* desc) {
    if (g_secOpen) row(lbl, desc, 0);
}
// a wrapped paragraph in the open section
static void paraRow(const char* s, int size, int color, bool bold = false, float gapAfter = 14) {
    if (!g_secOpen) return;
    float w = g_secW - 2 * kRowPad;
    if (g_secRows == 0) g_sy += 16;
    float h = wrapped(g_cur, s, size, rgb(color), bold, kRowPad, ly(), w);
    g_sy += h + gapAfter;
    g_secRows++;
}

// ======================= 游玩 =======================
static void onAccMode() {
    configSave();
    LOG("config: accuracy mode %d", g_cfg.accMode);
}
static void onCustom(void*) { customPanelClick(); }

static void onCalib(void*) { calibOpen(); }
static void latencyRow() {
    if (!g_secOpen) return;
    float bars[24], range, med;
    bool has = latencyHistogram(bars, 24, &range, &med);
    const char* btn = T("查看", "View");
    const char* cal = T("调延迟", "Calibrate");  // calib.cpp: tap along to set the latency
    const float cw = has ? 150 : 0, both = pillW(btn) + 12 + pillW(cal);
    float h;
    Obj* r = row(T("延迟分析", "Latency check"), latencySummary(), both + (has ? cw + 20 : 0), false, &h);
    pill(r, 0, btn, 1, onSaveButton, (void*)(intptr_t)SAVE_LATENCY);
    pill(r, pillW(btn) + 12, cal, 1, onCalib, nullptr);
    if (!has) return;
    // a small copy of the card's histogram (early on the left)
    const Hue& H = kHue[g_secHue];
    Obj* c = newUI("mini", r);
    place(c, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-both - 20, 0}, Vec2{cw, 46});
    image(c, "base", SPR_SOLID, rgb(H.line), Vec2{0.5f, 0}, Vec2{0, 1}, Vec2{cw, 2});
    float bw = cw / 24;
    for (int i = 0; i < 24; i++) {
        if (bars[i] <= 0) continue;
        float bh = 3 + bars[i] * 40;
        image(c, "bar", SPR_SOLID, rgb(C_CLAY, 0.5f + 0.5f * bars[i]), Vec2{0, 0},
              Vec2{bw * i + bw / 2, 2 + bh / 2}, Vec2{bw - 2, bh});
    }
    image(c, "zero", SPR_SOLID, rgb(C_TEXT, 0.5f), Vec2{0.5f, 0}, Vec2{0, 23}, Vec2{2, 46});
}

static void pagePlay() {
    pageTitle(catName(CAT_PLAY), catDesc(CAT_PLAY));
    if (secBegin(SEC_MODES, H_CLAY, T("辅助模式", "Assist modes"), T("选歌界面也有开关", "also in song select"))) {
        toggleRow(T("自动游玩", "Autoplay"),
                  T("Clawd 帮你把每个音符都打成 Perfect；结算照常显示，成绩不保存",
                    "Clawd hits every note as a Perfect; results show but are never saved"),
                  &g_cfg.autoplay);
        toggleRow(T("练习模式", "Practice mode"),
                  T("进歌后打开选段面板：A / B 段、0.05x～2x 速度、流速和循环；成绩不保存",
                    "A song opens the section editor: A / B, 0.05x–2x speed, flow and loop; nothing is saved"),
                  &g_cfg.practice);
        const char *l, *d, *b;
        if (customPanelRow(&l, &d, &b)) buttonRow(l, d, b, onCustom, nullptr);
    }
    secEnd();
    if (secBegin(SEC_RECORDS, H_GOLD, T("成绩与分析", "Records and analysis"))) {
        actionRow(T("B30 成绩", "Best 30"),
                  T("Best 27 + Phi 3、全部谱面排序和推分准度，可以生成一览图；也能看课题 B30",
                    "Best 27 + Phi 3, every chart sorted, the accuracy for +0.01, a summary image; course B30 too"),
                  T("查看", "Open"), SAVE_B30);
        latencyRow();
        char d[200];
        snprintf(d, sizeof d,
                 T("现在：%s。非 FC / 非 AP / ACC 门槛 / 推分 / 血量，达不到就立刻重开",
                   "Now: %s. Not FC / not AP / ACC limit / push / HP: starts over once it is out of reach"),
                 retryModeName(g_cfg.retryMode));
        actionRow(T("自动重开", "Auto restart"), d, T("设置", "Set"), SAVE_RETRY, false);
    }
    secEnd();
    if (secBegin(SEC_RESUME, H_BLUE, T("暂停后继续", "Resuming"))) {
        toggleRow(T("继续前回放谱面", "Replay before resuming"),
                  T("按「继续」后先倒数，同时回放前几秒的谱面，再交给你；不影响判定",
                    "After Resume, a countdown replays the last seconds of the chart, then it is yours; judging unchanged"),
                  &g_cfg.resumePreview, true);
        if (subBegin(&g_cfg.resumePreview)) {
            stepRow(T("准备时间", "Lead-in"), T("0 秒 = 立即开始", "0 s = start at once"), &g_cfg.resumePreviewTenths, 0,
                    30, 1, fmtTenths, "resumePreview tenths", true);
            subEnd();
        }
    }
    secEnd();
    if (secBegin(SEC_TIPS, H_STONE, T("不用设置的功能", "Features without a switch"))) {
        paraRow(T("· 选歌界面封面下方：镜像、练习、自动、普通 / 课题、详情（判定数和 4 位小数准度）\n"
                  "· 结算界面：「回放」重看上一局，[分数 | ACC] 切换大数字，RKS 增长动画\n"
                  "· 打歌时：开头和结尾较长的空白可以 SKIP\n"
                  "· 自动游玩、练习、回放和课题模式的成绩，都不会写进游戏的成绩记录",
                  "· Under the cover in song select: Mirror, Practice, Auto, Normal / Course, Details (judgement counts, "
                  "4-decimal accuracy)\n"
                  "· Result screen: Replay the last play, [Score | ACC] for the big number, the RKS count-up\n"
                  "· While playing: long empty intros and endings can be skipped\n"
                  "· Autoplay, practice, replay and course runs never reach the game's records"),
                19, C_BODY, false, 18);
    }
    secEnd();
}

// ======================= 界面 =======================
static void pageHud() {
    pageTitle(catName(CAT_HUD), catDesc(CAT_HUD));
    if (secBegin(SEC_ACC, H_BLUE, T("分数与准度", "Score and accuracy"))) {
        toggleRow(T("准度显示", "Accuracy line"), T("打歌时在分数下方用小字显示准度", "The accuracy under the score while playing"),
                  &g_cfg.accShow, true);
        if (subBegin(&g_cfg.accShow)) {
            const char* const modes[] = {T("实时", "Live"), T("最高", "Best")};
            segRow(0, T("计算方式", "Method"),
                   T("实时：按已判定的音符算；最高：之后全部 Perfect 能达到的准度",
                     "Live: the notes judged so far; Best: reachable with all Perfects from here"),
                   modes, 2, &g_cfg.accMode, onAccMode, 96, true);
            toggleRow(T("准度显示为大字", "Accuracy as the big number"),
                      T("准度换到分数的位置，分数改为下方小字", "Accuracy in the score's place, the score on the small line"),
                      &g_cfg.accSwap, false, true);
            subEnd();
        }
        toggleRow(T("隐藏分数和连击", "Hide score and combo"),
                  T("打歌时不显示分数、准度、连击数和 COMBO 字样", "No score, accuracy, combo count or COMBO label while playing"),
                  &g_cfg.hideScore);
    }
    secEnd();
    if (secBegin(SEC_JUDGE, H_GOLD, T("判定反馈", "Judgement feedback"))) {
        toggleRow(T("判定详情", "Judgement counts"),
                  T("连击下方显示 Perfect / Good / Bad+Miss 数量（黄 / 蓝 / 灰）",
                    "Perfect / Good / Bad+Miss counts under the combo (yellow / blue / grey)"),
                  &g_cfg.judgeShow);
        toggleRow(T("判定偏移条", "Timing bar"),
                  T("连击下方的指针条：每一下偏早（左）还是偏晚（右），颜色跟随判定区间，开皮肤时用皮肤的颜色",
                    "A pointer under the combo: early (left) or late (right), in the judgement colours (the skin's with a skin)"),
                  &g_cfg.offsetBar, true);
        if (subBegin(&g_cfg.offsetBar)) {
            stepRow(T("偏移条大小", "Bar size"), T("连同指针和 EARLY / LATE 一起缩放", "With the pointer and EARLY / LATE"),
                    &g_cfg.offsetSize, 50, 200, 10, fmtPct, "timing bar size", true);
            toggleRow(T("视觉暂留", "Afterimages"),
                      T("每次打击在条上留下一个小刻度，几秒内慢慢变淡", "Each hit leaves a small tick that fades over a few seconds"),
                      &g_cfg.offsetTrail, false, true);
            subEnd();
        }
        toggleRow(T("EARLY / LATE 提示", "EARLY / LATE"),
                  T("Good 和 Bad 时在连击下方提示偏早还是偏晚", "Says early or late under the combo on a Good or Bad"),
                  &g_cfg.earlyLate, true);
        if (subBegin(&g_cfg.earlyLate)) {
            toggleRow(T("小 P 也提示", "On small Perfects too"),
                      T("±40 ms 以外的 Perfect 也提示", "Also for Perfects outside the ±40 ms Critical window"),
                      &g_cfg.earlyLatePerfect, false, true);
            subEnd();
        }
        toggleRow(T("区分大小 P", "Critical Perfect"),
                  T("±40 ms 内算大 P（课题 ±20 ms）：金黄特效、每个 +1 分，只在打歌时显示；皮肤没有大小 P，开启会停用皮肤",
                    "Within ±40 ms (course ±20 ms): gold effect, +1 each, shown only in play; skins have no Critical, so this "
                    "turns the skin off"),
                  &g_cfg.critical);
    }
    secEnd();
    if (secBegin(SEC_COVER, H_STONE, T("遮挡", "Cover"))) {
        toggleRow(T("上隐条", "Top hide bar"),
                  T("屏幕上方的黑色遮罩，只遮谱面；有音符的判定线进入时自动变透明",
                    "A black band over the top of the chart; it clears for judge lines that carry notes"),
                  &g_cfg.maskOn, true);
        if (subBegin(&g_cfg.maskOn)) {
            stepRow(T("遮罩高度", "Band height"), T("从屏幕顶部算起", "From the top of the screen"), &g_cfg.maskPct, 0, 50,
                    1, fmtPct, "hide bar %", true);
            toggleRow(T("暂停界面开关", "Switch in the pause menu"),
                      T("暂停时左下角出现上隐条开关，打歌中途也能开关", "A hide bar switch at the bottom left of the pause menu, to change it mid-song"),
                      &g_cfg.maskPause, false, true);
            actionRow(T("预览调整", "Adjust in a preview"),
                      T("在 Rrhar'il AT 的 1:22 处拖动调整遮罩高度", "Drag the band's height over Rrhar'il AT from 1:22"),
                      T("开始", "Start"), SAVE_MASK_PREVIEW, false, true);
            subEnd();
        }
    }
    secEnd();
}

// ======================= 皮肤与音效 =======================
// ---- the preview stage: the pack's notes fall onto a judge line and burst, on a loop ----
static const float kLoop = 3.6f, kHitAt[3] = {0.55f, 1.15f, 1.75f}, kHoldA = 2.35f, kHoldB = 3.15f, kHoldFxGap = 0.16f;
static const int kFx = 8;
static struct {
    Handle root, note[4], body, end, fx[kFx], fxGroup[kFx];
    float fxBorn[kFx];
    int fxFrame[kFx];
    int fxNext;
    float clock, lineY, v, laneX[4], noteH[4], endH, bodyW, nextHoldFx;
    bool own, keepHead, live;
    int frameN;
    float fxDur;
    Color tint;
} V;
static int g_pvSel = -1;      // the pack in the preview (-1 = the one in use)
static int g_pvPrev = -1;     // the one before a new pick (its white card fades out)
static bool g_pvAnim = false;  // this page build follows a new pick

static void stageClear() {
    V.root.clear();
    for (Handle& h : V.note) h.clear();
    V.body.clear();
    V.end.clear();
    for (int i = 0; i < kFx; i++) V.fx[i].clear(), V.fxGroup[i].clear(), V.fxBorn[i] = -1;
    V.live = false;
}
static void show(Handle& h, bool on) {
    Obj* o = (Obj*)h.get();
    if (alive(o) && activeSelf(gameObject(o)) != on) setActive(gameObject(o), on);
}
static void moveTo(Handle& h, Vec2 p) {
    Obj* o = (Obj*)h.get();
    if (alive(o)) setPos(rt(o), p);
}
static void fxSpawn(float x) {
    int i = V.fxNext;
    V.fxNext = (V.fxNext + 1) % kFx;
    Obj* f = (Obj*)V.fx[i].get();
    if (!alive(f)) return;
    V.fxBorn[i] = V.clock;
    V.fxFrame[i] = -1;
    setPos(rt(f), Vec2{x, V.lineY});
    show(V.fx[i], true);
}

static void stageBuild(Obj* parent, float x, float y, float w, float h, const SkinLook* L, bool broken) {
    stageClear();
    Obj* st = newUI("stage", parent);
    place(st, Vec2{0, 1}, Vec2{0, 1}, Vec2{x, -y}, Vec2{w, h});
    image(st, "bg", SPR_ROUND, rgb(0x24221F), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{w, h}, 16);
    clipChildren(st);
    V.root.set(st);
    if (broken) {
        text(st, T("这个皮肤包读不出来了：删除后重新导入试试", "This pack cannot be read: delete it and import it again"), 21,
             Color{1, 1, 1, 0.75f}, MiddleCenter, false, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{w - 60, 40});
        return;
    }
    V.own = !L;
    V.keepHead = V.own || L->keepHead;
    V.lineY = -h / 2 + 82;
    float nw = w * 0.16f < 170 ? w * 0.16f : 170;
    const float lanes[4] = {-0.33f, -0.11f, 0.11f, 0.33f};
    for (int k = 0; k < 4; k++) V.laneX[k] = lanes[k] * w;
    V.v = (h / 2 - V.lineY + 50) / 1.0f;  // a note takes ~1 s from above the top to the line
    Color lineC = L ? L->perfect : rgb(0xFFEFA6);
    if (lineC.a < 0.6f) lineC.a = 0.6f;
    image(st, "line", SPR_SOLID, lineC, Vec2{0.5f, 0.5f}, Vec2{0, V.lineY}, Vec2{w - 56, 5});
    const char* const names[4] = {"Tap", "Drag", "Flick", "Hold"};
    for (int k = 0; k < 4; k++)
        text(st, names[k], 16, Color{1, 1, 1, 0.42f}, MiddleCenter, false, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
             Vec2{V.laneX[k], -h / 2 + 30}, Vec2{140, 24});
    auto clampH = [&](float a) {
        float v = nw * a;
        return v < 4 ? 4 : v > nw * 0.9f ? nw * 0.9f : v;
    };
    // notes: the pack's pictures, or the game's look drawn with plain shapes
    static const int kOwn[4] = {0x0AC3FF, 0xF0ED69, 0xFE4365, 0x0AC3FF};  // tap blue, drag yellow, flick red
    static const float kOwnH[4] = {0.11f, 0.075f, 0.11f, 0.11f};
    for (int k = 0; k < 4; k++) {
        V.noteH[k] = L ? clampH(L->aspect[k < 3 ? k : 3]) : nw * kOwnH[k];
        Obj* n = image(st, "note", L ? SPR_SOLID : SPR_ROUND, L ? rgb(0xFFFFFF) : rgb(kOwn[k]), Vec2{0.5f, 0.5f},
                       Vec2{V.laneX[k], h}, Vec2{nw, V.noteH[k]}, 3);
        if (L) {
            setSprite(n, L->spr[k < 3 ? k : 3]);
            if (!L->spr[k < 3 ? k : 3]) setColor(n, Color{1, 1, 1, 0});  // (no picture: nothing, not a white box)
        }
        if (!L && k == 2)  // the flick's white mark
            image(rt(n), "mark", SPR_ROUND, rgb(0xFFFFFF, 0.9f), Vec2{0.5f, 0.5f}, Vec2{0, 0},
                  Vec2{nw * 0.3f, V.noteH[k] * 0.36f}, 2);
        V.note[k].set(n);
    }
    // the hold: body (stretched between head and tail) under the head, tail on top
    V.bodyW = L ? nw : nw * 0.9f;
    V.endH = L ? clampH(L->aspect[5]) : nw * 0.04f;
    Obj* body = image(st, "body", SPR_SOLID, L ? rgb(0xFFFFFF) : rgb(0x0AC3FF, 0.5f), Vec2{0.5f, 0.5f},
                      Vec2{V.laneX[3], h}, Vec2{V.bodyW, 10});
    Obj* end = image(st, "end", L ? SPR_SOLID : SPR_ROUND, L ? rgb(0xFFFFFF) : rgb(0x0AC3FF), Vec2{0.5f, 0.5f},
                     Vec2{V.laneX[3], h}, Vec2{V.bodyW, V.endH}, 2);
    if (L) {
        setSprite(body, L->spr[4]);
        setSprite(end, L->spr[5]);
    }
    setSiblingIndex(rt(body), siblingIndex(rt((Obj*)V.note[3].get())));  // under the head
    V.body.set(body);
    V.end.set(end);
    // hit effects: the pack's frames (tinted when it says so), or a gold square opening up
    V.frameN = L ? L->frameN : 0;
    V.fxDur = L ? L->fxDuration : 0.42f;
    V.tint = L && L->fxTinted ? L->perfect : Color{1, 1, 1, 1};
    float fw = L ? nw * 1.15f * L->fxScale : nw * 0.62f, fh = L ? fw * L->fxAspect : fw;
    for (int i = 0; i < kFx; i++) {
        Obj* f;
        if (L) {
            f = image(st, "fx", SPR_SOLID, V.tint, Vec2{0.5f, 0.5f}, Vec2{0, V.lineY}, Vec2{fw, fh});
        } else {
            f = newUI("fx", st);
            place(f, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, V.lineY}, Vec2{fw, fw});
            const float t = 5;
            Color gold = rgb(0xFFE9A0);
            image(f, "e", SPR_SOLID, gold, Vec2{0.5f, 1}, Vec2{0, -t / 2}, Vec2{fw, t});
            image(f, "e", SPR_SOLID, gold, Vec2{0.5f, 0}, Vec2{0, t / 2}, Vec2{fw, t});
            image(f, "e", SPR_SOLID, gold, Vec2{0, 0.5f}, Vec2{t / 2, 0}, Vec2{t, fw});
            image(f, "e", SPR_SOLID, gold, Vec2{1, 0.5f}, Vec2{-t / 2, 0}, Vec2{t, fw});
            image(f, "core", SPR_SOLID, rgb(0xFFE9A0, 0.18f), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{fw - 2 * t, fw - 2 * t});
            V.fxGroup[i].set(addCanvasGroup(gameObject(f)));
        }
        V.fx[i].set(f);
        V.fxBorn[i] = -1;
        setActive(gameObject(f), false);
    }
    V.fxNext = 0;
    V.clock = 0;
    V.nextHoldFx = kHoldA;
    V.live = true;
    stageTick(0);
}

static void stageTick(float dt) {
    Obj* st = (Obj*)V.root.get();
    if (!V.live) return;
    if (!alive(st)) {
        stageClear();
        return;
    }
    if (dt > 0.1f) dt = 0.1f;
    float prev = V.clock - (int)(V.clock / kLoop) * kLoop;
    V.clock += dt;
    float t = V.clock - (int)(V.clock / kLoop) * kLoop;
    bool wrapped = t < prev;
    auto crossed = [&](float at) { return wrapped ? (prev < at || t >= at) : (prev < at && t >= at); };
    for (int k = 0; k < 3; k++) {
        bool on = t < kHitAt[k];
        show(V.note[k], on);
        if (on) moveTo(V.note[k], Vec2{V.laneX[k], V.lineY + (kHitAt[k] - t) * V.v});
        if (crossed(kHitAt[k])) fxSpawn(V.laneX[k]);
    }
    // the hold
    bool hold = t < kHoldB;
    float hy = V.lineY + (t < kHoldA ? (kHoldA - t) * V.v : 0), ey = V.lineY + (kHoldB - t) * V.v;
    show(V.note[3], hold && (t < kHoldA || V.keepHead));
    show(V.body, hold);
    show(V.end, hold);
    if (hold) {
        moveTo(V.note[3], Vec2{V.laneX[3], hy});
        Obj* b = (Obj*)V.body.get();
        float len = ey - hy > 0 ? ey - hy : 0;
        if (alive(b)) {
            setPos(rt(b), Vec2{V.laneX[3], hy + len / 2});
            setSize(rt(b), Vec2{V.bodyW, len});
        }
        moveTo(V.end, Vec2{V.laneX[3], ey + V.endH / 2});
    }
    if (t < kHoldA) V.nextHoldFx = kHoldA;
    if (t >= kHoldA && t < kHoldB && t >= V.nextHoldFx) {
        fxSpawn(V.laneX[3]);
        V.nextHoldFx += kHoldFxGap;
    }
    // the effects
    for (int i = 0; i < kFx; i++) {
        if (V.fxBorn[i] < 0) continue;
        float age = V.clock - V.fxBorn[i];
        Obj* f = (Obj*)V.fx[i].get();
        if (!alive(f)) continue;
        if (!V.own) {
            int idx = V.fxDur > 0 && V.frameN > 0 ? (int)(age / V.fxDur * V.frameN) : V.frameN;
            if (idx >= V.frameN) {
                V.fxBorn[i] = -1;
                show(V.fx[i], false);
                continue;
            }
            if (idx != V.fxFrame[i]) {
                V.fxFrame[i] = idx;
                setSprite(f, skinLookFrame(idx));
            }
        } else {
            float p = age / V.fxDur;
            if (p >= 1) {
                V.fxBorn[i] = -1;
                show(V.fx[i], false);
                continue;
            }
            setScale(rt(f), 0.55f + 0.6f * easeOutCubic(p));
            setGroupAlpha((Obj*)V.fxGroup[i].get(), 1 - p * p);
        }
    }
}

// a little chip: a colour square (or none) and a few words
static float chip(Obj* parent, float x, float y, int square, const char* s) {
    float w = textWidth(s, 16, false) + (square >= 0 ? 44 : 24);
    box(parent, "chip", SPR_ROUND, rgb(0xFFFFFF), x, y, w, 34, 10);
    float tx = x + 12;
    if (square >= 0) {
        box(parent, "sq", SPR_ROUND, rgb(square), x + 12, y + 9, 16, 16, 4);
        tx += 22;
    }
    label(parent, s, 16, rgb(C_BODY), MiddleLeft, false, tx, y, w, 34);
    return w;
}

static int previewId() {
    int sel = g_pvSel >= 0 ? g_pvSel : skinCurrent();
    if (sel == 0) return 0;
    int n = skinLibCount();
    for (int i = 0; i < n; i++) {
        int id;
        const char *nm, *au;
        if (skinLibEntry(i, &id, &nm, &au) && id == sel) return sel;
    }
    return skinCurrent();
}

static void previewSection() {
    int sel = previewId();
    SkinLook L;
    bool have = sel > 0 && !folded(SEC_PREVIEW) && skinLookGet(sel, &L);  // (folded: nothing decoded)
    const char* hint = have ? L.name : sel ? T("读不出来", "unreadable") : T("游戏原版（示意）", "the game's own (sketch)");
    if (secBegin(SEC_PREVIEW, H_VIOLET, T("预览", "Preview"), hint)) {
        float w = g_secW - 2 * kRowPad, h = 300;
        if (g_pvAnim) {  // another pack picked: the new look fades in (the rest of the page stays as it was)
            Obj* cg = addCanvasGroup(gameObject(g_cur));
            setGroupAlpha(cg, 0);
            uiFadeGroup(cg, 1);
        }
        g_sy += 16;
        stageBuild(g_cur, kRowPad, ly(), w, h, have ? &L : nullptr, sel > 0 && !have);
        g_sy += h + 14;
        if (have) {
            char b[700];
            if (L.author[0] || L.desc[0]) {
                snprintf(b, sizeof b, "%s%s%s", L.author[0] ? T("作者：", "By ") : "", L.author,
                         L.desc[0] ? (L.author[0] ? "  ·  " : "") : "");
                size_t n = strlen(b);
                if (L.desc[0]) snprintf(b + n, sizeof b - n, "%s", L.desc);
                g_sy += wrapped(g_cur, b, 18, rgb(C_BODY), false, kRowPad, ly(), w) + 12;
            }
            // what the pack has: its colours, the effect, sounds
            float x = kRowPad, cy = ly();
            char s[96];
            snprintf(s, sizeof s, "Perfect #%06X", L.perfectHex);
            x += chip(g_cur, x, cy, (int)L.perfectHex, s) + 10;
            snprintf(s, sizeof s, "Good #%06X", L.goodHex);
            x += chip(g_cur, x, cy, (int)L.goodHex, s) + 10;
            snprintf(s, sizeof s, T("打击特效 %d×%d · %.2f 秒", "Hit effect %dx%d · %.2f s"), L.fxCols, L.fxRows, L.fxDuration);
            float cw = textWidth(s, 16, false) + 24;
            if (x + cw > g_secW - kRowPad) x = kRowPad, cy += 44;
            x += chip(g_cur, x, cy, -1, s) + 10;
            const char* snd = L.sounds ? T("自带打击音", "Own hit sounds") : T("打击音用游戏原版", "The game's hit sounds");
            cw = textWidth(snd, 16, false) + 24;
            if (x + cw > g_secW - kRowPad) x = kRowPad, cy += 44;
            chip(g_cur, x, cy, -1, snd);
            g_sy = g_curTop + cy + 34 + 18;
        } else if (sel == 0) {
            g_sy += wrapped(g_cur,
                            T("游戏自带的音符和打击特效（这里是简化的示意图）。不用皮肤时可以开「区分大小 P」。",
                              "The game's own notes and hit effect (drawn simplified here). Critical Perfect works "
                              "without a skin."),
                            18, rgb(C_BODY), false, kRowPad, ly(), w) +
                    18;
        }
        g_secRows++;
    }
    secEnd();
}

// another pack in the preview: the page is built again, the picked row's white card fades over (no other motion)
static void previewPick(int id, void (*then)(int)) {
    g_pvPrev = previewId();
    g_pvSel = id;
    g_pvAnim = true;
    if (then) then(id);  // skinUse: it builds the page again itself (panelRefresh)
    else buildPage(true);
    g_pvAnim = false;
}
static void onSkinUse(void* u) { previewPick((int)(intptr_t)u, skinUse); }
static void onSkinDelete(void* u) { skinAskDelete((int)(intptr_t)u); }
static void onSkinPreview(void* u) {
    if (previewId() == (int)(intptr_t)u) return;
    previewPick((int)(intptr_t)u, nullptr);
}
static void skinRow(int id, const char* name, const char* desc, int sel) {
    if (!g_secOpen) return;
    bool cur = skinCurrent() == id;
    const char* use = cur ? T("使用中", "In use") : T("使用", "Use");
    const char* del = T("删除", "Delete");
    float cw = pillW(use) + (id ? 12 + pillW(del) : 0);
    Obj* r = row(name, desc, cw);
    bool picked = id == sel, left = g_pvAnim && id == g_pvPrev && !picked;
    if (picked || left) {  // the one in the preview: a white card behind it (fading over to a newly picked one)
        Obj* hl = image(r, "picked", SPR_ROUND, rgb(0xFFFFFF, g_pvAnim && picked ? 0.f : 1.f), Vec2{0.5f, 0.5f},
                        Vec2{0, 0}, Vec2{10, 10}, 14);
        stretch(rt(hl), 0);
        setSize(rt(hl), Vec2{20, -10});
        setSiblingIndex(rt(hl), 0);
        if (g_pvAnim) uiTint(hl, rgb(0xFFFFFF, picked ? 1.f : 0.f));
    }
    rowHit(r, onSkinPreview, (void*)(intptr_t)id);
    pill(r, 0, use, cur ? 2 : 1, onSkinUse, (void*)(intptr_t)id);
    if (id) pill(r, pillW(use) + 12, del, 0, onSkinDelete, (void*)(intptr_t)id);
}

static void pageSkin() {
    pageTitle(catName(CAT_SKIN), catDesc(CAT_SKIN));
    previewSection();
    int n = skinLibCount(), sel = previewId();
    char hint[64];
    snprintf(hint, sizeof hint, T("点一行预览 · %d / 16", "tap a row to preview · %d / 16"), n);
    if (secBegin(SEC_LIBRARY, H_CLAY, T("皮肤库", "Library"), hint)) {
        skinRow(0, T("游戏原版", "The game's own"), T("不换皮肤；可以使用「区分大小 P」", "No skin; Critical Perfect available"),
                sel);
        for (int i = 0; i < n; i++) {
            int id;
            const char *name, *author;
            if (!skinLibEntry(i, &id, &name, &author)) continue;
            char desc[200];
            snprintf(desc, sizeof desc, "%s%s", author[0] ? author : T("作者未知", "Unknown author"),
                     skinBroken(id) ? T("  ·  读不出来了，请删除后重新导入", "  ·  unreadable, delete and import again") : "");
            skinRow(id, name, desc, sel);
        }
        actionRow(T("导入皮肤包", "Import a skin"),
                  T("Phira 格式的 .zip，导入前会检查；音符、打击特效和打击音从下一首歌开始替换",
                    "A Phira .zip, checked first; notes, hit effects and hit sounds change from the next song"),
                  T("导入", "Import"), SAVE_SKIN_IMPORT, false);
    }
    secEnd();
    if (secBegin(SEC_SOUND, H_TEAL, T("打击音", "Hit sounds"), T("音量叠加在游戏的音效音量上", "on top of the game's SE volume"))) {
        toggleRow(T("正解音", "On-time hit sounds"),
                  T("打击音不跟手指，每个音符都在它的准确时间响", "Every note's hit sound at its exact time, not at your touch"),
                  &g_cfg.correctSound);
        int* vols[3] = {&g_cfg.volTap, &g_cfg.volDrag, &g_cfg.volFlick};
        const char* const names[3] = {T("蓝键音量", "Blue notes"), T("黄键音量", "Yellow notes"), T("红键音量", "Red notes")};
        const char* const descs[3] = {"Tap / Hold", "Drag", "Flick"};
        static const int dots[3] = {0x0AC3FF, 0xE3C93B, 0xFE4365};  // the game's tap blue, drag yellow, flick red
        static const char* const what[3] = {"hit volume tap", "hit volume drag", "hit volume flick"};
        for (int k = 0; k < 3; k++) {
            Obj* r = row(names[k], descs[k], kStepperW);
            stepper(r, vols[k], 0, 200, 10, fmtPct, what[k]);
            // the colour dot leads the label, inside the row's padding; both texts move right to make room
            RectInfo li;
            if (rectInfo(rt(g_rowLabel), &li)) {
                box(r, "dot", SPR_CIRCLE, rgb(dots[k]), 0, -li.pos.y + li.size.y / 2 - 7, 14, 14);
                setPos(rt(g_rowLabel), Vec2{li.pos.x + 26, li.pos.y});
                RectInfo di;
                if (g_rowDesc && rectInfo(rt(g_rowDesc), &di)) setPos(rt(g_rowDesc), Vec2{di.pos.x + 26, di.pos.y});
            }
        }
    }
    secEnd();
    if (secBegin(SEC_EXPERIMENT, H_ROSE, T("实验性", "Experimental"))) {
        toggleRow(T("手绘渲染", "Hand-drawn look"),
                  T("有噪域的谱面整局换成 PhiSketch 手绘纸面风格：纸面、手绘判定线和音符、撕纸噪域、墨水 HUD 和手绘打击音；需要高性能设备",
                    "Charts with noise blocks drawn as PhiSketch paper: hand-drawn lines and notes, torn-ink noise, ink HUD "
                    "and key sounds; needs a fast device"),
                  &g_cfg.sketchNoise);
    }
    secEnd();
}

// ======================= 通用 =======================
static void onLang() {
    configSave();  // also switches the font (English: serif)
    LOG("config: language %s", g_cfg.lang ? "English" : "中文");
    gameLangApply();       // the game's own UI follows (when 游戏界面跟随 is on)
    songButtonsRelabel();  // song select underneath, if it is up
    detailsRelabel();
    buildCard(true);  // the same card in the new language, in place (the switch's capsule glides on)
}

static void pageGeneral() {
    pageTitle(catName(CAT_GENERAL), catDesc(CAT_GENERAL));
    if (secBegin(SEC_LANG, H_BLUE, T("语言与字体", "Language and font"))) {
        const char* const langs[] = {"中文", "English"};
        segRow(1, "语言 / Language", nullptr, langs, 2, &g_cfg.lang, onLang, 112);
        toggleRow(T("游戏界面也切换", "The game follows"),
                  T("游戏自己的界面（设置、选曲、结算、剧情、登录弹窗等）也用上面的语言：用游戏自带的官方翻译，只有中文的地方由 PhiMe 补译；"
                    "已经打开的界面重新进入后完全生效。关掉 = 跟随设备语言",
                    "The game's own screens (settings, song select, results, story, login pop-ups) in the language above: "
                    "the game's official translation, PhiMe fills in what only had Chinese. Screens already open update "
                    "once entered again. Off = the device language"),
                  &g_cfg.gameLang);
        toggleRow(T("游戏字体改为衬线体", "Serif font in the game"),
                  T("游戏里的文字换成和 PhiMe 界面同款的衬线体（中日文用思源黑体）；关掉即换回原字体",
                    "The game's texts in the same serif as PhiMe's UI (CJK in Noto Sans); off puts the game's font back"),
                  &g_cfg.gameSerif);
    }
    secEnd();
    if (secBegin(SEC_GENERAL, H_STONE, T("通用", "General"))) {
        if (updateAvailable())
            actionRow(T("一键更新 mod", "Update the mod"),
                      T("选择新的 libPhiMeMod .so 文件，自动改名放好，重启游戏生效", "Pick the new libPhiMeMod .so: renamed and put in place, then restart"),
                      T("选择文件", "Pick"), SAVE_UPDATE);
        if (guidedAvailable())
            actionRow(T("引导式访问", "Guided access"),
                      T("防止打歌时误触划回桌面、拉出状态栏；熄屏自动关闭，暂停界面右下角也能开关",
                        "Stops swipes home and the status bar in play; ends when the screen turns off, also in the pause menu"),
                      guidedOn() ? T("关闭", "Turn off") : T("开启", "Turn on"), SAVE_GUIDED);
        toggleRow(T("快速加载", "Fast loading"),
                  T("进出曲包的加载界面加载好就进入，不再干等（进歌的加载要等谱面和音乐，不受影响）",
                    "Chapter loading screens go on as soon as they are ready (song loading is unchanged)"),
                  &g_cfg.fastLoad);
        toggleRow(T("打完直接结算", "Straight to the results"),
                  T("歌曲结束、画面收起后马上进入结算，省掉之后约 2 秒的空等（课题模式不受影响）",
                    "Once the song is over and the field has folded away, the results come at once (about 2 s sooner)"),
                  &g_cfg.fastResult);
    }
    secEnd();
    bool in = accountLoggedIn(), mod = accountModLogin();
    const char* nick = accountNick();
    char st[200];
    if (in && nick[0]) snprintf(st, sizeof st, T("已登录：%s", "Logged in: %s"), nick);
    else snprintf(st, sizeof st, "%s", in ? T("已登录", "Logged in") : T("未登录", "Not logged in"));
    if (secBegin(SEC_ACCOUNT, H_TEAL, T("账号", "Account"), in ? T("已登录", "logged in") : T("未登录", "not logged in"))) {
        if (!in && mod)
            actionRow(st, T("登录后才能用游戏的云存档同步", "Needed for the game's cloud save sync"), T("登录", "Log in"),
                      SAVE_LOGIN);
        else if (!in)
            infoRow(st, T("这个安装用游戏自带的登录：游戏「设置」里的账号页点「登录」", "This install uses the game's own login: 登录 on the game's account page"));
        else
            infoRow(st, T("同步：游戏「设置」里的账号页点「同步」，也可以打开自动同步", "Sync: 同步 on the game's account page, or turn on auto sync"));
        char how[200];
#if defined(__APPLE__)
        if (mod) snprintf(how, sizeof how, T("PhiMe 扫码登录（包名 %s）", "PhiMe's QR login (bundle ID %s)"), accountBundleId());
        else snprintf(how, sizeof how, "%s", T("游戏自带的 TapTap 登录（原版包名）", "The game's own TapTap login (official bundle ID)"));
#else
        snprintf(how, sizeof how, "%s", T("PhiMe 扫码登录（安装包重签过名）", "PhiMe's QR login (re-signed APK)"));
#endif
        infoRow(T("登录方式", "Login"), how);
        if (mod)
            actionRow(T("保存的登录", "Saved login"), T("清除后下次登录要重新扫码，换账号时用", "Clear it to scan again, e.g. for another account"),
                      T("清除", "Clear"), SAVE_FORGET_LOGIN, false);
    }
    secEnd();
    if (secBegin(SEC_CLOUDVER, H_TEAL, T("云存档版本", "Cloud save version"),
                 g_cfg.cloudVersionBypass || g_cfg.cloudCustomVer ? T("已开启", "on") : nullptr)) {
        toggleRow(T("跨版本覆盖与版本显示", "Cross-version overwrite & display"),
                  T("绕过云端版本高于本地的拦截，并在存档选择弹窗显示本地与云端的 gv / sv",
                    "Bypass cloud > local version blocks and display local / cloud gv & sv on the save popup"),
                  &g_cfg.cloudVersionBypass);
        toggleRow(T("自定义上传版本号", "Custom upload version"),
                  T("上传云存档时改写摘要里的 GameVersion / SaveVersion（同步或自动同步时生效）",
                    "Override GameVersion / SaveVersion in the uploaded cloud save summary"),
                  &g_cfg.cloudCustomVer, true);
        if (g_cfg.cloudCustomVer) {
            // [ -100 ] [ -10 ] [ -1 ]  4010  [ +1 ] [ +10 ] [ +100 ]
            const float bw1 = 62, bw2 = 54, bw3 = 46, vw = 90, gap = 4;
            const float totalW = (bw1 + bw2 + bw3) * 2 + vw + gap * 6;
            Obj* r = row(T("上传 GameVersion (gv)", "Upload GameVersion (gv)"),
                         T("调整上传云存档时写入的整数版本号（1–999999）", "Integer game version written to uploaded summary (1–999999)"),
                         totalW, true);
            float x = 0;
            gvBtn(r, x, bw1, "+100", 100); x += bw1 + gap;
            gvBtn(r, x, bw2, "+10", 10);   x += bw2 + gap;
            gvBtn(r, x, bw3, "+1", 1);     x += bw3 + gap;
            g_gvValText.set(text(r, "", 22, rgb(C_CLAY), MiddleCenter, true, Vec2{1, 0.5f}, Vec2{0.5f, 0.5f},
                                 Vec2{-x - vw / 2, 0}, Vec2{vw, 40}));
            paintGvVal();
            x += vw + gap;
            gvBtn(r, x, bw3, "-1", -1);     x += bw3 + gap;
            gvBtn(r, x, bw2, "-10", -10);   x += bw2 + gap;
            gvBtn(r, x, bw1, "-100", -100);
            stepRow(T("上传 SaveVersion (sv)", "Upload SaveVersion (sv)"),
                    T("0 = 保持游戏原值；1–255 = 强制写入指定存档格式版本号",
                      "0 = keep game's value; 1–255 = force a specific save format version"),
                    &g_cfg.cloudUploadSv, 0, 255, 1, fmtCloudSv, "cloudUploadSv", true);
        }
    }
    secEnd();
    if (secBegin(SEC_LOGIN_HELP, H_TEAL, T("为什么是这种登录", "Why this login"))) paraRow(loginHelpText(), 19, C_BODY, false, 18);
    secEnd();
    if (secBegin(SEC_HELP, H_ROSE, T("帮助", "Help"))) {
        actionRow(T("分析日志", "Check the log"),
                  T("遇到问题先点这里：看看日志里写了什么，并导出发给作者", "Something wrong? See what the log says, and export it for the author"),
                  T("分析", "Check"), SAVE_LOG_CHECK);
#if defined(__APPLE__)
        actionRow(T("Mod 文件夹", "Mod folder"), T("在「文件」App 里打开：日志 PhiMeMod.log 和皮肤", "Opens in Files: PhiMeMod.log and skins"),
                  T("打开", "Open"), SAVE_OPEN_FOLDER, false);
#else
        actionRow(T("Mod 文件夹", "Mod folder"), T("日志和皮肤都在这里；新的 libPhiMeMod.so 放进来重启即生效", "The log and skins; drop a new libPhiMeMod.so here and restart"),
                  T("打开", "Open"), SAVE_OPEN_FOLDER, false);
#endif
        actionRow(T("新手引导", "Guide"), T("功能介绍，以及这个安装该怎么登录 TapTap", "What PhiMe does, and how this install logs in to TapTap"),
                  T("查看", "Open"), SAVE_TUTORIAL, false);
    }
    secEnd();
}

// ======================= 关于 =======================
// one term of the license: its name on the left, what it means beside it
static void termRow(const char* term, const char* desc) {
    if (!g_secOpen) return;
    const float col = 170, w = g_secW - 2 * kRowPad - col;
    if (g_secRows == 0) g_sy += 6;
    label(g_cur, term, 20, rgb(C_TEXT), UpperLeft, true, kRowPad, ly(), col - 14, 30);
    float h = wrapped(g_cur, desc, 20, rgb(C_BODY), false, kRowPad + col, ly(), w);
    g_sy += (h > 28 ? h : 28) + 14;
    g_secRows++;
}

// ---- 冰冰冰模式 (egg.cpp): the 1.6.0 easter egg at the very end of 关于 ----
// Until Petrichor was finished with it, its title and text are garbled (only 模 readable, the glyphs keep changing)
// and the switch reads the other way round: it shows ON while the egg is off. A tap shakes it and it springs back;
// only the rhythm x . x . x x x (intervals 2 : 2 : 1 : 1), tapped out of silence and followed by silence, turns it
// off = the egg on. One tap turns it back on. After that play: a plain switch.
static Handle g_eggLabel, g_eggDesc, g_eggHead;
static ToggleRow* g_eggRow = nullptr;
static bool g_eggShown = true;  // the switch's look (!eggOn() while garbled, eggOn() after)
static float g_eggTapT[6];      // the last taps, oldest first (g_eggTapN of them)
static int g_eggTapN = 0;
static float g_eggClock = 0, g_eggShakeT = -1, g_eggGlitchT = 0, g_eggPendT = -1;
static unsigned g_eggSeed = 1;

// t = the last 5 taps (seconds), prev = the tap before them (or < -1e8: none). Returns the silence (s) that must
// follow before it counts, 0 when the taps are not the rhythm. x . x . x x x: intervals 2u 2u u u with one beat
// u of 0.09 .. 0.35 s; each interval within 22 % of the fitted beat, long : short 1.55 .. 2.6. Silence before: at
// least max(1.2 s, 6u) - a burst of random taps that happens to end in the rhythm does not count.
static float eggRhythm(const float* t, float prev) {
    static const float kE[4] = {2, 2, 1, 1};
    float iv[4];
    for (int i = 0; i < 4; i++) iv[i] = t[i + 1] - t[i];
    float u = (t[4] - t[0]) / 6;
    if (u < 0.09f || u > 0.35f) return 0;
    for (int i = 0; i < 4; i++) {
        float r = iv[i] / (kE[i] * u);
        if (r < 0.8f || r > 1.2f) return 0;
    }
    float dl = iv[0] - iv[1], ds = iv[2] - iv[3];  // the two longs alike, the two shorts alike
    if (dl * dl > 0.0324f * iv[0] * iv[0] && dl * dl > 0.0324f * iv[1] * iv[1]) return 0;   // 18 %
    if (ds * ds > 0.0625f * iv[2] * iv[2] && ds * ds > 0.0625f * iv[3] * iv[3]) return 0;   // 25 %
    float ratio = (iv[0] + iv[1]) / (iv[2] + iv[3]);
    if (ratio < 1.65f || ratio > 2.45f) return 0;
    float before = 6 * u > 1.2f ? 6 * u : 1.2f;
    if (t[0] - prev < before) return 0;
    return 3 * u > 0.45f ? 3 * u : 0.45f;  // > the long interval: a 6th tap in time cancels it
}

static void garble(char* out, int cap, int n, unsigned seed) {  // (as the private builds' 乱码 cover text)
    // no P / T / lowercase: the description's readable "P" and "t" (of Petrichor) must stand out
    static const char kGl[] = "#$%&*@?!/<>=+~^ABCDEFGHJKLMNQRSUVWXYZ0123456789";
    unsigned x = seed * 2654435761u + 12345u;
    int i = 0;
    for (; i < n && i < cap - 1; i++) {
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        out[i] = kGl[x % (sizeof kGl - 1)];
    }
    out[i] = 0;
}
static void eggTexts(char* title, int tcap, char* desc, int dcap) {
    char a[8], b[8];
    garble(a, sizeof a, 6, g_eggSeed);
    garble(b, sizeof b, 2, g_eggSeed + 7);
    snprintf(title, tcap, "%s模%s", a, b);  // 冰冰冰 模 式
    // the hint: the text reads "打 Petrichor 时，..." once unlocked; garbled, only the P and the t of Petrichor stay
    char c[4], d[4], e[8], f[32];
    garble(c, sizeof c, 2, g_eggSeed + 13);
    garble(d, sizeof d, 1, g_eggSeed + 17);
    garble(e, sizeof e, 6, g_eggSeed + 19);
    garble(f, sizeof f, 22, g_eggSeed + 23);
    snprintf(desc, dcap, "%s P%st%s %s", c, d, e, f);
}
static void onEggClick(void*) {
    ToggleRow* r = g_eggRow;
    if (!r) return;
    if (eggDone() || !g_eggShown) {  // a plain switch (or turning the egg off again)
        g_eggShown = !g_eggShown;
        eggSetOn(eggDone() ? g_eggShown : !g_eggShown);
        g_eggTapN = 0;
        g_eggPendT = -1;
        paintRow(*r, false);
        return;
    }
    if (g_eggTapN == 6) {
        for (int i = 0; i < 5; i++) g_eggTapT[i] = g_eggTapT[i + 1];
        g_eggTapN = 5;
    }
    g_eggTapT[g_eggTapN++] = g_eggClock;
    g_eggPendT = -1;  // any tap cancels a rhythm waiting for its silence
    if (g_eggTapN >= 5) {
        const float* t = g_eggTapT + g_eggTapN - 5;
        float quiet = eggRhythm(t, g_eggTapN == 6 ? g_eggTapT[0] : -1e9f);
        if (quiet > 0) {
            g_eggPendT = g_eggClock + quiet;
            LOG("egg: the rhythm tapped (%.0f %.0f %.0f %.0f ms), waiting %.0f ms of silence", (t[1] - t[0]) * 1000,
                (t[2] - t[1]) * 1000, (t[3] - t[2]) * 1000, (t[4] - t[3]) * 1000, quiet * 1000);
        }
    }
    r->knobX = -4;  // pushed most of the way, then it springs back (panelTick slides it home)
    paintRow(*r, false);
    g_eggShakeT = 0;
}
static void eggUnlock() {  // the rhythm stood: off it goes, the egg is on
    ToggleRow* r = g_eggRow;
    g_eggPendT = -1;
    g_eggTapN = 0;
    if (!r) return;
    g_eggShakeT = -1;
    g_eggShown = false;
    eggSetOn(true);
    Obj* track = (Obj*)r->track.get();
    if (alive(track)) setPos(rt(track), Vec2{-42, 0});
    paintRow(*r, false);
    LOG("egg: switch off by the rhythm, 冰冰冰模式 on");
}
static void eggSection() {
    if (!eggAvailable()) return;
    bool done = eggDone();
    char title[24], text_[48];
    eggTexts(title, sizeof title, text_, sizeof text_);
    char head[16];
    garble(head, sizeof head, 4, g_eggSeed + 29);
    bool open = secBegin(SEC_EGG, H_STONE, done ? T("彩蛋", "Easter egg") : head, nullptr, false);
    g_eggHead.set(done ? nullptr : g_secTitle);
    if (open && g_rowCount < kMaxRows) {
        g_eggShown = done ? eggOn() : !eggOn();
        ToggleRow& tr = g_rows[g_rowCount++];
        tr.value = &g_eggShown;
        tr.rebuild = false;
        Obj* r = row(done ? T("冰冰冰模式", "Bing Bing Bing mode") : title,
                     done ? T("打 Petrichor 时，打击音变成跟着主旋律音高的“冰”。主旋律来自 Uaaaaak（으엑희）扒的 MIDI。",
                              "In Petrichor every hit sound is a \"bing\" at the pitch of the main melody. Melody from "
                              "the MIDI transcribed by Uaaaaak (으엑희).")
                          : text_,
                     84);
        g_eggLabel.set(done ? nullptr : g_rowLabel);
        g_eggDesc.set(done ? nullptr : g_rowDesc);
        g_eggRow = &tr;
        rowHit(r, onEggClick, nullptr);
        Obj* track = image(r, "track", SPR_ROUND, rgb(C_TRACK_OFF), Vec2{1, 0.5f}, Vec2{-42, 0}, Vec2{84, 48}, 24);
        Obj* knob = image(rt(track), "knob", SPR_CIRCLE, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{40, 40});
        shadow(knob, Color{0, 0, 0, 0.12f}, Vec2{0, -1.5f});
        tr.track.set(track);
        tr.knob.set(knob);
        paintRow(tr, true);
        g_eggShakeT = -1;
        g_eggTapN = 0;
        g_eggPendT = -1;
    }
    secEnd();
}
static void eggTick(float dt) {
    g_eggClock += dt;
    if (!g_eggRow) return;
    Obj* track = (Obj*)g_eggRow->track.get();
    if (!alive(track)) {
        g_eggRow = nullptr;
        g_eggPendT = -1;
        return;
    }
    if (g_eggPendT >= 0 && g_eggClock >= g_eggPendT) eggUnlock();
    if (g_eggShakeT >= 0) {  // a short, dying shake sideways
        g_eggShakeT += dt;
        float t = g_eggShakeT / 0.36f;
        float dx = 0;
        if (t >= 1) {
            g_eggShakeT = -1;
        } else {
            float ph = t * 5;  // 5 swings: a triangle wave (no libm)
            float tri = ph - (int)ph;
            tri = tri < 0.5f ? 4 * tri - 1 : 3 - 4 * tri;
            dx = tri * 9 * (1 - t);
        }
        setPos(rt(track), Vec2{-42 + dx, 0});
    }
    Obj* l = (Obj*)g_eggLabel.get();
    if (alive(l)) {  // the glyphs keep changing, a little
        g_eggGlitchT += dt;
        if (g_eggGlitchT > 0.11f) {
            g_eggGlitchT = 0;
            g_eggSeed = g_eggSeed * 1103515245u + 12345u;
            char title[24], text_[48];
            eggTexts(title, sizeof title, text_, sizeof text_);
            setText(l, title);
            Obj* d = (Obj*)g_eggDesc.get();
            if (alive(d)) setText(d, text_);
            Obj* h = (Obj*)g_eggHead.get();
            if (alive(h)) {
                char head[16];
                garble(head, sizeof head, 4, g_eggSeed + 29);
                setText(h, head);
            }
        }
    }
}

static void onDevUnlock(void*) { devmodePromptUnlock(); }

// ======================= 开发者 =======================
static int g_devBgAlphaIdx = 1, g_devStutterIdx = 0;

static void onDevBgAlpha() {
    static const int kAlphas[3] = {30, 55, 80};
    int idx = g_devBgAlphaIdx < 0 ? 1 : g_devBgAlphaIdx > 2 ? 1 : g_devBgAlphaIdx;
    g_cfg.devBgAlpha = kAlphas[idx];
    configSave();
    LOG("config: devBgAlpha %d%%", g_cfg.devBgAlpha);
}
static void onDevStutterMs() {
    static const int kMs[5] = {0, 20, 33, 50, 100};
    int idx = g_devStutterIdx < 0 ? 0 : g_devStutterIdx > 4 ? 0 : g_devStutterIdx;
    g_cfg.devStutterMs = kMs[idx];
    configSave();
    LOG("config: devStutterMs %d", g_cfg.devStutterMs);
}

static void pageDev() {
    pageTitle(catName(CAT_DEV), catDesc(CAT_DEV));
    if (secBegin(SEC_DEV_FPS, H_TEAL, T("性能显示", "Performance"))) {
        toggleRow(T("帧率显示", "FPS overlay"),
                  T("在屏幕底部中间显示 0.5 秒平均帧率、当前帧耗时与 0.5 秒最大耗时（菜单与打歌均显示）",
                    "Shows 0.5 s average FPS, frame time and 0.5 s max at the bottom centre everywhere"),
                  &g_cfg.devFps);
    }
    secEnd();
    if (secBegin(SEC_DEV_REC, H_ROSE, T("录制模式", "Recording mode"))) {
        toggleRow(T("录制模式", "Recording mode"),
                  T("用于录制画面：纯视觉叠加，不影响判定、分数和时序；游戏自带课题模式中自动隐藏",
                    "For filming: visual overlays only, never changes judging, score or timing; hidden in game challenge mode"),
                  &g_cfg.devRec, true);
        if (subBegin(&g_cfg.devRec)) {
            toggleRow(T("背景帧率大字", "Background FPS display"),
                      T("打歌时在画面最上层居中显示大字帧率与帧耗时（盖在谱面和游戏界面之上）",
                        "Big centered FPS and mspf on the top layer, over the chart and the game UI"),
                      &g_cfg.devBgFps, false, true);
            g_devBgAlphaIdx = g_cfg.devBgAlpha == 30 ? 0 : g_cfg.devBgAlpha == 80 ? 2 : 1;
            const char* const alphaOpts[] = {"30%", "55%", "80%"};
            segRow(2, T("背景大字透明度", "Background text opacity"),
                   T("默认 55%（清晰可读）", "Default 55% (clearly readable)"), alphaOpts, 3, &g_devBgAlphaIdx,
                   onDevBgAlpha, 84, true);
            toggleRow(T("卡顿闪红", "Stutter red flash"),
                      T("单帧耗时超过阈值时全屏立刻闪红并淡出（冷却 0.15 秒）",
                        "Full-screen red flash fading out over 0.4 s when a frame exceeds the threshold (0.15 s cooldown)"),
                      &g_cfg.devStutter, false, true);
            g_devStutterIdx = g_cfg.devStutterMs == 20 ? 1 : g_cfg.devStutterMs == 33 ? 2 : g_cfg.devStutterMs == 50 ? 3 : g_cfg.devStutterMs == 100 ? 4 : 0;
            const char* const stOpts[] = {T("自动", "Auto"), "20", "33", "50", "100"};
            segRow(3, T("卡顿阈值 (ms)", "Stutter threshold (ms)"),
                   T("自动 = 近 60 帧中位数的 2 倍（不低于 25 ms）",
                     "Auto = 2x running median of the last 60 frames (at least 25 ms)"),
                   stOpts, 5, &g_devStutterIdx, onDevStutterMs, 80, true);
            subEnd();
        }
    }
    secEnd();
}

static void devUnlockRow() {
    if (g_cfg.devMode) return;
    const Hue& H = kHue[H_STONE];
    float h = 84;
    Obj* card = newUI("devUnlock", g_page);
    place(card, Vec2{0, 1}, Vec2{0, 1}, Vec2{g_secX, -g_y}, Vec2{g_secW, h});
    image(card, "frame", SPR_ROUND, rgb(H.line), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_secW, h}, 18);
    image(card, "tint", SPR_ROUND, rgb(H.bg), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_secW - 4, h - 4}, 16);
    Obj* hit = image(card, "hit", SPR_SOLID, Color{1, 1, 1, 0}, Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_secW, h}, 0, true);
    onClick(gameObject(hit), nullptr, onDevUnlock, nullptr);
    const char* btn = T("解锁", "Unlock");
    float bw = pillW(btn);
    float tw = g_secW - 2 * kRowPad - bw - 24;
    label(card, T("开发者模式", "Developer mode"), 24, rgb(C_TEXT), MiddleLeft, false, kRowPad, 16, tw, 32);
    label(card, T("输入口令解锁", "Enter token to unlock"), 18, rgb(C_MUTED), MiddleLeft, false, kRowPad, 48, tw, 24);
    Obj* rightAnchor = newUI("r", card);
    place(rightAnchor, Vec2{0, 1}, Vec2{0, 1}, Vec2{kRowPad, 0}, Vec2{g_secW - 2 * kRowPad, h});
    pill(rightAnchor, 0, btn, 0, onDevUnlock, nullptr);
    g_y += h + 22;
}

static void pageAbout() {
    // the hero: name, version, what it is, and that it is free
    const Hue& H = kHue[H_CLAY];
    float hh = 196;
    Obj* hero = newUI("hero", g_page);
    place(hero, Vec2{0, 1}, Vec2{0, 1}, Vec2{g_secX, -(g_y + 22)}, Vec2{g_secW, hh});
    image(hero, "frame", SPR_ROUND, rgb(H.line), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_secW, hh}, 18);
    image(hero, "tint", SPR_ROUND, rgb(H.bg), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_secW - 4, hh - 4}, 16);
    label(hero, "PhiMe", 50, rgb(C_TEXT), MiddleLeft, true, 34, 26, 300, 66);
    float vw = textWidth("v" PM_VERSION, 18, true) + 26;
    float nx = 34 + textWidth("PhiMe", 50, true) + 18;
    box(hero, "ver", SPR_ROUND, rgb(C_CLAY), nx, 44, vw, 32, 10);
    label(hero, "v" PM_VERSION, 18, rgb(0xFFFFFF), MiddleCenter, true, nx, 44, vw, 32);
    label(hero, T("Phigros 的非官方练习 Mod · 免费 · 开源", "An unofficial Phigros practice mod · free · open source"), 21,
          rgb(C_BODY), MiddleLeft, false, 34, 100, g_secW - 68, 32);
    label(hero, T("PhiMe 完全免费。如果你是花钱买到的，那你被骗了！", "PhiMe is free. If you paid for it, you were scammed!"), 21,
          rgb(H.deep), MiddleLeft, true, 34, 140, g_secW - 68, 32);
    g_y += 22 + hh + 22;

    if (secBegin(SEC_LICENSE, H_BLUE, T("开源协议", "License"), "CC BY-NC-SA 4.0")) {
        termRow(T("署名", "Attribution"),
                T("转载、修改或再发布时，注明出自 PhiMe，并附上原项目的链接。", "Credit PhiMe and link the original project when you share or modify it."));
        termRow(T("非商业性使用", "NonCommercial"),
                T("不得用于任何商业用途：售卖、付费代装、捆绑收费、加广告盈利都不行。", "No commercial use of any kind: no selling, paid installs, paid bundles or ads."));
        termRow(T("相同方式共享", "ShareAlike"),
                T("基于 PhiMe 修改的版本，也要用同一个协议发布。", "Modified versions must be shared under the same license."));
        actionRow(T("协议原文", "Full text"), T("在浏览器里打开 Creative Commons 的协议页面", "Opens the Creative Commons page in a browser"),
                  T("打开", "Open"), SAVE_LICENSE, false);
    }
    secEnd();
    if (secBegin(SEC_COPYRIGHT, H_GOLD, T("尊重官方版权", "Respecting the official copyright"))) {
        paraRow(T("PhiMe 是玩家自制的非官方 Mod，与鸽游（Pigeon Games）没有关联。它不包含、也不分发游戏本体和任何游戏资源。",
                  "PhiMe is an unofficial, fan-made mod with no connection to Pigeon Games. It neither contains nor distributes the "
                  "game or any of its assets."),
                20, C_BODY);
        paraRow(T("Phigros 以及其中的曲目、曲绘和谱面，版权归鸽游和各位原作者所有。请从官方渠道获取游戏，支持正版，支持鸽游！",
                  "Phigros and its songs, illustrations and charts belong to Pigeon Games and their original authors. Please get "
                  "the game from official sources and support it!"),
                20, C_BODY);
        paraRow(T("如果鸽游认为 PhiMe 有任何不妥，作者会第一时间配合处理。",
                  "If Pigeon Games finds anything about PhiMe inappropriate, the author will cooperate right away."),
                18, C_MUTED, false, 18);
    }
    secEnd();
    if (secBegin(SEC_FAIR, H_SAGE, T("只为推分，绝不作弊", "For practice, never for cheating"))) {
        const char* fair = customFairText();
        paraRow(fair ? fair
                     : T("PhiMe 不修改官方的判定、分数和 RKS；练习、自动游玩和课题模式的成绩，都不会写进游戏的成绩记录。PhiMe 也不提供自制谱导入，以后也不会有。",
                         "PhiMe never changes the official judgements, scores or RKS; practice, autoplay and course runs never "
                         "reach the game's records. There is no custom chart import, and there never will be."),
                20, C_BODY, false, 18);
    }
    secEnd();
    if (secBegin(SEC_THANKS, H_STONE, T("第三方代码、字体与素材", "Third-party code, fonts and assets"))) {
        // the egg's credits (its ice cube, its result music) stay garbled until the egg itself reads plainly (eggDone)
        static char para[1024];
        char eggA[48], eggB[48];
        garble(eggA, sizeof eggA, 26, 101);
        garble(eggB, sizeof eggB, 30, 211);
        if (eggDone())
            snprintf(para, sizeof para, "%s",
                     T("stb_vorbis、stb_truetype（Sean Barrett，公共领域 / MIT）\ndr_mp3、dr_flac（David Reid，公共领域 / MIT-0）\n"
                       "字体：霞鹜漫黑 LXGW Marker Gothic、思源黑体 Noto Sans SC、Source Serif 4（SIL OFL 1.1）\n"
                       "冰块图标：Twemoji（© Twitter, Inc. 及贡献者，CC BY 4.0，已改色、旋转）\n"
                       "冰冰冰结算音乐：Shikana鹿奈（哔哩哔哩 BV12Jnb6yEzp，经作者授权使用）",
                       "stb_vorbis, stb_truetype (Sean Barrett, public domain / MIT)\ndr_mp3, dr_flac (David Reid, public "
                       "domain / MIT-0)\nFonts: LXGW Marker Gothic, Noto Sans SC, Source Serif 4 (SIL OFL 1.1)\n"
                       "Ice cube icon: Twemoji (© Twitter, Inc. and contributors, CC BY 4.0, recoloured and turned)\n"
                       "Ice egg result music: Shikana鹿奈 (bilibili BV12Jnb6yEzp, used with the author's permission)"));
        else
            snprintf(para, sizeof para, "%s%s\n%s",
                     T("stb_vorbis、stb_truetype（Sean Barrett，公共领域 / MIT）\ndr_mp3、dr_flac（David Reid，公共领域 / MIT-0）\n"
                       "字体：霞鹜漫黑 LXGW Marker Gothic、思源黑体 Noto Sans SC、Source Serif 4（SIL OFL 1.1）\n",
                       "stb_vorbis, stb_truetype (Sean Barrett, public domain / MIT)\ndr_mp3, dr_flac (David Reid, public "
                       "domain / MIT-0)\nFonts: LXGW Marker Gothic, Noto Sans SC, Source Serif 4 (SIL OFL 1.1)\n"),
                     eggA, eggB);
        paraRow(para, 19, C_BODY, false, 18);
    }
    secEnd();
    eggSection();
    devUnlockRow();
}

// ======================= the panel =======================
static void clearPage() {
    for (int i = 0; i < 8; i++) g_steps[i].text.clear();
    g_stepN = 0;
    for (Seg& s : g_segs) clearSeg(s);
    for (int i = 0; i < g_rowCount; i++) {
        g_rows[i].track.clear();
        g_rows[i].knob.clear();
    }
    g_rowCount = 0;
    g_eggRow = nullptr;  // (its g_rows slot is reused)
    g_eggLabel.clear(), g_eggDesc.clear(), g_eggHead.clear();
    stageClear();
    animClear();
    g_settle.on = false;  // (the new page has its own, free ScrollRect)
    for (int i = 0; i < g_boxN; i++) {
        FoldBox& b = g_boxes[i];
        b.box.clear(), b.chev.clear(), b.rule.clear(), b.hintOpen.clear(), b.hintFold.clear(), b.group.clear(),
            b.mask.clear();
    }
    g_boxN = 0;
}

static float scrolledY() {  // how far the page is scrolled now
    Obj* c = (Obj*)g_content.get();
    RectInfo ri;
    return alive(c) && rectInfo(c, &ri) ? ri.pos.y : 0;
}
static void buildPageAt(bool fade, float keepY);
// The page scrolls in a viewport that fills the card right of the sidebar. keepScroll: the same page again (a fold,
// a switch with options, a value changed elsewhere): it stays where it was scrolled to, no fade.
static void buildPage(bool keepScroll) { buildPageAt(!keepScroll, keepScroll ? scrolledY() : 0); }
static void buildPageAt(bool fade, float keepY) {
    Obj* card = (Obj*)g_card.get();
    if (!alive(card)) return;
    Obj* oldView = (Obj*)g_view.get();
    bool swap = !fade && alive(oldView);
    if (swap && alive((Obj*)g_swapOld.get())) {
        // built again while a swap still waits: the page on screen is the old one, the hidden new one goes (finishing
        // the swap here showed a page still at alpha 0 for a frame = the white card)
        destroy(gameObject(oldView));
        g_swapGroup.clear();
        g_swapWait = 1;
    } else {
        swapFinish();
        if (swap) g_swapOld.set(oldView);
        else if (alive(oldView)) destroy(gameObject(oldView));
    }
    clearPage();
    float vw = g_cardW - kSideW - 4;
    g_viewH = g_cardH - 4;
    Obj* content = scrollArea(card, "pageView", Vec2{kSideW / 2, 0}, Vec2{vw, g_viewH}, 0);  // right of the sidebar
    g_view.set(parentOf(content));
    g_content.set(content);
    g_secW = vw - 2 * 44 < kSecMaxW ? vw - 2 * 44 : kSecMaxW;
    g_secX = (vw - g_secW) / 2;
    Obj* page = newUI("page", content);
    stretch(page, 0);
    g_page = page;
    g_y = 22;
    switch (g_cat) {
    case CAT_PLAY: pagePlay(); break;
    case CAT_HUD: pageHud(); break;
    case CAT_SKIN: pageSkin(); break;
    case CAT_GENERAL: pageGeneral(); break;
    case CAT_DEV: if (g_cfg.devMode) { pageDev(); break; } // fallthrough
    default: pageAbout(); break;
    }
    g_y += 30;
    g_page = nullptr;
    scrollAreaSetHeight(content, g_y);
    if (keepY > 0) {
        float maxY = g_y - g_viewH;
        if (keepY > maxY) keepY = maxY;
        if (keepY > 0) setPos(content, Vec2{0, keepY});
    }
    if (swap) {
        Obj* grp = addCanvasGroup(gameObject(parentOf(content)));
        if (grp) {
            setGroupAlpha(grp, 0);
            g_swapGroup.set(grp);
            g_swapWait = 1;
        } else {
            swapFinish();
        }
    }
    g_pageT = -1;
    if (fade) {  // another category's page fades in (the capsule glides over meanwhile)
        Obj* pg = addCanvasGroup(gameObject(page));
        setGroupAlpha(pg, 0);
        g_pageGroup.set(pg);
        g_pageT = 0;
    }
}

// ---- category icons: thin strokes in ink (the chosen one in clay), no coloured tiles ----
static const int kIconParts = 32;  // strokes per icon (rounded corners take 3 each)
static Handle g_catIcon[CAT_N][kIconParts];
static int g_catIconN[CAT_N];
static void iconAdd(int cat, Obj* s) {
    if (g_catIconN[cat] < kIconParts) g_catIcon[cat][g_catIconN[cat]++].set(s);
}
static float iconAngle(float dy, float dx) {  // degrees (no libm atan2f in the build); plenty for an icon
    float ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (ax < 1e-6f && ay < 1e-6f) return 0;
    float a = ax > ay ? ay / ax : ax / ay;
    float r = a * (0.7854f + 0.273f * (1 - a));  // atan(a), a in [0, 1]
    if (ay > ax) r = 1.5708f - r;
    if (dx < 0) r = 3.14159f - r;
    if (dy < 0) r = -r;
    return r * 57.29578f;
}
static void iconStroke(Obj* ic, int cat, float x1, float y1, float x2, float y2) {
    float dx = x2 - x1, dy = y2 - y1, len = __builtin_sqrtf(dx * dx + dy * dy) + 3;
    Obj* s = image(ic, "stroke", SPR_ROUND, rgb(C_MUTED), Vec2{0.5f, 0.5f}, Vec2{(x1 + x2) / 2, (y1 + y2) / 2},
                   Vec2{len, 3}, 1.5f);
    setEuler(rt(s), Vec3{0, 0, iconAngle(dy, dx)});
    iconAdd(cat, s);
}
static void iconDot(Obj* ic, int cat, float x, float y, float d) {
    iconAdd(cat, image(ic, "dot", SPR_CIRCLE, rgb(C_MUTED), Vec2{0.5f, 0.5f}, Vec2{x, y}, Vec2{d, d}));
}
// a polyline (x0, y0, x1, y1, ...) with rounded corners: each corner cut back by up to `r` on both edges and joined
// by a quadratic curve (corner = control point) in 3 short strokes; the round stroke ends close the joins
static void iconPoly(Obj* ic, int cat, const float* p, int n, bool closed, float r) {
    float cut[16];  // per vertex: how far its corner reaches into its edges (0 = no rounding)
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) {
        bool corner = closed || (i > 0 && i < n - 1);
        if (!corner) {
            cut[i] = 0;
            continue;
        }
        int a = (i + n - 1) % n, b = (i + 1) % n;
        float l1 = __builtin_sqrtf((p[2 * i] - p[2 * a]) * (p[2 * i] - p[2 * a]) +
                                   (p[2 * i + 1] - p[2 * a + 1]) * (p[2 * i + 1] - p[2 * a + 1]));
        float l2 = __builtin_sqrtf((p[2 * b] - p[2 * i]) * (p[2 * b] - p[2 * i]) +
                                   (p[2 * b + 1] - p[2 * i + 1]) * (p[2 * b + 1] - p[2 * i + 1]));
        float m = (l1 < l2 ? l1 : l2) * 0.4f;
        cut[i] = r < m ? r : m;
    }
    auto toward = [&](int from, int to, float d, float* x, float* y) {
        float dx = p[2 * to] - p[2 * from], dy = p[2 * to + 1] - p[2 * from + 1];
        float len = __builtin_sqrtf(dx * dx + dy * dy);
        float k = len > 1e-4f ? d / len : 0;
        *x = p[2 * from] + dx * k;
        *y = p[2 * from + 1] + dy * k;
    };
    int edges = closed ? n : n - 1;
    for (int e = 0; e < edges; e++) {  // the straight parts
        int i = e, j = (e + 1) % n;
        float x1, y1, x2, y2;
        toward(i, j, cut[i], &x1, &y1);
        toward(j, i, cut[j], &x2, &y2);
        iconStroke(ic, cat, x1, y1, x2, y2);
    }
    for (int i = 0; i < n; i++) {  // the corners
        if (cut[i] <= 0) continue;
        int a = (i + n - 1) % n, b = (i + 1) % n;
        float ax, ay, bx, by, vx = p[2 * i], vy = p[2 * i + 1];
        toward(i, a, cut[i], &ax, &ay);
        toward(i, b, cut[i], &bx, &by);
        float px = ax, py = ay;
        for (int s = 1; s <= 3; s++) {
            float t = s / 3.f, u = 1 - t;
            float qx = u * u * ax + 2 * u * t * vx + t * t * bx, qy = u * u * ay + 2 * u * t * vy + t * t * by;
            iconStroke(ic, cat, px, py, qx, qy);
            px = qx;
            py = qy;
        }
    }
}
static void iconRect(Obj* ic, int cat, float cx, float cy, float w, float h) {
    float l = cx - w / 2, r = cx + w / 2, b = cy - h / 2, t = cy + h / 2;
    const float pts[] = {l, t, r, t, r, b, l, b};
    iconPoly(ic, cat, pts, 4, true, 5);
}
static void drawCatIcon(Obj* ic, int cat) {
    for (Handle& h : g_catIcon[cat]) h.clear();
    g_catIconN[cat] = 0;
    switch (cat) {
    case CAT_PLAY: {  // a play triangle
        const float tri[] = {-6, 10, 11, 0, -6, -10};
        iconPoly(ic, cat, tri, 3, true, 4);
        break;
    }
    case CAT_HUD:  // a screen on a stand
        iconRect(ic, cat, 0, 3, 26, 17);
        iconStroke(ic, cat, -5, -11, 5, -11);
        break;
    case CAT_SKIN:  // a note
    {
        const float stem[] = {4, -6, 4, 11, 11, 6};
        iconPoly(ic, cat, stem, 3, false, 3);
        iconDot(ic, cat, -1, -7, 11);
    }
        break;
    case CAT_GENERAL:  // sliders
        for (int k = 0; k < 3; k++) iconStroke(ic, cat, -12, 8.f - k * 8, 12, 8.f - k * 8);
        iconDot(ic, cat, -5, 8, 8);
        iconDot(ic, cat, 6, 0, 8);
        iconDot(ic, cat, -1, -8, 8);
        break;
    case CAT_DEV:  // terminal prompt >_ in a frame
    {
        iconRect(ic, cat, 0, 0, 26, 22);
        const float chev[] = {-7, 4.5f, -1.5f, 0, -7, -4.5f};
        iconPoly(ic, cat, chev, 3, false, 2);
        iconStroke(ic, cat, 2, -4.5f, 8.5f, -4.5f);
        break;
    }
    default:  // about: an i in a frame
        iconRect(ic, cat, 0, 0, 24, 24);
        iconDot(ic, cat, 0, 5.5f, 4.5f);
        iconStroke(ic, cat, 0, -7, 0, 0);
        break;
    }
}

static void paintSide(bool snap = false) {
    int n = catCount();
    for (int i = 0; i < n; i++) {
        Obj* l = (Obj*)g_catLabel[i].get();
        if (alive(l)) uiTint(l, rgb(i == g_cat ? C_TEXT : C_MUTED), snap);
        for (int k = 0; k < g_catIconN[i]; k++) {
            Obj* s = (Obj*)g_catIcon[i][k].get();
            if (alive(s)) uiTint(s, rgb(i == g_cat ? C_CLAY : C_MUTED), snap);
        }
    }
    Obj* s = (Obj*)g_sideSel.get();
    if (alive(s) && g_cat >= 0 && g_cat < n) uiGlide(s, g_catPos[g_cat]);
}
static void onCat(void* u) {
    int c = (int)(intptr_t)u;
    if (c == g_cat) return;
    g_cat = c;
    paintSide();
    buildPage(false);
}

static void closePanel(void*) {
    devmodeCancelKeyboard();
    Obj* root = (Obj*)g_root.get();
    uiFadeAway(root, (Obj*)g_card.get());  // fades out (the card shrinking a little), then destroyed
    g_root.clear();
    g_card.clear();
    g_dim.clear();
    g_clawd.clear();
    g_view.clear();
    g_content.clear();
    g_sideSel.clear();
    for (Handle& h : g_catLabel) h.clear();
    clearPage();
    skinLookFree();  // a previewed pack's own pictures
    g_openT = -1;
    songButtonsRepaint();  // the panel can change 练习 / 自动 while song select is underneath
}

bool panelIsOpen() { return g_root.h && alive((Obj*)g_root.get()); }
void panelCloseNow() {
    if (panelIsOpen()) closePanel(nullptr);
}
void panelRefresh() {
    if (panelIsOpen()) buildPage(true);
}
void panelRebuildCard() {
    if (panelIsOpen()) buildCard(true);
}

static void onGuidedForce(void*) { guidedForceExit(); }
void panelGuidedChanged() {
    if (panelIsOpen()) buildCard(true);
}

// The card and everything on it, in g_root. inPlace: it replaces the card on screen (the language switch): no fade,
// no zoom, the page stays where it was scrolled to (the panel closing and opening again blinked the whole screen).
static void buildCard(bool inPlace) {
    Obj* root = (Obj*)g_root.get();
    if (!alive(root)) return;
    float keepY = inPlace ? scrolledY() : 0;
    Obj* old = (Obj*)g_card.get();
    if (alive(old)) destroy(gameObject(old));
    clearPage();
    g_card.clear(), g_clawd.clear(), g_view.clear(), g_content.clear(), g_sideSel.clear();
    for (Handle& h : g_catLabel) h.clear();

    // the card: most of the screen, whatever its shape (room above it for Clawd)
    float cw = canvasW(), ch = canvasH();
    g_cardW = cw - 96 < kMaxCardW ? cw - 96 : kMaxCardW;
    g_cardH = ch - 140;
    Obj* card = newUI("card", root);
    place(card, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, -24}, Vec2{g_cardW, g_cardH});
    g_card.set(card);
    image(card, "border", SPR_ROUND, rgb(C_LINE), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_cardW + 4, g_cardH + 4}, 26);
    image(card, "bg", SPR_ROUND, rgb(C_IVORY), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_cardW, g_cardH}, 24, true);

    // sidebar: rounded on the left only (a plain strip covers its right corners), a hairline beside it
    Obj* side = newUI("side", card);
    place(side, Vec2{0, 1}, Vec2{0, 1}, Vec2{0, 0}, Vec2{kSideW, g_cardH});
    image(side, "bg", SPR_ROUND, rgb(C_SIDE), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{kSideW, g_cardH}, 24);
    image(side, "edge", SPR_SOLID, rgb(C_SIDE), Vec2{1, 0.5f}, Vec2{-15, 0}, Vec2{30, g_cardH});
    image(side, "rule", SPR_SOLID, rgb(C_LINE), Vec2{1, 0.5f}, Vec2{1, 0}, Vec2{2, g_cardH});
    label(side, T("PhiMe 小助手", "PhiMe Assistant"), 27, rgb(C_TEXT), MiddleLeft, true, 26, 30, kSideW - 40, 40);
    label(side, "v" PM_VERSION, 17, rgb(C_MUTED), MiddleLeft, false, 26, 68, kSideW - 40, 26);
    // the capsule under the chosen category (white, a hairline round it), gliding between them
    int nCat = catCount();
    if (g_cat < 0 || g_cat >= nCat) g_cat = 0;
    const float ix = 14, iw = kSideW - 28;
    const bool compactSide = nCat > 5 && g_cardH < 740;
    const float ih = compactSide ? 54.f : 60.f, igap = compactSide ? 4.f : 6.f, top = compactSide ? 112.f : 118.f;
    for (int i = 0; i < nCat; i++) g_catPos[i] = Vec2{ix, -(top + i * (ih + igap))};
    Obj* sel = newUI("selected", side);
    place(sel, Vec2{0, 1}, Vec2{0, 1}, g_catPos[g_cat], Vec2{iw, ih});
    Obj* sb = image(sel, "border", SPR_ROUND, rgb(C_LINE), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{iw, ih}, 15);
    stretch(rt(sb), 0);
    Obj* sf = image(sel, "fill", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{iw, ih}, 14);
    stretch(rt(sf), 2);
    g_sideSel.set(sel);
    for (int i = 0; i < nCat; i++) {
        float y = top + i * (ih + igap);
        Obj* it = box(side, "cat", SPR_SOLID, Color{1, 1, 1, 0}, ix, y, iw, ih, 0, true);
        Obj* ic = newUI("icon", rt(it));
        place(ic, Vec2{0, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{14 + 18, 0}, Vec2{36, 36});
        drawCatIcon(ic, i);
        g_catLabel[i].set(text(rt(it), catName(i), 23, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f},
                               Vec2{14 + 36 + 16, 0}, Vec2{iw - 80, 36}));
        onClick(gameObject(it), nullptr, onCat, (void*)(intptr_t)i);
    }
    Obj* done = box(side, "done", SPR_ROUND, rgb(C_CLAY), ix, g_cardH - 26 - 56, iw, 56, 14, true);
    text(rt(done), T("完成", "Done"), 23, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 1},
         Vec2{iw, 50});
    onClick(gameObject(done), done, closePanel, nullptr);
    if (guidedOn()) {  // the way out if 引导式访问 ever gets stuck
        const float fy = g_cardH - 26 - 56 - 12 - 60;
        label(side, T("如果卡在引导式访问，点这个", "Stuck in guided access? Tap this"), 18, rgb(0xC62828), MiddleCenter, true, ix,
              fy - 34, iw, 28);
        Obj* force = box(side, "forceExit", SPR_ROUND, rgb(0xD32F2F), ix, fy, iw, 60, 14, true);
        text(rt(force), T("强制退出", "Force exit"), 25, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
             Vec2{0, 1}, Vec2{iw, 54});
        onClick(gameObject(force), force, onGuidedForce, nullptr);
    }
    paintSide(true);

    // Clawd on the top edge, hopping now and then
    Obj* clawd = image(card, "clawd", SPR_CLAWD, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, clawdPos(), Vec2{120, 68});
    g_clawd.set(clawd);
    if (!inPlace) g_clawdT = 0;

    buildPageAt(false, keepY);  // (opening: the whole card fades in already)
    if (!inPlace) {
        setScale(card, 0.96f);
        g_openT = 0;
    }
}

static void openPanel(void*) {
    configLoad();
    if (maskPreviewPending()) maskPreviewDisarm("settings panel opened");
    closePanel(nullptr);
    if (g_cat < 0 || g_cat >= catCount()) g_cat = 0;
    g_pvSel = -1;
    Obj* root = overlayCanvas("PhiMeModPanel", 32000);
    g_root.set(root);
    // backdrop, tap outside the card to close
    Obj* dim = image(root, "dim", SPR_SOLID, Color{0.08f, 0.07f, 0.06f, 0.f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
                     Vec2{100, 100}, 0, true);
    stretch(rt(dim), -20);
    onClick(gameObject(dim), nullptr, closePanel, nullptr);
    g_dim.set(dim);
    buildCard(false);
}

// driven by Setting.Update in the settings screen and by the per-frame callback elsewhere: once a frame
static int g_tickFrame = -1;
static void panelTick(bool inRender) {
    if (!g_root.h) return;
    int frame = frameCount();
    if (frame == g_tickFrame) return;
    g_tickFrame = frame;
    Obj* root = (Obj*)g_root.get();
    if (!alive(root)) {  // scene changed under us
        closePanel(nullptr);
        return;
    }
    float dt = unscaledDt();
    if (g_openT >= 0) {  // quiet fade + slight zoom in
        g_openT += dt / 0.18f;
        float e = easeOutCubic(g_openT >= 1 ? 1 : g_openT);
        Obj* card = (Obj*)g_card.get();
        if (alive(card)) setScale(card, 0.96f + 0.04f * e);
        Obj* dim = (Obj*)g_dim.get();
        if (alive(dim)) setColor(dim, Color{0.08f, 0.07f, 0.06f, 0.4f * e});
        if (g_openT >= 1) g_openT = -1;
    }
    if (g_pageT >= 0) {
        g_pageT += dt / 0.16f;
        Obj* pg = (Obj*)g_pageGroup.get();
        if (alive(pg)) setGroupAlpha(pg, easeOutCubic(g_pageT >= 1 ? 1 : g_pageT));
        if (g_pageT >= 1) g_pageT = -1;
    }
    Obj* clawd = (Obj*)g_clawd.get();
    if (alive(clawd)) {
        g_clawdT += dt;
        Vec2 cp = clawdPos();
        setPos(rt(clawd), Vec2{cp.x, cp.y + clawdHop(g_clawdT, 14)});
    }
    float k = dt * 18;
    if (k > 1) k = 1;
    for (int i = 0; i < g_rowCount; i++) {
        ToggleRow& r = g_rows[i];
        float tx = knobTarget(r);
        if (r.knobX != tx) {
            r.knobX += (tx - r.knobX) * k;
            if ((tx - r.knobX) * (tx - r.knobX) < 0.04f) r.knobX = tx;
            paintRow(r, false);
        }
    }
    animTick(dt, inRender);
    stageTick(dt);
    eggTick(dt);
    devmodePanelTick();
}

static void panelFrame(void*) { panelTick(true); }

void panelOpen() {
    onEveryFrame(panelFrame);
    openPanel(nullptr);
    LOG("panel opened from song select");
}

static void addEntry(Obj* setting) {
    Obj* mgr = fld<Obj*>(setting, P.settingItemsManager);
    if (!mgr) return;
    Obj* title = il2cpp_object_new(P.MLTS);
    callm<void>(P.mltsCtor, title);
    callm<void>(P.mltsSet, title, str(T("PhiMe 小助手", "PhiMe Assistant")));
    Obj* action = makeUnityAction(openPanel, nullptr);
    if (!action) return;
    Obj* listeners = action;
    if (P.listenersIsArray) {
        Il2CppArray* arr = newArray(P.UnityAction, 1);
        arrayData(arr)[0] = action;
        listeners = (Obj*)arr;
    }
    callm<Obj*>(P.addButton, mgr, title, listeners);
    if (P.refreshItems) callm<void>(P.refreshItems, mgr);
    LOG("settings entry added");
}

static void hk_Setting_Start(Obj* self, const MethodInfo* m) {
    orig_Setting_Start(self, m);
    configLoad();
    addEntry(self);
    skinSettingStart(self);  // the delay preview's note, click effect and hit sound in the skin
}

static void hk_Setting_Update(Obj* self, const MethodInfo* m) {
    orig_Setting_Update(self, m);
    panelTick(false);
}

bool panelInstall() {
    Il2CppClass* Setting = findClass("", "Setting");
    Il2CppClass* SIM = findClass("", "SettingItemsManager");
    P.MLTS = findClass("Phigros2.Utils.MultiLanguageText", "MultiLanguageTextString");
    P.UnityAction = findClass("UnityEngine.Events", "UnityAction");
    if (!Setting || !SIM || !P.MLTS || !P.UnityAction) return false;
    P.settingItemsManager = fieldOffset(Setting, "settingItemsManager");
    P.addButton = findMethod(SIM, "AddButton", 2);
    P.refreshItems = findMethod(SIM, "RefreshItems", 0);
    P.mltsCtor = findMethod(P.MLTS, ".ctor", 0);
    P.mltsSet = findMethod(P.MLTS, "set_NewString", 1);
    if (P.settingItemsManager < 0 || !P.addButton || !P.mltsCtor || !P.mltsSet) return false;
    P.listenersIsArray = il2cpp_type_get_type(il2cpp_method_get_param(P.addButton, 1)) == IL2CPP_TYPE_SZARRAY;

    const MethodInfo* start = findMethod(Setting, "Start", 0);
    const MethodInfo* update = findMethod(Setting, "Update", 0);
    if (!start || !update) return false;
    hookMethod(start, (void*)hk_Setting_Start, &orig_Setting_Start);
    hookMethod(update, (void*)hk_Setting_Update, &orig_Setting_Update);
    return true;
}
