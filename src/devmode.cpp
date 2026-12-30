// 开发者模式 (developer mode): hidden until unlocked via 关于 -> 开发者模式 with a token.
// Zero extra per-frame work and nothing visible while locked.
// Once unlocked (pref PhiMeMod.devMode = 1):
//   - Corner FPS overlay everywhere (menus + play): 0.5 s average FPS, current frame mspf + 0.5 s max mspf.
//   - Recording mode (filming, hidden in game challenge mode):
//       * Big FPS + mspf on the top layer, over the chart and the game UI (score font), 3-step opacity
//         0.30 / 0.55 / 0.80 (default 0.55), updated ~4x/s.
//       * Full-screen red stutter flash (alpha 0.35 -> 0 over 0.4 s, cooldown 0.15 s, auto max(25, 2*median60) or
//         fixed 20/33/50/100 ms), under PhiMe's overlay canvases.
//       * Frame log: every played frame -> <mod folder>/devrec-<unix time>.csv + a "devrec:" summary log line
//         (avg / 1 % low fps, frames over 33 / 50 / 100 ms, flashes), PhiOpt's state in the header.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

static struct {
    Il2CppClass *SC, *CG;
    int pcPlaying, pcLi, liOver, scScore, pcNow;
    bool kbLooked;
    const MethodInfo *kbOpen, *kbGetText, *kbStatus, *kbSetActive;
} D;

// ======================= unlock token =======================
static const char kDevToken[] = ""; // No unlock token is embedded in the public source export.
static Handle g_kb;

static bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static bool tokenMatches(const char* raw) {
    if (!raw) return false;
    const char* s = raw;
    while (*s && isSpace(*s)) s++;
    const char* e = s + strlen(s);
    while (e > s && isSpace(e[-1])) e--;
    size_t len = (size_t)(e - s);
    size_t want = sizeof(kDevToken) - 1;
    if (!want || len != want) return false;
    for (size_t i = 0; i < want; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
        if (c != kDevToken[i]) return false;
    }
    return true;
}

static bool hasNonSpace(const char* s) {
    if (!s) return false;
    for (; *s; s++)
        if (!isSpace(*s)) return true;
    return false;
}

static void kbLook() {
    if (D.kbLooked) return;
    D.kbLooked = true;
    Il2CppClass* k = findClass("UnityEngine", "TouchScreenKeyboard");
    D.kbOpen = k ? findMethod(k, "Open", 5) : nullptr;
    D.kbGetText = k ? findMethod(k, "get_text", 0) : nullptr;
    D.kbStatus = k ? findMethod(k, "get_status", 0) : nullptr;
    D.kbSetActive = k ? findMethod(k, "set_active", 1) : nullptr;
    LOG("devmode: keyboard %s", D.kbOpen && D.kbGetText && D.kbStatus ? "ready" : "MISSING");
}

static void devmodeFrame(void*);
static bool g_frameReg = false;
static void ensureFrameCb() {
    if (!g_cfg.devMode || g_frameReg) return;
    g_frameReg = true;
    onEveryFrame(devmodeFrame);
}

void devmodeConfigured() {
    if (g_cfg.devMode) ensureFrameCb();
}

void devmodePromptUnlock() {
    if (g_cfg.devMode) return;
    kbLook();
    if (!D.kbOpen || !D.kbGetText || !D.kbStatus) {
        saveMessage(T("开发者模式", "Developer mode"), T("无法打开系统键盘。", "Could not open the system keyboard."));
        return;
    }
    if (g_kb.h) return;
    Obj* kb = callm<Obj*>(D.kbOpen, str(""), 0 /* Default */, false, false, false);
    if (!kb) {
        LOG("devmode: TouchScreenKeyboard.Open returned null");
        saveMessage(T("开发者模式", "Developer mode"), T("无法打开系统键盘。", "Could not open the system keyboard."));
        return;
    }
    g_kb.set(kb);
}

void devmodeCancelKeyboard() {
    Obj* kb = (Obj*)g_kb.get();
    if (kb && D.kbSetActive) callm<void>(D.kbSetActive, kb, false);
    g_kb.clear();
}

void devmodePanelTick() {
    if (!g_kb.h) return;
    Obj* kb = (Obj*)g_kb.get();
    if (!kb || !D.kbStatus || !D.kbGetText) {
        g_kb.clear();
        return;
    }
    int st = callm<int>(D.kbStatus, kb);  // 0 Visible, 1 Done, 2 Canceled, 3 LostFocus
    if (st == 0) return;
    char buf[128] = {0};
    utf8(callm<Il2CppString*>(D.kbGetText, kb), buf, sizeof buf);
    g_kb.clear();
    if (st == 2 || (st != 1 && !hasNonSpace(buf))) {
        memset(buf, 0, sizeof buf);
        return;
    }
    bool ok = tokenMatches(buf);
    memset(buf, 0, sizeof buf);
    if (ok) {
        g_cfg.devMode = true;
        configSave();
        ensureFrameCb();
        LOG("devmode: unlocked");
        panelRebuildCard();
        saveMessage(T("开发者模式", "Developer mode"),
                    T("已解锁，左侧已显示「开发者」页面。", "Unlocked. The Developer tab is now in the sidebar."));
    } else {
        LOG("devmode: wrong token");
        saveMessage(T("开发者模式", "Developer mode"), T("口令不正确。", "Invalid token."));
    }
}

// ======================= PhiOpt (its own settings page now; we only read its state) =======================
// PhiOpt_Describe (PhiOpt's opt_ui.cpp) writes its state for the frame log. Android: PhiOpt's loader dlopens it
// without RTLD_GLOBAL, so the default lookup does not see it (seen on the emulator); an already loaded library is
// found by its soname with RTLD_NOLOAD (loads nothing new).
typedef int (*PhiOptDescribeFn)(char*, int);
static void phiOptDescribe(char* out, int cap) {
    void* f = dlsym(PM_RTLD_DEFAULT, "PhiOpt_Describe");
    void* claim = dlsym(PM_RTLD_DEFAULT, "PhiOpt_Claim");
    if (!f) {
        void* h = dlopen("libPhiOpt.so", PM_RTLD_NOW | PM_RTLD_NOLOAD);
        if (h) f = dlsym(h, "PhiOpt_Describe"), claim = claim ? claim : dlsym(h, "PhiOpt_Claim");
    }
    if (f && ((PhiOptDescribeFn)f)(out, cap) > 0) return;
    snprintf(out, (size_t)cap, claim ? "PhiOpt loaded (older build, state unknown)" : "PhiOpt NOT loaded");
}

// ======================= runtime frame stats & overlays =======================
static constexpr int kRingN = 256;
static float g_ring[kRingN];
static int g_ringPos = 0, g_ringCount = 0;
static int g_lastFrame = -1;

// corner FPS overlay
static Handle g_fpsRoot, g_fpsText;
static float g_fpsTimer = 0;

// in-level state (recording mode)
static Handle g_pc;
static Handle g_bgRoot, g_bgBig, g_bgSub;
static int g_bgUnder = 0, g_bgTry = 0, g_bgAlphaShown = -1;
static bool g_bgHasScoreFont = false;
static float g_bgTimer = 0;

static Handle g_flashRoot, g_flashImg;
static float g_lvlRing[60];
static int g_lvlPos = 0, g_lvlSamples = 0;
static float g_lvlWarmup = 0;
static float g_flashAlpha = 0, g_flashCooldown = 0;
static bool g_flashHit = false;  // a flash started this frame

// ---- recording mode's frame log (for the promo video's numbers and frame-time line) ----
// Every played frame of a level (music running, not over): song time, frame time, flash. Written at the level's end
// (or when it is left) to <mod folder>/devrec-<unix time>.csv, with the PhiOpt state of that level in its header,
// and summed up in one "devrec:" log line.
struct RecFrame {
    float t, ms;
    unsigned char flash;
};
static RecFrame* g_rec = nullptr;
static int g_recN = 0, g_recCap = 0;
static bool g_recDone = false;  // this level's log is written
static char g_recHead[600];

static void recBegin();
static void recFlush(const char* why) {
    if (g_recN < 30) {  // nothing worth a file (a level left at once)
        g_recN = 0;
        return;
    }
    const char* dir = modFolderPath();
    double sum = 0;
    float mx = 0;
    int over33 = 0, over50 = 0, over100 = 0, flashes = 0;
    static int hist[512];  // 0.5 ms bins up to 256 ms: the 1 % slowest frames
    memset(hist, 0, sizeof hist);
    for (int i = 0; i < g_recN; i++) {
        float ms = g_rec[i].ms;
        sum += ms;
        mx = ms > mx ? ms : mx;
        over33 += ms > 33.4f;
        over50 += ms > 50;
        over100 += ms > 100;
        flashes += g_rec[i].flash;
        int b = (int)(ms * 2);
        hist[b < 0 ? 0 : b > 511 ? 511 : b]++;
    }
    int want = g_recN / 100, acc = 0, p99b = 511;
    for (int b = 511; b >= 0; b--) {
        acc += hist[b];
        if (acc > want) {
            p99b = b;
            break;
        }
    }
    float avgFps = sum > 0 ? (float)(g_recN * 1000.0 / sum) : 0, low1 = p99b > 0 ? 2000.f / p99b : 0;
    char path[512] = "";
    long stamp = (long)time(nullptr);
    bool ok = false;
    if (dir && dir[0]) {
        snprintf(path, sizeof path, "%s/devrec-%ld.csv", dir, stamp);
        int cap = (int)strlen(g_recHead) + 64 + g_recN * 28;
        char* b = (char*)malloc(cap);
        if (b) {
            int n = snprintf(b, cap, "%s# frames %d, avg fps %.1f, 1%% low fps %.1f, max %.1f ms, flashes %d\n"
                                     "frame,song_s,frame_ms,flash\n",
                             g_recHead, g_recN, avgFps, low1, mx, flashes);
            for (int i = 0; i < g_recN && n < cap - 40; i++)
                n += snprintf(b + n, cap - n, "%d,%.4f,%.2f,%d\n", i, g_rec[i].t, g_rec[i].ms, g_rec[i].flash);
            int fd = open(path, PM_O_REPLACE, 0644);
            ok = fd >= 0 && write(fd, b, n) == n;
            if (fd >= 0) close(fd);
            free(b);
        }
    }
    LOG("devrec: %s - %d frames, %.1f s, avg %.1f fps, 1%% low %.1f fps, max %.1f ms, > 33 ms %d, > 50 ms %d, > 100 ms "
        "%d, flashes %d; %s %s",
        why, g_recN, sum / 1000, avgFps, low1, mx, over33, over50, over100, flashes, ok ? "written" : "NOT written",
        path);
    g_recN = 0;
}
static void recBegin() {
    g_recN = 0;
    g_recDone = false;
    char opt[360];
    phiOptDescribe(opt, sizeof opt);
    int n = snprintf(g_recHead, sizeof g_recHead, "# PhiMe %s devrec, %s", PM_VERSION, opt);
    if (n < (int)sizeof g_recHead - 60)
        snprintf(g_recHead + n, sizeof g_recHead - n, "\n# stutter flash %s, threshold %s%d ms\n",
                 g_cfg.devStutter ? "on" : "off", g_cfg.devStutterMs > 0 ? "" : "auto, at least ",
                 g_cfg.devStutterMs > 0 ? g_cfg.devStutterMs : 25);
    LOG("devrec: level start, %s", g_recHead + 2);
}
static void recFrame(Obj* pc, float ms, bool playing, bool over) {
    if (g_recDone) return;
    if (over) {
        recFlush("level over");
        g_recDone = true;
        return;
    }
    if (!playing || ms <= 0) return;
    if (g_recN == g_recCap) {
        int cap = g_recCap ? g_recCap * 2 : 16384;
        if (cap > 1 << 20) return;  // > 2 h at 120 fps: stop growing
        RecFrame* r = (RecFrame*)realloc(g_rec, sizeof(RecFrame) * cap);
        if (!r) return;
        g_rec = r;
        g_recCap = cap;
    }
    float t = D.pcNow >= 0 ? fld<float>(pc, D.pcNow) : 0;
    g_rec[g_recN++] = RecFrame{t, ms, (unsigned char)(g_flashHit ? 1 : 0)};
}

static void noRaycast(Obj* root) {
    if (!alive(root) || !D.CG) return;
    Obj* cg = getComponent(gameObject(root), D.CG);
    if (alive(cg)) setBlocksRaycasts(cg, false);
}

static void dropHandleRoot(Handle& root) {
    Obj* r = (Obj*)root.get();
    if (alive(r)) destroy(gameObject(r));
    root.clear();
}

static void clearLevelVisuals() {
    dropHandleRoot(g_bgRoot);
    g_bgBig.clear();
    g_bgSub.clear();
    g_bgUnder = 0;
    g_bgTry = 0;
    g_bgAlphaShown = -1;
    g_bgHasScoreFont = false;
    g_bgTimer = 0;
    dropHandleRoot(g_flashRoot);
    g_flashImg.clear();
    g_flashAlpha = 0;
    g_flashCooldown = 0;
}

static char g_lastFpsStr[64], g_lastBigStr[32], g_lastSubStr[32];  // what the texts show now (setTextCached)

static void buildCornerFps() {
    g_lastFpsStr[0] = 0;
    Obj* root = overlayCanvas("PhiMeDevFps", 30200);
    noRaycast(root);
    g_fpsRoot.set(root);
    // bottom centre: the corners hold the pause button / score / song name / level in play and the import button
    // (private) in the song select
    const float w = 380, h = 38;
    Obj* pill = image(root, "pill", SPR_ROUND, rgb(0x141413, 0.72f), Vec2{0.5f, 0}, Vec2{0, 10 + h / 2},
                      Vec2{w, h}, 12, false);
    Obj* t = text(rt(pill), "FPS --  ·  -- ms", 19, rgb(0xFFFFFF, 0.95f), MiddleCenter, true, Vec2{0.5f, 0.5f},
                  Vec2{0.5f, 0.5f}, Vec2{0, 1}, Vec2{w - 20, h});
    g_fpsText.set(t);
    g_fpsTimer = 1.f;  // populate on this frame
}

static Obj* findScoreFont() {
    if (!D.SC || D.scScore < 0) return nullptr;
    Obj* sc = findObjectOfType(D.SC);
    Obj* score = alive(sc) ? fld<Obj*>(sc, D.scScore) : nullptr;
    return alive(score) ? textFont(score) : nullptr;
}

static void applyBgScoreFont() {
    if (g_bgHasScoreFont) return;
    Obj* f = findScoreFont();
    if (!f) return;
    Obj* big = (Obj*)g_bgBig.get();
    Obj* sub = (Obj*)g_bgSub.get();
    if (alive(big)) setTextFont(big, f);
    if (alive(sub)) setTextFont(sub, f);
    g_bgHasScoreFont = true;
}

static void buildBgFps() {
    g_lastBigStr[0] = g_lastSubStr[0] = 0;
    // the top layer (over the chart, the red flash and the game UI; under PhiMe's own FPS pill and dialogs), so the
    // numbers stay readable in a recording whatever the chart draws
    Obj* root = overlayCanvas("PhiMeDevBgFps", 30150);
    noRaycast(root);
    g_bgRoot.set(root);
    float h = canvasH();
    int size = (int)(h * 0.26f);
    int subSize = (int)(h * 0.085f);
    float alpha = g_cfg.devBgAlpha / 100.f;
    Color c = Color{1, 1, 1, alpha};
    Obj* big = text(root, "", size, c, MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, size * 0.14f},
                    Vec2{h * 2.0f, size * 1.35f});
    Obj* sub = text(root, "", subSize, c, MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
                    Vec2{0, -size * 0.56f}, Vec2{h * 1.4f, subSize * 1.5f});
    g_bgBig.set(big);
    g_bgSub.set(sub);
    g_bgHasScoreFont = false;
    applyBgScoreFont();
    g_bgUnder = 0;
    g_bgTry = 0;
    g_bgAlphaShown = g_cfg.devBgAlpha;
    g_bgTimer = 1.f;
    g_bgUnder = 1;  // nothing to place: shown at once
}

static void buildFlash() {
    Obj* root = overlayCanvas("PhiMeDevFlash", 550);
    noRaycast(root);
    g_flashRoot.set(root);
    Obj* img = image(root, "red", SPR_SOLID, Color{0.92f, 0.08f, 0.08f, 0.f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
                     Vec2{100, 100}, 0, false);
    stretch(rt(img), -20);
    setActive(gameObject(img), false);
    g_flashImg.set(img);
}

static float medianOf(const float* src, int n) {
    float a[60];
    if (n <= 0) return 0;
    if (n > 60) n = 60;
    for (int i = 0; i < n; i++) a[i] = src[i];
    // insertion sort on <= 60 floats: tiny, allocation-free, fast
    for (int i = 1; i < n; i++) {
        float v = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > v) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = v;
    }
    return (n & 1) ? a[n / 2] : 0.5f * (a[n / 2 - 1] + a[n / 2]);
}

// setText rebuilds the text mesh: skip it when the string did not change (the tool must not cost frames itself)
static void setTextCached(Obj* t, char* last, int cap, const char* s) {
    if (!alive(t) || strcmp(last, s) == 0) return;
    snprintf(last, cap, "%s", s);
    setText(t, s);
}
static void devmodeFrame(void*) {
    if (!g_cfg.devMode || courseClean()) return;
    int fc = frameCount();
    if (fc == g_lastFrame) return;
    g_lastFrame = fc;

    bool wantFps = g_cfg.devFps;
    bool wantRec = g_cfg.devRec && (g_cfg.devBgFps || g_cfg.devStutter);
    if (!wantFps && !wantRec) {
        if (g_fpsRoot.h) dropHandleRoot(g_fpsRoot), g_fpsText.clear();
        if (g_bgRoot.h || g_flashRoot.h) clearLevelVisuals();
        return;
    }

    float dt = unscaledDt();
    float wdt = dt <= 0.f ? 0.f : dt > 2.f ? 2.f : dt;
    if (wdt > 0.f) {
        g_ring[g_ringPos] = wdt;
        g_ringPos = (g_ringPos + 1) % kRingN;
        if (g_ringCount < kRingN) g_ringCount++;
    }

    // 0.5 s rolling window: average FPS and max mspf
    float sum = 0.f, maxDt = wdt;
    int cnt = 0;
    for (int i = 0; i < g_ringCount; i++) {
        int idx = (g_ringPos - 1 - i + kRingN) % kRingN;
        float v = g_ring[idx];
        sum += v;
        if (v > maxDt) maxDt = v;
        cnt++;
        if (sum >= 0.5f) break;
    }
    int avgFps = sum > 1e-5f ? (int)(cnt / sum + 0.5f) : 0;
    float curMs = (dt > 0.f ? dt : 0.f) * 1000.f;
    float maxMs = maxDt * 1000.f;

    // ---- 2a. corner FPS overlay (everywhere) ----
    if (!wantFps) {
        if (g_fpsRoot.h) dropHandleRoot(g_fpsRoot), g_fpsText.clear();
    } else {
        if (!alive((Obj*)g_fpsRoot.get())) buildCornerFps();
        g_fpsTimer += wdt;
        if (g_fpsTimer >= 0.15f) {
            g_fpsTimer = 0.f;
            char buf[64];
            snprintf(buf, sizeof buf, "FPS %d  ·  %.1f ms  max %.1f", avgFps, curMs, maxMs);
            setTextCached((Obj*)g_fpsText.get(), g_lastFpsStr, sizeof g_lastFpsStr, buf);
        }
    }

    // ---- 2c. recording mode (in level only) ----
    g_flashHit = false;
    Obj* pc = (Obj*)g_pc.get();
    if (!pc || !alive(pc)) {
        if (g_pc.h) g_pc.clear();
        if (g_recN) recFlush("level left");
        if (g_bgRoot.h || g_flashRoot.h) clearLevelVisuals();
        return;
    }
    if (!g_cfg.devRec) {
        g_recN = 0;
        if (g_bgRoot.h || g_flashRoot.h) clearLevelVisuals();
        return;
    }

    // background big FPS
    if (!g_cfg.devBgFps) {
        if (g_bgRoot.h) dropHandleRoot(g_bgRoot), g_bgBig.clear(), g_bgSub.clear(), g_bgUnder = 0;
    } else {
        if (!alive((Obj*)g_bgRoot.get())) buildBgFps();
        Obj* bgRoot = (Obj*)g_bgRoot.get();
        if (alive(bgRoot)) {
            if (!g_bgHasScoreFont && (g_bgTry++ % 10 == 0)) applyBgScoreFont();  // the HUD may come a bit later
            if (g_bgUnder != 0) {
                if (g_bgAlphaShown != g_cfg.devBgAlpha) {
                    g_bgAlphaShown = g_cfg.devBgAlpha;
                    Color c = Color{1, 1, 1, g_cfg.devBgAlpha / 100.f};
                    Obj* big = (Obj*)g_bgBig.get();
                    Obj* sub = (Obj*)g_bgSub.get();
                    if (alive(big)) setColor(big, c);
                    if (alive(sub)) setColor(sub, c);
                }
                g_bgTimer += wdt;
                if (g_bgTimer >= 0.25f) {  // ~4x per second
                    g_bgTimer = 0.f;
                    char b[32];
                    snprintf(b, sizeof b, "%d", avgFps);
                    setTextCached((Obj*)g_bgBig.get(), g_lastBigStr, sizeof g_lastBigStr, b);
                    snprintf(b, sizeof b, "%.1f ms", curMs);
                    setTextCached((Obj*)g_bgSub.get(), g_lastSubStr, sizeof g_lastSubStr, b);
                }
            }
        }
    }

    // stutter red flash
    if (!g_cfg.devStutter) {
        if (g_flashRoot.h) dropHandleRoot(g_flashRoot), g_flashImg.clear();
        g_flashAlpha = 0.f;
    } else {
        if (!alive((Obj*)g_flashRoot.get())) buildFlash();
        bool playing = D.pcPlaying >= 0 ? fld<bool>(pc, D.pcPlaying) : true;
        Obj* li = D.pcLi >= 0 ? fld<Obj*>(pc, D.pcLi) : nullptr;
        bool over = li && D.liOver >= 0 && fld<bool>(li, D.liOver);
        Obj* img = (Obj*)g_flashImg.get();
        if (!playing || over) {
            g_flashAlpha = 0.f;
            if (alive(img) && activeSelf(gameObject(img))) setActive(gameObject(img), false);
        } else {
            g_lvlWarmup += (dt > 0.1f ? 0.1f : dt > 0.f ? dt : 0.f);
            bool triggered = false;
            if (dt > 0.f && g_lvlWarmup >= 0.6f && g_lvlSamples >= 15) {
                float thresh = g_cfg.devStutterMs > 0 ? (float)g_cfg.devStutterMs : 0.f;
                if (thresh <= 0.f) {
                    float med = medianOf(g_lvlRing, g_lvlSamples);
                    thresh = med * 2.f;
                    if (thresh < 25.f) thresh = 25.f;
                }
                if (curMs > thresh && g_flashCooldown <= 0.f) {
                    g_flashAlpha = 0.35f;
                    g_flashCooldown = 0.15f;
                    triggered = true;
                    g_flashHit = true;
                }
            }
            if (dt > 0.f) {
                g_lvlRing[g_lvlPos] = curMs;
                g_lvlPos = (g_lvlPos + 1) % 60;
                if (g_lvlSamples < 60) g_lvlSamples++;
            }
            if (!triggered) {
                if (g_flashCooldown > 0.f) g_flashCooldown -= (dt > 0.f ? dt : 0.f);
                if (g_flashAlpha > 0.f) {
                    float fdt = dt > 0.05f ? 0.05f : dt > 0.f ? dt : 0.f;
                    g_flashAlpha -= 0.35f * (fdt / 0.4f);
                    if (g_flashAlpha < 0.001f) g_flashAlpha = 0.f;
                }
            }
            if (alive(img)) {
                Obj* go = gameObject(img);
                if (g_flashAlpha > 0.001f) {
                    if (!activeSelf(go)) setActive(go, true);
                    setColor(img, Color{0.92f, 0.08f, 0.08f, g_flashAlpha});
                } else if (activeSelf(go)) {
                    setActive(go, false);
                }
            }
        }
    }

    // the frame log
    bool playing = D.pcPlaying >= 0 ? fld<bool>(pc, D.pcPlaying) : true;
    Obj* li = D.pcLi >= 0 ? fld<Obj*>(pc, D.pcLi) : nullptr;
    bool over = li && D.liOver >= 0 && fld<bool>(li, D.liOver);
    recFrame(pc, curMs, playing, over);
}

void devmodeLevelStart(Obj* progressControl) {
    if (!g_cfg.devMode || courseClean()) return;
    ensureFrameCb();
    if (g_recN) recFlush("next level");  // (a retry: the old ProgressControl may still be alive)
    if (g_cfg.devRec) recBegin();
    g_pc.set(progressControl);
    // old scene canvases died with the previous scene; reset handles & per-level stutter stats
    g_bgRoot.clear();
    g_bgBig.clear();
    g_bgSub.clear();
    g_bgUnder = 0;
    g_bgTry = 0;
    g_bgAlphaShown = -1;
    g_bgHasScoreFont = false;
    g_bgTimer = 0;
    g_flashRoot.clear();
    g_flashImg.clear();
    g_lvlPos = 0;
    g_lvlSamples = 0;
    g_lvlWarmup = 0;
    g_flashAlpha = 0;
    g_flashCooldown = 0;
}

bool devmodeInstall() {
    Il2CppClass* PC = findClass("", "ProgressControl");
    Il2CppClass* LI = findClass("", "LevelInformation");
    D.SC = findClass("", "ScoreControl");
    D.CG = findClass("UnityEngine", "CanvasGroup");
    D.pcPlaying = PC ? fieldOffset(PC, "isPlaying") : -1;
    D.pcNow = PC ? fieldOffset(PC, "nowTime") : -1;
    D.pcLi = PC ? fieldOffset(PC, "levelInformation") : -1;
    D.liOver = LI ? fieldOffset(LI, "levelOver") : -1;
    D.scScore = D.SC ? fieldOffset(D.SC, "score") : -1;
    return true;
}
