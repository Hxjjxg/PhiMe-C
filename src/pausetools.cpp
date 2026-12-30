// Pause menu pills at the bottom left: 转板 (the whole screen turned 180°, for the player on the other side of a tablet
// lying on the table) and, when 设置 → 上隐条 → 暂停界面开关 is on, the 上隐条 switch.
// Many players keep the rotation lock on, so 转板 never waits for the device's sensor:
// iOS = our own 180° transform on Unity's view (with a turning animation; touches follow through UIKit),
// Android (1.6.5) = our own turn too: Unity's surface buffers turned by the compositor + mirrored touches, behind a
// short black dip (see below). Activity.setRequestedOrientation(REVERSE_LANDSCAPE) is only the fallback now: on the
// user's phone it turned nothing unless auto-rotate was on.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

enum { OR_LEFT = 3, OR_RIGHT = 4 };  // UnityEngine.ScreenOrientation

static const MethodInfo* g_getOr = nullptr;
static Handle g_pause, g_root, g_flipBg, g_flipText, g_maskBg, g_maskText;
static bool g_madeMask = false;
static int g_animOff = -1, g_backOff = -1;
typedef void (*PauseFn)(Obj*, const MethodInfo*);
static PauseFn orig_Pause_OnEnable = nullptr;

static bool g_flipped = false;  // our lock is the opposite of where the player started
static int g_want = 0;          // an orientation asked for and not seen yet
static float g_wantT = 0;
static float g_autoAt = -1;     // turned back: hand rotation back to the system after this many seconds

// FACT (libunity.so 4.0.1.2): Screen.orientation's setter icall (RequestOrientation) is stripped; GetScreenOrientation
// and SetOrientationEnabled remain. FACT (emulator, Android 14): SetOrientationEnabled requests nothing (the activity
// stays UNSPECIFIED), hence the platform calls below.
typedef int (*GetOrFn)();
static GetOrFn g_getOrNative = nullptr;

static int orientation() {
    if (g_getOr) return callm<int>(g_getOr);
    return g_getOrNative ? g_getOrNative() : -1;
}

#if defined(__APPLE__)
typedef void* ObjcId;
static struct {
    bool tried, ok;
    ObjcId (*getClass)(const char*);
    void* (*sel)(const char*);
    void* send;
} O;
static bool objcReady() {
    if (!O.tried) {
        O.tried = true;
        O.getClass = (ObjcId(*)(const char*))dlsym(PM_RTLD_DEFAULT, "objc_getClass");
        O.sel = (void* (*)(const char*))dlsym(PM_RTLD_DEFAULT, "sel_registerName");
        O.send = dlsym(PM_RTLD_DEFAULT, "objc_msgSend");
        O.ok = O.getClass && O.sel && O.send;
    }
    return O.ok;
}
static ObjcId msg0(ObjcId o, const char* s) { return o ? ((ObjcId(*)(ObjcId, void*))O.send)(o, O.sel(s)) : nullptr; }
static bool responds(ObjcId o, const char* s) {
    return o && ((bool (*)(ObjcId, void*, void*))O.send)(o, O.sel("respondsToSelector:"), O.sel(s));
}
struct AffineT {
    double a, b, c, d, tx, ty;
};
static ObjcId nsString(const char* s) {
    return ((ObjcId(*)(ObjcId, void*, const char*))O.send)(O.getClass("NSString"), O.sel("stringWithUTF8String:"), s);
}
static ObjcId nsNumber(double v) {
    return ((ObjcId(*)(ObjcId, void*, double))O.send)(O.getClass("NSNumber"), O.sel("numberWithDouble:"), v);
}
// iOS: our own turn, so the device's rotation lock and 引导式访问 do not matter. Unity's whole view (the game, every
// canvas) gets a 180° transform; UIKit's locationInView: undoes it for touches, so judging sees the right places.
// The turn itself is a 0.45 s Core Animation rotation (eases in and out), the model transform is set at once.
static bool iosTurn(bool flipped) {
    if (!objcReady()) return false;
    ObjcId app = msg0(O.getClass("UIApplication"), "sharedApplication");
    ObjcId win = msg0(app, "keyWindow");
    ObjcId view = msg0(msg0(win, "rootViewController"), "view");
    ObjcId layer = msg0(view, "layer");
    ObjcId animK = O.getClass("CABasicAnimation");
    if (!view || !layer || !animK) {
        LOG("pausetools: iOS view not found (window %d, view %d, layer %d)", win != nullptr, view != nullptr, layer != nullptr);
        return false;
    }
    static const double kPi = 3.14159265358979323846;
    AffineT t = flipped ? AffineT{-1, 0, 0, -1, 0, 0} : AffineT{1, 0, 0, 1, 0, 0};
    ((void (*)(ObjcId, void*, AffineT))O.send)(view, O.sel("setTransform:"), t);
    ObjcId anim = ((ObjcId(*)(ObjcId, void*, ObjcId))O.send)(animK, O.sel("animationWithKeyPath:"), nsString("transform.rotation.z"));
    if (anim) {  // always the same way round: 0 -> 180° on, 180° -> 360° back
        ((void (*)(ObjcId, void*, ObjcId))O.send)(anim, O.sel("setFromValue:"), nsNumber(flipped ? 0 : kPi));
        ((void (*)(ObjcId, void*, ObjcId))O.send)(anim, O.sel("setToValue:"), nsNumber(flipped ? kPi : 2 * kPi));
        ((void (*)(ObjcId, void*, double))O.send)(anim, O.sel("setDuration:"), 0.45);
        ObjcId ease = ((ObjcId(*)(ObjcId, void*, ObjcId))O.send)(O.getClass("CAMediaTimingFunction"),
                                                                  O.sel("functionWithName:"), nsString("easeInEaseOut"));
        if (ease) ((void (*)(ObjcId, void*, ObjcId))O.send)(anim, O.sel("setTimingFunction:"), ease);
        ((void (*)(ObjcId, void*, ObjcId, ObjcId))O.send)(layer, O.sel("addAnimation:forKey:"), anim, nsString("PhiMeTurn"));
    }
    return true;
}
static bool release() { return true; }  // (the Android path's; the view transform needs nothing handed back)
#else
#include "jni_lite.h"
// ---- Android: our own turn (1.6.5) ----
// The picture: Unity's SurfaceView buffers are posted with a 180° buffer transform (ANativeWindow_setBuffersTransform,
// API 26+): the compositor turns them, the game renders exactly as before. Re-applied while turned (a recreated
// surface / swapchain, e.g. after the app was in the background, starts at 0 again).
// The touches: Input's GetTouch and mousePosition icalls answer mirrored (W - x, H - y; the delta negated) while
// turned. FACT (il2.py 4.0.1.2): Input.GetTouch, Input.get_touches (= MyInput.get_touches, the game's judging) and
// GetTouch_Injected (PhiOpt, UGUI's input module through BaseInput) all load the one cached icall slot.
enum { TF_ROT180 = 3 };  // ANATIVEWINDOW_TRANSFORM_ROTATE_180 (= FLIP_H | FLIP_V)
typedef void* (*NwFromSurfaceFn)(void* env, JObj surface);
typedef void (*NwReleaseFn)(void* w);
typedef int (*NwSetTfFn)(void* w, int tf);
typedef int (*NwIntFn)(void* w);
static struct {
    bool tried, ok;
    NwFromSurfaceFn fromSurface;
    NwReleaseFn release;
    NwSetTfFn setTf;
    NwIntFn width, height;
} NW;
static bool nwReady() {
    if (NW.tried) return NW.ok;
    NW.tried = true;
    static const char* const libs[] = {"libandroid.so", "libnativewindow.so"};  // (public NDK libraries)
    for (const char* l : libs) {
        void* h = dlopen(l, PM_RTLD_NOW);
        if (!h) continue;
        if (!NW.fromSurface) NW.fromSurface = (NwFromSurfaceFn)dlsym(h, "ANativeWindow_fromSurface");
        if (!NW.release) NW.release = (NwReleaseFn)dlsym(h, "ANativeWindow_release");
        if (!NW.setTf) NW.setTf = (NwSetTfFn)dlsym(h, "ANativeWindow_setBuffersTransform");
        if (!NW.width) NW.width = (NwIntFn)dlsym(h, "ANativeWindow_getWidth");
        if (!NW.height) NW.height = (NwIntFn)dlsym(h, "ANativeWindow_getHeight");
    }
    NW.ok = NW.fromSurface && NW.release && NW.setTf && NW.width && NW.height;
    LOG("pausetools: ANativeWindow API %s (fromSurface %d, setBuffersTransform %d)", NW.ok ? "found" : "MISSING",
        NW.fromSurface != nullptr, NW.setTf != nullptr);
    return NW.ok;
}

// Unity's SurfaceView, found once in the activity's view tree: its Surface (the same Java object for the view's life,
// its native window changes when the surface is made again)
static JObj g_surface = nullptr;  // a global ref
static bool findSurface(J& j) {
    if (j.pushFrame(160) != 0) return false;
    JObj found = nullptr;
    JObj act = jniActivity(j);
    JObj actK = j.findClass("android/app/Activity");
    JObj winK = j.findClass("android/view/Window");
    JObj svK = j.findClass("android/view/SurfaceView");
    JObj vgK = j.findClass("android/view/ViewGroup");
    JObj shK = j.findClass("android/view/SurfaceHolder");
    if (j.exc()) act = nullptr;
    JObj getWin = act ? j.method(actK, "getWindow", "()Landroid/view/Window;") : nullptr;
    JObj getDecor = act ? j.method(winK, "getDecorView", "()Landroid/view/View;") : nullptr;
    JObj count = act ? j.method(vgK, "getChildCount", "()I") : nullptr;
    JObj childAt = act ? j.method(vgK, "getChildAt", "(I)Landroid/view/View;") : nullptr;
    JObj getHolder = act ? j.method(svK, "getHolder", "()Landroid/view/SurfaceHolder;") : nullptr;
    JObj getSurface = act ? j.method(shK, "getSurface", "()Landroid/view/Surface;") : nullptr;
    if (j.exc()) getWin = nullptr;
    JObj win = getWin ? j.callObj(act, getWin, nullptr) : nullptr;
    JObj root = win && !j.exc() && getDecor ? j.callObj(win, getDecor, nullptr) : nullptr;
    if (j.exc()) root = nullptr;
    static const int kQ = 64;
    JObj queue[kQ];
    int qh = 0, qt = 0, views = 0;
    if (root && count && childAt && getHolder && getSurface) queue[qt++] = root;
    while (qh < qt && !found) {  // breadth first: DecorView -> content -> UnityPlayer -> its SurfaceView
        JObj v = queue[qh++];
        views++;
        if (j.isInstance(v, svK)) {
            JObj holder = j.callObj(v, getHolder, nullptr);
            JObj s = holder && !j.exc() ? j.callObj(holder, getSurface, nullptr) : nullptr;
            if (j.exc()) s = nullptr;
            if (s) found = j.globalRef(s);
            continue;
        }
        if (!j.isInstance(v, vgK)) continue;
        int n = j.callInt(v, count, nullptr);
        if (j.exc()) continue;
        for (int i = 0; i < n && qt < kQ; i++) {
            JValue a[1];
            a[0].i = i;
            JObj c = j.callObj(v, childAt, a);
            if (j.exc()) break;
            if (c) queue[qt++] = c;
        }
    }
    j.popFrame();
    if (found) g_surface = found;
    LOG("pausetools: Unity's SurfaceView %s (%d views looked at)", found ? "found" : "NOT found", views);
    return found != nullptr;
}

// 0 = done; else why not (1 no JNI, 2 no SurfaceView, 3 no live surface right now, 4 refused). size = the buffers'
static void* g_nwSeen = nullptr;
static int nwTransform(int tf, bool set, int* bw, int* bh) {
    *bw = *bh = 0;
    J j;
    if (!jniEnv(j)) return 1;
    if (!g_surface && !findSurface(j)) return 2;
    void* w = NW.fromSurface(j.e, g_surface);
    if (j.exc()) w = nullptr;
    if (!w) return 3;
    int r = set ? NW.setTf(w, tf) : 0;
    *bw = NW.width(w);
    *bh = NW.height(w);
    if (set && w != g_nwSeen) {
        g_nwSeen = w;
        LOG("pausetools: window %p (%dx%d): buffer transform %d -> %d", w, *bw, *bh, tf, r);
    }
    NW.release(w);
    return r == 0 ? 0 : 4;
}

typedef void (*GetTouchFn)(int, void*);
typedef void (*MousePosFn)(void*);
static GetTouchFn orig_getTouch = nullptr;
static MousePosFn orig_mousePos = nullptr;
static volatile bool g_mirror = false;
static bool g_touchOk = false;    // both icalls hooked
static float g_mw = 0, g_mh = 0;  // Screen.width / height while mirrored
// UnityEngine.Touch: fingerId 0, position 4, rawPosition 12, positionDelta 20 (il2.py fields Touch)
static void hk_getTouch(int i, void* t) {
    orig_getTouch(i, t);
    if (!g_mirror || !t) return;
    float* f = (float*)((char*)t + 4);
    f[0] = g_mw - f[0], f[1] = g_mh - f[1];
    f[2] = g_mw - f[2], f[3] = g_mh - f[3];
    f[4] = -f[4], f[5] = -f[5];
}
static void hk_mousePos(void* v) {
    orig_mousePos(v);
    if (!g_mirror || !v) return;
    float* f = (float*)v;
    f[0] = g_mw - f[0], f[1] = g_mh - f[1];
}

static int g_own = -1;  // our own turn: -1 not checked yet, 1 yes, 0 no (the system request instead)
static bool ownTurnReady() {
    if (g_own >= 0) return g_own == 1;
    const char* why = nullptr;
    int bw = 0, bh = 0, r = 0;
    Vec2 s = screenSize();
    if (!g_touchOk) why = "touch icalls not hooked";
    else if (!nwReady()) why = "no ANativeWindow API (Android 8+ needed)";
    else if ((r = nwTransform(0, false, &bw, &bh)) != 0) why = r == 2 ? "no SurfaceView" : "no live surface";
    else if ((bw > bh) != (s.x > s.y)) why = "the buffers are pre-rotated (Vulkan pre-transform)";
    g_own = why ? 0 : 1;
    LOG("pausetools: own turn %s (screen %.0fx%.0f, buffers %dx%d)%s%s", g_own ? "ready" : "OFF, system request instead",
        s.x, s.y, bw, bh, why ? ": " : "", why ? why : "");
    return g_own == 1;
}
static bool ownTurn(bool on) {
    Vec2 s = screenSize();
    g_mw = s.x, g_mh = s.y;
    int bw, bh;
    int r = nwTransform(on ? TF_ROT180 : 0, true, &bw, &bh);
    if (r && on) {
        LOG("pausetools: own turn failed (%d)", r);
        return false;
    }
    g_mirror = on;
    return true;
}
static float g_ownTick = 0;
static void ownTurnKeep(float dt) {  // while turned: a new surface / swapchain must not come back upright
    if (g_own != 1 || !g_mirror || (g_ownTick += dt) < 0.25f) return;
    g_ownTick = 0;
    Vec2 s = screenSize();
    if (s.x != g_mw || s.y != g_mh) LOG("pausetools: screen %.0fx%.0f now (was %.0fx%.0f)", s.x, s.y, g_mw, g_mh);
    g_mw = s.x, g_mh = s.y;
    int bw, bh;
    nwTransform(TF_ROT180, true, &bw, &bh);
}

// ---- Android fallback: the system's orientation request ----
static int g_savedReq = -100;  // the activity's requested orientation before our first turn
static int activityOrientation(int set) {  // set >= -1: setRequestedOrientation(set); returns the requested one
    J j;
    if (!jniEnv(j) || j.pushFrame(8) != 0) return -100;
    int r = -100;
    JObj a = jniActivity(j);
    JObj k = a ? j.findClass("android/app/Activity") : nullptr;
    JObj get = k ? j.method(k, "getRequestedOrientation", "()I") : nullptr;
    JObj put = k ? j.method(k, "setRequestedOrientation", "(I)V") : nullptr;
    if (j.exc()) get = put = nullptr;
    if (a && get && put) {
        if (set >= -1) {
            JValue v[1];
            v[0].i = set;
            j.callVoid(a, put, v);
        }
        if (!j.exc()) r = j.callInt(a, get, nullptr);
        if (j.exc()) r = -100;
    }
    j.popFrame();
    return r;
}
// Android ScreenOrientation: LANDSCAPE 0, REVERSE_LANDSCAPE 8 (Unity LandscapeLeft = 0 on a landscape tablet: logged 3 at ROTATION_0)
static bool turnTo(int side) {
    bool hadSaved = g_savedReq != -100;
    int saved = hadSaved ? g_savedReq : activityOrientation(-100);
    if (saved == -100) {
        LOG("pausetools: getRequestedOrientation failed, skipping turn");
        return false;
    }
    int now = activityOrientation(side == OR_RIGHT ? 8 : 0);
    if (now == -100) {
        LOG("pausetools: setRequestedOrientation failed");
        return false;
    }
    if (!hadSaved) g_savedReq = saved;
    return true;
}
static bool release() {
    if (g_savedReq == -100) return true;
    int now = activityOrientation(g_savedReq);
    if (now != g_savedReq) {
        LOG("pausetools: failed to restore requested orientation to %d (got %d)", g_savedReq, now);
        return false;
    }
    LOG("pausetools: requested orientation back to %d", g_savedReq);
    g_savedReq = -100;
    return true;
}
#endif

static void flipNow() {
#if defined(__APPLE__)
    bool to = !g_flipped;
    if (iosTurn(to)) g_flipped = to;
    LOG("pausetools: 转板 %s (own 180 degree view transform)%s", to ? "on" : "back", g_flipped == to ? "" : ", FAILED");
#else
    if (g_want) return;  // still turning
    if (ownTurnReady()) {
        bool to = !g_flipped;
        if (ownTurn(to)) g_flipped = to;
        LOG("pausetools: 转板 %s (own: buffer transform + mirrored touches)%s", to ? "on" : "back",
            g_flipped == to ? "" : ", FAILED");
        return;
    }
    int cur = orientation();
    int to = cur == OR_RIGHT ? OR_LEFT : OR_RIGHT;  // (anything else: LandscapeLeft is the usual one, go right)
    if (!turnTo(to)) return;
    g_autoAt = -1;
    g_want = to;
    g_wantT = 0;
    LOG("pausetools: 转板 %s, orientation %d -> %d%s", g_flipped ? "back" : "on", cur, to, guidedOn() ? " (guided access on)" : "");
#endif
}

// ---- Android: the turning animation, as on iOS (0.45 s, eased, always clockwise) ----
// The compositor turns the buffers at once, so the turn is shown with a picture of the screen: at the end of a frame
// the whole screen (game, pause menu, our pills) is read into a texture; in the next frame it covers everything on a
// top canvas, drawn so that it looks exactly like the screen did; at the end of that frame the buffer transform and the
// touches switch; then the picture turns by 180 degrees and goes, revealing the same screen, turned.
// The switch must land between two presented frames: the frame before it shows the old screen in the old transform,
// the frame after it the picture drawn for the new one. Unity presents a frame on its render thread after the frame's
// end-of-frame callbacks, so the switch happens in an end-of-frame callback, after a 1-pixel ReadPixels (it waits until
// the render thread has done everything queued before it: the previous frame's present included).
// End-of-frame callbacks are coroutines yielding WaitForEndOfFrame: ours is an instance of a game coroutine class whose
// MoveNext is hooked (every other instance passes straight through), started on the Pause component.
// Buffer transform T and the picture's angle a: what the player sees = the picture turned by a + T.
//   turning on (T 0 -> 180): seen 0 -> 180 = a 180 -> 0;   back (T 180 -> 0): seen 180 -> 360 = a 180 -> 0.
static bool inLevelScene();
#if defined(__APPLE__)
static bool animating() { return false; }
static void animTick(float) {}
static void animInstall() {}
#else
enum { AN_IDLE, AN_CAPTURE, AN_CAPTURED, AN_SWITCH, AN_RUN };
static struct {
    Il2CppClass *Tex2D, *Wait, *Enum;
    const MethodInfo *texCtor, *readPixels, *texApply, *rawTex, *startCo, *hideFlags, *waitCtor;
    int enState = -1, enCurrent = -1;
    bool ok;
} AN;
typedef bool (*MoveNextFn)(Obj*, const MethodInfo*);
static MoveNextFn orig_enumMoveNext = nullptr;
static Handle g_anEnum, g_anTex, g_anRoot, g_anPic;
static int g_anState = AN_IDLE, g_anWaits = 0;
static bool g_anTo = false;
static float g_anT = 0;
static bool animating() { return g_anState != AN_IDLE; }

static Obj* newTexture(int w, int h) {
    Obj* tex = il2cpp_object_new(AN.Tex2D);
    int fmt = 3;  // TextureFormat.RGB24
    bool mips = false;
    void* a[] = {&w, &h, &fmt, &mips};
    if (!tex || !invokeSafe(AN.texCtor, tex, a)) return nullptr;
    if (AN.hideFlags) callm<void>(AN.hideFlags, tex, 32);
    return tex;
}
static bool readScreen(Obj* tex, float w, float h) {
    Rect r{0, 0, w, h};
    int zero = 0;
    void* a[] = {&r, &zero, &zero};
    return invokeSafe(AN.readPixels, tex, a);
}
static void animEnd(const char* why) {
    Obj* root = (Obj*)g_anRoot.get();
    if (alive(root)) destroy(gameObject(root));
    Obj* tex = (Obj*)g_anTex.get();
    if (alive(tex)) destroy(tex);
    g_anRoot.clear(), g_anPic.clear(), g_anTex.clear(), g_anEnum.clear();
    g_anState = AN_IDLE;
    if (why) LOG("pausetools: turning animation stopped: %s", why);
}
static void animSwitch() {  // the turn itself (an end-of-frame callback, or the fallback)
    if (ownTurn(g_anTo)) g_flipped = g_anTo;
    LOG("pausetools: 转板 %s (own: buffer transform + mirrored touches, animated)%s", g_anTo ? "on" : "back",
        g_flipped == g_anTo ? "" : ", FAILED");
}
static bool hk_enumMoveNext(Obj* self, const MethodInfo* m) {
    if (!self || self != g_anEnum.get()) return orig_enumMoveNext(self, m);
    int& step = fld<int>(self, AN.enState);
    Obj* wait = il2cpp_object_new(AN.Wait);
    if (wait && AN.waitCtor) invokeSafe(AN.waitCtor, wait);
    fld<Obj*>(self, AN.enCurrent) = wait;
    if (step == 0) {  // StartCoroutine: wait for the end of this frame
        step = 1;
        return wait != nullptr;
    }
    if (step == 1) {  // end of the frame: the screen into a texture
        Vec2 s = screenSize();
        Obj* tex = newTexture((int)s.x, (int)s.y);
        bool ok = tex && readScreen(tex, s.x, s.y) && invokeSafe(AN.texApply, tex);
        if (!ok) {
            if (tex) destroy(tex);
            g_anState = AN_IDLE;
            animSwitch();  // no picture: the turn without the animation
            g_anEnum.clear();
            return false;
        }
        g_anTex.set(tex);
        g_anState = AN_CAPTURED;
        step = 2;
        return true;
    }
    // end of a later frame: once the picture is on screen (drawn for the new transform), switch
    if (g_anState == AN_SWITCH || ++g_anWaits > 10) {
        Obj* one = newTexture(1, 1);
        if (one) {
            readScreen(one, 1, 1);  // (waits for the render thread: the frame before this one is presented)
            destroy(one);
        }
        bool pic = g_anState == AN_SWITCH;
        animSwitch();
        if (pic) {
            g_anState = AN_RUN;
            g_anT = 0;
        } else {
            animEnd("the picture never showed");
        }
        return false;
    }
    return true;
}
static void animStart(bool to) {
    Obj* pause = (Obj*)g_pause.get();
    Obj* en = AN.ok && alive(pause) ? il2cpp_object_new(AN.Enum) : nullptr;
    g_anTo = to;
    g_anWaits = 0;
    if (!en) {
        animSwitch();
        return;
    }
    fld<int>(en, AN.enState) = 0;
    g_anEnum.set(en);
    g_anState = AN_CAPTURE;
    g_anT = 0;
    void* a[] = {en};
    if (!invokeSafe(AN.startCo, pause, a)) {
        animEnd("StartCoroutine failed");
        animSwitch();
    }
}
static void animTick(float dt) {
    if (g_anState == AN_IDLE) return;
    if (g_anState == AN_CAPTURE || g_anState == AN_SWITCH) {  // waiting for an end of frame that may never come
        if ((g_anT += dt) > 1.f) {                           // (the pause menu closed under the coroutine)
            animEnd("no end-of-frame callback");
            if (g_flipped != g_anTo && inLevelScene()) animSwitch();  // (left the level: pauseToolsFrame turns back)
        }
        return;
    }
    if (g_anState == AN_CAPTURED) {  // the picture, over everything, as the screen looks now
        Obj* root = overlayCanvas("PhiMeTurnAnim", 32760);
        if (root) uiShowNow(root);
        float W = canvasW(), H = canvasH(), D = W > H ? W : H;
        Obj* back = root ? image(root, "back", SPR_SOLID, Color{0, 0, 0, 1}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
                                 Vec2{D * 1.3f, D * 1.3f}, 0, true)
                         : nullptr;  // (behind the turning picture's corners; takes the taps meanwhile)
        Obj* pic = back ? rawImage(root, "picture", Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{W, H}) : nullptr;
        if (!pic || !AN.rawTex) {
            if (root) destroy(gameObject(root));
            g_anState = AN_SWITCH;  // (the coroutine switches; the turn just shows without the animation)
            g_anRoot.clear();
            return;
        }
        callm<void>(AN.rawTex, pic, (Obj*)g_anTex.get());
        setEuler(rt(pic), Vec3{0, 0, 180});
        g_anRoot.set(root), g_anPic.set(pic);
        g_anState = AN_SWITCH;
        g_anT = 0;
        return;
    }
    Obj* pic = (Obj*)g_anPic.get();  // AN_RUN
    if (!alive(pic)) {
        animEnd(g_anRoot.h ? "the picture went with the scene" : nullptr);
        return;
    }
    const float kDur = 0.45f;
    g_anT += dt;
    float u = g_anT / kDur;
    if (u >= 1) {
        animEnd(nullptr);
        return;
    }
    float e = u * u * (3 - 2 * u);         // ease in and out
    setEuler(rt(pic), Vec3{0, 0, 180 - 180 * e});  // (decreasing = clockwise, as the iOS turn)
}

// the animation's game classes (iOS turns its own view)
static void animInstall() {
    AN.Tex2D = findClass("UnityEngine", "Texture2D");
    AN.Wait = findClass("UnityEngine", "WaitForEndOfFrame");
    Il2CppClass* raw = findClass("UnityEngine.UI", "RawImage");
    Il2CppClass* mb = findClass("UnityEngine", "MonoBehaviour");
    Il2CppClass* uo = findClass("UnityEngine", "Object");
    if (AN.Tex2D) {
        static const char* const sig[] = {"Int32", "Int32", "TextureFormat", "Boolean"};
        AN.texCtor = findMethodSig(AN.Tex2D, ".ctor", 4, sig);
        AN.readPixels = findMethod(AN.Tex2D, "ReadPixels", 3);
        AN.texApply = findMethod(AN.Tex2D, "Apply", 0);
    }
    AN.rawTex = raw ? findMethod(raw, "set_texture", 1) : nullptr;
    AN.startCo = mb ? findMethod(mb, "StartCoroutine", 1, IL2CPP_TYPE_CLASS) : nullptr;
    AN.hideFlags = uo ? findMethod(uo, "set_hideFlags", 1) : nullptr;
    AN.waitCtor = AN.Wait ? findMethod(AN.Wait, ".ctor", 0) : nullptr;
    // a coroutine class of the game that never runs in a level (the About page's; else the pause menu's own)
    static const char* const hosts[] = {"AboutUs", "Pause"};
    const MethodInfo* mn = nullptr;
    for (const char* h : hosts) {
        Il2CppClass* k = findClass("", h);
        Il2CppClass* d = k ? findNestedPrefix(k, "<StartNextScene>d__") : nullptr;
        mn = d ? findMethod(d, "MoveNext", 0) : nullptr;
        if (!mn) continue;
        AN.Enum = d;
        AN.enState = fieldOffset(d, "<>1__state");
        AN.enCurrent = fieldOffset(d, "<>2__current");
        break;
    }
    bool parts = AN.Tex2D && AN.Wait && AN.texCtor && AN.readPixels && AN.texApply && AN.rawTex && AN.startCo && mn &&
                 AN.enState >= 0 && AN.enCurrent >= 0;
    if (parts) hookMethod(mn, (void*)hk_enumMoveNext, &orig_enumMoveNext);
    AN.ok = parts && orig_enumMoveNext;
    LOG("pausetools: turning animation %s (coroutine %s)", AN.ok ? "ready" : "OFF (the turn is instant)",
        AN.Enum ? il2cpp_class_get_name(AN.Enum) : "none");
}
#endif

static int sceneIndex();
static int g_levelIdx = -1;  // build index of the scene the screen was turned in
static void onFlip(void*) {
    if (animating() || g_want) return;
    if (!g_flipped) {
        g_levelIdx = sceneIndex();
        LOG("pausetools: level scene index %d", g_levelIdx);
    }
#if !defined(__APPLE__)
    if (ownTurnReady()) {
        animStart(!g_flipped);
        return;
    }
#endif
    flipNow();
}

static void onMask(void*) {
    bool on = g_cfg.maskOn && g_cfg.maskPct > 0;
    g_cfg.maskOn = !on;
    if (g_cfg.maskOn && g_cfg.maskPct <= 0) g_cfg.maskPct = 25;
    configSave();
    LOG("pausetools: 上隐条 %s from the pause menu", g_cfg.maskOn ? "on" : "off");
}

static void notTurned() {
    LOG("pausetools: the system did not turn the screen (still %d, wanted %d)", orientation(), g_want);
    if (!release()) g_autoAt = 0.5f;  // never leave a request the system did not follow; retry if activity busy
    g_flipped = false;
    SaveDialog d{};
    d.title = T("转板", "Turn around");
    d.body = T("系统没有把画面转过来。\n请把日志发给开发者。", "The system did not turn the screen.\nPlease send the log to the developer.");
    d.ok = T("好", "OK");
    saveDialog(d);
}

static void turnTick() {
    float dt = unscaledDt();
    animTick(dt);
#if !defined(__APPLE__)
    ownTurnKeep(dt);
#endif
    if (g_want) {
        g_wantT += dt;
        if (orientation() == g_want) {
            g_flipped = !g_flipped;
            LOG("pausetools: screen turned to %d after %.2f s", g_want, g_wantT);
            g_want = 0;
            if (!g_flipped) g_autoAt = 1.0f;  // back where the player started: let the device turn it again later
        } else if (g_wantT > 2.0f) {
            notTurned();
            g_want = 0;
        }
    }
    if (g_autoAt >= 0 && (g_autoAt -= dt) < 0) {
        if (!g_flipped && !g_want) {
            if (release()) {
                g_autoAt = -1;
                LOG("pausetools: orientation handed back to the system");
            } else {
                g_autoAt = 0.5f;  // activity unavailable (e.g. recreating): retry until restored
            }
        } else {
            g_autoAt = -1;
        }
    }
}

// ---- the pills ----
static const float kW = 230, kH = 68, kGap = 16, kMargin = 40, kBottom = 36;

static Handle g_flipMirror;  // Android's own turn: the 转回 pill's spot mirrored (see pillsMake)
static void pillsDrop() {
    Obj* r = (Obj*)g_root.get();
    if (alive(r)) uiFadeAway(r);
    g_root.clear(), g_flipBg.clear(), g_flipText.clear(), g_maskBg.clear(), g_maskText.clear(), g_flipMirror.clear();
}

static Obj* pill(Obj* root, int slot, Handle& bg, Handle& tx, NativeCallback cb) {
    float x = kMargin + kW / 2 + slot * (kW + kGap);
    Obj* b = image(root, slot ? "mask" : "flip", SPR_ROUND, rgb(0x141413, 0.72f), Vec2{0, 0}, Vec2{x, kBottom + kH / 2},
                   Vec2{kW, kH}, 22, true);
    bg.set(b);
    tx.set(text(rt(b), "", 25, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 1},
                Vec2{kW - 20, kH}));
    onClick(gameObject(b), b, cb, nullptr);
    return b;
}

static bool wantMaskPill() {
    return g_cfg.maskPause && !courseClean() && !practiceLevelNow() && !replayLevelActive() && !maskPreviewActive();
}

static void pillsMake() {
    ensureEventSystem();
    Obj* root = overlayCanvas("PhiMePauseTools", 31500);
    g_root.set(root);
    pill(root, 0, g_flipBg, g_flipText, onFlip);
    g_madeMask = wantMaskPill();
    if (g_madeMask) pill(root, 1, g_maskBg, g_maskText, onMask);
#if !defined(__APPLE__)
    // safety for the own turn: should a device not show the buffers turned, the picture stays upright while the touches
    // are mirrored, and the 转回 pill could never be hit. An invisible twin at the mirrored spot (top right) takes that
    // tap; while the turn works, that spot is the far corner for the player across the table (nothing of the pause
    // menu there). Only takes taps while turned.
    if (g_own == 1) {
        float x = kMargin + kW / 2, y = kBottom + kH / 2;
        Obj* m = image(root, "flipMirror", SPR_SOLID, Color{1, 1, 1, 0}, Vec2{1, 1}, Vec2{-x, -y}, Vec2{kW, kH}, 0, true);
        if (m) {
            g_flipMirror.set(m);
            onClick(gameObject(m), m, onFlip, nullptr);
        }
    }
#endif
}

static void pillsPaint() {
    Obj* bg = (Obj*)g_flipBg.get();
    Obj* tx = (Obj*)g_flipText.get();
    if (alive(bg)) setColor(bg, g_flipped ? rgb(0xD97757) : rgb(0x141413, 0.72f));
    if (alive(tx))
        setText(tx, g_want || animating() ? T("转向中", "Turning") : g_flipped ? T("转回", "Turn back") : T("转板", "Turn around"));
    Obj* mirror = (Obj*)g_flipMirror.get();
    if (alive(mirror)) setRaycast(mirror, g_flipped && !animating());
    bool maskOn = g_cfg.maskOn && g_cfg.maskPct > 0;
    bg = (Obj*)g_maskBg.get();
    tx = (Obj*)g_maskText.get();
    if (alive(bg)) setColor(bg, maskOn ? rgb(0xD97757) : rgb(0x141413, 0.72f));
    if (alive(tx)) setText(tx, maskOn ? T("上隐条：开", "Hide bar: on") : T("上隐条：关", "Hide bar: off"));
}

// 转板 lives only inside a level: it is offered in the normal pause menu (not practice / replay / the game's
// challenge mode / the 上隐条 preview, which have no game pause menu or must stay untouched), and the moment the
// active scene is no longer "Level" (back to song select, the result screen) the screen turns back by itself.
// Retry reloads the same scene, so a turned screen stays turned across retries.
// FACT (il2.py, 4.0.1.2): scene names are stripped (no Scene.get_name / GetNameInternal); the build index is left
// (Scene.GetBuildIndexInternal(int handle)), so the level's index is taken when the screen turns.
static const MethodInfo* g_sceneIndex = nullptr;
static int sceneIndex() { return g_sceneIndex ? callm<int>(g_sceneIndex, activeSceneHandle()) : -1; }
static bool inLevelScene() {
    if (!g_sceneIndex || g_levelIdx < 0) return true;  // unknown: never turn back on a guess
    return sceneIndex() == g_levelIdx;
}

static bool pauseMenuShown() {
    Obj* p = (Obj*)g_pause.get();
    if (!alive(p) || !activeInHierarchy(gameObject(p))) return false;
    if (courseClean() || practiceLevelNow() || replayLevelActive() || maskPreviewActive()) return false;
    if (g_animOff >= 0 && alive(fld<Obj*>(p, g_animOff))) return false;  // the resume countdown (a destroyed one = none)
    if (g_backOff >= 0 && fld<bool>(p, g_backOff)) return false;  // leaving
    return true;
}

static void pauseToolsFrame(void*) {
    turnTick();
    if (g_flipped && !g_want && !inLevelScene()) {  // left the level (exit / result screen): turn back
        LOG("pausetools: left the level (scene %d), 转板 back", sceneIndex());
        flipNow();
        g_levelIdx = -1;
    }
    bool show = pauseMenuShown();
    bool have = alive((Obj*)g_root.get());
    if (have && g_madeMask != wantMaskPill()) pillsDrop(), have = false;
    if (show && !have) pillsMake();
    if (!show && g_root.h) pillsDrop();
    if (show) pillsPaint();
}

static void hk_Pause_OnEnable(Obj* self, const MethodInfo* m) {
    orig_Pause_OnEnable(self, m);
    g_pause.set(self);
    onEveryFrame(pauseToolsFrame);
}

bool pausetoolsInstall() {
    Il2CppClass* scr = findClass("UnityEngine", "Screen");
    g_getOr = scr ? findMethod(scr, "get_orientation", 0) : nullptr;
    if (!g_getOr) g_getOrNative = (GetOrFn)il2cpp_resolve_icall("UnityEngine.Screen::GetScreenOrientation");
    Il2CppClass* k = findClass("", "Pause");
    const MethodInfo* en = k ? findMethod(k, "OnEnable", 0) : nullptr;
    bool canGet = g_getOr || g_getOrNative;
    if (!en || !canGet) {
        LOG("pausetools: not installed (Pause.OnEnable %d, Screen orientation get %d)", en != nullptr, canGet);
        return false;
    }
    g_animOff = fieldOffset(k, "instantiatedContinueAnimation");
    g_backOff = fieldOffset(k, "onBack");
    Il2CppClass* sc = findClass("UnityEngine.SceneManagement", "Scene");
    g_sceneIndex = sc ? findMethod(sc, "GetBuildIndexInternal", 1, IL2CPP_TYPE_I4) : nullptr;
    if (!g_sceneIndex) LOG("pausetools: Scene.GetBuildIndexInternal not found: 转板 will not turn back by itself");
#if !defined(__APPLE__)
    // the own turn's mirrored touches (pass-through until a turn: one flag test per call)
    if (Il2CppClass* in = findClass("UnityEngine", "Input")) {
        hookIcall(findMethod(in, "GetTouch_Injected", 2), "UnityEngine.Input::GetTouch_Injected(System.Int32,UnityEngine.Touch&)",
                  (void*)hk_getTouch, &orig_getTouch);
        hookIcall(findMethod(in, "get_mousePosition_Injected", 1),
                  "UnityEngine.Input::get_mousePosition_Injected(UnityEngine.Vector3&)", (void*)hk_mousePos, &orig_mousePos);
    }
    g_touchOk = orig_getTouch && orig_mousePos;  // (both or none: half-mirrored input is worse than the system request)
    if (!g_touchOk) LOG("pausetools: touch icalls not hooked: 转板 uses the system request");
#endif
    animInstall();
    hookMethod(en, (void*)hk_Pause_OnEnable, &orig_Pause_OnEnable);
    LOG("pausetools: ready");  // (no Screen call here: this is the init thread)
    return orig_Pause_OnEnable != nullptr;
}
