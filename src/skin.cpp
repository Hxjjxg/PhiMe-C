// Phira-format skins (resource packs): note sprites and hit effects. Hit sounds are not replaced yet.
//
// The pack (a .zip) is checked by skinpack.cpp and kept as <mod folder>/skin.zip. Its PNGs become textures once
// (ImageConversion.LoadImage); sprites are cut from them with the same world size as the game's own:
//   - notes: the game's sprites are learned from the notes themselves (ClickControl / DragControl / FlickControl
//     ._spriteRenderer, HoldControl head / body / end renderers) and from the judge lines' multi-hit (HL) sprite
//     fields. Each original sprite maps to a skin sprite with pixelsPerUnit = skin width x original ppu / original
//     width (same width on screen, the skin's own aspect). A hold body is a centre slice of the atlas' middle part,
//     as tall as the game's body sprite (the game stretches it to the hold's length).
//   - hit effects: a clone of ScoreControl.perfectJudge / goodJudge (critical.cpp's Instantiate hook calls
//     skinOnClone) gets its sprite renderers switched off and a frame animation of hit_fx.png on top, tinted with
//     colorPerfect / colorGood, as wide as the game's effect sprite x hitFxScale.
// While a skin is on, Critical Perfect is off (skins have no gold / orange variants).
#include "mod.h"
#include "skinpack.h"
#include "skin_retire.h"

using namespace il2cpp;
using namespace unity;

static struct {
    bool ok;
    Il2CppClass *Texture2D, *Byte, *SR, *Renderer, *HoldC, *ClickC, *DragC, *FlickC;
    const MethodInfo *texCtor, *loadImage, *texWrap, *spriteCreate, *spRect, *spPPU, *spPivot;
    const MethodInfo *srGetSprite, *srSetSprite, *srSetColor, *rEnabled, *rGetOrder, *rSetOrder, *rGetLayer,
        *rSetLayer, *lossy, *hideFlags, *goGetLayer, *goSetLayer, *rGetShared, *rSetShared, *rGetMat, *matHas, *matSetColor, *srDrawMode, *srSize, *trGetLocal, *trSetLocal, *getPixels, *setPixels, *texApply, *imgSprite, *imgGetSprite;
    Il2CppClass* Image;
    int setNote;
    Il2CppClass* Color32;
    FieldInfo* giMain;
    int giNoteScale;
    int pcJc, pcScore, jcNum, jcLines, numLists[4];
    int ccSR, dcSR, fcSR, hHead, hBody, hEnd;
    int scPerfect, scGood;
    int jlHL[6];  // ClickHL, DragHL, FlickHL, HoldHL0, HoldHL1, (unused)
    int listItems = -1, listSize = -1;
} S;

// ---- the loaded pack ----
static bool g_loaded = false;
static char g_name[128], g_author[128];
static SkinPack g_info;  // values only (its blobs are freed after the textures are made)
static Handle g_tex[SK_FILE_COUNT];
static Handle g_frames[256];
static int g_frameN = 0;
// the note sprite map (game sprite -> skin sprite) and the skin's pixels per unit per note kind (from its plain note)
// rf / rt: the same objects as raw pointers, for the lookups done for every note (the handles keep them alive and
// IL2CPP's GC does not move objects; resolving a GC handle each time was most of a scan's cost)
struct MapE {
    Handle from, to;
    Obj *rf, *rt;
};
static MapE g_map[24];
static int g_mapN = 0;
static float g_ppu[6];
// stand-ins made so far, by what they depend on (see standIn)
struct StandIn {
    int role;
    bool mh;
    float w, h, ppu, px, py;
    Handle s;
    Obj* raw;  // the same as s, for isStandIn
};
static StandIn g_si[32];
static int g_siN = 0;
static Handle g_bodyTex[2];  // the hold bodies (normal, multi-hit), resampled from the atlas' middle
static int g_bodyRows[2];
static Handle g_oldBodyTex[16];  // replaced hold bodies kept alive until pack unload
static int g_oldBodyN = 0;
static int g_loadErr = 0;  // the last load's SkinError (0 = fine)

static void fxDetachAll();
static void clearLevelRefs();
static void restoreLevelHolders();
static void uiTapRestoreOnly();
static void pvDropIfShared(bool defer, int scene);
static int g_packUsedScene = -1;  // scene where any sprite/texture of the current pack was handed out
static bool g_restoring = false;  // bypass hk_setSprite while restoring original sprites

static void markPackUsed() { g_packUsedScene = activeSceneHandle(); }

static int g_loadedIdEarly();
bool skinActive() { return g_cfg.skin && g_loaded && g_loadedIdEarly() == g_cfg.skinId; }
const char* skinName() { return g_loaded ? g_name : ""; }

// ---- small helpers ----
static int listView(Obj* list, Obj*** out) {
    if (!list) return 0;
    if (S.listItems < 0) {
        Il2CppClass* k = il2cpp_object_get_class(list);
        S.listItems = fieldOffset(k, "_items");
        S.listSize = fieldOffset(k, "_size");
        if (S.listItems < 0 || S.listSize < 0) return 0;
    }
    Il2CppArray* items = fld<Il2CppArray*>(list, S.listItems);
    int n = fld<int>(list, S.listSize);
    if (!items || n <= 0 || (uintptr_t)n > items->max_length) return 0;
    *out = (Obj**)arrayData(items);
    return n;
}
// ARGB; a colour written as 6 hex digits (0xRRGGBB) has no alpha byte: opaque, not invisible
static Color argb(uint32_t c) {
    uint32_t a = (c >> 24) & 255;
    return Color{((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, (a ? a : 255) / 255.f};
}
enum SkinReadStatus { SKIN_READ_OK, SKIN_READ_MISSING, SKIN_READ_ERR };
static SkinReadStatus readAllStatus(const char* path, uint8_t** out, uint32_t* n, bool allowEmpty = false) {
    *out = nullptr;
    *n = 0;
    int fd = open(path, 0);
    if (fd < 0) return pm_errno() == PM_ENOENT ? SKIN_READ_MISSING : SKIN_READ_ERR;
    long len = lseek(fd, 0, 2);
    if (len < 0 || (!allowEmpty && len == 0) || len > 256L * 1024 * 1024) {  // (skinpack.cpp takes up to 256 MiB)
        close(fd);
        return SKIN_READ_ERR;
    }
    if (len == 0) {
        close(fd);
        return SKIN_READ_OK;
    }
    uint8_t* b = (uint8_t*)malloc((size_t)len);
    if (!b) {
        close(fd);
        return SKIN_READ_ERR;
    }
    long got = 0;
    bool ok = true;
    while (got < len) {
        ssize_t r = pread(fd, b + got, (size_t)(len - got), got);
        if (r <= 0) {
            ok = false;
            break;
        }
        got += r;
    }
    close(fd);
    if (!ok) {
        free(b);
        return SKIN_READ_ERR;
    }
    *out = b;
    *n = (uint32_t)len;
    return SKIN_READ_OK;
}
static bool readAll(const char* path, uint8_t** out, uint32_t* n) {
    return readAllStatus(path, out, n) == SKIN_READ_OK;
}
static bool writeAll(const char* path, const uint8_t* b, uint32_t n) {
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, PM_O_REPLACE, 0644);
    if (fd < 0) return false;
    bool ok = true;
    for (uint32_t off = 0; off < n;) {
        ssize_t w = write(fd, b + off, n - off);
        if (w <= 0) {
            ok = false;
            break;
        }
        off += (uint32_t)w;
    }
    if (close(fd) != 0) ok = false;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) unlink(tmp);
    return ok;
}
// ---- the library: <mod folder>/skins/<id>.zip + index.txt ("id\tname\tauthor" per line) ----
extern "C" int unlink(const char* path);
struct LibEntry {
    int id;
    char name[128], author[128];
};
static const int kLibMax = 16;
static LibEntry g_lib[kLibMax];
static int g_libN = 0, g_loadedId = 0, g_failedId = 0;
static bool g_libRead = false;
static bool g_legacyDone = false;
static bool g_legacyTried = false;
static int g_loadedIdEarly() { return g_loadedId; }
static void libDir(char* out, int cap) {
    snprintf(out, cap, "%s/skins", modFolderPath());
    mkdir(out, 0770);
}
static void libFile(int id, char* out, int cap) {
    char d[500];
    libDir(d, sizeof d);
    snprintf(out, cap, "%s/%d.zip", d, id);
}
static bool libRead();
static bool libWrite() {
    if (!pmskin::libCanMutate(g_libRead)) {
        PM_ONCE("skin: refusing to write skins/index.txt before index is loaded");
        return false;
    }
    char d[500], p[600];
    libDir(d, sizeof d);
    snprintf(p, sizeof p, "%s/index.txt", d);
    static char buf[kLibMax * 280];
    int len = 0;
    for (int i = 0; i < g_libN; i++) {
        int r = snprintf(buf + len, sizeof buf - len, "%d\t%s\t%s\n", g_lib[i].id, g_lib[i].name, g_lib[i].author);
        if (r < 0 || len + r >= (int)sizeof buf) return false;
        len += r;
    }
    return writeAll(p, (const uint8_t*)buf, (uint32_t)len);
}
static void cleanCopy(char* dst, int cap, const char* s) {  // no tabs / line breaks in the index
    snprintf(dst, cap, "%s", s);
    for (char* c = dst; *c; c++)
        if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
}
static int libAdd(const uint8_t* zip, uint32_t n, const char* name, const char* author) {
    if (!libRead()) {
        PM_ONCE("skin: refusing libAdd while skins/index.txt is unread");
        return 0;
    }
    if (g_libN >= kLibMax) return 0;
    int id = 1;
    for (int i = 0; i < g_libN; i++)
        if (g_lib[i].id >= id) id = g_lib[i].id + 1;
    char p[600];
    libFile(id, p, sizeof p);
    if (!writeAll(p, zip, n)) {
        LOG("skin: failed to write pack zip %s", p);
        return 0;
    }
    LibEntry& e = g_lib[g_libN++];
    e.id = id;
    cleanCopy(e.name, sizeof e.name, name && name[0] ? name : "Phira skin");
    cleanCopy(e.author, sizeof e.author, author ? author : "");
    if (!libWrite()) {
        g_libN--;
        unlink(p);
        LOG("skin: failed to commit index.txt for pack %d, rolled back zip", id);
        return 0;
    }
    return id;
}
static void libMigrateLegacy() {
    if (g_legacyDone || g_legacyTried) return;
    g_legacyTried = true;
    // 0.26.x kept one pack as <mod folder>/skin.zip: move it into the library, deleting old ONLY after commit succeeds
    char old[600];
    snprintf(old, sizeof old, "%s/skin.zip", modFolderPath());
    uint8_t* b = nullptr;
    uint32_t n = 0;
    SkinReadStatus st = readAllStatus(old, &b, &n);
    if (st == SKIN_READ_MISSING) {
        g_legacyDone = true;
        return;
    }
    if (st != SKIN_READ_OK) {
        LOG("skin: legacy skin.zip could not be read, kept for retry");
        return;
    }
    SkinPack pk;
    SkinResult res;
    if (!skinPackLoad(b, n, &pk, &res)) {
        LOG("skin: legacy skin.zip failed to parse (%s), kept untouched", skinErrorName(res.err));
        free(b);
        return;
    }
    int id = libAdd(b, n, pk.name, pk.author);
    skinPackFree(&pk);
    free(b);
    if (id > 0) {
        if (g_cfg.skinId == 0) g_cfg.skinId = id;
        unlink(old);
        g_legacyDone = true;
        LOG("skin: old skin.zip moved into the library as %d", id);
    } else {
        LOG("skin: legacy skin.zip migration failed (%d/%d packs), original kept for retry", g_libN, kLibMax);
    }
}
static bool libRead() {
    if (g_libRead) {
        libMigrateLegacy();
        return true;
    }
    char d[500], p[600];
    libDir(d, sizeof d);
    snprintf(p, sizeof p, "%s/index.txt", d);
    uint8_t* b = nullptr;
    uint32_t n = 0;
    SkinReadStatus st = readAllStatus(p, &b, &n, true);
    if (st == SKIN_READ_ERR) {
        PM_ONCE("skin: skins/index.txt read failed, keeping retryable");
        return false;
    }
    g_libRead = true;
    if (st == SKIN_READ_OK && b && n > 0) {
        char* s = (char*)b;
        uint32_t i = 0;
        while (i < n && g_libN < kLibMax) {
            char* line = s + i;
            uint32_t j = i;
            while (j < n && s[j] != '\n') j++;
            char save = j < n ? s[j] : 0;
            if (j < n) s[j] = 0;
            else {
                // unterminated last line: copy safely into local buffer
                char last[320];
                uint32_t len = n - i;
                if (len >= sizeof last) len = sizeof last - 1;
                memcpy(last, line, len);
                last[len] = 0;
                char* f[3] = {last, nullptr, nullptr};
                int k = 1;
                for (char* c = last; *c && k < 3; c++)
                    if (*c == '\t') {
                        *c = 0;
                        f[k++] = c + 1;
                    }
                int id = 0;
                for (char* c = f[0]; *c >= '0' && *c <= '9'; c++) id = id * 10 + (*c - '0');
                if (id > 0 && f[1]) {
                    LibEntry& e = g_lib[g_libN++];
                    e.id = id;
                    snprintf(e.name, sizeof e.name, "%s", f[1]);
                    snprintf(e.author, sizeof e.author, "%s", f[2] ? f[2] : "");
                }
                break;
            }
            (void)save;
            char* f[3] = {line, nullptr, nullptr};
            int k = 1;
            for (char* c = line; *c && k < 3; c++)
                if (*c == '\t') {
                    *c = 0;
                    f[k++] = c + 1;
                }
            int id = 0;
            for (char* c = f[0]; *c >= '0' && *c <= '9'; c++) id = id * 10 + (*c - '0');
            if (id > 0 && f[1]) {
                LibEntry& e = g_lib[g_libN++];
                e.id = id;
                snprintf(e.name, sizeof e.name, "%s", f[1]);
                snprintf(e.author, sizeof e.author, "%s", f[2] ? f[2] : "");
            }
            i = j + 1;
        }
        free(b);
    }
    libMigrateLegacy();
    LOG("skin: library has %d pack(s), current %d (%s)", g_libN, g_cfg.skinId, g_cfg.skin ? "on" : "off");
    return true;
}

// ours, not referenced by any scene: without this, a scene change's UnloadUnusedAssets may destroy it
static Obj* keep(Obj* o) {
    if (o && S.hideFlags) callm<void>(S.hideFlags, o, 32);  // HideFlags.DontUnloadUnusedAsset
    return o;
}
// Pictures over 4096 px (or what the device takes) are shrunk on the GPU: blit into a smaller render texture and
// read it back. *k = the factor (1 = as it was); b.w / b.h follow the new size.
static struct {
    const MethodInfo *texW, *texH, *maxSize, *rtGet, *rtRelease, *rtActive, *rtSetActive, *blit, *readPixels;
} K;
static Obj* shrinkTexture(Obj* tex, SkinBlob& b, float* k) {
    *k = 1;
    if (!K.texW || !K.texH) return tex;
    int W = callm<int>(K.texW, tex), H = callm<int>(K.texH, tex), lim = 4096;
    if (K.maxSize) {
        int m = callm<int>(K.maxSize);
        if (m >= 1024 && m < lim) lim = m;
    }
    if (W <= lim && H <= lim) return tex;
    if (!K.rtGet || !K.rtRelease || !K.rtActive || !K.rtSetActive || !K.blit || !K.readPixels) {
        LOG("skin: a %dx%d picture is over %d px and the GPU shrink is not available: used as it is", W, H, lim);
        return tex;
    }
    float s = (float)lim / (W > H ? W : H);
    int w = (int)(W * s + 0.5f), h = (int)(H * s + 0.5f);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    int depth = 0;
    Obj* rt = callm<Obj*>(K.rtGet, w, h, depth);
    if (!rt) return tex;
    Obj* prev = callm<Obj*>(K.rtActive);
    callm<void>(K.blit, tex, rt);
    callm<void>(K.rtSetActive, rt);
    Obj* small = il2cpp_object_new(S.Texture2D);
    callm<void>(S.texCtor, small, w, h);
    callm<void>(K.readPixels, small, Rect{0, 0, (float)w, (float)h}, 0, 0);
    callm<void>(S.texApply, small);
    callm<void>(K.rtSetActive, prev);
    callm<void>(K.rtRelease, rt);
    destroy(tex);
    LOG("skin: a %dx%d picture shrunk to %dx%d on the GPU (limit %d)", W, H, w, h, lim);
    b.w = w, b.h = h;
    *k = (float)w / W;
    return small;
}
// Sprite.Create through the runtime: a rect it refuses throws, and a throw out of a direct call silently ended the
// whole import (1.5.10 log: a 4096 px hit_fx in 7 x 7 frames, 585.14 px each; float rounding put the last frame
// 0.0002 px outside the picture). Null when it fails, logged.
static Obj* spriteSafe(Obj* tex, Rect r, Vec2 pivot, float ppu) {
    unsigned extrude = 0;
    int meshType = 0;
    Vec4 border{0, 0, 0, 0};
    void* args[] = {tex, &r, &pivot, &ppu, &extrude, &meshType, &border};
    bool ok = false;
    Obj* s = invokeObj(S.spriteCreate, nullptr, args, &ok);
    if (!ok || !s) {
        static int logged = 0;
        if (logged++ < 6) LOG("skin: Sprite.Create refused %.2f,%.2f %.2fx%.2f (ppu %.1f)", r.x, r.y, r.w, r.h, ppu);
        return nullptr;
    }
    return s;
}
// nonReadable: the picture lives on the GPU only (the panel's preview: nothing reads its pixels back)
static Obj* makeTexture(SkinBlob& b, float* k, bool nonReadable = false) {
    *k = 1;
    if (!b.data || !b.size) return nullptr;
    Obj* tex = il2cpp_object_new(S.Texture2D);
    callm<void>(S.texCtor, tex, 2, 2);
    Il2CppArray* arr = newArray(S.Byte, b.size);
    if (!arr) {
        destroy(tex);
        return nullptr;
    }
    memcpy(arrayData(arr), b.data, b.size);
    bool readable = nonReadable;  // (LoadImage's markNonReadable)
    void* args[] = {tex, arr, &readable};
    bool ok;
    Obj* r = invokeObj(S.loadImage, nullptr, args, &ok);
    if (!ok || !r || !*(bool*)((char*)r + sizeof(Il2CppObject))) {  // boxed bool
        destroy(tex);
        return nullptr;
    }
    tex = shrinkTexture(tex, b, k);
    if (S.texWrap) callm<void>(S.texWrap, tex, 1);  // clamp: no bleeding at the edges
    keep(tex);
    return tex;
}

// Hit effect frames: cols x rows, left to right, top to bottom, on whole pixels (a size that does not divide, 4096 / 7,
// leaves frames a pixel apart in size, never a rect outside the picture). Returns how many were made.
static int cutFrames(Obj* tex, int w, int h, int cols, int rows, Handle* out, int cap) {
    int n = 0, bad = 0;
    for (int r = 0; r < rows && n < cap; r++)
        for (int c = 0; c < cols && n < cap; c++) {
            int x0 = c * w / cols, x1 = (c + 1) * w / cols;
            int y0 = r * h / rows, y1 = (r + 1) * h / rows;  // from the top
            Rect rc{(float)x0, (float)(h - y1), (float)(x1 - x0), (float)(y1 - y0)};
            Obj* s = alive(tex) ? spriteSafe(tex, rc, Vec2{0.5f, 0.5f}, 100.f) : nullptr;
            if (!s) {
                bad++;
                continue;
            }
            out[n++].set(keep(s));
        }
    if (bad) LOG("skin: %d of %d hit effect frames could not be made", bad, cols * rows);
    return n;
}

static int g_loadGen = 0;           // +1 for every pack loaded (the panel's preview shares its textures)
static bool g_infoSounds = false;   // the loaded pack has hit sounds of its own

static int destroyHandle(Handle& h) {
    Obj* o = (Obj*)h.get();
    h.clear();
    if (alive(o)) {
        destroy(o);
        return 1;
    }
    return 0;
}

static bool isLevelAlive();
static bool isSettingAlive();
static bool isSharedPreviewActive();
static int releaseUiTap(bool defer, int scene);

struct RetiredAsset {
    Handle h;
    int scene;
};
static RetiredAsset* g_retAssets = nullptr;
static int g_retAssetsN = 0, g_retAssetsCap = 0;
static int g_retWatchScene = -1;
static bool g_retWatchReg = false;

static int flushRetiredAssets() {
    if (g_retAssetsN <= 0) return 0;
    int curScene = activeSceneHandle();
    int freed = 0;
    for (int i = 0; i < g_retAssetsN;) {
        if (!pmskin::retiredAssetCanFlush(curScene, g_retAssets[i].scene)) {
            i++;
            continue;
        }
        freed += destroyHandle(g_retAssets[i].h);
        g_retAssets[i] = g_retAssets[--g_retAssetsN];
        g_retAssets[g_retAssetsN].h.h = 0;
    }
    if (freed > 0) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG("skin: flushed %d deferred old skin asset(s) after scene change", freed);
        }
    }
    return freed;
}

static void retireAssetFrame(void*) {
    if (g_retAssetsN <= 0) return;
    int sc = activeSceneHandle();
    if (sc == g_retWatchScene) return;
    g_retWatchScene = sc;
    flushRetiredAssets();
}

static int retireHandle(Handle& h, int scene) {
    if (!h.h) return 0;
    if (g_retAssetsN == g_retAssetsCap) {
        int c = g_retAssetsCap ? g_retAssetsCap * 2 : 128;
        RetiredAsset* q = (RetiredAsset*)malloc(sizeof(RetiredAsset) * (size_t)c);
        if (!q) {
            PM_ONCE("skin: out of memory growing deferred skin asset queue");
            h.clear();
            return 0;
        }
        if (g_retAssets) {
            memcpy(q, g_retAssets, sizeof(RetiredAsset) * (size_t)g_retAssetsN);
            free(g_retAssets);
        }
        g_retAssets = q;
        g_retAssetsCap = c;
    }
    g_retAssets[g_retAssetsN].h.h = h.h;
    g_retAssets[g_retAssetsN].scene = scene;
    g_retAssetsN++;
    h.h = 0;
    if (!g_retWatchReg) {
        g_retWatchReg = true;
        g_retWatchScene = scene;
        onEveryFrame(retireAssetFrame);
    }
    return 1;
}

static int retireOrDestroyHandle(Handle& h, bool defer, int scene) {
    return defer ? retireHandle(h, scene) : destroyHandle(h);
}

// Restore all known active renderers / Images / note templates back to the game's original sprites,
// then destroy (or defer to next scene change if any untracked holder may remain) every Unity asset owned by the pack (C3).
static void releaseLoadedPack() {
    int curScene = activeSceneHandle();
    bool levelAlive = isLevelAlive();
    bool settingAlive = isSettingAlive();
    bool sharedPreview = isSharedPreviewActive();
    bool usedHere = (g_packUsedScene == curScene);
    // Immediate destroy is only safe when this pack never handed sprites to anything in the current scene.
    bool defer = pmskin::packMustDeferDestroy(usedHere, levelAlive, settingAlive, sharedPreview,
                                              !usedHere && !levelAlive && !settingAlive && !sharedPreview);

    g_restoring = true;
    fxDetachAll();
    restoreLevelHolders();
    uiTapRestoreOnly();
    g_restoring = false;

    pvDropIfShared(defer, curScene);
    int released = 0;
    released += releaseUiTap(defer, curScene);
    for (int i = 0; i < g_frameN; i++) released += retireOrDestroyHandle(g_frames[i], defer, curScene);
    g_frameN = 0;
    for (int i = 0; i < g_mapN; i++) {
        Obj* to = (Obj*)g_map[i].to.get();
        bool inSi = false;
        for (int j = 0; j < g_siN; j++)
            if (g_si[j].raw == to) {
                inSi = true;
                break;
            }
        g_map[i].from.clear();
        g_map[i].rf = g_map[i].rt = nullptr;
        if (inSi) {
            g_map[i].to.clear();
        } else {
            released += retireOrDestroyHandle(g_map[i].to, defer, curScene);
        }
    }
    g_mapN = 0;
    for (int i = 0; i < g_siN; i++) {
        released += retireOrDestroyHandle(g_si[i].s, defer, curScene);
        g_si[i].raw = nullptr;
    }
    g_siN = 0;
    for (float& p : g_ppu) p = 0;
    clearLevelRefs();
    for (int i = 0; i < 2; i++) {
        released += retireOrDestroyHandle(g_bodyTex[i], defer, curScene);
        g_bodyRows[i] = 0;
    }
    for (int i = 0; i < g_oldBodyN; i++) released += retireOrDestroyHandle(g_oldBodyTex[i], defer, curScene);
    g_oldBodyN = 0;
    for (int i = 0; i < SK_FILE_COUNT; i++) released += retireOrDestroyHandle(g_tex[i], defer, curScene);
    g_loaded = false;
    g_loadedId = 0;
    g_packUsedScene = -1;
    if (released > 0) {
        if (defer) {
            static bool loggedDefer = false;
            if (!loggedDefer) {
                loggedDefer = true;
                LOG("skin: deferred destruction of %d old skin asset(s) until next scene change", released);
            }
        } else {
            static bool logged = false;
            if (!logged) {
                logged = true;
                LOG("skin: released %d old skin asset(s)", released);
            }
        }
    }
}

// Loads <mod folder>/skin.zip (or the bytes given) into textures. Main thread.
static bool loadPack(const uint8_t* zip, uint32_t n, SkinResult* res) {
    SkinPack p;
    if (!skinPackLoad(zip, n, &p, res)) return false;
    if (res->detail[0]) LOG("skin: pack loaded with notes: %s", res->detail);  // lines skipped, cuts adjusted
    Obj* tex[SK_FILE_COUNT] = {};
    bool ok = true;
    for (int i = 0; i < SK_SND_CLICK && ok; i++) {
        if (!p.files[i].data) continue;
        float k;
        tex[i] = makeTexture(p.files[i], &k);
        if (k != 1 && (i == SK_HOLD || i == SK_HOLD_MH)) {  // the atlas cuts are in the picture's pixels
            int* cut[2] = {i == SK_HOLD ? &p.holdTop : &p.holdTopMH, i == SK_HOLD ? &p.holdBottom : &p.holdBottomMH};
            for (int* v : cut) *v = (int)(*v * k + 0.5f);
        }
        if (!tex[i]) {
            res->err = SKE_BAD_IMAGE;
            snprintf(res->detail, sizeof res->detail, "image %d could not be decoded", i);
            ok = false;
        }
    }
    if (ok) {
        releaseLoadedPack();
        for (int i = 0; i < SK_FILE_COUNT; i++) g_tex[i].set(i < SK_SND_CLICK ? tex[i] : nullptr);
        g_info = p;
        for (int i = 0; i < SK_FILE_COUNT; i++) g_info.files[i].data = nullptr;  // freed below
        snprintf(g_name, sizeof g_name, "%s", p.name[0] ? p.name : "Phira skin");
        snprintf(g_author, sizeof g_author, "%s", p.author);
        g_infoSounds = p.files[SK_SND_CLICK].data || p.files[SK_SND_DRAG].data || p.files[SK_SND_FLICK].data;
        g_loadGen++;
        // hit effect frames: cols x rows, left to right, top to bottom
        const SkinBlob& fx = p.files[SK_HIT_FX];
        int cols = p.hitFxCols, rows = p.hitFxRows;
        g_frameN = cutFrames(tex[SK_HIT_FX], fx.w, fx.h, cols, rows, g_frames, 256);
        g_loaded = true;
        LOG("skin: '%s' by '%s' loaded, hit fx %dx%d (%d frames, %.2f s, scale %.2f), hold atlas %d/%d, mh %d/%d",
            g_name, g_author, cols, rows, g_frameN, p.hitFxDuration, p.hitFxScale, p.holdTop, p.holdBottom,
            p.holdTopMH, p.holdBottomMH);
    } else {
        int dropped = 0;
        for (int i = 0; i < SK_SND_CLICK; i++)
            if (alive(tex[i])) {
                destroy(tex[i]);
                dropped++;
            }
        if (dropped > 0) {
            static bool logged = false;
            if (!logged) {
                logged = true;
                LOG("skin: released %d partial texture(s) from failed load", dropped);
            }
        }
    }
    if (ok) skinSoundsLoad(p);  // decoded while the pack's files are still here
    skinPackFree(&p);
    return ok;
}

static void ensureLoaded() {
    if (!S.ok) return;
    libRead();
    int want = g_cfg.skin ? g_cfg.skinId : 0;
    if (!want || (g_loaded && g_loadedId == want) || g_failedId == want) return;
    char path[600];
    libFile(want, path, sizeof path);
    uint8_t* b;
    uint32_t n;
    SkinResult res;
    res.err = SKE_NOT_ZIP;
    snprintf(res.detail, sizeof res.detail, "file missing");
    bool ok = readAll(path, &b, &n);
    if (ok) {
        ok = loadPack(b, n, &res);
        free(b);
    }
    if (ok) {
        g_loadedId = want;
        g_loadErr = 0;
    } else {
        g_failedId = want;
        g_loadErr = res.err ? res.err : 1;
        LOG("skin: %s failed: %s %s", path, skinErrorName(res.err), res.detail);
    }
}

// ---- note sprites ----
enum { R_CLICK, R_DRAG, R_FLICK, R_HEAD, R_BODY, R_END };
static Obj* mapped(Obj* s) {
    for (int i = 0; i < g_mapN; i++) {
        if (g_map[i].rf == s) return g_map[i].rt;
        if (g_map[i].rt == s) return nullptr;  // already ours
    }
    return nullptr;
}
// Every SpriteRenderer.sprite set in the game passes the engine call (icall) below: a game note sprite we already
// know becomes the skin's right there. The scans only have to learn each sprite once; whatever the game sets later
// (a reused note, a multi-hit switch, a hold's parts) can no longer slip through between two scans (1.5.57).
typedef void (*SetSpriteFn)(Obj*, Obj*);
static SetSpriteFn orig_setSprite = nullptr;
static int g_swapsAtSource = 0;
static void setSpriteRaw(Obj* sr, Obj* sprite) {
    if (orig_setSprite) orig_setSprite(sr, sprite);
    else if (S.srSetSprite) callm<void>(S.srSetSprite, sr, sprite);
}
static void hk_setSprite(Obj* sr, Obj* sprite) {
    if (!g_restoring && sprite && g_mapN && skinActive()) {
        Obj* to = mapped(sprite);
        if (to) {
            sprite = to;
            g_swapsAtSource++;
            markPackUsed();
        }
    }
    orig_setSprite(sr, sprite);
}
static bool isStandIn(Obj* s);
static bool known(Obj* s) {
    for (int i = 0; i < g_mapN; i++)
        if (g_map[i].rf == s || g_map[i].rt == s) return true;
    return isStandIn(s);  // ours but not in the map (the multi-hit hold tail)
}

// The hold atlas' middle part resampled to `rows` rows (box filter: every source row counts), as its own texture
struct Px {
    uint8_t r, g, b, a;
};
static Obj* bodyTexture(int ti, int rows, int bot, int top) {
    int slot = ti == SK_HOLD_MH;
    if (alive((Obj*)g_bodyTex[slot].get()) && g_bodyRows[slot] == rows) return (Obj*)g_bodyTex[slot].get();
    Obj* src = (Obj*)g_tex[ti].get();
    int W = g_info.files[ti].w, H = g_info.files[ti].h, y0 = bot, mid = H - top - bot;
    if (!alive(src) || !S.getPixels || !S.setPixels || !S.texApply || !S.Color32 || mid < 1 || W < 1) return nullptr;
    if (rows < 1) rows = 1;
    if (rows > 4096) rows = 4096;
    Il2CppArray* in = callm<Il2CppArray*>(S.getPixels, src);  // bottom row first
    if (!in || in->max_length < (uintptr_t)(W * H)) return nullptr;
    const Px* p = (const Px*)arrayData(in);
    Il2CppArray* out = newArray(S.Color32, (uintptr_t)W * rows);
    if (!out) return nullptr;
    Px* q = (Px*)arrayData(out);
    for (int j = 0; j < rows; j++) {
        int a = y0 + (int)((long)j * mid / rows), b = y0 + (int)((long)(j + 1) * mid / rows);
        if (b <= a) b = a + 1;
        int n = b - a;
        for (int x = 0; x < W; x++) {
            unsigned sr = 0, sg = 0, sb = 0, sa = 0;
            for (int y = a; y < b; y++) {
                const Px& c = p[y * W + x];
                sr += c.r, sg += c.g, sb += c.b, sa += c.a;
            }
            q[j * W + x] = Px{(uint8_t)(sr / n), (uint8_t)(sg / n), (uint8_t)(sb / n), (uint8_t)(sa / n)};
        }
    }
    Obj* tex = il2cpp_object_new(S.Texture2D);
    callm<void>(S.texCtor, tex, W, rows);
    if (S.texWrap) callm<void>(S.texWrap, tex, 1);
    callm<void>(S.setPixels, tex, out);
    callm<void>(S.texApply, tex);
    keep(tex);
    if (g_bodyTex[slot].h) {
        Obj* prev = (Obj*)g_bodyTex[slot].get();
        if (alive(prev) && g_oldBodyN < 16) g_oldBodyTex[g_oldBodyN++].set(prev);
        else if (alive(prev)) retireHandle(g_bodyTex[slot], activeSceneHandle());
    }
    g_bodyTex[slot].set(tex);
    g_bodyRows[slot] = rows;
    LOG("skin: hold%s body: middle %d rows -> %d rows (%dx%d)", slot ? " (multi-hit)" : "", mid, rows, W, rows);
    return tex;
}

// a skin sprite standing in for `orig`: same width on screen, same pivot
static bool g_deferred = false;
// Stand-ins made so far, by what they depend on: the game loads its note sprites again for every song (new objects,
// same look), so a new level reuses these instead of making more
static Obj* makeStandIn(Obj* orig, int role, bool mh);
static bool isStandIn(Obj* s) {
    for (int i = 0; i < g_siN; i++)
        if (s && g_si[i].raw == s) return true;
    return false;
}
static Obj* standIn(Obj* orig, int role, bool mh) {
    if (!alive(orig)) return nullptr;
    Rect o = callm<Rect>(S.spRect, orig);
    float ppu = callm<float>(S.spPPU, orig);
    Vec2 pv = callm<Vec2>(S.spPivot, orig);
    for (int i = 0; i < g_siN; i++) {
        StandIn& c = g_si[i];
        if (c.role == role && c.mh == mh && c.w == o.w && c.h == o.h && c.ppu == ppu && c.px == pv.x && c.py == pv.y &&
            alive((Obj*)c.s.get()))
            return (Obj*)c.s.get();
    }
    Obj* s = makeStandIn(orig, role, mh);
    if (s && g_siN < 32) g_si[g_siN++] = StandIn{role, mh, o.w, o.h, ppu, pv.x, pv.y, {}, s}, g_si[g_siN - 1].s.set(s);
    return s;
}
static Obj* makeStandIn(Obj* orig, int role, bool mh) {
    bool mhOrig = mh;  // orig is the game's multi-hit sprite (even when the skin has no _mh image)
    static const int texOf[2][6] = {{SK_CLICK, SK_DRAG, SK_FLICK, SK_HOLD, SK_HOLD, SK_HOLD},
                                    {SK_CLICK_MH, SK_DRAG_MH, SK_FLICK_MH, SK_HOLD_MH, SK_HOLD_MH, SK_HOLD_MH}};
    int ti = texOf[mh ? 1 : 0][role];
    Obj* tex = (Obj*)g_tex[ti].get();
    if (!alive(tex) && mh) {  // no _mh image: the normal one
        ti = texOf[0][role];
        tex = (Obj*)g_tex[ti].get();
        mh = false;
    }
    if (!alive(tex) || !alive(orig)) return nullptr;
    Rect o = callm<Rect>(S.spRect, orig);
    float ppu = callm<float>(S.spPPU, orig);
    Vec2 pv = callm<Vec2>(S.spPivot, orig);  // pixels
    if (o.w < 1 || o.h < 1 || ppu <= 0) return nullptr;
    float W = (float)g_info.files[ti].w, H = (float)g_info.files[ti].h;  // hold.png: tail on top, head at the bottom
    // Phira draws a multi-hit image at the plain one's scale (its extra width is the glow): one pixels-per-unit per
    // note kind, learned from the plain note (0.28.5 fitted _mh to the game's narrower HL sprite: notes shrank)
    float nppu;
    if (!mhOrig) {
        nppu = W * ppu / o.w;
        g_ppu[role] = nppu;
    } else if (g_ppu[role] > 0) {
        nppu = g_ppu[role];
    } else {
        g_deferred = true;  // the plain note of this kind is not known yet: next scan
        return nullptr;
    }
    Rect r{0, 0, W, H};
    if (role == R_HEAD || role == R_BODY || role == R_END) {
        bool m = ti == SK_HOLD_MH;
        float top = (float)(m ? g_info.holdTopMH : g_info.holdTop), bot = (float)(m ? g_info.holdBottomMH : g_info.holdBottom);
        if (role == R_END) r = Rect{0, H - top, W, top};
        else if (role == R_HEAD) r = Rect{0, 0, W, bot};
        else {
            // the whole middle part (Phira stretches all of it), squeezed into the game's body aspect: the game then
            // stretches it back over the hold's length (0.28.2 took a centre slice: a gradient body lost its top)
            float want = o.h / ppu * nppu;  // as tall (world) as the sprite it replaces
            Obj* bt = bodyTexture(ti, (int)(want + 0.5f), (int)bot, (int)top);
            if (bt) {
                tex = bt;
                r = Rect{0, 0, W, (float)g_bodyRows[ti == SK_HOLD_MH]};
            } else {
                float mid = H - top - bot;
                if (want < 1) want = 1;
                if (want > mid) want = mid;
                r = Rect{0, bot + (mid - want) / 2, W, want};
            }
        }
        if (r.h < 1) return nullptr;
    }
    Vec2 pivot{pv.x / o.w, pv.y / o.h};
    Obj* s = spriteSafe(tex, r, pivot, nppu);
    return s ? keep(s) : nullptr;
}
// The game's plain hold tail of this level. The game has no multi-hit tail: CreateNote swaps only noteImages[0] and
// [1] (head, body) for a multi-hit hold and keeps the shared tail [2]. Skins draw hold_mh.png's tail there too.
static Handle g_endOrig;
static void learn(Obj* orig, int role, bool mh) {
    if (role == R_END && !mh && orig && !isStandIn(orig) && !mapped(orig) && !g_endOrig.h) {
        bool ours = false;
        for (int i = 0; i < g_mapN; i++) ours = ours || g_map[i].rt == orig;
        if (!ours) g_endOrig.set(orig);
    }
    if (!orig || known(orig) || g_mapN >= 24) return;
    g_deferred = false;
    Obj* s = standIn(orig, role, mh);
    if (!s && g_deferred) return;
    if (!s) {
        static int failed = 0;
        if (failed++ < 6) {
            Rect o = callm<Rect>(S.spRect, orig);
            LOG("skin: no stand-in for role %d%s: original %.0fx%.0f ppu %.1f, skin texture %s", role, mh ? " mh" : "",
                o.w, o.h, callm<float>(S.spPPU, orig), alive((Obj*)g_tex[SK_CLICK].get()) ? "alive" : "GONE");
        }
        return;
    }
    g_map[g_mapN].from.set(orig);
    g_map[g_mapN].to.set(s);
    g_map[g_mapN].rf = orig;
    g_map[g_mapN].rt = s;
    g_mapN++;
    char n[64] = "?";
    objName(orig, n, sizeof n);
    static const char* const roles[] = {"tap", "drag", "flick", "hold head", "hold body", "hold end"};
    LOG("skin: %s%s sprite '%s' -> skin", roles[role], mh ? " (multi-hit)" : "", n);
}

// the game's multi-hit sprites of this level (read from the judge lines before they get ours)
static Handle g_hl[5];
static Obj* g_hlRaw[5];  // the same, raw (see MapE)
static void clearLevelRefs() {
    for (Handle& h : g_hl) h.clear();
    for (Obj*& h : g_hlRaw) h = nullptr;
    g_endOrig.clear();
}
Obj* skinOriginalSprite(Obj* sprite) {
    for (int i=0;i<g_mapN;i++)
        if (g_map[i].rt==sprite && alive(g_map[i].rf)) return g_map[i].rf;
    if (alive((Obj*)g_endOrig.get()) && sprite && isStandIn(sprite)) {
        for (int i=0;i<g_siN;i++)
            if (g_si[i].raw==sprite && g_si[i].role==R_END) return (Obj*)g_endOrig.get();
    }
    return sprite;
}
static bool isHL(Obj* s) {
    for (Obj* h : g_hlRaw)
        if (h && h == s) return true;
    return false;
}

// The game keeps each note's sprites in its own fields (ClickControl.noteImage, HoldControl.noteImages, ...) and puts
// them on the renderer when the note comes onto the screen: those fields get the skin's sprites, so a note never
// shows the game's look first (0.28.6 only swapped renderers, once a second: notes appeared in the game's skin)
struct SpriteFields {
    Il2CppClass* k;
    int off[8];
    bool arr[8];
    int n;
};
static SpriteFields g_sf[8];
static int g_sfN = 0;
static Il2CppClass* g_Sprite = nullptr;
static const SpriteFields* spriteFields(Il2CppClass* k) {
    for (int i = 0; i < g_sfN; i++)
        if (g_sf[i].k == k) return &g_sf[i];
    if (g_sfN >= 8 || !g_Sprite) return nullptr;
    SpriteFields& f = g_sf[g_sfN++];
    f.k = k;
    f.n = 0;
    char names[200] = "";
    for (Il2CppClass* c = k; c && f.n < 8; c = il2cpp_class_get_parent(c)) {
        void* it = nullptr;
        while (FieldInfo* fi = il2cpp_class_get_fields(c, &it)) {
            if (f.n >= 8) break;
            if (il2cpp_field_get_flags(fi) & 0x10) continue;  // static
            const Il2CppType* t = il2cpp_field_get_type(fi);
            int tt = il2cpp_type_get_type(t);
            Il2CppClass* fk = il2cpp_class_from_type(t);
            bool one = tt == IL2CPP_TYPE_CLASS && fk == g_Sprite;
            bool many = tt == IL2CPP_TYPE_SZARRAY && fk && !strcmp(il2cpp_class_get_name(fk), "Sprite[]");
            if (!one && !many) continue;
            f.off[f.n] = (int)il2cpp_field_get_offset(fi);
            f.arr[f.n] = many;
            f.n++;
            size_t l = strlen(names);
            snprintf(names + l, sizeof names - l, "%s%s%s", l ? ", " : "", il2cpp_field_get_name(fi), many ? "[]" : "");
        }
    }
    LOG("skin: %s keeps its sprites in %s", il2cpp_class_get_name(k), f.n ? names : "no fields");
    return &f;
}
static int holdRole(Obj* s) {  // a hold sprite's part, by its name (Hold_Head / Hold / Hold_End, Hold2HL_0 / _1)
    char n[64] = "";
    objName(s, n, sizeof n);
    size_t l = strlen(n);
    for (char* c = n; *c; c++) {
        if ((c[0] == 'H' || c[0] == 'h') && !memcmp(c + 1, "ead", 3)) return R_HEAD;
        if ((c[0] == 'E' || c[0] == 'e') && c[1] == 'n' && c[2] == 'd') return R_END;
    }
    if (l >= 2 && n[l - 2] == '_' && n[l - 1] == '0') return R_HEAD;
    return R_BODY;
}
static void fixSlot(Obj** slot, int kind) {  // kind: 0 tap, 1 drag, 2 flick, 3 hold
    Obj* s = *slot;
    if (!s) return;
    for (int i = 0; i < g_mapN; i++) {
        if (g_map[i].rt == s) return;
        if (g_map[i].rf == s) {
            *slot = g_map[i].rt;
            markPackUsed();
            return;
        }
    }
    if (isStandIn(s)) return;
    learn(s, kind < 3 ? kind : holdRole(s), isHL(s));
    Obj* to = mapped(s);
    if (to) {
        *slot = to;
        markPackUsed();
    }
}
// a multi-hit hold head / body: the game's HoldHL0 / HoldHL1 or our stand-in for them
static bool mhHoldSprite(Obj* s) {
    if (!s) return false;
    for (int k = 3; k < 5; k++) {
        Obj* o = g_hl[k].h ? (Obj*)g_hl[k].get() : nullptr;
        if (o && (o == s || mapped(o) == s)) return true;
    }
    return false;
}
// The tail for a hold: hold_mh.png's when it is a multi-hit hold (null = keep what it has)
static Obj* holdTail(bool mh) {
    Obj* end = g_endOrig.h ? (Obj*)g_endOrig.get() : nullptr;
    if (!alive(end) || !alive((Obj*)g_tex[SK_HOLD_MH].get())) return nullptr;
    return mh ? standIn(end, R_END, true) : mapped(end);
}
static void fixFields(Obj* note, int kind, bool* mhHold = nullptr) {
    const SpriteFields* f = spriteFields(il2cpp_object_get_class(note));
    for (int i = 0; f && i < f->n; i++) {
        if (!f->arr[i]) {
            fixSlot(&fld<Obj*>(note, f->off[i]), kind);
            continue;
        }
        Il2CppArray* a = fld<Il2CppArray*>(note, f->off[i]);
        Obj** s = a ? (Obj**)arrayData(a) : nullptr;
        bool mh = kind == 3 && a && a->max_length >= 3 && (mhHoldSprite(s[0]) || mhHoldSprite(s[1]));
        for (uintptr_t j = 0; a && j < a->max_length && j < 16; j++) fixSlot(&s[j], kind);
        if (kind == 3 && a && a->max_length >= 3) {  // noteImages: head, body, tail
            Obj* t = holdTail(mh);
            if (t) s[2] = t;
            if (mhHold) *mhHold = mh;
        }
    }
}

static void swapRenderer(Obj* sr, int role) {
    if (!alive(sr)) return;
    Obj* s = callm<Obj*>(S.srGetSprite, sr);
    if (!s) return;
    for (int i = 0; i < g_mapN; i++) {
        if (g_map[i].rt == s) return;
        if (g_map[i].rf == s) {
            callm<void>(S.srSetSprite, sr, g_map[i].rt);
            markPackUsed();
            return;
        }
    }
    if (isStandIn(s)) return;
    learn(s, role, isHL(s));
    Obj* to = mapped(s);
    if (to) {
        callm<void>(S.srSetSprite, sr, to);
        markPackUsed();
    }
}

static int g_lastN[4] = {-1, -1, -1, -1}, g_diag = 0;  // g_diag: note diagnostics logged this level
static Handle g_lastList[4];                           // List<T> instances seen last frame (detect replacement)
static int g_lastLoadGen = -1;
bool af2024OwnsNotes();  // the 2024 show supplies its own note sprites and hit effects
static float g_nextScan = 0;
// full scans in a row that changed nothing: once the level has settled, the safety rescan slows down (1.2.0 and
// older rescanned every note whenever the note count changed, i.e. on nearly every frame of a dense part, since
// judged notes leave the lists)
static int g_stableScans = 0;
// settled safety rescan spread over frames (walks each list backwards so removals never skip unvisited notes)
static bool g_sweepActive = false;
static int g_sweepList = 0, g_sweepIdx = -1, g_sweepMapBefore = 0;
static Handle g_pc;

static void captureHL(Obj** lines, int nl) {
    if (nl <= 0 || !alive(lines[0])) return;
    for (int k = 0; k < 5; k++) {
        Obj* o = S.jlHL[k] >= 0 ? fld<Obj*>(lines[0], S.jlHL[k]) : nullptr;
        if (!g_hl[k].h && o && !strcmp(il2cpp_class_get_name(il2cpp_object_get_class(o)), "Sprite") && !mapped(o) &&
            !known(o))
            g_hl[k].set(o), g_hlRaw[k] = o;
    }
}
static void applyLineHL(Obj** lines, int nl) {
    static const int hlRoles[5] = {R_CLICK, R_DRAG, R_FLICK, R_HEAD, R_BODY};
    for (int k = 0; k < 5; k++)
        if (g_hl[k].h) learn((Obj*)g_hl[k].get(), hlRoles[k], true);
    // future notes take the skin's multi-hit sprites straight from the lines
    for (int l = 0; l < nl; l++) {
        if (!alive(lines[l])) continue;
        for (int k = 0; k < 5; k++) {
            if (S.jlHL[k] < 0) continue;
            Obj* o = fld<Obj*>(lines[l], S.jlHL[k]);
            Obj* to = o ? mapped(o) : nullptr;
            if (to) {
                fld<Obj*>(lines[l], S.jlHL[k]) = to;
                markPackUsed();
            }
        }
    }
}
static void skinPlainNote(Obj* note, int t, int srOff, bool allowDiag) {
    if (!alive(note)) return;
    Obj* sr = srOff >= 0 ? fld<Obj*>(note, srOff) : nullptr;
    if (!alive(sr)) sr = getComponent(gameObject(note), S.SR);  // field not set yet: the renderer itself
    if (!alive(sr)) {
        Il2CppArray* rs = componentsInChildren(gameObject(note), S.SR);
        sr = rs && rs->max_length ? (Obj*)arrayData(rs)[0] : nullptr;
    }
    if (allowDiag && g_diag < 3 && alive(sr)) {
        g_diag++;
        Obj* s = alive(sr) ? callm<Obj*>(S.srGetSprite, sr) : nullptr;
        char sn[64] = "-";
        if (s) objName(s, sn, sizeof sn);
        float ns = -1;  // the game's 按键大小 (GameInformation.noteScale) and what it does to a note
        if (S.giNoteScale >= 0 && S.giMain) {
            Obj* gi = nullptr;
            il2cpp_field_static_get_value(S.giMain, &gi);
            if (gi) ns = fld<float>(gi, S.giNoteScale);
        }
        Vec3 ls = alive(sr) ? callm<Vec3>(S.lossy, goTransform(gameObject(sr))) : Vec3{0, 0, 0};
        int dm = alive(sr) && S.srDrawMode ? callm<int>(S.srDrawMode, sr) : -1;
        Vec2 sz = alive(sr) && S.srSize ? callm<Vec2>(S.srSize, sr) : Vec2{0, 0};
        LOG("skin: %s note: renderer field %s, renderer %s, sprite '%s', noteScale %.3f, renderer scale %.3f x %.3f, "
            "drawMode %d size %.3f x %.3f",
            t == 0 ? "tap" : t == 1 ? "drag" : "flick", srOff >= 0 && fld<Obj*>(note, srOff) ? "set" : "EMPTY",
            alive(sr) ? "found" : "MISSING", sn, ns, ls.x, ls.y, dm, sz.x, sz.y);
    }
    swapRenderer(sr, t);
    fixFields(note, t);
}
static void skinHoldNote(Obj* h) {
    if (!alive(h)) return;
    Obj* part[3] = {S.hHead >= 0 ? fld<Obj*>(h, S.hHead) : nullptr, S.hBody >= 0 ? fld<Obj*>(h, S.hBody) : nullptr,
                    S.hEnd >= 0 ? fld<Obj*>(h, S.hEnd) : nullptr};
    if (!alive(part[0]) || !alive(part[1]) || !alive(part[2])) {  // fields not set yet: by child name
        Il2CppArray* rs = componentsInChildren(gameObject(h), S.SR);
        int rn = rs ? (int)rs->max_length : 0;
        for (int k = 0; k < rn; k++) {
            Obj* r = (Obj*)arrayData(rs)[k];
            char nm[64] = "";
            objName(gameObject(r), nm, sizeof nm);
            bool head = false, end = false;
            for (char* c = nm; *c; c++) {
                if ((c[0] == 'H' || c[0] == 'h') && c[1] == 'e' && c[2] == 'a' && c[3] == 'd') head = true;
                if ((c[0] == 'E' || c[0] == 'e') && c[1] == 'n' && c[2] == 'd') end = true;
            }
            int slot = head ? 0 : end ? 2 : 1;
            if (!alive(part[slot])) part[slot] = r;
            static int hl = 0;
            if (hl < 4) {
                hl++;
                LOG("skin: hold renderer %d '%s' -> %s", k, nm, slot == 0 ? "head" : slot == 2 ? "end" : "body");
            }
        }
    }
    swapRenderer(part[0], R_HEAD);
    swapRenderer(part[1], R_BODY);
    swapRenderer(part[2], R_END);
    bool mh = false;
    fixFields(h, 3, &mh);
    Obj* tail = holdTail(mh);  // a hold already on screen: its tail renderer too
    if (tail && alive(part[2])) {
        Obj* cur = callm<Obj*>(S.srGetSprite, part[2]);
        if (cur && cur != tail) {
            callm<void>(S.srSetSprite, part[2], tail);
            markPackUsed();
        }
    }
    static int mhLogged = 0;
    if (mh && tail && mhLogged++ < 1) LOG("skin: multi-hit hold gets hold_mh.png's tail");
}
static void scanNotesFull(Obj* jc, Obj** e[4], const int n[4], int total) {
    int mapBefore = g_mapN;
    // the game's multi-hit sprites (judge line fields), remembered before the lines get ours
    Obj** lines = nullptr;
    int nl = listView(fld<Obj*>(jc, S.jcLines), &lines);
    captureHL(lines, nl);
    // plain notes first (they set each kind's scale), then the multi-hit sprites, then once more for those
    const int srOff[3] = {S.ccSR, S.dcSR, S.fcSR};
    const int lists[3] = {0, 1, 3};  // click, drag, flick lists (2 = holds)
    for (int pass = 0; pass < 2; pass++) {
        int before = g_mapN;
        for (int t = 0; t < 3; t++)
            for (int i = 0; i < n[lists[t]]; i++) skinPlainNote(e[lists[t]][i], t, srOff[t], i == 0);
        for (int i = 0; i < n[2]; i++) skinHoldNote(e[2][i]);
        applyLineHL(lines, nl);
        if (g_mapN == before) break;
    }
    static int logged = 0;
    if (logged++ < 3) LOG("skin: %d notes skinned (%d sprite pairs, %d set by the game turned into the skin's so far)", total,
                          g_mapN, g_swapsAtSource);
    g_stableScans = g_mapN == mapBefore && !g_deferred ? g_stableScans + 1 : 0;
}
static void scanNotes(bool timerDue, bool forceFull) {
    if (af2024OwnsNotes()) return;
    Obj* pc = (Obj*)g_pc.get();
    Obj* jc = alive(pc) ? fld<Obj*>(pc, S.pcJc) : nullptr;
    Obj* num = alive(jc) ? fld<Obj*>(jc, S.jcNum) : nullptr;
    if (!alive(num)) return;
    Obj** e[4];
    int n[4], total = 0;
    bool grew = false, listChanged = false;
    for (int i = 0; i < 4; i++) {
        Obj* lo = fld<Obj*>(num, S.numLists[i]);
        n[i] = listView(lo, &e[i]);
        total += n[i];
        if (n[i] > g_lastN[i]) grew = true;
        if (g_lastList[i].get() != lo) {
            listChanged = true;
            g_lastList[i].set(lo);
        }
        g_lastN[i] = n[i];
    }
    if (g_lastLoadGen != g_loadGen) {
        g_lastLoadGen = g_loadGen;
        g_stableScans = 0;
        forceFull = true;
    }
    // only new notes, list replacements, or unsettled scans need an immediate full walk; judged notes just leave
    if (forceFull || grew || listChanged || (timerDue && g_stableScans < 3)) {
        g_sweepActive = false;
        if ((grew || listChanged) && g_stableScans >= 3) g_nextScan = 5.f;
        PerfScope ps(PF_SKIN_SCAN);
        scanNotesFull(jc, e, n, total);
        return;
    }
    if (timerDue && !g_sweepActive) {
        g_sweepActive = true;
        g_sweepList = 0;
        g_sweepIdx = -1;
        g_sweepMapBefore = g_mapN;
    }
    if (!g_sweepActive) return;
    PerfScope ps(PF_SKIN_SCAN);
    static const int order[4] = {0, 1, 3, 2};
    const int srOff[3] = {S.ccSR, S.dcSR, S.fcSR};
    int budget = 128;
    int mapBefore = g_mapN;
    g_deferred = false;
    while (g_sweepList < 4 && budget > 0) {
        int li = order[g_sweepList];
        int cnt = n[li];
        if (g_sweepIdx < 0 || g_sweepIdx >= cnt) g_sweepIdx = cnt - 1;
        while (g_sweepIdx >= 0 && budget > 0) {
            Obj* note = e[li][g_sweepIdx--];
            if (li == 2) {
                skinHoldNote(note);
                budget -= 2;
            } else {
                int t = li == 3 ? 2 : li;
                skinPlainNote(note, t, srOff[t], false);
                budget--;
            }
        }
        if (g_sweepIdx < 0) {
            g_sweepList++;
            g_sweepIdx = -1;
        }
    }
    if (g_mapN != mapBefore || g_deferred) {
        g_sweepActive = false;
        g_stableScans = 0;
        g_nextScan = 1.f;
        scanNotesFull(jc, e, n, total);
        return;
    }
    if (g_sweepList >= 4) {
        Obj** lines = nullptr;
        int nl = listView(fld<Obj*>(jc, S.jcLines), &lines);
        captureHL(lines, nl);
        applyLineHL(lines, nl);
        g_sweepActive = false;
        g_nextScan = 5.f;
        if (g_mapN != g_sweepMapBefore || g_deferred) {
            g_stableScans = 0;
            g_nextScan = 1.f;
            scanNotesFull(jc, e, n, total);
        } else {
            g_stableScans++;
        }
    }
}
void skinRefreshNotes() {
    if (!skinActive()) return;
    g_stableScans = 0;  // new note objects: watch closely again for a moment
    g_sweepActive = false;
    g_nextScan = 1.f;
    scanNotes(true, true);
}

static void restoreRenderer(Obj* sr) {
    if (!alive(sr) || !S.srGetSprite) return;
    Obj* cur = callm<Obj*>(S.srGetSprite, sr);
    if (!cur) return;
    Obj* orig = skinOriginalSprite(cur);
    if (orig && orig != cur) setSpriteRaw(sr, orig);
}

static void restoreNoteFields(Obj* note) {
    if (!alive(note)) return;
    const SpriteFields* f = spriteFields(il2cpp_object_get_class(note));
    for (int i = 0; f && i < f->n; i++) {
        if (!f->arr[i]) {
            Obj*& slot = fld<Obj*>(note, f->off[i]);
            if (slot) {
                Obj* orig = skinOriginalSprite(slot);
                if (orig && orig != slot) slot = orig;
            }
            continue;
        }
        Il2CppArray* a = fld<Il2CppArray*>(note, f->off[i]);
        Obj** s = a ? (Obj**)arrayData(a) : nullptr;
        for (uintptr_t j = 0; a && j < a->max_length && j < 16; j++) {
            if (s[j]) {
                Obj* orig = skinOriginalSprite(s[j]);
                if (orig && orig != s[j]) s[j] = orig;
            }
        }
    }
}

static bool isLevelAlive() { return alive((Obj*)g_pc.get()); }

// ---- hit effects ----
struct Fx {
    Handle sr;      // the game's own effect sprite renderer, now showing our frames
    Handle go;      // the effect object: whatever else renders under it (its sparks, made after the clone) is hidden
    Handle tr;      // main renderer's transform, cached at clone time
    Handle origSprite;  // the game's original effect sprite, restored if detached early
    float born;
    Color c;
    bool good;
    Vec3 scale;     // its local scale for our frame size (the game's animation is overridden every frame)
    Handle rs;      // its renderers, looked up again only on a few early frames (the sparks appear after the clone)
    int frames;     // frames it has been on screen
};
static Fx g_fx[96];
static int g_fxNext = 0;
static int g_fxLive = 0;  // effects on screen at the last tick (0: fxTick has nothing to do)
static void fxClearAll() {
    for (Fx& f : g_fx) {
        f.sr.clear();
        f.go.clear();
        f.tr.clear();
        f.origSprite.clear();
        f.rs.clear();
    }
    g_fxLive = 0;
}
static void fxDetachAll() {
    for (Fx& f : g_fx) {
        Obj* sr = (Obj*)f.sr.get();
        if (alive(sr)) {
            if (S.rEnabled) callm<void>(S.rEnabled, sr, false);
            Obj* orig = (Obj*)f.origSprite.get();
            setSpriteRaw(sr, alive(orig) ? orig : nullptr);
        }
    }
    fxClearAll();
}
static int g_inLevelFrames = 0;  // frames since the level started (clone logging only during play)
static Handle g_setting;          // the settings scene (its delay preview gets the skin too)

static bool isSettingAlive() { return alive((Obj*)g_setting.get()); }

// Put every active note controller, note renderer, judge line HL field, and settings preview renderer back
// on the game's original sprite before releasing the outgoing skin pack (C3).
static void restoreLevelHolders() {
    if (!S.ok || (g_mapN == 0 && !g_endOrig.h)) return;
    Obj* pc = (Obj*)g_pc.get();
    if (alive(pc)) {
        Obj* jc = fld<Obj*>(pc, S.pcJc);
        if (alive(jc)) {
            Obj** lines = nullptr;
            int nl = listView(fld<Obj*>(jc, S.jcLines), &lines);
            for (int l = 0; l < nl; l++) {
                if (!alive(lines[l])) continue;
                for (int k = 0; k < 5; k++) {
                    if (S.jlHL[k] < 0) continue;
                    Obj* cur = fld<Obj*>(lines[l], S.jlHL[k]);
                    Obj* orig = cur ? skinOriginalSprite(cur) : nullptr;
                    if (orig && orig != cur) fld<Obj*>(lines[l], S.jlHL[k]) = orig;
                }
            }
            Obj* num = fld<Obj*>(jc, S.jcNum);
            if (alive(num)) {
                const int srOff[4] = {S.ccSR, S.dcSR, -1, S.fcSR};
                for (int li = 0; li < 4; li++) {
                    Obj** notes = nullptr;
                    int cnt = listView(fld<Obj*>(num, S.numLists[li]), &notes);
                    for (int i = 0; i < cnt; i++) {
                        Obj* note = notes[i];
                        if (!alive(note)) continue;
                        restoreNoteFields(note);
                        if (li == 2) {
                            Obj* parts[3] = {S.hHead >= 0 ? fld<Obj*>(note, S.hHead) : nullptr,
                                             S.hBody >= 0 ? fld<Obj*>(note, S.hBody) : nullptr,
                                             S.hEnd >= 0 ? fld<Obj*>(note, S.hEnd) : nullptr};
                            for (Obj* r : parts) restoreRenderer(r);
                            Il2CppArray* rs = componentsInChildren(gameObject(note), S.SR);
                            int rn = rs ? (int)rs->max_length : 0;
                            for (int k = 0; k < rn; k++) restoreRenderer((Obj*)arrayData(rs)[k]);
                        } else {
                            Obj* sr = srOff[li] >= 0 ? fld<Obj*>(note, srOff[li]) : nullptr;
                            restoreRenderer(sr);
                            Obj* sr2 = getComponent(gameObject(note), S.SR);
                            if (sr2 != sr) restoreRenderer(sr2);
                        }
                    }
                }
            }
        }
    }
    Obj* st = (Obj*)g_setting.get();
    if (alive(st) && S.setNote >= 0) {
        Obj* o = fld<Obj*>(st, S.setNote);
        if (alive(o)) {
            const char* cn = il2cpp_class_get_name(il2cpp_object_get_class(o));
            Obj* go = !strcmp(cn, "GameObject") ? o : gameObject(o);
            Obj* sr = getComponent(go, S.SR);
            restoreRenderer(sr);
            Il2CppArray* rs = componentsInChildren(go, S.SR);
            int rn = rs ? (int)rs->max_length : 0;
            for (int k = 0; k < rn; k++) restoreRenderer((Obj*)arrayData(rs)[k]);
        }
    }
}

// The game's effect keeps its renderer (layer, material, camera all stay right: a renderer of our own drew nothing,
// 0.27.1): only its sprite, colour and size are ours, set again every frame after the game's animation.
void skinOnClone(Obj* src, Obj* clone) {
    // Every Instantiate passes here (materials too, while scenes load): compare pointers only, nothing else is
    // touched unless src is one of the two effect prefabs (0.26.0 called gameObject() on anything -> black screen)
    if (!skinActive() || !g_frameN || !src || !clone || af2024OwnsNotes()) return;
    Obj* pc = (Obj*)g_pc.get();
    bool good = false, perf = false;
    if (pc) {
        Obj* sc = alive(pc) ? fld<Obj*>(pc, S.pcScore) : nullptr;  // read now: not set yet at ProgressControl.Start
        Obj* sp = alive(sc) && S.scPerfect >= 0 ? fld<Obj*>(sc, S.scPerfect) : nullptr;
        Obj* gp = alive(sc) && S.scGood >= 0 ? fld<Obj*>(sc, S.scGood) : nullptr;
        good = gp && src == gp, perf = sp && src == sp;
    } else if (alive((Obj*)g_setting.get()) && !strcmp(il2cpp_class_get_name(il2cpp_object_get_class(src)), "GameObject")) {
        // the settings' delay preview: the same "perfect" effect prefab, found by its name
        char n[32] = "";
        objName(src, n, sizeof n);
        perf = !strcmp(n, "perfect");
        static int logged = 0;
        if (logged < 6) {
            logged++;
            LOG("skin: settings clone '%s'%s", n, perf ? " -> the skin's effect" : "");
        }
        if (!perf) return;
    } else {
        return;
    }
    if (!good && !perf) {
        static int logged = 0;  // which prefabs a level clones (distinct names), to find where sparks come from
        static char seen[12][48];
        if (logged < 12 && g_inLevelFrames > 0) {
            char n[64] = "?";
            objName(src, n, sizeof n);
            bool dup = !strcmp(n, "JudgeLine");
            for (int q = 0; q < logged && !dup; q++) dup = !strcmp(seen[q], n);
            if (dup) return;
            snprintf(seen[logged++], 48, "%s", n);
            LOG("skin: clone of '%s' (%s) left alone", n, il2cpp_class_get_name(il2cpp_object_get_class(src)));
        }
        return;
    }
    Obj* go = strcmp(il2cpp_class_get_name(il2cpp_object_get_class(clone)), "GameObject") == 0 ? clone : gameObject(clone);
    Il2CppArray* rs = componentsInChildren(go, S.Renderer);
    int n = rs ? (int)rs->max_length : 0;
    Obj* main = nullptr;
    Obj* mainTr = nullptr;
    Obj* mainOrigSp = nullptr;
    float width = 0;
    Vec3 ls0{1, 1, 1}, lossy{1, 1, 1};
    Color c = g_info.hitFxTinted ? argb(good ? g_info.colorGood : g_info.colorPerfect) : Color{1, 1, 1, 1};
    int sprites = 0, sparks = 0;
    for (int i = 0; i < n; i++) {
        Obj* r = (Obj*)arrayData(rs)[i];
        if (!alive(r)) continue;
        if (il2cpp_object_get_class(r) == S.SR) {
            sprites++;
            Obj* s = !main ? callm<Obj*>(S.srGetSprite, r) : nullptr;
            if (s) {
                Rect o = callm<Rect>(S.spRect, s);
                float ppu = callm<float>(S.spPPU, s);
                Obj* tr = goTransform(gameObject(r));
                lossy = callm<Vec3>(S.lossy, tr);
                if (S.trGetLocal) ls0 = callm<Vec3>(S.trGetLocal, tr);
                if (ppu > 0) width = o.w / ppu * lossy.x;
                main = r;
                mainTr = tr;
                mainOrigSp = s;
            } else {
                callm<void>(S.rEnabled, r, false);  // any other sprite of the effect
            }
        } else if (g_info.hideParticles) {
            callm<void>(S.rEnabled, r, false);
            sparks++;
        } else if (g_info.hitFxTinted && S.rGetMat && S.matHas && S.matSetColor) {  // the game's sparks, in skin colours
            Obj* m = callm<Obj*>(S.rGetMat, r);
            const char* props[2] = {"_Color", "_TintColor"};
            for (const char* p : props)
                if (m && callm<bool>(S.matHas, m, str(p))) callm<void>(S.matSetColor, m, str(p), c);
        }
    }
    if (!main || width <= 0) return;
    // our frame (100 px per unit) as wide as the game's sprite x hitFxScale, at the scale it has now
    Rect fr = callm<Rect>(S.spRect, (Obj*)g_frames[0].get());
    float frameW = fr.w / 100.f * (ls0.x != 0 ? lossy.x / ls0.x : 1);  // world width at local scale 1
    float k = frameW > 0 ? width * g_info.hitFxScale / frameW : 1;
    Fx& f = g_fx[g_fxNext];
    g_fxNext = (g_fxNext + 1) % 96;
    f.sr.set(main);
    f.go.set(go);
    f.tr.set(mainTr);
    f.origSprite.set(mainOrigSp);
    f.born = timeSinceLevelLoad();
    f.c = c;
    f.good = good;
    f.scale = Vec3{k, k, ls0.z};
    f.rs.clear();
    f.frames = 0;
    g_fxLive++;
    callm<void>(S.srSetSprite, main, (Obj*)g_frames[0].get());
    markPackUsed();
    callm<void>(S.srSetColor, main, c);
    if (S.trSetLocal && mainTr) callm<void>(S.trSetLocal, mainTr, f.scale);
    static int logged = 0;
    if (logged++ < 2)
        LOG("skin: %s effect: its renderer shows our frames (game sprite %.3f wide, local scale %.3f -> %.3f; %d sprites, "
            "%d sparks hidden, tint %s %.2f %.2f %.2f a %.2f, pack colour %08X)",
            good ? "Good" : "Perfect", width, ls0.x, k, sprites, sparks, g_info.hitFxTinted ? "on" : "off", c.r, c.g, c.b, c.a,
            good ? g_info.colorGood : g_info.colorPerfect);
}

// the sparks' material colour: the skin colour over the game's own spark colour (their particle colour is gold /
// blue; the material is white), so what shows is the skin colour
static Color sparkTint(bool good) {
    Color s = argb(good ? g_info.colorGood : g_info.colorPerfect);
    Color base = good ? Color{0.70f, 0.88f, 1.f, 1} : Color{1.f, 0.93f, 0.63f, 1};
    return Color{s.r / base.r, s.g / base.g, s.b / base.b, s.a};
}
// the skin's Perfect / Good colours as RRGGBB for rich text (the in-level judgement counts); false = no skin
bool skinJudgeHex(char perf[8], char good[8]) {
    if (!skinActive()) return false;
    snprintf(perf, 8, "%06X", g_info.colorPerfect & 0xFFFFFF);
    snprintf(good, 8, "%06X", g_info.colorGood & 0xFFFFFF);
    return true;
}
bool skinLineColors(Color out[2]) {
    if (!skinActive()) return false;
    out[0] = argb(g_info.colorPerfect);
    out[1] = argb(g_info.colorGood);
    return true;
}

static void fxTick() {
    if (!g_fxLive) return;
    PerfScope ps(PF_SKIN_FX);
    float now = timeSinceLevelLoad(), dur = g_info.hitFxDuration > 0 ? g_info.hitFxDuration : 0.5f;
    bool hideSparks = g_info.hideParticles;
    bool tintSparks = !hideSparks && g_info.hitFxTinted;
    Color tintPerf = tintSparks ? sparkTint(false) : Color{1, 1, 1, 1};
    Color tintGood = tintSparks ? sparkTint(true) : Color{1, 1, 1, 1};
    int live = 0;
    for (Fx& f : g_fx) {
        if (!f.sr.h) continue;
        Obj* sr = (Obj*)f.sr.get();
        if (!alive(sr)) {
            f.sr.clear();
            f.go.clear();
            f.tr.clear();
            f.origSprite.clear();
            f.rs.clear();
            continue;
        }
        int i = (int)((now - f.born) / dur * g_frameN);
        if (i >= g_frameN) {
            callm<void>(S.rEnabled, sr, false);
            f.sr.clear();
            f.go.clear();
            f.tr.clear();
            f.origSprite.clear();
            f.rs.clear();
            continue;
        }
        live++;
        if (i < 0) i = 0;
        // the game's own sparks (spawned by the effect after it was cloned): in the skin's colours (hidden with
        // hideParticles). The renderer list is looked up again on frames 0, 1, 2, 4, 8, 16, 32 of the effect;
        // when only tinting (not hiding), non-discovery frames need no renderer scan at all.
        int fr = f.frames++;
        bool fresh = fr <= 2 || fr == 4 || fr == 8 || fr == 16 || fr == 32;
        if (hideSparks || (tintSparks && fresh)) {
            Il2CppArray* rs = nullptr;
            if (fresh) {
                Obj* go = (Obj*)f.go.get();
                rs = alive(go) ? componentsInChildren(go, S.Renderer) : nullptr;
                if (rs && hideSparks) f.rs.set(rs);
            } else {
                rs = (Il2CppArray*)f.rs.get();
            }
            if (rs) {
                Obj** arr = (Obj**)arrayData(rs);
                uintptr_t rn = rs->max_length;
                if (hideSparks) {
                    for (uintptr_t k = 0; k < rn; k++) {
                        Obj* r = arr[k];
                        if (r && r != sr && alive(r)) callm<void>(S.rEnabled, r, false);  // the game may turn them on again
                    }
                } else {
                    Color tk = f.good ? tintGood : tintPerf;
                    for (uintptr_t k = 0; k < rn; k++) {
                        Obj* r = arr[k];
                        if (r && r != sr && alive(r)) critTintRenderer(r, tk);  // the material stays ours
                    }
                }
            }
        }
        callm<void>(S.srSetSprite, sr, (Obj*)g_frames[i].get());
        callm<void>(S.srSetColor, sr, f.c);  // after the game's fade animation
        if (S.trSetLocal) {
            Obj* tr = (Obj*)f.tr.get();
            if (tr) callm<void>(S.trSetLocal, tr, f.scale);
        }
    }
    g_fxLive = live;
}
// ---- the settings' delay preview: its note in the skin's tap look, its click effect (skinOnClone) and sounds ----
static Handle g_uiTap;      // the skin's tap image as a UI sprite
static Handle g_uiTapOrig;  // the game's original UI sprite for the delay preview note
static void uiTapRestoreOnly() {
    Obj* s = (Obj*)g_uiTap.get();
    if (!s) {
        g_uiTapOrig.clear();
        return;
    }
    Obj* st = (Obj*)g_setting.get();
    if (alive(st) && S.setNote >= 0 && S.Image && S.imgGetSprite && S.imgSprite) {
        Obj* o = fld<Obj*>(st, S.setNote);
        if (alive(o)) {
            const char* cn = il2cpp_class_get_name(il2cpp_object_get_class(o));
            Obj* go = !strcmp(cn, "GameObject") ? o : gameObject(o);
            Obj* img = getComponent(go, S.Image);
            if (!img) {
                Il2CppArray* a = componentsInChildren(go, S.Image);
                img = a && a->max_length ? (Obj*)arrayData(a)[0] : nullptr;
            }
            if (alive(img) && callm<Obj*>(S.imgGetSprite, img) == s) {
                Obj* orig = (Obj*)g_uiTapOrig.get();
                callm<void>(S.imgSprite, img, alive(orig) ? orig : nullptr);
            }
        }
    }
    g_uiTapOrig.clear();
}
static int releaseUiTap(bool defer, int scene) {
    return retireOrDestroyHandle(g_uiTap, defer, scene);
}
static void skinSettingFrame(void*) {
    Obj* st = (Obj*)g_setting.get();
    if (!st) return;
    if (!alive(st) || !skinActive()) {
        g_setting.clear();
        return;
    }
    fxTick();
    Obj* o = S.setNote >= 0 ? fld<Obj*>(st, S.setNote) : nullptr;
    if (!alive(o)) return;
    const char* cn = il2cpp_class_get_name(il2cpp_object_get_class(o));
    Obj* go = !strcmp(cn, "GameObject") ? o : gameObject(o);
    // a UI Image: the skin's tap texture, stretched over the note's rect
    Obj* img = S.Image ? getComponent(go, S.Image) : nullptr;
    if (!img && S.Image) {
        Il2CppArray* a = componentsInChildren(go, S.Image);
        img = a && a->max_length ? (Obj*)arrayData(a)[0] : nullptr;
    }
    if (img && S.imgSprite) {
        if (!alive((Obj*)g_uiTap.get())) {
            Obj* tex = (Obj*)g_tex[SK_CLICK].get();
            float w = (float)g_info.files[SK_CLICK].w, h = (float)g_info.files[SK_CLICK].h;
            Obj* sp = alive(tex) ? spriteSafe(tex, Rect{0, 0, w, h}, Vec2{0.5f, 0.5f}, 100.f) : nullptr;
            if (sp) g_uiTap.set(keep(sp));
        }
        Obj* s = (Obj*)g_uiTap.get();
        if (alive(s)) {
            Obj* cur = S.imgGetSprite ? callm<Obj*>(S.imgGetSprite, img) : nullptr;
            if (cur != s) {
                if (cur && !g_uiTapOrig.h) g_uiTapOrig.set(cur);
                callm<void>(S.imgSprite, img, s);
                markPackUsed();
            }
        }
        return;
    }
    // a world sprite: the same stand-in as a tap note's
    Obj* sr = getComponent(go, S.SR);
    if (!sr) {
        Il2CppArray* a = componentsInChildren(go, S.SR);
        sr = a && a->max_length ? (Obj*)arrayData(a)[0] : nullptr;
    }
    if (alive(sr)) swapRenderer(sr, R_CLICK);
}

void skinSettingStart(Obj* setting) {
    if (!S.ok) return;
    flushRetiredAssets();
    ensureLoaded();
    skinSoundsApply(skinActive());  // the preview's hit sound too
    g_setting.clear();
    g_uiTapOrig.clear();
    fxClearAll();
    if (!skinActive()) return;
    g_setting.set(setting);
    Obj* o = S.setNote >= 0 ? fld<Obj*>(setting, S.setNote) : nullptr;
    LOG("skin: settings preview, note is %s", o ? il2cpp_class_get_name(il2cpp_object_get_class(o)) : "missing");
    static bool registered = false;
    if (!registered) {
        registered = true;
        onEveryFrame(skinSettingFrame);
    }
}
// ---- per level ----
static void skinFrame(void*) {
    Obj* pc = (Obj*)g_pc.get();
    if (!pc) return;
    if (!alive(pc)) {
        g_pc.clear();
        for (Handle& h : g_lastList) h.clear();
        g_sweepActive = false;
        fxClearAll();
        return;
    }
    g_inLevelFrames++;
    fxTick();
    if (!g_sweepActive) g_nextScan -= unscaledDt();
    bool timerDue = !g_sweepActive && g_nextScan <= 0;
    if (timerDue && g_stableScans < 3) g_nextScan = 1.f;
    scanNotes(timerDue, false);
}

void skinLevelStart(Obj* pc) {
    if (!S.ok) return;
    flushRetiredAssets();
    ensureLoaded();
    g_pc.clear();
    for (Handle& h : g_lastList) h.clear();
    g_sweepActive = false;
    fxClearAll();
    skinSoundsApply(skinActive());  // the skin's hit sounds, or the game's back
    if (!skinActive()) return;
    g_pc.set(pc);
    for (int i = 0; i < 4; i++) g_lastN[i] = -1;
    g_sweepList = 0;
    g_sweepIdx = -1;
    g_sweepMapBefore = 0;
    g_lastLoadGen = g_loadGen;
    g_nextScan = 0;
    g_inLevelFrames = 0;
    g_diag = 0;
    for (Handle& h : g_hl) h.clear();
    for (Obj*& h : g_hlRaw) h = nullptr;
    g_endOrig.clear();
    g_stableScans = 0;
    // the game's sprites of the last song are gone (it loads them again per song): a fresh map, so it never fills up
    // (0.28.7 kept them: after two or three songs the 24 entries were full and notes stayed unskinned)
    for (int i = 0; i < g_mapN; i++) g_map[i].from.clear(), g_map[i].to.clear();
    g_mapN = 0;
    static bool registered = false;
    if (!registered) {
        registered = true;
        onEveryFrame(skinFrame);
    }
    LOG("skin: level start with '%s'", g_name);
}

// ---- import (settings panel) ----
static const char* errText(SkinError e) {
    switch (e) {
    case SKE_NOT_ZIP: return T("这不是 zip 压缩包。", "This is not a zip file.");
    case SKE_ZIP_CORRUPT: return T("压缩包已损坏。", "The zip file is damaged.");
    case SKE_ZIP_UNSUPPORTED: return T("压缩包用了不支持的格式（加密、zip64 或特殊压缩方式）。", "The zip uses an unsupported format (encryption, zip64 or an unusual compression).");
    case SKE_TOO_BIG: return T("皮肤包太大了。", "The skin pack is too big.");
    case SKE_NO_INFO: return T("缺少 info.yml，可能不是 Phira 格式的皮肤包。", "info.yml is missing: probably not a Phira skin pack.");
    case SKE_INFO_SYNTAX: return T("info.yml 格式有误。", "info.yml has a syntax error.");
    case SKE_INFO_VALUE: return T("info.yml 里有不合法的数值。", "info.yml has an invalid value.");
    case SKE_MISSING_FILE: return T("缺少必需的图片。", "A required image is missing.");
    case SKE_BAD_IMAGE: return T("有图片不是 PNG / JPG，或者超过 4096 像素。", "An image is not a PNG / JPG, or is over 4096 px.");
    case SKE_BAD_SOUND: return T("有音效文件格式不对。", "A sound file has the wrong format.");
    case SKE_NO_MEMORY: return T("内存不足。", "Out of memory.");
    default: return "";
    }
}

static void imported(int status, const char* path, const char* name) {
    if (status == 0) return;
    if (status < 0 || !path) {
        LOG("skin: import: the picker failed (%s)", name ? name : "?");
        saveMessage(T("没能打开文件", "Could not open the file"), name ? name : "");
        return;
    }
    uint8_t* b;
    uint32_t n;
    bool readOk = readAll(path, &b, &n);
    unlink(path);  // the picker's copy in the game's cache (one file per request since review 38)
    if (!readOk) {
        LOG("skin: import: %s could not be read (empty, over 256 MiB, or unreadable)", name ? name : path);
        saveMessage(T("没能读取文件", "Could not read the file"), T("文件为空、太大（超过 256 MB）或无法读取。", "The file is empty, too big (over 256 MB) or unreadable."));
        return;
    }
    LOG("skin: import: %s, %u bytes", name ? name : path, n);
    if (!libRead()) {
        LOG("skin: import of %s aborted: skins/index.txt could not be read", name ? name : path);
        saveMessage(T("没能保存皮肤包", "Could not keep the skin"),
                    T("皮肤库索引暂时无法读取，请稍后再试。", "Skin library index could not be read; please try again later."));
        free(b);
        return;
    }
    if (g_libN >= kLibMax) {
        LOG("skin: import of %s aborted: library full (%d/%d)", name ? name : path, g_libN, kLibMax);
        saveMessage(T("没能保存皮肤包", "Could not keep the skin"), T("最多 16 个皮肤包，先删掉几个吧。", "16 packs at most: delete some first."));
        free(b);
        return;
    }
    SkinResult res;
    char msg[700];
    if (!loadPack(b, n, &res)) {
        LOG("skin: import of %s rejected: %s %s", name ? name : path, skinErrorName(res.err), res.detail);
        snprintf(msg, sizeof msg, "%s\n\n%s", errText(res.err), res.detail);
        saveMessage(T("皮肤包无法使用", "This skin pack cannot be used"), msg);
        free(b);
        return;
    }
    int id = libAdd(b, n, g_name, g_author);
    free(b);
    if (!id) {
        LOG("skin: import: %s read fine but could not be kept (%d of %d packs in the library)", name ? name : path, g_libN, kLibMax);
        releaseLoadedPack();  // the textures are of a pack we could not keep
        skinSoundsUnload();
        saveMessage(T("没能保存皮肤包", "Could not keep the skin"), g_libN >= kLibMax ? T("最多 16 个皮肤包，先删掉几个吧。", "16 packs at most: delete some first.") : T("写入失败，存储空间可能不足。", "Writing failed; storage may be full."));
        return;
    }
    g_loadedId = id;
    g_failedId = 0;
    skinLookFree();  // the preview starts over (a deleted pack's id may be this one)
    g_cfg.skin = true;
    g_cfg.skinId = id;
    g_cfg.critical = false;
    configSave();
    panelRefresh();
    LOG("skin: imported %s as pack %d", name ? name : path, id);
    char by[200] = "";
    if (g_author[0]) snprintf(by, sizeof by, T("（作者：%s）", " (by %s)"), g_author);
    snprintf(msg, sizeof msg, T("%s%s\n\n已开启，下一首歌生效。皮肤开启时不区分大小 P。", "%s%s\n\nOn from the next song. Critical Perfect is off while a skin is on."),
             g_name, by);
    saveMessage(T("皮肤已导入", "Skin imported"), msg);
}

void skinImport() {
    char copy[600] = "";
    if (!saveTempFile(copy, sizeof copy, "PhiMeSkin", "skin.zip")) copy[0] = 0;
    if (pickerAvailable() && pickerOpen(PICK_ZIP, copy, imported)) return;
    char hint[700];
    snprintf(hint, sizeof hint, T("系统文件选择器打不开。可以把皮肤包改名为 skin.zip 放进：\n%s\n然后重启游戏。", "The file picker could not open. Rename the pack to skin.zip, put it in:\n%s\nand restart the game."), saveFolderHint());
    saveMessage(T("导入皮肤包", "Import a skin"), hint);
}

// ---- the panel's 皮肤 page ----
int skinLibCount() {
    libRead();
    return g_libN;
}
bool skinLibEntry(int i, int* id, const char** name, const char** author) {
    if (i < 0 || i >= g_libN) return false;
    *id = g_lib[i].id;
    *name = g_lib[i].name;
    *author = g_lib[i].author;
    return true;
}
int skinCurrent() { return g_cfg.skin ? g_cfg.skinId : 0; }
bool skinBroken(int id) { return id && id == g_failedId && g_loadErr; }

// ---- the panel's preview: a pack's pictures as UI sprites ----
// The pack in use shares the level's textures and hit effect frames (nothing extra in memory). Any other pack is
// decoded on its own (GPU-only textures) and dropped when another pack is previewed or the panel closes.
static struct {
    int id = -1, gen = -1;  // gen: g_loadGen while it shares the loaded pack, -1 = its own textures
    int failed = 0;         // a pack that could not be read (not tried again on every page build)
    Handle tex[SK_FILE_COUNT];
    Handle spr[6];          // tap, drag, flick, hold head / body / end
    Handle frames[256];
    int frameN = 0;
    float aspect[6];
    SkinPack info;          // values only
    bool sounds = false;
} PV;

static void pvDrop(bool defer = false, int scene = -1) {
    for (Handle& h : PV.spr) retireOrDestroyHandle(h, defer, scene);
    for (int i = 0; i < PV.frameN; i++) retireOrDestroyHandle(PV.frames[i], defer, scene);
    PV.frameN = 0;
    for (Handle& h : PV.tex) retireOrDestroyHandle(h, defer, scene);
    PV.id = PV.gen = -1;
}
static bool isSharedPreviewActive() { return PV.gen >= 0; }
static void pvDropIfShared(bool defer, int scene) {
    if (PV.gen >= 0) pvDrop(defer, scene);
}

static Obj* uiSprite(Obj* tex, Rect r) {  // part of a picture as a sprite, centre pivot
    Obj* s = alive(tex) && r.w >= 1 && r.h >= 1 ? spriteSafe(tex, r, Vec2{0.5f, 0.5f}, 100.f) : nullptr;
    return s ? keep(s) : nullptr;
}
// tap, drag, flick, then hold.png cut like Phira: head at the bottom, the whole middle as the body, tail on top
static void pvSprites(Obj* const* tex, const SkinPack& p) {
    const int ti[3] = {SK_CLICK, SK_DRAG, SK_FLICK};
    for (int k = 0; k < 3; k++) {
        float w = (float)p.files[ti[k]].w, h = (float)p.files[ti[k]].h;
        PV.spr[k].set(uiSprite(tex[ti[k]], Rect{0, 0, w, h}));
        PV.aspect[k] = w > 0 ? h / w : 0.1f;
    }
    float W = (float)p.files[SK_HOLD].w, H = (float)p.files[SK_HOLD].h, top = (float)p.holdTop, bot = (float)p.holdBottom;
    Rect parts[3] = {{0, 0, W, bot}, {0, bot, W, H - top - bot}, {0, H - top, W, top}};
    for (int k = 0; k < 3; k++) {
        PV.spr[3 + k].set(uiSprite(tex[SK_HOLD], parts[k]));
        PV.aspect[3 + k] = W > 0 ? parts[k].h / W : 0.1f;
    }
}

static bool pvLoad(int id) {
    char path[600];
    libFile(id, path, sizeof path);
    uint8_t* b;
    uint32_t n;
    if (!readAll(path, &b, &n)) {
        LOG("skin: preview of pack %d: %s could not be read", id, path);
        return false;
    }
    SkinPack p;
    SkinResult res;
    bool ok = skinPackLoad(b, n, &p, &res);
    free(b);
    if (!ok) {
        LOG("skin: preview of pack %d: %s %s", id, skinErrorName(res.err), res.detail);
        return false;
    }
    Obj* tex[SK_FILE_COUNT] = {};
    const int need[] = {SK_CLICK, SK_DRAG, SK_FLICK, SK_HOLD, SK_HIT_FX};
    for (int i : need) {
        if (!p.files[i].data) continue;
        float k;
        tex[i] = makeTexture(p.files[i], &k, true);
        if (k != 1 && i == SK_HOLD) {  // the atlas cuts are in the picture's pixels
            p.holdTop = (int)(p.holdTop * k + 0.5f);
            p.holdBottom = (int)(p.holdBottom * k + 0.5f);
        }
        PV.tex[i].set(tex[i]);
    }
    PV.sounds = p.files[SK_SND_CLICK].data || p.files[SK_SND_DRAG].data || p.files[SK_SND_FLICK].data;
    const SkinBlob& fx = p.files[SK_HIT_FX];
    PV.frameN = cutFrames(tex[SK_HIT_FX], fx.w, fx.h, p.hitFxCols, p.hitFxRows, PV.frames, 256);
    pvSprites(tex, p);
    PV.info = p;
    for (SkinBlob& f : PV.info.files) f.data = nullptr;  // freed below
    skinPackFree(&p);
    PV.gen = -1;
    LOG("skin: preview of pack %d ('%s'): %d effect frames, sounds %s", id, PV.info.name, PV.frameN,
        PV.sounds ? "yes" : "no");
    return true;
}

bool skinLookGet(int id, SkinLook* L) {
    *L = SkinLook{};
    if (!S.ok || id <= 0 || id == PV.failed) return false;
    libRead();
    if (id == skinCurrent()) ensureLoaded();  // the pack in use: loaded for the levels anyway
    bool shared = g_loaded && g_loadedId == id;
    bool fresh = PV.id == id && (shared ? PV.gen == g_loadGen : PV.gen < 0);
    if (!fresh) {
        pvDrop();
        if (shared) {
            Obj* tex[SK_FILE_COUNT] = {};
            for (int i = 0; i < SK_SND_CLICK; i++) tex[i] = (Obj*)g_tex[i].get();
            pvSprites(tex, g_info);
            PV.info = g_info;
            PV.sounds = g_infoSounds;
            PV.gen = g_loadGen;
            markPackUsed();
        } else if (!pvLoad(id)) {
            PV.failed = id;
            pvDrop();
            return false;
        }
        PV.id = id;
    }
    for (int k = 0; k < 6; k++) {
        L->spr[k] = (Obj*)PV.spr[k].get();
        L->aspect[k] = PV.aspect[k];
    }
    L->frameN = PV.gen >= 0 ? g_frameN : PV.frameN;
    L->fxCols = PV.info.hitFxCols;
    L->fxRows = PV.info.hitFxRows;
    L->fxDuration = PV.info.hitFxDuration > 0 ? PV.info.hitFxDuration : 0.5f;
    L->fxScale = PV.info.hitFxScale > 0 ? PV.info.hitFxScale : 1;
    L->fxAspect = 1;
    Obj* f0 = skinLookFrame(0);
    if (f0) {
        Rect r = callm<Rect>(S.spRect, f0);
        if (r.w > 0) L->fxAspect = r.h / r.w;
    }
    L->fxTinted = PV.info.hitFxTinted;
    L->keepHead = PV.info.holdKeepHead;
    L->sounds = PV.sounds;
    L->perfect = argb(PV.info.colorPerfect);
    L->good = argb(PV.info.colorGood);
    L->perfectHex = PV.info.colorPerfect & 0xFFFFFF;
    L->goodHex = PV.info.colorGood & 0xFFFFFF;
    L->name = PV.info.name;
    L->author = PV.info.author;
    L->desc = PV.info.description;
    return true;
}
Obj* skinLookFrame(int i) {
    bool shared = PV.gen >= 0;
    int n = shared ? g_frameN : PV.frameN;
    if (PV.id < 0 || i < 0 || i >= n) return nullptr;
    return (Obj*)(shared ? g_frames : PV.frames)[i].get();
}
void skinLookFree() {
    pvDrop();
    PV.failed = 0;
}

void skinUse(int id) {
    if (id == 0) {
        g_cfg.skin = false;
        if (g_loaded) {
            releaseLoadedPack();
            skinSoundsUnload();
        }
    } else {
        g_cfg.skin = true;
        g_cfg.skinId = id;
        g_cfg.critical = false;
        if (g_failedId == id) g_failedId = 0;  // try it again
        ensureLoaded();
        if (g_failedId == id) {
            g_cfg.skin = false;
            saveMessage(T("皮肤包读不出来了", "The skin could not be read"), T("文件可能被删掉或损坏了，删掉它重新导入吧。", "The file may be gone or damaged: delete it and import it again."));
        }
    }
    configSave();
    panelRefresh();
    LOG("skin: using %d (%s)", id, g_cfg.skin ? "on" : "off");
}

static int g_pendingDelete = 0;
static void doDelete() {
    if (!libRead()) {
        LOG("skin: delete aborted: skins/index.txt could not be read");
        return;
    }
    int id = g_pendingDelete;
    for (int i = 0; i < g_libN; i++)
        if (g_lib[i].id == id) {
            for (int k = i; k < g_libN - 1; k++) g_lib[k] = g_lib[k + 1];
            g_libN--;
            break;
        }
    char p[600];
    libFile(id, p, sizeof p);
    unlink(p);
    if (!libWrite()) LOG("skin: warning: could not update index.txt after deleting pack %d", id);
    g_legacyTried = false;
    libMigrateLegacy();  // if legacy skin.zip was waiting for a free slot, retry now
    if (g_cfg.skinId == id) {
        g_cfg.skin = false;
        g_cfg.skinId = 0;
        configSave();
    }
    if (g_loadedId == id) {
        releaseLoadedPack();
        skinSoundsUnload();
    }
    pvDrop();  // (a new import may get this id again)
    PV.failed = 0;
    panelRefresh();
    LOG("skin: pack %d deleted", id);
}
void skinAskDelete(int id) {
    static char body[300];
    const char* name = "?";
    for (int i = 0; i < g_libN; i++)
        if (g_lib[i].id == id) name = g_lib[i].name;
    g_pendingDelete = id;
    snprintf(body, sizeof body, T("删除皮肤包「%s」？", "Delete the skin \"%s\"?"), name);
    SaveDialog d = {};
    d.title = T("删除皮肤包", "Delete skin");
    d.body = body;
    d.cancel = T("取消", "Cancel");
    d.ok = T("删除", "Delete");
    d.onOk = doDelete;
    saveDialog(d);
}

bool skinInstall() {
    S.Texture2D = findClass("UnityEngine", "Texture2D");
    g_Sprite = findClass("UnityEngine", "Sprite");
    S.Image = findClass("UnityEngine.UI", "Image");
    S.imgSprite = S.Image ? findMethod(S.Image, "set_sprite", 1) : nullptr;
    S.imgGetSprite = S.Image ? findMethod(S.Image, "get_sprite", 0) : nullptr;
    Il2CppClass* SetC = findClass("", "Setting");
    S.setNote = SetC ? fieldOffset(SetC, "note") : -1;
    S.Byte = findClass("System", "Byte");
    S.SR = findClass("UnityEngine", "SpriteRenderer");
    S.Renderer = findClass("UnityEngine", "Renderer");
    Il2CppClass* Sprite = findClass("UnityEngine", "Sprite");
    Il2CppClass* IC = findClass("UnityEngine", "ImageConversion");
    Il2CppClass* Tex = findClass("UnityEngine", "Texture");
    Il2CppClass* Tr = findClass("UnityEngine", "Transform");
    Il2CppClass* PC = findClass("", "ProgressControl");
    Il2CppClass* JC = findClass("", "JudgeControl");
    Il2CppClass* JL = findClass("", "JudgeLineControl");
    Il2CppClass* NUM = findClass("", "NoteUpdateManager");
    Il2CppClass* SC = findClass("", "ScoreControl");
    S.ClickC = findClass("", "ClickControl");
    S.DragC = findClass("", "DragControl");
    S.FlickC = findClass("", "FlickControl");
    S.HoldC = findClass("", "HoldControl");
    if (!S.Texture2D || !S.Byte || !S.SR || !S.Renderer || !Sprite || !IC || !Tr || !PC || !JC || !JL || !NUM || !SC)
        return false;
    S.texCtor = findMethod(S.Texture2D, ".ctor", 2, IL2CPP_TYPE_I4);
    S.getPixels = findMethod(S.Texture2D, "GetPixels32", 0);
    S.setPixels = findMethod(S.Texture2D, "SetPixels32", 1);
    S.texApply = findMethod(S.Texture2D, "Apply", 0);
    S.Color32 = findClass("UnityEngine", "Color32");
    S.loadImage = findMethod(IC, "LoadImage", 3);
    S.texWrap = Tex ? findMethod(Tex, "set_wrapMode", 1) : nullptr;
    K.texW = Tex ? findMethod(Tex, "get_width", 0) : nullptr;
    K.texH = Tex ? findMethod(Tex, "get_height", 0) : nullptr;
    Il2CppClass* SI = findClass("UnityEngine", "SystemInfo");
    Il2CppClass* RT = findClass("UnityEngine", "RenderTexture");
    Il2CppClass* Gfx = findClass("UnityEngine", "Graphics");
    K.maxSize = SI ? findMethod(SI, "get_maxTextureSize", 0) : nullptr;
    K.rtGet = RT ? findMethod(RT, "GetTemporary", 3, IL2CPP_TYPE_I4) : nullptr;
    K.rtRelease = RT ? findMethod(RT, "ReleaseTemporary", 1) : nullptr;
    K.rtActive = RT ? findMethod(RT, "get_active", 0) : nullptr;
    K.rtSetActive = RT ? findMethod(RT, "set_active", 1) : nullptr;
    const char* blitSig[2] = {"Texture", "RenderTexture"};
    K.blit = Gfx ? findMethodSig(Gfx, "Blit", 2, blitSig) : nullptr;
    K.readPixels = findMethod(S.Texture2D, "ReadPixels", 3);
    S.spriteCreate = findMethod(Sprite, "Create", 7);
    S.spRect = findMethod(Sprite, "get_rect", 0);
    S.spPPU = findMethod(Sprite, "get_pixelsPerUnit", 0);
    S.spPivot = findMethod(Sprite, "get_pivot", 0);
    S.srGetSprite = findMethod(S.SR, "get_sprite", 0);
    S.srSetSprite = findMethod(S.SR, "set_sprite", 1);
    S.srSetColor = findMethod(S.SR, "set_color", 1);
    S.rEnabled = findMethod(S.Renderer, "set_enabled", 1);
    S.rGetOrder = findMethod(S.Renderer, "get_sortingOrder", 0);
    S.rSetOrder = findMethod(S.Renderer, "set_sortingOrder", 1);
    S.rGetLayer = findMethod(S.Renderer, "get_sortingLayerID", 0);
    S.rSetLayer = findMethod(S.Renderer, "set_sortingLayerID", 1);
    S.lossy = findMethod(Tr, "get_lossyScale", 0);
    S.trGetLocal = findMethod(Tr, "get_localScale", 0);
    S.trSetLocal = findMethod(Tr, "set_localScale", 1);
    Il2CppClass* UObj = findClass("UnityEngine", "Object");
    S.hideFlags = UObj ? findMethod(UObj, "set_hideFlags", 1) : nullptr;
    Il2CppClass* GO = findClass("UnityEngine", "GameObject");
    Il2CppClass* Mat = findClass("UnityEngine", "Material");
    S.goGetLayer = GO ? findMethod(GO, "get_layer", 0) : nullptr;
    S.goSetLayer = GO ? findMethod(GO, "set_layer", 1) : nullptr;
    S.rGetShared = findMethod(S.Renderer, "get_sharedMaterial", 0);
    S.srDrawMode = findMethod(S.SR, "get_drawMode", 0);
    S.srSize = findMethod(S.SR, "get_size", 0);
    Il2CppClass* GI = findClass("", "GameInformation");
    S.giMain = GI ? il2cpp_class_get_field_from_name(GI, "_main") : nullptr;
    S.giNoteScale = GI ? fieldOffset(GI, "noteScale") : -1;
    // (Renderer.set_sharedMaterial / get_material are stripped in 4.0.x: the sparks are tinted by fxTick through
    // critTintRenderer instead; not looked up, so the log has no "method not found" for them)
    S.matHas = Mat ? findMethod(Mat, "HasProperty", 1, IL2CPP_TYPE_STRING) : nullptr;
    S.matSetColor = Mat ? findMethod(Mat, "SetColor", 2, IL2CPP_TYPE_STRING) : nullptr;
    S.pcJc = fieldOffset(PC, "judgeControl");
    S.pcScore = fieldOffset(PC, "scoreControl");
    S.jcNum = fieldOffset(JC, "noteUpdateManager");
    S.jcLines = fieldOffset(JC, "judgeLineControls");
    const char* lists[4] = {"clickControls", "dragControls", "holdControls", "flickControls"};
    for (int i = 0; i < 4; i++) S.numLists[i] = fieldOffset(NUM, lists[i]);
    S.ccSR = S.ClickC ? fieldOffset(S.ClickC, "_spriteRenderer") : -1;
    S.dcSR = S.DragC ? fieldOffset(S.DragC, "_spriteRenderer") : -1;
    S.fcSR = S.FlickC ? fieldOffset(S.FlickC, "_spriteRenderer") : -1;
    S.hHead = S.HoldC ? fieldOffset(S.HoldC, "_holdHeadSpriteRenderer") : -1;
    S.hBody = S.HoldC ? fieldOffset(S.HoldC, "_holdSpriteRenderer") : -1;
    S.hEnd = S.HoldC ? fieldOffset(S.HoldC, "_holdEndSpriteRenderer1") : -1;
    S.scPerfect = fieldOffset(SC, "perfectJudge");
    S.scGood = fieldOffset(SC, "goodJudge");
    const char* hl[5] = {"ClickHL", "DragHL", "FlickHL", "HoldHL0", "HoldHL1"};
    for (int i = 0; i < 5; i++) S.jlHL[i] = fieldOffset(JL, hl[i]);
    S.jlHL[5] = -1;
    const void* must[] = {S.texCtor, S.loadImage, S.spriteCreate, S.spRect, S.spPPU, S.spPivot, S.srGetSprite,
                          S.srSetSprite, S.srSetColor, S.rEnabled, S.rGetOrder, S.rSetOrder, S.rGetLayer, S.rSetLayer,
                          S.lossy};
    S.ok = true;
    for (const void* m : must) S.ok = S.ok && m;
    if (S.srSetSprite && !orig_setSprite)
        hookIcall(S.srSetSprite, "UnityEngine.SpriteRenderer::set_sprite(UnityEngine.Sprite)",
                  (void*)hk_setSprite, &orig_setSprite);
    LOG("skin: SpriteRenderer.sprite engine call %s", orig_setSprite ? "hooked (skin applied at the source)" : "NOT hooked");
    LOG("skin: %s; renderers tap %d drag %d flick %d hold %d/%d/%d, HL %d %d %d %d %d, effects %d %d",
        S.ok ? "ready" : "off (methods missing)", S.ccSR, S.dcSR, S.fcSR, S.hHead, S.hBody, S.hEnd, S.jlHL[0], S.jlHL[1],
        S.jlHL[2], S.jlHL[3], S.jlHL[4], S.scPerfect, S.scGood);
    return S.ok;
}
