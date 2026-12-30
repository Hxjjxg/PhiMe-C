// 引导式访问 (Android): the system's screen pinning + immersive bars + side gesture exclusion (android/picker Guided.java).
// Entries: the pause menu's bottom-right pill, 通用 in the panel. Ways out, so nobody gets stuck: the same pill, the
// screen turning off (Guided's receiver, works even if the game hangs), the panel's red 强制退出, the system's own gesture.
// iOS has its own 引导式访问, nothing here.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

#if defined(__APPLE__)
bool guidedAvailable() { return false; }
bool guidedOn() { return false; }
void guidedToggle() {}
void guidedForceExit() {}
void guidedBeforeExternal() {}
bool guidedInstall() { return true; }
void guidedEnsureFrame() {}
void touchDiagLevel(Obj*) {}
#else
#include "jni_lite.h"

enum { G_OFF, G_ASKING, G_ON };
static int g_state = G_OFF;
static bool g_requested = false;  // true only while this mod requested screen pinning
static float g_askT = 0, g_pollT = 0;
static bool g_hint = false;  // the "not on yet" card is up
static JObj g_k = nullptr, mStart, mExtras, mStop, mLeave, mState, mTake, mSetting, mOpen;
static bool g_tried = false;
static Handle g_pause, g_pill, g_pillBg, g_pillText;
static int g_animOff = -1, g_backOff = -1;
typedef void (*PauseFn)(Obj*, const MethodInfo*);
static PauseFn orig_Pause_OnEnable = nullptr;

static bool link(J& j) {
    if (g_k) return true;
    if (g_tried) return false;
    JObj k = jniModClass(j, "phime.Guided");
    if (!k) return false;  // (no activity yet: try again)
    g_tried = true;
    const char* one = "(Landroid/app/Activity;)I";
    mStart = j.staticMethod(k, "start", "(Landroid/app/Activity;)V");
    mStop = j.staticMethod(k, "stop", "(Landroid/app/Activity;Z)V");
    mLeave = j.staticMethod(k, "leave", "(Landroid/app/Activity;)V");
    mState = j.staticMethod(k, "state", one);
    mExtras = j.staticMethod(k, "extras", "(Landroid/app/Activity;)V");
    mTake = j.staticMethod(k, "takeOffReason", one);
    mSetting = j.staticMethod(k, "pinSetting", one);
    mOpen = j.staticMethod(k, "openSettings", one);
    if (j.exc() || !mStart || !mStop || !mLeave || !mState || !mExtras || !mTake || !mSetting || !mOpen) {
        LOG("guided: Java side incomplete");
        return false;
    }
    g_k = k;
    return true;
}

// a static call with the activity (+ a flag); -1 = could not
static int callJ(JObj* m, int flag = -1, bool isVoid = false) {
    J j;
    if (!jniEnv(j) || !link(j) || j.pushFrame(8) != 0) return -1;
    int r = -1;
    if (JObj a = jniActivity(j)) {
        JValue v[2];
        v[0].l = a;
        if (flag >= 0) v[1].z = flag != 0;
        if (isVoid) j.callStaticVoid(g_k, *m, v), r = 0;
        else r = j.callStaticInt(g_k, *m, v);
        if (j.exc()) r = -1;
    }
    j.popFrame();
    return r;
}

bool guidedAvailable() { return pickerAvailable(); }
bool guidedOn() { return g_state == G_ON; }

static void changed() {
    panelGuidedChanged();
}

static void openPinSettings() {
    if (callJ(&mOpen) != 1) saveMessage(T("引导式访问", "Guided access"),
        T("没能打开系统设置。请手动搜索「应用固定」或「屏幕固定」并打开。", "Could not open Settings. Search for App pinning there and turn it on."));
}

static void cardNeedsSetting(const char* body) {
    SaveDialog d{};
    d.title = T("引导式访问", "Guided access");
    d.body = body;
    d.cancel = T("取消", "Cancel");
    d.ok = T("打开系统设置", "Open Settings");
    d.onOk = openPinSettings;
    saveDialog(d);
}

static void request() {
    prefSetInt("PhiMeMod.guidedSeen", 1);
    prefSave();
    if (callJ(&mStart, -1, true) < 0) {
        saveMessage(T("引导式访问", "Guided access"), T("这台设备没能启动屏幕固定。", "Screen pinning could not start on this device."));
        return;
    }
    g_state = G_ASKING;
    g_requested = true;
    g_askT = g_pollT = 0;
    g_hint = false;
    LOG("guided: asked the system to pin");
}

void guidedToggle() {
    if (g_state == G_ASKING) {  // declined a moment ago: ask again
        request();
        return;
    }
    if (g_state == G_ON) {
        guidedForceExit();
        return;
    }
    if (!g_requested && callJ(&mState) > 0) {
        LOG("guided: already pinned externally, leaving it alone");
        saveMessage(T("引导式访问", "Guided access"),
                    T("当前已由系统自行固定屏幕，请使用系统手势退出。",
                      "This app is already pinned by the system. Use the system gesture to unpin."));
        return;
    }
    if (callJ(&mSetting) == 0) {
        LOG("guided: the system's app pinning is off");
        cardNeedsSetting(T("需要先打开系统的「应用固定」（也叫屏幕固定）。\n通常在 设置 → 安全 → 更多安全设置，也可以在设置里直接搜索。打开后回到游戏再点一次。",
                           "Turn on App pinning (screen pinning) first: usually Settings > Security > More, or search for it. Then come back and tap again."));
        return;
    }
    if (prefGetInt("PhiMeMod.guidedSeen", 0)) {
        request();
        return;
    }
    SaveDialog d{};
    d.title = T("引导式访问", "Guided access");
    d.body = T("开启后不会再被上划、下拉状态栏打断。\n接下来系统会询问是否固定此应用，请选择同意。\n\n退出方法：暂停界面右下角的按钮、熄屏，或 PhiMe 小助手里的红色按钮。",
               "Swipes home and the status bar stop interrupting you.\nThe system will ask whether to pin this app: accept.\n\n"
               "To leave: the button at the bottom right of the pause menu, turning the screen off, or the red button in PhiMe Assistant.");
    d.cancel = T("取消", "Cancel");
    d.ok = T("继续", "Continue");
    d.onOk = request;
    saveDialog(d);
}

void guidedForceExit() {
    if (g_state == G_OFF && !g_requested) return;
    callJ(&mStop, 1, true);
    g_state = G_OFF;
    g_requested = false;
    LOG("guided: turned off");
    changed();
}

void guidedBeforeExternal() {
    if (g_state == G_OFF && !g_requested) return;
    callJ(&mStop, 1, true);
    g_state = G_OFF;
    g_requested = false;
    LOG("guided: off for another app");
    changed();
}

static void onPill(void*) { guidedToggle(); }

static void pillDrop() {
    Obj* r = (Obj*)g_pill.get();
    if (alive(r)) uiFadeAway(r);
    g_pill.clear(), g_pillBg.clear(), g_pillText.clear();
}

static void pillPaint() {
    Obj* bg = (Obj*)g_pillBg.get();
    Obj* tx = (Obj*)g_pillText.get();
    if (alive(bg)) setColor(bg, g_state == G_ON ? rgb(0xD97757) : rgb(0x141413, 0.72f));
    if (alive(tx)) setText(tx, g_state == G_ON ? T("引导式访问：开", "Guided access: on")
                               : g_state == G_ASKING ? T("等待系统确认", "Waiting for the system")
                                                     : T("引导式访问：关", "Guided access: off"));
}

static void pillMake() {
    ensureEventSystem();
    Obj* root = overlayCanvas("PhiMeGuided", 31500);
    g_pill.set(root);
    const float w = 290, h = 68;
    Obj* bg = image(root, "pill", SPR_ROUND, rgb(0x141413, 0.72f), Vec2{1, 0}, Vec2{-(w / 2 + 40), h / 2 + 36}, Vec2{w, h}, 22, true);
    g_pillBg.set(bg);
    g_pillText.set(text(rt(bg), "", 25, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 1}, Vec2{w - 20, h}));
    onClick(gameObject(bg), bg, onPill, nullptr);
}

static bool pauseMenuShown() {
    Obj* p = (Obj*)g_pause.get();
    if (!alive(p) || !activeInHierarchy(gameObject(p))) return false;
    if (practiceLevelNow() || replayLevelActive()) return false;
    if (g_animOff >= 0 && fld<Obj*>(p, g_animOff)) return false;  // the resume countdown
    if (g_backOff >= 0 && fld<bool>(p, g_backOff)) return false;  // leaving
    return true;
}

static void askGiveUp() {
    g_hint = false;
    if (g_state != G_ASKING) return;
    callJ(&mStop, 0, true);
    g_state = G_OFF;
    changed();
}
static void askToSettings() {
    askGiveUp();
    openPinSettings();
}

static void guidedFrame(void*) {
    bool show = pauseMenuShown();
    bool have = alive((Obj*)g_pill.get());
    if (show && !have) pillMake();
    if (!show && g_pill.h) pillDrop();
    float dt = unscaledDt();
    g_pollT += dt;
    if (g_state == G_ASKING) g_askT += dt;
    if (g_pollT >= 0.25f) {
        g_pollT = 0;
        int st = callJ(&mState);
        if (g_state == G_OFF) {
            if (g_requested && st == 2) {  // accepted after we stopped waiting (ordinary screen pinning only)
                callJ(&mExtras, -1, true);
                g_state = G_ON;
                LOG("guided: on, accepted late (mode %d)", st);
                changed();
            }
        } else if (g_state == G_ASKING) {
            // FACT (emulator, Android 14): the system's prompt does not take the window focus, so there is no telling
            // "still reading it" from "declined" or "never shown": wait for the result, explain after a few seconds
            if (st == 2) {
                g_state = G_ON;
                LOG("guided: on (mode %d)", st);
                if (g_hint) saveDialogClose();
                g_hint = false;
                changed();
            } else if (g_askT > 6 && !g_hint) {
                g_hint = true;
                LOG("guided: not pinned after 6 s");
                SaveDialog d{};
                d.title = T("引导式访问", "Guided access");
                d.body = T("还没有开启。\n\n看到系统询问：请选择同意（「知道了」或「开始」）。\n选了拒绝：关掉这张卡片，再点一次开启。\n"
                           "没看到询问：需要打开系统的「应用固定」（也叫屏幕固定），通常在 设置 → 安全 → 更多安全设置。",
                           "Not on yet.\n\nIf the system is asking: accept.\nIf you declined: close this card and turn it on again.\n"
                           "If nothing appeared: turn on App pinning, usually under Settings > Security > More.");
                d.cancel = T("关闭", "Close");
                d.ok = T("打开系统设置", "Open Settings");
                d.onCancel = askGiveUp;
                d.onOk = askToSettings;
                saveDialog(d);
            }
        } else if (st == 0) {
            int why = callJ(&mTake);
            callJ(&mStop, 0, true);
            g_state = G_OFF;
            g_requested = false;
            LOG("guided: ended by %s", why == 1 ? "the screen turning off" : "the system");
            changed();
        }
    }
    if (show) pillPaint();
}

static void hk_Pause_OnEnable(Obj* self, const MethodInfo* m) {
    orig_Pause_OnEnable(self, m);
    if (courseClean() || !guidedAvailable()) return;
    g_pause.set(self);
    onEveryFrame(guidedFrame);
}

bool guidedInstall() {
    Il2CppClass* k = findClass("", "Pause");
    const MethodInfo* en = k ? findMethod(k, "OnEnable", 0) : nullptr;
    if (!en) {
        LOG("guided: Pause.OnEnable not found");
        return false;
    }
    g_animOff = fieldOffset(k, "instantiatedContinueAnimation");
    g_backOff = fieldOffset(k, "onBack");
    hookMethod(en, (void*)hk_Pause_OnEnable, &orig_Pause_OnEnable);
    return orig_Pause_OnEnable != nullptr;
}

void guidedEnsureFrame() { onEveryFrame(guidedFrame); }

// ---- 断触 diagnostics: what happens to the fingers during a level ----
// Cancelled = the system took the touch away (a gesture, palm / edge rejection). Vanished = a finger that was down is
// gone without any end. Neither = the game saw every release: the cause is elsewhere (the panel, the driver's limit).
static Handle g_tdLevel;
static int g_tdMax, g_tdCancelled, g_tdVanished, g_tdLines, g_tdPrevN;
static int g_tdPrev[20];

static void touchFrame(void*) {
    if (!g_tdLevel.h) return;
    if (!alive((Obj*)g_tdLevel.get())) {
        LOG("touch: level over: up to %d fingers at once, %d cancelled by the system, %d vanished, guided access %s",
            g_tdMax, g_tdCancelled, g_tdVanished, guidedOn() ? "on" : "off");
        g_tdLevel.clear();
        g_tdPrevN = 0;
        return;
    }
    TouchInfo t[20];
    int n = touches(t, 20), cancelled = 0, edge = 0, vanished = 0;
    if (n > g_tdMax) g_tdMax = n;
    Vec2 s = screenSize();
    float mx = s.x * 0.04f, my = s.y * 0.04f;
    for (int i = 0; i < n; i++) {
        if (t[i].phase != 4) continue;
        cancelled++;
        if (t[i].pos.x < mx || t[i].pos.x > s.x - mx || t[i].pos.y < my || t[i].pos.y > s.y - my) edge++;
    }
    for (int k = 0; k < g_tdPrevN; k++) {
        bool found = false;
        for (int i = 0; i < n && !found; i++) found = t[i].id == g_tdPrev[k];
        if (!found) vanished++;
    }
    g_tdCancelled += cancelled;
    g_tdVanished += vanished;
    if ((cancelled || vanished) && g_tdLines < 20) {
        g_tdLines++;
        LOG("touch: %d cancelled (%d at a screen edge), %d vanished, %d fingers down, at %.2f s in the level",
            cancelled, edge, vanished, n, (double)timeSinceLevelLoad());
    }
    g_tdPrevN = 0;
    for (int i = 0; i < n; i++)
        if (t[i].phase <= 2) g_tdPrev[g_tdPrevN++] = t[i].id;
}

void touchDiagLevel(Obj* pc) {
    if (courseClean()) return;
    if (g_tdLevel.h && g_tdMax)  // a retry: the last level's numbers before they are reset
        LOG("touch: level over: up to %d fingers at once, %d cancelled by the system, %d vanished, guided access %s",
            g_tdMax, g_tdCancelled, g_tdVanished, guidedOn() ? "on" : "off");
    g_tdLevel.clear();
    g_tdLevel.set(pc);
    g_tdMax = g_tdCancelled = g_tdVanished = g_tdLines = g_tdPrevN = 0;
    onEveryFrame(touchFrame);
}
#endif
