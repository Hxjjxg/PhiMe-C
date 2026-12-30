// B30 查分: the save's Best 27 + Phi 3, worked out in the game like the community score checkers do.
//   single chart RKS = constant x ((acc - 55) / 45)^2 (0 below 70 %)
//   RKS = (the 27 best single RKS + the constants of the 3 hardest APs) / 30
// Per chart, 推分 = the accuracy that lifts the 2-decimal RKS by 0.01 (new APs not counted).
// Data: SongBase.AllSongs (SongsItem: songsId, songsName, levels, difficulty) and GameInformation.GetSongRecord,
// read once when the page opens. The game's own RankingScore is shown beside ours as a check.
//
// The page has two tabs: B30 (the grid) and 全部 (every played chart, a virtual scrolling list: a pool of rows
// rebound as it scrolls). Tapping a chart jumps to it in song select's 所有歌曲 (chapter "AllSong"):
//   - already in AllSong: like the game's Random button (SongSelector.RandomSong): targetSong = index in SongItems,
//     StartCoroutine("ToNowSong"); SetLevel picks the difficulty;
//   - else: SongSelector.Start reads SaveManagement "NowSongId" + chapter code and "NowLevel", so those are saved,
//     GameInformation.nowChapterCode = "AllSong" and SongSelector.StartNextScene("SongSelector") reloads it;
//   - AllSong still locked (story not done): no jump. Its lock is read from the chapter select's AllSong card
//     (ChapterInfo.locked active) and kept as PhiMeMod.allSongOpen.
// 一览图: the B30 laid out on a Screen Space - Camera canvas rendered by our own camera into a RenderTexture
// (layer 31, far below the scene), covers through the game's AddressableImageLoader
// ("Assets/Tracks/<id>/IllustrationLowRes.jpg"), read back with Texture2D.ReadPixels, ImageConversion.EncodeToPNG
// into <mod folder>/B30-<date>.png, shown turned 90 degrees. 保存到相册: iOS UIImageWriteToSavedPhotosAlbum (needs
// NSPhotoLibraryAddUsageDescription in Info.plist, else the Files export), Android MediaStore (Pictures/PhiMe,
// Android 10+, else the system save dialog).
#include "mod.h"
#if !defined(__APPLE__)
#include "jni_lite.h"
#endif

using namespace il2cpp;
using namespace unity;

extern "C" void qsort(void* base, size_t n, size_t size, int (*cmp)(const void*, const void*));

static const int C_COURSE = 0xFF993D;  // rks.cpp kCourse (1, 0.6, 0.24)
static const int C_CLAY = 0xD97757, C_IVORY = 0xFAF9F5, C_LINE = 0xE8E6DC, C_TEXT = 0x141413, C_MUTED = 0x87867F,
                 C_BODY = 0x3D3D3A, C_GOLD = 0xE7B24A, C_BLUE = 0x5AA9E6;

static struct {
    Il2CppClass* GI;
    const MethodInfo *allSongs, *getRec, *getRks;
    int giSong, songId, songName, songLevels, songDiff, recS, recA, recC;
    bool recCBool, ok;
} K;

// jump, image, photos: looked up when first needed
static struct {
    bool looked;
    Il2CppClass *SS, *SM, *MB, *AIL, *Cam, *RT, *Tex2D, *Canvas, *Raw, *GO, *Mask;
    const MethodInfo *ssSetLevel, *ssNext, *startCo, *saveStr, *saveInt, *aiCode, *camTarget, *camOrtho, *camClear,
        *camBg, *camMask, *camDepth, *rtCtor, *rtActive, *rtSetActive, *texCtor, *readPixels, *texApply, *png, *cvMode,
        *cvCam, *cvPlane, *goLayer, *rawTex;
    int ssNowSong, ssNowLevel, ssTarget, ssItems, itemSong, aiLoaded, aiHide;
    FieldInfo* fChapter;
} N;

struct Chart {
    char name[96], level[8], id[96];
    float k, a, rks;
    int s, li, best;  // li: index in SongsItem.levels; best: place among the best (-1 = not in the top 40)
    bool fc;
};
static Chart* g_ch = nullptr;
static int g_n = 0, g_cap = 0;
static int g_best[40], g_nBest = 0;  // indices by single RKS, best first (27 + the next few)
static int g_phi[3], g_nPhi = 0;     // APs, highest constant first
static float g_sum27 = 0, g_sumPhi = 0, g_rks = 0, g_gameRks = -1;
static bool g_course = false;  // 课题 B30: the course records (course.cpp) instead of the save's
static int g_nFc = 0, g_nAp = 0;

static Obj* gameInfo() {
    FieldInfo* f = K.GI ? il2cpp_class_get_field_from_name(K.GI, "_main") : nullptr;
    Obj* gi = nullptr;
    if (f) il2cpp_field_static_get_value(f, &gi);
    return gi;
}
// elements of a List<T> or a T[]
static int seq(Obj* o, void*** out) {
    *out = nullptr;
    if (!o) return 0;
    Il2CppClass* k = il2cpp_object_get_class(o);
    FieldInfo* fi = il2cpp_class_get_field_from_name(k, "_items");
    FieldInfo* fs = il2cpp_class_get_field_from_name(k, "_size");
    Il2CppArray* a;
    int n;
    if (fi && fs) {
        a = fld<Il2CppArray*>(o, (int)il2cpp_field_get_offset(fi));
        n = fld<int>(o, (int)il2cpp_field_get_offset(fs));
        if (!a || n < 0 || (uintptr_t)n > a->max_length) return 0;
    } else {
        const char* nm = il2cpp_class_get_name(k);
        size_t L = strlen(nm);
        if (L < 2 || nm[L - 2] != '[' || nm[L - 1] != ']') return 0;
        a = (Il2CppArray*)o;
        n = (int)a->max_length;
    }
    *out = arrayData(a);
    return n;
}
static float chartRks(float k, float a) {
    if (a < 70) return 0;
    float x = (a - 55) / 45;
    return k * x * x;
}

// ---------------- the numbers ----------------
static bool gather() {
    g_n = 0;
    g_nBest = g_nPhi = g_nFc = g_nAp = 0;
    g_sum27 = g_sumPhi = g_rks = 0;
    g_gameRks = -1;
    Obj* gi = gameInfo();
    Obj* base = gi && K.giSong >= 0 ? fld<Obj*>(gi, K.giSong) : nullptr;
    if (!base || !K.ok) return false;
    bool ok = false;
    Obj* list = invokeObj(K.allSongs, base, nullptr, &ok);
    void** songs;
    int ns = ok ? seq(list, &songs) : 0;
    int recs = 0;
    for (int i = 0; i < ns; i++) {
        Obj* s = (Obj*)songs[i];
        if (!s) continue;
        Il2CppString* id = fld<Il2CppString*>(s, K.songId);
        void** lv;
        int nl = seq(fld<Obj*>(s, K.songLevels), &lv);
        Obj* d = K.songDiff >= 0 ? fld<Obj*>(s, K.songDiff) : nullptr;
        if (!id || !d || strcmp(il2cpp_class_get_name(il2cpp_object_get_class(d)), "Single[]")) continue;
        float* diffs = (float*)arrayData((Il2CppArray*)d);
        int nd = (int)((Il2CppArray*)d)->max_length;
        char sid[160];
        if (utf8(id, sid, sizeof sid) <= 0) continue;
        for (int l = 0; l < nl && l < nd; l++) {
            if (!lv[l] || !(diffs[l] > 0)) continue;
            int sc;
            float a;
            bool fc;
            if (g_course) {
                char lname[16];
                if (diffs[l] > 100 || utf8((Il2CppString*)lv[l], lname, sizeof lname) <= 0) continue;  // > 100: no chart
                if (!courseRecGet(sid, lname, &sc, &a, &fc)) continue;
            } else {
                void* args[2] = {id, lv[l]};
                bool rok = false;
                Obj* rec = invokeObj(K.getRec, gi, args, &rok);
                if (!rok || !rec) continue;
                sc = fld<int>(rec, K.recS);
                a = fld<float>(rec, K.recA);
                fc = K.recCBool ? fld<bool>(rec, K.recC) : fld<int>(rec, K.recC) != 0;
            }
            if (sc <= 0 && a <= 0) continue;
            recs++;
            if (g_n == g_cap) {
                int cap = g_cap ? g_cap * 2 : 512;
                Chart* m = (Chart*)malloc(sizeof(Chart) * cap);
                if (!m) break;
                if (g_ch) {
                    memcpy(m, g_ch, sizeof(Chart) * g_n);
                    free(g_ch);
                }
                g_ch = m;
                g_cap = cap;
            }
            Chart& c = g_ch[g_n++];
            c.name[0] = c.level[0] = 0;
            snprintf(c.id, sizeof c.id, "%s", sid);
            Il2CppString* nm = K.songName >= 0 ? fld<Il2CppString*>(s, K.songName) : nullptr;
            if (!nm || utf8(nm, c.name, sizeof c.name) <= 0) utf8(id, c.name, sizeof c.name);
            utf8((Il2CppString*)lv[l], c.level, sizeof c.level);
            c.k = diffs[l];
            c.s = sc;
            c.a = a > 100 ? 100 : a;
            c.fc = fc;
            c.li = l;
            c.best = -1;
            c.rks = chartRks(c.k, c.a);
            if (sc >= 1000000) g_nAp++;
            else if (fc) g_nFc++;
        }
    }
    // best by single RKS (top 40 kept: 27 + candidates), APs by constant (top 3)
    for (int i = 0; i < g_n; i++) {
        const Chart& c = g_ch[i];
        if (c.rks > 0) {
            int p = g_nBest < 40 ? g_nBest++ : 40;
            while (p > 0 && g_ch[g_best[p - 1]].rks < c.rks) {
                if (p < 40) g_best[p] = g_best[p - 1];
                p--;
            }
            if (p < 40) g_best[p] = i;
        }
        if (c.s >= 1000000) {
            int p = g_nPhi < 3 ? g_nPhi++ : 3;
            while (p > 0 && g_ch[g_phi[p - 1]].k < c.k) {
                if (p < 3) g_phi[p] = g_phi[p - 1];
                p--;
            }
            if (p < 3) g_phi[p] = i;
        }
    }
    for (int i = 0; i < g_nBest; i++) g_ch[g_best[i]].best = i;
    for (int i = 0; i < g_nBest && i < 27; i++) g_sum27 += g_ch[g_best[i]].rks;
    for (int i = 0; i < g_nPhi; i++) g_sumPhi += g_ch[g_phi[i]].k;
    g_rks = (g_sum27 + g_sumPhi) / 30;
    if (K.getRks && !g_course) g_gameRks = callm<float>(K.getRks, gi);
    LOG("b30%s: %d songs, %d played charts, %d APs counted; RKS %.4f (best 27 %.3f + phi %.3f), game says %.4f",
        g_course ? " (课题)" : "", ns, recs, g_nPhi, g_rks, g_sum27, g_sumPhi, g_gameRks);
    return true;
}

// 课题 RKS: the same rule over the course records (course.cpp, PhiMeMod.course.<id>.<level>: course scoring, so an
// AP is 1000000 there too). -1 if the song list cannot be read. ~1000 PlayerPrefs reads: rks.cpp caches it.
float b30CourseRks(int* charts) {
    if (charts) *charts = 0;
    Obj* gi = gameInfo();
    Obj* base = gi && K.giSong >= 0 ? fld<Obj*>(gi, K.giSong) : nullptr;
    if (!base || !K.allSongs || K.songId < 0 || K.songLevels < 0 || K.songDiff < 0) return -1;
    bool ok = false;
    Obj* list = invokeObj(K.allSongs, base, nullptr, &ok);
    void** songs;
    int ns = ok ? seq(list, &songs) : 0;
    if (!ns) return -1;
    float best[27];
    int nBest = 0;
    float phi[3];
    int nPhi = 0, n = 0;
    for (int i = 0; i < ns; i++) {
        Obj* s = (Obj*)songs[i];
        if (!s) continue;
        Il2CppString* id = fld<Il2CppString*>(s, K.songId);
        void** lv;
        int nl = seq(fld<Obj*>(s, K.songLevels), &lv);
        Obj* d = fld<Obj*>(s, K.songDiff);
        if (!id || !d || strcmp(il2cpp_class_get_name(il2cpp_object_get_class(d)), "Single[]")) continue;
        float* diffs = (float*)arrayData((Il2CppArray*)d);
        int nd = (int)((Il2CppArray*)d)->max_length;
        char sid[160];
        if (utf8(id, sid, sizeof sid) <= 0) continue;
        for (int l = 0; l < nl && l < nd; l++) {
            float k = diffs[l];
            if (!lv[l] || !(k > 0) || k > 100) continue;  // (> 100: a custom slot without a chart)
            char lname[16];
            if (utf8((Il2CppString*)lv[l], lname, sizeof lname) <= 0) continue;
            int sc;
            float a;
            bool fc;
            if (!courseRecGet(sid, lname, &sc, &a, &fc)) continue;
            n++;
            float r = chartRks(k, a > 100 ? 100 : a);
            if (r > 0) {  // keep the 27 best, highest first
                int p = nBest < 27 ? nBest++ : 27;
                while (p > 0 && best[p - 1] < r) {
                    if (p < 27) best[p] = best[p - 1];
                    p--;
                }
                if (p < 27) best[p] = r;
            }
            if (sc >= 1000000) {  // the 3 hardest APs
                int p = nPhi < 3 ? nPhi++ : 3;
                while (p > 0 && phi[p - 1] < k) {
                    if (p < 3) phi[p] = phi[p - 1];
                    p--;
                }
                if (p < 3) phi[p] = k;
            }
        }
    }
    float sum = 0;
    for (int i = 0; i < nBest; i++) sum += best[i];
    for (int i = 0; i < nPhi; i++) sum += phi[i];
    if (charts) *charts = n;
    return sum / 30;
}

// The accuracy this chart needs for the 2-decimal RKS to go up by 0.01; 0 = not possible below 100 % (or already AP)
static float pushAcc(int idx, int rank) {
    const Chart& c = g_ch[idx];
    if (c.s >= 1000000) return 0;
    float shown = (float)(int)(g_rks * 100 + 0.5f) / 100;
    float need = (shown + 0.005f) * 30 - (g_sum27 + g_sumPhi);  // what the 27 must gain
    if (need < 0.00001f) need = 0.00001f;
    float floorRks = g_nBest >= 27 ? g_ch[g_best[26]].rks : 0;   // what an outsider has to beat
    float want = (rank >= 0 && rank < 27 ? c.rks : floorRks) + need;
    if (want > c.k) return 0;
    float a = 55 + 45 * __builtin_sqrtf(want / c.k);
    a = (float)(int)(a * 100 + 0.999f) / 100;  // up to the next 0.01 %
    if (a > 100) return 0;
    return a < c.a ? c.a : a;
}

static int diffColor(const char* lv) {
    if (!strcmp(lv, "EZ")) return 0x57B65A;
    if (!strcmp(lv, "HD")) return 0x3B7DD8;
    if (!strcmp(lv, "IN")) return 0xC93B3B;
    if (!strcmp(lv, "AT")) return 0x3A3A3A;
    return C_MUTED;
}
static void accText(char* b, int cap, float a) {  // cut, not rounded
    int ac = (int)(a * 100 + 0.0001f);
    snprintf(b, cap, "%d.%02d%%", ac / 100, ac % 100);
}
static void rks3(char* b, int cap, float r) {
    int r3 = (int)(r * 1000 + 0.0001f);
    snprintf(b, cap, "%d.%03d", r3 / 1000, r3 % 1000);
}
static void pushText(char* b, int cap, int idx) {
    const Chart& c = g_ch[idx];
    if (c.s >= 1000000) {
        snprintf(b, cap, "AP");
        return;
    }
    float pa = pushAcc(idx, c.best);
    if (pa > 0) {
        int pc = (int)(pa * 100 + 0.5f);
        snprintf(b, cap, T("推分 %d.%02d%%", "+0.01 at %d.%02d%%"), pc / 100, pc % 100);
    } else {
        snprintf(b, cap, "%s", T("推分需 AP", "only an AP helps"));
    }
}

// ---------------- game names for the jump / image (first use) ----------------
static bool lookUp() {
    if (N.looked) return N.SS != nullptr;
    N.looked = true;
    N.SS = findClass("", "SongSelector");
    N.SM = findClass("", "SaveManagement");
    N.MB = findClass("UnityEngine", "MonoBehaviour");
    N.AIL = findClass("", "AddressableImageLoader");
    N.Cam = findClass("UnityEngine", "Camera");
    N.RT = findClass("UnityEngine", "RenderTexture");
    N.Tex2D = findClass("UnityEngine", "Texture2D");
    N.Canvas = findClass("UnityEngine", "Canvas");
    N.Raw = findClass("UnityEngine.UI", "RawImage");
    N.GO = findClass("UnityEngine", "GameObject");
    N.Mask = findClass("UnityEngine.UI", "RectMask2D");
    Il2CppClass* SSI = findClass("", "SongSelectorItem");
    Il2CppClass* IC = findClass("UnityEngine", "ImageConversion");
    if (N.SS) {
        N.ssSetLevel = findMethod(N.SS, "SetLevel", 1);
        N.ssNext = findMethod(N.SS, "StartNextScene", 1);
        N.ssNowSong = fieldOffset(N.SS, "nowSong");
        N.ssNowLevel = fieldOffset(N.SS, "nowLevel");
        N.ssTarget = fieldOffset(N.SS, "targetSong");
        N.ssItems = fieldOffset(N.SS, "<SongItems>k__BackingField");
    }
    N.itemSong = SSI ? fieldOffset(SSI, "songInfo") : -1;
    N.startCo = N.MB ? findMethod(N.MB, "StartCoroutine", 1, IL2CPP_TYPE_STRING) : nullptr;
    N.saveStr = N.SM ? findMethod(N.SM, "SaveString", 2) : nullptr;
    N.saveInt = N.SM ? findMethod(N.SM, "SaveInt", 2) : nullptr;
    N.fChapter = K.GI ? il2cpp_class_get_field_from_name(K.GI, "nowChapterCode") : nullptr;
    if (N.AIL) {
        N.aiCode = findMethod(N.AIL, "set_Code", 1);
        N.aiLoaded = fieldOffset(N.AIL, "<ImageLoaded>k__BackingField");
        N.aiHide = fieldOffset(N.AIL, "disappearBeforeLoaded");
    }
    if (N.Cam) {
        N.camTarget = findMethod(N.Cam, "set_targetTexture", 1);
        N.camOrtho = findMethod(N.Cam, "set_orthographic", 1);
        N.camClear = findMethod(N.Cam, "set_clearFlags", 1);
        N.camBg = findMethod(N.Cam, "set_backgroundColor", 1);
        N.camMask = findMethod(N.Cam, "set_cullingMask", 1);
        N.camDepth = findMethod(N.Cam, "set_depth", 1);
    }
    if (N.RT) {
        static const char* const iii[] = {"Int32", "Int32", "Int32"};
        N.rtCtor = findMethodSig(N.RT, ".ctor", 3, iii);
        N.rtActive = findMethod(N.RT, "get_active", 0);
        N.rtSetActive = findMethod(N.RT, "set_active", 1);
    }
    if (N.Tex2D) {
        static const char* const sig[] = {"Int32", "Int32", "TextureFormat", "Boolean"};
        N.texCtor = findMethodSig(N.Tex2D, ".ctor", 4, sig);
        N.readPixels = findMethod(N.Tex2D, "ReadPixels", 3);
        N.texApply = findMethod(N.Tex2D, "Apply", 0);
    }
    N.png = IC ? findMethod(IC, "EncodeToPNG", 1) : nullptr;
    if (N.Canvas) {
        N.cvMode = findMethod(N.Canvas, "set_renderMode", 1);
        N.cvCam = findMethod(N.Canvas, "set_worldCamera", 1);
        N.cvPlane = findMethod(N.Canvas, "set_planeDistance", 1);
    }
    N.goLayer = N.GO ? findMethod(N.GO, "set_layer", 1) : nullptr;
    N.rawTex = N.Raw ? findMethod(N.Raw, "set_texture", 1) : nullptr;
    LOG("b30: jump %s (SetLevel %d StartNextScene %d StartCoroutine %d SaveString %d nowSong 0x%x targetSong 0x%x "
        "items 0x%x), image %s (cam %d rt %d readPixels %d png %d canvas %d layer %d loader %d raw %d)",
        N.ssSetLevel && N.ssNext && N.startCo && N.saveStr && N.saveInt && N.ssTarget >= 0 && N.ssItems >= 0 &&
                N.itemSong >= 0 && N.fChapter ? "ok" : "INCOMPLETE",
        !!N.ssSetLevel, !!N.ssNext, !!N.startCo, !!N.saveStr, N.ssNowSong, N.ssTarget, N.ssItems,
        N.camTarget && N.rtCtor && N.readPixels && N.png && N.cvMode && N.cvCam && N.goLayer ? "ok" : "INCOMPLETE",
        !!N.camTarget, !!N.rtCtor, !!N.readPixels, !!N.png, !!N.cvCam, !!N.goLayer, !!N.aiCode, !!N.rawTex);
    return N.SS != nullptr;
}

static void coverKey(char* b, int cap, const char* id) { snprintf(b, cap, "Assets/Tracks/%s/IllustrationLowRes.jpg", id); }
// the game's own loader on one of our Images: it loads the sprite (async) and puts it on the Image
static Obj* coverLoader(Obj* img, const char* id) {
    if (!N.AIL || !N.aiCode || !alive(img)) return nullptr;
    Obj* ail = addComponent(gameObject(img), N.AIL);
    if (!ail) return nullptr;
    if (N.aiHide >= 0) fld<bool>(ail, N.aiHide) = true;
    char key[200];
    coverKey(key, sizeof key, id);
    void* a[] = {str(key)};
    invokeSafe(N.aiCode, ail, a);
    return ail;
}
static void coverSet(Obj* ail, const char* id) {
    if (!alive(ail) || !N.aiCode) return;
    char key[200];
    coverKey(key, sizeof key, id);
    void* a[] = {str(key)};
    invokeSafe(N.aiCode, ail, a);
}

// ---------------- 所有歌曲 lock (from the chapter select) ----------------
typedef void (*VoidFn)(Obj*, const MethodInfo*);
static VoidFn orig_CSU = nullptr;
static int g_csInfos = -1, g_ciCode = -1, g_ciLocked = -1, g_csTick = 0, g_allOpen = -2;
static void hk_CSU(Obj* self, const MethodInfo* m) {
    orig_CSU(self, m);
    if (++g_csTick % 30 != 1 || g_csInfos < 0 || g_ciCode < 0 || g_ciLocked < 0) return;
    void** infos;
    int n = seq(fld<Obj*>(self, g_csInfos), &infos);
    if (n <= 0) return;
    int open = 0;  // no AllSong card at all = not there yet
    for (int i = 0; i < n; i++) {
        Obj* ci = (Obj*)infos[i];
        Il2CppString* code = alive(ci) ? fld<Il2CppString*>(ci, g_ciCode) : nullptr;
        char c[32];
        if (!code || utf8(code, c, sizeof c) <= 0 || strcmp(c, "AllSong")) continue;
        Obj* lk = fld<Obj*>(ci, g_ciLocked);
        open = alive(lk) && activeSelf(lk) ? 0 : 1;
        break;
    }
    if (g_allOpen == -2) g_allOpen = prefGetInt("PhiMeMod.allSongOpen", -1);
    if (open != g_allOpen) {
        g_allOpen = open;
        prefSetInt("PhiMeMod.allSongOpen", open);
        prefSave();
        LOG("b30: 所有歌曲 is %s (chapter select, %d cards)", open ? "open" : "locked / missing", n);
    }
}

// 1 = 所有歌曲 is open (seen on the chapter select), 0 = locked, -1 = not seen yet (favorite.cpp too)
int allSongOpenState() {
    if (g_allOpen == -2) g_allOpen = prefGetInt("PhiMeMod.allSongOpen", -1);
    return g_allOpen;
}

// ---------------- jump to a chart in 所有歌曲 ----------------
static void closePage(void*);
static struct {
    Handle ss;
    int target, level;
    float t;
    bool on;
} g_jump;

static bool chapterNow(char* out, int cap) {
    out[0] = 0;
    Il2CppString* s = nullptr;
    if (N.fChapter) il2cpp_field_static_get_value(N.fChapter, &s);
    return s && utf8(s, out, cap) > 0;
}
static int itemIndex(Obj* ss, const char* id) {
    void** items;
    int n = seq(fld<Obj*>(ss, N.ssItems), &items);
    for (int i = 0; i < n; i++) {
        Obj* it = (Obj*)items[i];
        Obj* song = it ? fld<Obj*>(it, N.itemSong) : nullptr;
        Il2CppString* sid = song ? fld<Il2CppString*>(song, K.songId) : nullptr;
        char b[160];
        if (sid && utf8(sid, b, sizeof b) > 0 && !strcmp(b, id)) return i;
    }
    return -1;
}
static void jumpTo(int idx) {
    if (idx < 0 || idx >= g_n) return;
    const Chart c = g_ch[idx];
    lookUp();
    if (g_allOpen == -2) g_allOpen = prefGetInt("PhiMeMod.allSongOpen", -1);
    if (g_allOpen != 1) {
        LOG("b30: jump to %s %s refused: 所有歌曲 %s", c.id, c.level, g_allOpen == 0 ? "locked" : "not seen yet");
        saveMessage(T("跳转不可用", "No jump"),
                    g_allOpen == 0 ? T("「所有歌曲」还没有解锁（主线剧情过完后才有），暂时不能一键跳转。",
                                       "\"All Songs\" is not unlocked yet (it opens after the main story).")
                                   : T("还不知道「所有歌曲」有没有解锁：先回章节选择界面看一眼再来。",
                                       "Not known yet whether \"All Songs\" is unlocked: visit the chapter select once."));
        return;
    }
    Obj* ss = N.SS ? findObjectOfType(N.SS) : nullptr;
    bool names = N.ssSetLevel && N.ssNext && N.startCo && N.saveStr && N.saveInt && N.ssTarget >= 0 && N.ssItems >= 0 &&
                 N.itemSong >= 0 && N.fChapter;
    if (!alive(ss) || !names || challengeUiActive()) {
        LOG("b30: jump refused (song selector %d, names %d, challenge %d)", alive(ss), names, challengeUiActive());
        saveMessage(T("跳转不可用", "No jump"), T("只能在选曲界面跳转（课题模式选曲时不行）。",
                                                 "Only from the song select (not while picking a course)."));
        return;
    }
    char code[48];
    chapterNow(code, sizeof code);
    int li = c.li;
    if (!strcmp(code, "AllSong")) {
        int oldLevel = N.ssNowLevel >= 0 ? fld<int>(ss, N.ssNowLevel) : -1;
        void* a[] = {&li};
        invokeSafe(N.ssSetLevel, ss, a);  // first: it sorts the list again when sorting by difficulty / score
        int i = itemIndex(ss, c.id);
        if (i < 0) {
            if (oldLevel >= 0 && oldLevel != li) {
                void* r[] = {&oldLevel};
                invokeSafe(N.ssSetLevel, ss, r);
            }
            LOG("b30: jump: %s not in this song list", c.id);
            saveMessage(T("跳转", "Jump"), T("所有歌曲里找不到这首歌。", "This song is not in All Songs."));
            return;
        }
        closePage(nullptr);
        panelCloseNow();
        fld<int>(ss, N.ssTarget) = i;
        void* b[] = {str("ToNowSong")};
        invokeSafe(N.startCo, ss, b);  // as SongSelector.RandomSong
        g_jump.ss.set(ss);
        g_jump.target = i;
        g_jump.level = li;
        g_jump.t = 0;
        g_jump.on = true;
        LOG("b30: jump in 所有歌曲 to %s %s (item %d of the list, now %d)", c.id, c.level, i,
            N.ssNowSong >= 0 ? fld<int>(ss, N.ssNowSong) : -1);
        return;
    }
    // another chapter: song select again, in AllSong at this song (SongSelector.Start reads these)
    char key[64];
    snprintf(key, sizeof key, "NowSongId%s", "AllSong");
    void* s1[] = {str(key), str(c.id)};
    void* s2[] = {str("NowLevel"), &li};
    bool ok = invokeSafe(N.saveStr, nullptr, s1) && invokeSafe(N.saveInt, nullptr, s2);
    if (ok) {
        Il2CppString* oldChap = nullptr;
        il2cpp_field_static_get_value(N.fChapter, &oldChap);
        il2cpp_field_static_set_value(N.fChapter, str("AllSong"));
        void* n[] = {str("SongSelector")};
        ok = invokeSafe(N.ssNext, ss, n);
        if (!ok) il2cpp_field_static_set_value(N.fChapter, oldChap);
    }
    if (ok) {
        closePage(nullptr);
        panelCloseNow();
    } else {
        saveMessage(T("跳转", "Jump"), T("跳转失败。", "Jump failed."));
    }
    LOG("b30: jump from chapter %s to 所有歌曲 %s %s: %s", code, c.id, c.level, ok ? "scene reload started" : "FAILED");
}
static void jumpFrame(float dt) {
    if (!g_jump.on) return;
    Obj* ss = (Obj*)g_jump.ss.get();
    g_jump.t += dt;
    if (!alive(ss) || g_jump.t > 4) {
        LOG("b30: jump: stopped waiting (%s)", alive(ss) ? "4 s" : "song select gone");
        g_jump.on = false;
        g_jump.ss.clear();
        return;
    }
    if (N.ssNowSong >= 0 && fld<int>(ss, N.ssNowSong) != g_jump.target) return;
    int li = g_jump.level;
    void* a[] = {&li};
    invokeSafe(N.ssSetLevel, ss, a);  // the difficulty again, now on this song
    LOG("b30: jump arrived after %.2f s", g_jump.t);
    g_jump.on = false;
    g_jump.ss.clear();
}

// ---------------- the page ----------------
static Handle g_root, g_card, g_dim, g_clawd, g_body, g_tabs[2], g_tabTx[2];
static float g_openT = -1, g_clawdT = 0, g_cardW = 1700, g_cardH = 1000;
static int g_tab = 0;

// list view: every played chart, a pool of rows rebound while scrolling
static const int kPool = 24;
static const float kRowH = 84, kRowStep = 94;
static int* g_order = nullptr;  // chart indices in list order
static int g_sort = 0;          // 0 single RKS, 1 constant, 2 accuracy, 3 score
static struct Row {
    Handle row, rank, cover, ail, name, chip, chipTx, tag, tagTx, score, acc, rks, push;
    int idx;  // list position shown (-1 none)
} g_rows[kPool];
static int g_nRows = 0;
static Handle g_list, g_sortBtn[4], g_sortTx[4];

static int cmpOrder(const void* a, const void* b) {
    const Chart& x = g_ch[*(const int*)a];
    const Chart& y = g_ch[*(const int*)b];
    float kx, ky;
    switch (g_sort) {
    case 1: kx = x.k, ky = y.k; break;
    case 2: kx = x.a, ky = y.a; break;
    case 3: kx = (float)x.s, ky = (float)y.s; break;
    default: kx = x.rks, ky = y.rks; break;
    }
    if (kx != ky) return kx > ky ? -1 : 1;
    if (x.rks != y.rks) return x.rks > y.rks ? -1 : 1;
    return x.k > y.k ? -1 : x.k < y.k ? 1 : 0;
}
static void sortList() {
    free(g_order);
    g_order = g_n ? (int*)malloc(sizeof(int) * g_n) : nullptr;
    if (!g_order) return;
    for (int i = 0; i < g_n; i++) g_order[i] = i;
    qsort(g_order, g_n, sizeof(int), cmpOrder);
}

static void cellTap(void* user) { jumpTo((int)(intptr_t)user); }

static void cell(Obj* page, float x, float y, float w, float h, int idx, const char* rank, bool phi, int pushRank,
                 bool dimmed) {
    const Chart& c = g_ch[idx];
    Obj* border = image(page, "chart", SPR_ROUND, rgb(phi ? 0xF0C9B8 : C_LINE), Vec2{0.5f, 1}, Vec2{x, y - h / 2},
                        Vec2{w + 4, h + 4}, 16, true);
    onClick(gameObject(border), border, cellTap, (void*)(intptr_t)idx);
    Obj* bg = image(rt(border), "bg", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{w, h}, 14);
    Obj* r = rt(bg);
    if (dimmed) setGroupAlpha(addCanvasGroup(gameObject(border)), 0.72f);
    // line 1: rank + song name
    text(r, rank, 20, rgb(phi ? C_CLAY : C_MUTED), MiddleLeft, true, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{18, 28},
         Vec2{60, 32});
    text(r, c.name, 24, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{76, 28}, Vec2{w - 76 - 170, 34});
    // line 2: difficulty chip + FC / AP
    char b[48];
    snprintf(b, sizeof b, "%s %.1f", c.level, c.k);
    Obj* chip = image(r, "chip", SPR_ROUND, rgb(diffColor(c.level)), Vec2{0, 0.5f}, Vec2{18 + 52, -2}, Vec2{104, 30}, 9);
    text(rt(chip), b, 17, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
         Vec2{104, 30});
    if (c.s >= 1000000 || c.fc) {
        bool ap = c.s >= 1000000;
        Obj* tag = image(r, "fc", SPR_ROUND, rgb(ap ? C_GOLD : C_BLUE), Vec2{0, 0.5f}, Vec2{130 + 24, -2},
                         Vec2{48, 30}, 9);
        text(rt(tag), ap ? "AP" : "FC", 17, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
             Vec2{0, 0}, Vec2{48, 30});
    }
    // line 3: score + accuracy (cut, not rounded)
    char ac[16];
    accText(ac, sizeof ac, c.a);
    snprintf(b, sizeof b, "%07d   %s", c.s, ac);
    text(r, b, 19, rgb(C_BODY), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{18, -33}, Vec2{w - 200, 30});
    // right: single RKS, 推分
    snprintf(b, sizeof b, "%.3f", c.rks);
    text(r, b, 32, rgb(C_TEXT), MiddleRight, true, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-18, 16}, Vec2{160, 40});
    if (pushRank < 0 && c.s < 1000000) return;  // (Phi cards: an AP needs none)
    pushText(b, sizeof b, idx);
    bool can = c.s < 1000000 && pushAcc(idx, pushRank) > 0;
    text(r, b, 17, rgb(can ? C_CLAY : C_MUTED), MiddleRight, can, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-18, -26},
         Vec2{190, 26});
}

static void section(Obj* page, float pad, float& y, const char* title, const char* note) {
    text(page, title, 25, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{pad, y - 20}, Vec2{260, 36});
    text(page, note, 19, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{pad + 150, y - 21},
         Vec2{900, 30});
    y -= 46;
}

static void resetRows() {
    for (Row& r : g_rows) {
        r.row.clear(), r.rank.clear(), r.cover.clear(), r.ail.clear(), r.name.clear(), r.chip.clear();
        r.chipTx.clear(), r.tag.clear(), r.tagTx.clear(), r.score.clear(), r.acc.clear(), r.rks.clear();
        r.push.clear();
        r.idx = -1;
    }
    g_nRows = 0;
    g_list.clear();
}

static void closePage(void*) {
    Obj* root = (Obj*)g_root.get();
    if (root) uiFadeAway(root, (Obj*)g_card.get());  // the card shrinks a little as it fades
    g_root.clear();
    g_card.clear();
    g_dim.clear();
    g_clawd.clear();
    g_body.clear();
    resetRows();
    g_openT = -1;
}

// --- B30 tab: the grid ---
static void buildGrid(Obj* body, float top) {
    const float pad = 44;
    float vpTop = top - 120, vpBot = -g_cardH / 2 + 16;
    Obj* content = scrollArea(body, "grid", Vec2{0, (vpTop + vpBot) / 2}, Vec2{g_cardW, vpTop - vpBot}, 0);
    Obj* page = newUI("page", content);
    place(page, Vec2{0.5f, 1}, Vec2{0.5f, 1}, Vec2{0, 0}, Vec2{g_cardW, 10});
    const float gap = 18, cw3 = (g_cardW - 2 * pad - 2 * gap) / 3, ch = 112, step = ch + 16;
    float y = -14;
    auto colX = [&](int c) { return -g_cardW / 2 + pad + cw3 / 2 + c * (cw3 + gap); };
    char rank[8];
    section(page, pad, y, "Phi 3", T("AP 的谱面里定数最高的 3 张，每张按定数计入", "The 3 hardest APs, each counts its constant"));
    if (!g_nPhi) {
        text(page, T("还没有 AP 的谱面。", "No AP yet."), 21, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 1}, Vec2{0, 0.5f},
             Vec2{pad, y - 24}, Vec2{600, 32});
        y -= 56;
    } else {
        for (int i = 0; i < g_nPhi; i++) {
            snprintf(rank, sizeof rank, "P%d", i + 1);
            cell(page, colX(i), y, cw3, ch, g_phi[i], rank, true, -1, false);
        }
        y -= step;
    }
    y -= 10;
    section(page, pad, y, "Best 27", T("单曲 RKS 最高的 27 张；推分 = 打到这个准度，RKS 两位小数 +0.01；点卡片跳到这首歌",
                                       "The 27 best single RKS; +0.01 = the accuracy that lifts RKS by 0.01; tap to go to the song"));
    int nb = g_nBest < 27 ? g_nBest : 27;
    for (int i = 0; i < nb; i++) {
        snprintf(rank, sizeof rank, "#%d", i + 1);
        cell(page, colX(i % 3), y - (i / 3) * step, cw3, ch, g_best[i], rank, false, i, false);
    }
    y -= ((nb + 2) / 3) * step;
    if (g_nBest > 27) {
        y -= 10;
        section(page, pad, y, T("候补", "Next up"), T("差一点进 B27 的谱面", "Just outside the best 27"));
        int extra = g_nBest - 27 < 6 ? g_nBest - 27 : 6;
        for (int i = 0; i < extra; i++) {
            snprintf(rank, sizeof rank, "#%d", 28 + i);
            cell(page, colX(i % 3), y - (i / 3) * step, cw3, ch, g_best[27 + i], rank, false, 27 + i, true);
        }
        y -= ((extra + 2) / 3) * step;
    }
    scrollAreaSetHeight(content, -y + 20);
}

// --- 全部 tab: the list ---
static void rowTap(void* user) {
    Row& r = g_rows[(int)(intptr_t)user];
    if (r.idx >= 0 && r.idx < g_n && g_order) jumpTo(g_order[r.idx]);
}
static void bindRow(Row& r, int pos) {
    Obj* row = (Obj*)r.row.get();
    if (!alive(row)) return;
    r.idx = pos;
    bool on = pos >= 0 && pos < g_n && g_order;
    setActive(gameObject(row), on);
    if (!on) return;
    int idx = g_order[pos];
    const Chart& c = g_ch[idx];
    setPos(rt(row), Vec2{0, -(10 + pos * kRowStep + kRowH / 2)});
    char b[64];
    snprintf(b, sizeof b, "#%d", pos + 1);
    Obj* t = (Obj*)r.rank.get();
    setText(t, b);
    setColor(t, rgb(c.best >= 0 && c.best < 27 ? C_CLAY : C_MUTED));
    setText((Obj*)r.name.get(), c.name);
    snprintf(b, sizeof b, "%s %.1f", c.level, c.k);
    setColor((Obj*)r.chip.get(), rgb(diffColor(c.level)));
    setText((Obj*)r.chipTx.get(), b);
    Obj* tag = (Obj*)r.tag.get();
    bool ap = c.s >= 1000000;
    setActive(gameObject(tag), ap || c.fc);
    if (ap || c.fc) {
        setColor(tag, rgb(ap ? C_GOLD : C_BLUE));
        setText((Obj*)r.tagTx.get(), ap ? "AP" : "FC");
    }
    snprintf(b, sizeof b, "%07d", c.s);
    setText((Obj*)r.score.get(), b);
    accText(b, sizeof b, c.a);
    setText((Obj*)r.acc.get(), b);
    rks3(b, sizeof b, c.rks);
    setText((Obj*)r.rks.get(), b);
    pushText(b, sizeof b, idx);
    bool can = !ap && pushAcc(idx, c.best) > 0;
    t = (Obj*)r.push.get();
    setText(t, b);
    setColor(t, rgb(can ? C_CLAY : C_MUTED));
    coverSet((Obj*)r.ail.get(), c.id);
}
static void listScroll(bool force) {
    Obj* list = (Obj*)g_list.get();
    if (!alive(list) || !g_nRows) return;
    RectInfo ri;
    float y = rectInfo(list, &ri) ? ri.pos.y : 0;
    int first = (int)((y - 10) / kRowStep) - 2;
    if (first < 0) first = 0;
    for (int k = 0; k < g_nRows; k++) {
        int pos = first + k;
        Row& r = g_rows[pos % g_nRows];
        if (force || r.idx != pos) bindRow(r, pos);
    }
}
static void sortTap(void* user) {
    int s = (int)(intptr_t)user;
    if (s == g_sort) return;
    g_sort = s;
    sortList();
    for (int i = 0; i < 4; i++) {  // the chips change colour over a moment, not at once
        uiTint((Obj*)g_sortBtn[i].get(), rgb(i == g_sort ? C_CLAY : C_LINE));
        uiTint((Obj*)g_sortTx[i].get(), rgb(i == g_sort ? 0xFFFFFF : C_BODY));
    }
    Obj* list = (Obj*)g_list.get();
    if (alive(list)) setPos(list, Vec2{0, 0});
    for (int k = 0; k < g_nRows; k++) g_rows[k].idx = -1;
    listScroll(true);
}
static void buildList(Obj* body, float top) {
    const float pad = 44;
    float rw = g_cardW - 2 * pad;
    // toolbar: sort chips + count
    const char* names[4] = {T("单曲 RKS", "Single RKS"), T("定数", "Constant"), T("准度", "Accuracy"), T("分数", "Score")};
    float x = -g_cardW / 2 + pad;
    text(body, T("排序", "Sort"), 20, rgb(C_MUTED), MiddleLeft, false, Vec2{0.5f, 0.5f}, Vec2{0, 0.5f}, Vec2{x, top - 150},
         Vec2{70, 30});
    x += 70;
    for (int i = 0; i < 4; i++) {
        float w = textWidth(names[i], 19, true) + 36;
        Obj* b = image(body, "sort", SPR_ROUND, rgb(i == g_sort ? C_CLAY : C_LINE), Vec2{0.5f, 0.5f},
                       Vec2{x + w / 2, top - 150}, Vec2{w, 42}, 12, true);
        Obj* t = text(rt(b), names[i], 19, rgb(i == g_sort ? 0xFFFFFF : C_BODY), MiddleCenter, true, Vec2{0.5f, 0.5f},
                      Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{w, 40});
        onClick(gameObject(b), b, sortTap, (void*)(intptr_t)i);
        g_sortBtn[i].set(b);
        g_sortTx[i].set(t);
        x += w + 10;
    }
    char cnt[96];
    snprintf(cnt, sizeof cnt, T("共 %d 张已游玩谱面 · 点一行跳到这首歌", "%d played charts · tap a row to go to the song"), g_n);
    text(body, cnt, 19, rgb(C_MUTED), MiddleRight, false, Vec2{0.5f, 0.5f}, Vec2{1, 0.5f}, Vec2{g_cardW / 2 - pad, top - 150},
         Vec2{700, 30});
    float vpTop = top - 180, vpBot = -g_cardH / 2 + 16;
    Obj* content = scrollArea(body, "list", Vec2{0, (vpTop + vpBot) / 2}, Vec2{g_cardW, vpTop - vpBot}, 0);
    g_list.set(content);
    if (!g_n) {
        text(content, T("还没有成绩。", "No records yet."), 21, rgb(C_MUTED), MiddleCenter, false, Vec2{0.5f, 1},
             Vec2{0.5f, 1}, Vec2{0, -20}, Vec2{600, 40});
        return;
    }
    int pool = (int)((vpTop - vpBot) / kRowStep) + 5;
    g_nRows = pool < kPool ? pool : kPool;
    if (g_nRows > g_n) g_nRows = g_n;
    for (int k = 0; k < g_nRows; k++) {
        Row& r = g_rows[k];
        Obj* row = image(content, "row", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 1}, Vec2{0, -(10 + k * kRowStep + kRowH / 2)},
                         Vec2{rw, kRowH}, 14, true);
        onClick(gameObject(row), row, rowTap, (void*)(intptr_t)k);
        Obj* p = rt(row);
        r.row.set(row);
        r.rank.set(text(p, "", 21, rgb(C_MUTED), MiddleLeft, true, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{18, 0}, Vec2{76, 30}));
        image(p, "coverBack", SPR_SOLID, rgb(C_LINE), Vec2{0, 0.5f}, Vec2{100 + 64, 0}, Vec2{128, 68});
        Obj* cover = image(p, "cover", SPR_SOLID, rgb(0xFFFFFF), Vec2{0, 0.5f}, Vec2{100 + 64, 0}, Vec2{128, 68});
        r.cover.set(cover);
        if (Obj* ail = coverLoader(cover, g_ch[0].id)) r.ail.set(ail);
        const float nx = 248;
        r.name.set(text(p, "", 24, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{nx, 16},
                        Vec2{rw - nx - 600, 32}));
        Obj* chip = image(p, "chip", SPR_ROUND, rgb(C_MUTED), Vec2{0, 0.5f}, Vec2{nx + 50, -18}, Vec2{100, 28}, 9);
        r.chip.set(chip);
        r.chipTx.set(text(rt(chip), "", 16, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
                          Vec2{0, 0}, Vec2{100, 28}));
        Obj* tag = image(p, "fc", SPR_ROUND, rgb(C_BLUE), Vec2{0, 0.5f}, Vec2{nx + 110 + 24, -18}, Vec2{48, 28}, 9);
        r.tag.set(tag);
        r.tagTx.set(text(rt(tag), "FC", 16, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
                         Vec2{0, 0}, Vec2{48, 28}));
        r.score.set(text(p, "", 26, rgb(C_BODY), MiddleRight, true, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-400, 0},
                         Vec2{170, 34}));
        r.acc.set(text(p, "", 22, rgb(C_BODY), MiddleRight, false, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-240, 0},
                       Vec2{140, 30}));
        r.rks.set(text(p, "", 28, rgb(C_TEXT), MiddleRight, true, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-20, 13},
                       Vec2{160, 34}));
        r.push.set(text(p, "", 17, rgb(C_CLAY), MiddleRight, false, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-20, -21},
                        Vec2{200, 24}));
        r.idx = -1;
    }
    scrollAreaSetHeight(content, 20 + g_n * kRowStep);
    listScroll(true);
}

static void buildBody() {
    Obj* card = (Obj*)g_card.get();
    if (!alive(card)) return;
    Obj* old = (Obj*)g_body.get();
    if (alive(old)) destroy(gameObject(old));
    resetRows();
    Obj* body = newUI("body", card);
    place(body, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_cardW, g_cardH});
    g_body.set(body);
    if (g_tab == 0) buildGrid(body, g_cardH / 2);
    else buildList(body, g_cardH / 2);
}
static void tabTap(void* user) {
    int t = (int)(intptr_t)user;
    if (t == g_tab) return;
    g_tab = t;
    for (int i = 0; i < 2; i++) {
        uiTint((Obj*)g_tabs[i].get(), rgb(i == g_tab ? C_TEXT : C_LINE));
        uiTint((Obj*)g_tabTx[i].get(), rgb(i == g_tab ? 0xFFFFFF : C_BODY));
    }
    buildBody();
    Obj* body = (Obj*)g_body.get();  // the other tab's content fades in (the header stays as it is)
    if (alive(body)) {
        Obj* cg = addCanvasGroup(gameObject(body));
        setGroupAlpha(cg, 0);
        uiFadeGroup(cg, 1);
    }
}

// ---------------- 一览图 ----------------
static const int kLayer = 31;
static const float kShotW = 1800;
static struct {
    int stage;  // 0 idle, 1 waiting for covers, 2 counting frames to the read-back
    Handle cam, canvas, rtex, ail[40];
    int nAil, frames, W, H;
    float t;
} g_shot;
static struct {
    Handle root, tex, png;
    char path[400];
} g_prev;
static int g_photo = 0;  // iOS save result: 1 saved, -1 failed (set by the callback)
static char g_photoErr[160];

static void localDate(char* out, int cap, bool forFile) {
    long now = time(nullptr);
    int tm[16] = {0};  // struct tm: sec, min, hour, mday, mon, year, ... (the same first ints on iOS and Android)
    typedef void* (*LocalR)(const long*, void*);
    LocalR lr = (LocalR)dlsym(PM_RTLD_DEFAULT, "localtime_r");
    if (!lr || !lr(&now, tm)) {
        if (forFile) snprintf(out, cap, "%ld", now);
        else out[0] = 0;
        return;
    }
    if (forFile) snprintf(out, cap, "%04d%02d%02d-%02d%02d%02d", tm[5] + 1900, tm[4] + 1, tm[3], tm[2], tm[1], tm[0]);
    else snprintf(out, cap, "%04d-%02d-%02d %02d:%02d", tm[5] + 1900, tm[4] + 1, tm[3], tm[2], tm[1]);
}

static void setLayerDeep(Obj* t, int depth) {
    if (!alive(t) || depth > 12) return;
    callm<void>(N.goLayer, gameObject(t), kLayer);
    int n = childCount(t);
    for (int i = 0; i < n; i++) setLayerDeep(childAt(t, i), depth + 1);
}

// one card of the image: cover left, text right. (x, y) = its top-left, image units (y down)
static void shotCard(Obj* root, float x, float y, float w, float h, int idx, const char* rank, bool phi) {
    const Chart& c = g_ch[idx];
    Obj* border = image(root, "card", SPR_ROUND, rgb(phi ? 0xF0C9B8 : C_LINE), Vec2{0, 1}, Vec2{x + w / 2, -(y + h / 2)},
                        Vec2{w + 4, h + 4}, 18);
    Obj* bg = image(rt(border), "bg", SPR_ROUND, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{w, h}, 16);
    Obj* r = rt(bg);
    const float in = 8, ch = h - 2 * in, cw = ch * 512 / 270;  // IllustrationLowRes is 512 x 270
    image(r, "coverBack", SPR_ROUND, rgb(C_LINE), Vec2{0, 0.5f}, Vec2{in + cw / 2, 0}, Vec2{cw, ch}, 10);
    Obj* cover = image(r, "cover", SPR_SOLID, rgb(0xFFFFFF), Vec2{0, 0.5f}, Vec2{in + cw / 2, 0}, Vec2{cw, ch});
    if (Obj* ail = coverLoader(cover, c.id))
        if (g_shot.nAil < 40) g_shot.ail[g_shot.nAil++].set(ail);
    // rank badge on the cover
    float bw = textWidth(rank, 20, true) + 22;
    Obj* badge = image(r, "rank", SPR_ROUND, rgb(phi ? C_CLAY : C_TEXT, 0.86f), Vec2{0, 1},
                       Vec2{in + 8 + bw / 2, -(in + 8 + 16)}, Vec2{bw, 32}, 10);
    text(rt(badge), rank, 20, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
         Vec2{bw, 32});
    // FC / AP on the cover's top right
    if (c.s >= 1000000 || c.fc) {
        bool ap = c.s >= 1000000;
        Obj* tag = image(r, "fc", SPR_ROUND, rgb(ap ? C_GOLD : C_BLUE), Vec2{0, 1}, Vec2{in + cw - 8 - 26, -(in + 8 + 16)},
                         Vec2{52, 32}, 10);
        text(rt(tag), ap ? "AP" : "FC", 19, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
             Vec2{0, 0}, Vec2{52, 32});
    }
    // text side
    float tx = in + cw + 16, tw = w - tx - 14;
    text(r, c.name, 25, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{tx, h / 2 - 30},
         Vec2{tw, 34});
    char b[48];
    snprintf(b, sizeof b, "%s %.1f", c.level, c.k);
    float chipW = textWidth(b, 18, true) + 22;
    Obj* chip = image(r, "chip", SPR_ROUND, rgb(diffColor(c.level)), Vec2{0, 0.5f}, Vec2{tx + chipW / 2, h / 2 - 66},
                      Vec2{chipW, 30}, 9);
    text(rt(chip), b, 18, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
         Vec2{chipW, 30});
    snprintf(b, sizeof b, "%07d", c.s);
    text(r, b, 36, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{tx, -h / 2 + 62}, Vec2{tw, 42});
    accText(b, sizeof b, c.a);
    text(r, b, 21, rgb(C_BODY), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{tx, -h / 2 + 26}, Vec2{tw, 28});
    rks3(b, sizeof b, c.rks);
    text(r, b, 24, rgb(phi ? C_CLAY : C_TEXT), MiddleRight, true, Vec2{1, 0.5f}, Vec2{1, 0.5f}, Vec2{-14, -h / 2 + 26},
         Vec2{tw, 30});
}

// the whole image on `root` (W wide); returns its height
static float shotLayout(Obj* root, float W, bool build) {
    const float pad = 60, gap = 24, cardH = 156, step = cardH + 22;
    const float cw = (W - 2 * pad - 2 * gap) / 3;
    float y = 0;
    char b[200];
    int accent = g_course ? C_COURSE : C_CLAY;
    // header
    if (build) {
        image(root, "band", SPR_SOLID, rgb(accent), Vec2{0, 1}, Vec2{W / 2, -6}, Vec2{W, 12});
        text(root, "PhiMe", 28, rgb(accent), MiddleLeft, true, Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{pad, -70}, Vec2{400, 36});
        text(root, g_course ? T("课题 Best 30", "Course Best 30") : "Best 30", 76, rgb(C_TEXT), MiddleLeft, true,
             Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{pad, -138}, Vec2{900, 90});
        char date[40];
        localDate(date, sizeof date, false);
        snprintf(b, sizeof b, "%s · %s", g_course ? T("课题模式成绩", "course-mode records") : T("本机存档", "this device's save"),
                 date);
        text(root, b, 24, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{pad, -200}, Vec2{1000, 32});
        text(root, "RKS", 30, rgb(C_MUTED), MiddleRight, true, Vec2{1, 1}, Vec2{1, 0.5f}, Vec2{-pad, -62}, Vec2{200, 36});
        rks3(b, sizeof b, g_rks);
        text(root, b, 128, rgb(accent), MiddleRight, true, Vec2{1, 1}, Vec2{1, 0.5f}, Vec2{-pad, -148}, Vec2{700, 140});
        // numbers line
        float avg27 = g_nBest ? g_sum27 / (g_nBest < 27 ? g_nBest : 27) : 0;
        char a27[16], g3[16];
        rks3(a27, sizeof a27, avg27);
        int n = snprintf(b, sizeof b, T("已游玩 %d 张谱面 · FC %d · AP %d · B27 均值 %s · Phi %d", "%d charts played · FC %d · AP %d · B27 mean %s · Phi %d"),
                         g_n, g_nFc, g_nAp, a27, g_nPhi);
        if (g_gameRks >= 0 && n > 0 && n < (int)sizeof b) {
            rks3(g3, sizeof g3, g_gameRks);
            snprintf(b + n, sizeof b - n, T(" · 游戏内 %s", " · in game %s"), g3);
        }
        text(root, b, 24, rgb(C_BODY), MiddleLeft, false, Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{pad, -252}, Vec2{W - 2 * pad, 32});
        image(root, "divider", SPR_SOLID, rgb(C_LINE), Vec2{0, 1}, Vec2{W / 2, -292}, Vec2{W - 2 * pad, 3});
    }
    y = 310;
    auto head = [&](const char* title, const char* note) {
        if (build) {
            text(root, title, 34, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{pad, -(y + 30)},
                 Vec2{400, 44});
            text(root, note, 22, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{pad + 220, -(y + 32)},
                 Vec2{1200, 30});
        }
        y += 66;
    };
    char rank[8];
    head("Phi 3", T("AP 谱面中定数最高的 3 张", "The 3 hardest APs"));
    if (!g_nPhi) {
        if (build)
            text(root, T("还没有 AP 的谱面。", "No AP yet."), 26, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 1}, Vec2{0, 0.5f},
                 Vec2{pad, -(y + 30)}, Vec2{800, 36});
        y += 70;
    } else {
        for (int i = 0; build && i < g_nPhi; i++) {
            snprintf(rank, sizeof rank, "P%d", i + 1);
            shotCard(root, pad + i * (cw + gap), y, cw, cardH, g_phi[i], rank, true);
        }
        y += step;
    }
    y += 10;
    head("Best 27", T("单曲 RKS 最高的 27 张", "The 27 best single RKS"));
    int nb = g_nBest < 27 ? g_nBest : 27;
    for (int i = 0; build && i < nb; i++) {
        snprintf(rank, sizeof rank, "#%d", i + 1);
        shotCard(root, pad + (i % 3) * (cw + gap), y + (i / 3) * step, cw, cardH, g_best[i], rank, false);
    }
    y += ((nb + 2) / 3) * step;
    if (g_nBest > 27) {
        y += 10;
        head(T("候补", "Next up"), T("差一点进 B27 的谱面", "Just outside the best 27"));
        int extra = g_nBest - 27 < 6 ? g_nBest - 27 : 6;
        for (int i = 0; build && i < extra; i++) {
            snprintf(rank, sizeof rank, "#%d", 28 + i);
            shotCard(root, pad + (i % 3) * (cw + gap), y + (i / 3) * step, cw, cardH, g_best[27 + i], rank, false);
        }
        y += ((extra + 2) / 3) * step;
    }
    y += 16;
    if (build) {
        snprintf(b, sizeof b, T("PhiMe v%s · 单曲 RKS = 定数 × ((ACC − 55) / 45)²，RKS = (B27 + Phi3) / 30",
                                "PhiMe v%s · single RKS = constant × ((ACC − 55) / 45)², RKS = (B27 + Phi3) / 30"),
                 PM_VERSION);
        text(root, b, 22, rgb(C_MUTED), MiddleCenter, false, Vec2{0, 1}, Vec2{0.5f, 0.5f}, Vec2{W / 2, -(y + 24)},
             Vec2{W - 2 * pad, 30});
    }
    return y + 60;
}

static void shotDrop() {
    Obj* cam = (Obj*)g_shot.cam.get();
    if (alive(cam) && N.camTarget) callm<void>(N.camTarget, cam, (Obj*)nullptr);
    if (alive(cam)) destroy(gameObject(cam));
    Obj* cv = (Obj*)g_shot.canvas.get();
    if (alive(cv)) destroy(gameObject(cv));
    Obj* rtex = (Obj*)g_shot.rtex.get();
    if (alive(rtex)) destroy(rtex);
    g_shot.cam.clear();
    g_shot.canvas.clear();
    g_shot.rtex.clear();
    for (int i = 0; i < 40; i++) g_shot.ail[i].clear();
    g_shot.nAil = 0;
    g_shot.stage = 0;
}
static void shotFail(const char* why) {
    LOG("b30: image failed: %s", why);
    shotDrop();
    saveDialogClose();
    saveMessage(T("一览图", "Overview image"), T("生成失败（日志里有原因）。", "Could not make the image (see the log)."));
}

static void shotStart(void*) {
    if (g_shot.stage) return;
    lookUp();
    if (!N.camTarget || !N.rtCtor || !N.readPixels || !N.texCtor || !N.png || !N.cvMode || !N.cvCam || !N.goLayer ||
        !N.Cam || !N.Canvas || !N.rtSetActive || !N.rtActive) {
        shotFail("Unity methods missing");
        return;
    }
    float W = kShotW, H = shotLayout(nullptr, W, false);
    g_shot.W = (int)W;
    g_shot.H = (int)(H + 0.5f);
    // the camera, far below the scene, into a RenderTexture
    Obj* rtex = il2cpp_object_new(N.RT);
    int w = g_shot.W, h = g_shot.H, depth = 24;
    void* ra[] = {&w, &h, &depth};
    if (!invokeSafe(N.rtCtor, rtex, ra)) {
        shotFail("RenderTexture");
        return;
    }
    g_shot.rtex.set(rtex);
    Obj* camT = newUI("PhiMeB30Camera", nullptr);
    setWorldPos(camT, Vec3{0, -30000, -100});
    Obj* cam = addComponent(gameObject(camT), N.Cam);
    if (!cam) {
        shotFail("Camera");
        return;
    }
    g_shot.cam.set(cam);
    callm<void>(N.goLayer, gameObject(camT), kLayer);
    if (N.camOrtho) callm<void>(N.camOrtho, cam, true);
    if (N.camClear) callm<void>(N.camClear, cam, 2);  // solid colour
    if (N.camBg) callm<void>(N.camBg, cam, rgb(C_IVORY));
    if (N.camMask) callm<void>(N.camMask, cam, 1 << kLayer);
    if (N.camDepth) callm<void>(N.camDepth, cam, -90.f);
    callm<void>(N.camTarget, cam, rtex);
    // the canvas: Screen Space - Camera on it, 1 unit = 1 pixel of the texture
    Obj* root = newUI("PhiMeB30Image", nullptr);
    Obj* cv = addComponent(gameObject(root), N.Canvas);
    g_shot.canvas.set(cv);
    callm<void>(N.cvMode, cv, 1);
    callm<void>(N.cvCam, cv, cam);
    if (N.cvPlane) callm<void>(N.cvPlane, cv, 10.f);
    Obj* page = newUI("page", root);
    stretch(page);
    g_shot.nAil = 0;
    shotLayout(page, W, true);
    setLayerDeep(root, 0);
    g_shot.stage = 1;
    g_shot.t = 0;
    g_shot.frames = 0;
    LOG("b30: image %dx%d being drawn (%d covers loading)", g_shot.W, g_shot.H, g_shot.nAil);
    SaveDialog d = {};
    d.title = T("一览图", "Overview image");
    d.body = T("正在绘制，等曲绘加载……", "Drawing, waiting for the covers...");
    d.modal = true;
    saveDialog(d);
}

static void previewClose(void*) {
    Obj* root = (Obj*)g_prev.root.get();
    if (root) uiFadeAway(root);
    Obj* tex = (Obj*)g_prev.tex.get();
    if (alive(tex)) destroy(tex);
    g_prev.root.clear();
    g_prev.tex.clear();
    g_prev.png.clear();
}

static void savedDone(int status, const char*, const char* name) {
    if (status == 1) saveMessage(T("一览图", "Overview image"), T("已保存。", "Saved."));
    else if (status < 0) saveMessage(T("一览图", "Overview image"), name ? name : T("保存失败。", "Could not save."));
}

#if defined(__APPLE__)
typedef void* ObjId;
typedef void* SEL;
static struct {
    bool tried, ok;
    ObjId (*getClass)(const char*);
    SEL (*sel)(const char*);
    void* send;
    ObjId saver;
    void (*write)(ObjId, ObjId, SEL, void*);
} O;
template <class R = ObjId, class... A>
static R msg(ObjId o, const char* s, A... a) {
    return ((R(*)(ObjId, SEL, A...))O.send)(o, O.sel(s), a...);
}
static void dSaved(ObjId, SEL, ObjId, ObjId error, void*) {  // image:didFinishSavingWithError:contextInfo:
    g_photoErr[0] = 0;
    if (error) {
        ObjId d = msg(error, "localizedDescription");
        const char* s = d ? msg<const char*>(d, "UTF8String") : nullptr;
        snprintf(g_photoErr, sizeof g_photoErr, "%s", s ? s : "");
    }
    g_photo = error ? -1 : 1;
}
static bool photosInit() {
    if (O.tried) return O.ok;
    O.tried = true;
    O.getClass = (ObjId(*)(const char*))dlsym(PM_RTLD_DEFAULT, "objc_getClass");
    O.sel = (SEL(*)(const char*))dlsym(PM_RTLD_DEFAULT, "sel_registerName");
    O.send = dlsym(PM_RTLD_DEFAULT, "objc_msgSend");
    O.write = (void (*)(ObjId, ObjId, SEL, void*))dlsym(PM_RTLD_DEFAULT, "UIImageWriteToSavedPhotosAlbum");
    auto allocPair = (ObjId(*)(ObjId, const char*, size_t))dlsym(PM_RTLD_DEFAULT, "objc_allocateClassPair");
    auto regPair = (void (*)(ObjId))dlsym(PM_RTLD_DEFAULT, "objc_registerClassPair");
    auto addMethod = (bool (*)(ObjId, SEL, void*, const char*))dlsym(PM_RTLD_DEFAULT, "class_addMethod");
    if (!O.getClass || !O.sel || !O.send || !O.write || !allocPair || !regPair || !addMethod) {
        LOG("b30: photos: objc / UIKit functions missing");
        return false;
    }
    ObjId k = allocPair(O.getClass("NSObject"), "PhiMePhotoSaver", 0);
    if (k) {
        addMethod(k, O.sel("image:didFinishSavingWithError:contextInfo:"), (void*)dSaved, "v@:@@^v");
        regPair(k);
    } else {
        k = O.getClass("PhiMePhotoSaver");
    }
    O.saver = k ? msg(msg(k, "alloc"), "init") : nullptr;
    O.ok = O.saver != nullptr;
    return O.ok;
}
static void savePhoto() {
    const char* path = g_prev.path;
    bool key = false;
    if (photosInit()) {
        ObjId bundle = msg(O.getClass("NSBundle"), "mainBundle");
        ObjId k = msg(O.getClass("NSString"), "stringWithUTF8String:", "NSPhotoLibraryAddUsageDescription");
        ObjId k2 = msg(O.getClass("NSString"), "stringWithUTF8String:", "NSPhotoLibraryUsageDescription");
        key = bundle && (msg(bundle, "objectForInfoDictionaryKey:", k) || msg(bundle, "objectForInfoDictionaryKey:", k2));
    }
    if (key) {
        ObjId img = msg(O.getClass("UIImage"), "imageWithContentsOfFile:",
                        msg(O.getClass("NSString"), "stringWithUTF8String:", path));
        if (img) {
            g_photo = 0;
            O.write(img, O.saver, O.sel("image:didFinishSavingWithError:contextInfo:"), nullptr);
            LOG("b30: saving %s to Photos", path);
            return;
        }
        LOG("b30: UIImage could not read %s", path);
    } else {
        LOG("b30: no NSPhotoLibraryAddUsageDescription in Info.plist: Files export instead");
    }
    // the Files export (an IPA packed before 1.5.51 has no photo permission text: iOS would close the app)
    if (pickerAvailable() && pickerSave(path, PICK_PNG, savedDone)) {
        if (!key)
            saveMessage(T("保存一览图", "Save the image"),
                        T("这个安装包没有相册权限说明（用新版打包脚本重装后可以直接存相册）。先存到「文件」，再在文件里分享到相册吧。",
                          "This install has no Photos permission text (repack with the new script for Photos). Saved to Files instead."));
        return;
    }
    saveMessage(T("保存一览图", "Save the image"), T("保存失败。", "Could not save."));
}
#else
// MediaStore (Android 10+): Pictures/PhiMe, no permission needed. Older: the system save dialog.
static bool mediaStore(const char* name, const uint8_t* data, int n, char* why, int whyCap) {
    J j;
    if (!jniEnv(j)) {
        snprintf(why, whyCap, "no JNI");
        return false;
    }
    if (j.pushFrame(64) != 0) {
        j.exc();
        snprintf(why, whyCap, "JNI frame");
        return false;
    }
    bool ok = false;
    JObj cr = nullptr, item = nullptr, os = nullptr, closeM = nullptr, del = nullptr;
    do {
        JObj ver = j.findClass("android/os/Build$VERSION");
        JObj fid = ver && !j.exc() ? j.staticField(ver, "SDK_INT", "I") : nullptr;
        int sdk = fid && !j.exc() ? j.f<int (*)(void*, JObj, JObj)>(150)(j.e, ver, fid) : 0;  // GetStaticIntField
        if (sdk < 29) {
            snprintf(why, whyCap, "Android API %d", sdk);
            break;
        }
        JObj act = jniActivity(j);
        JObj ctx = j.findClass("android/content/Context");
        JObj getCR = ctx ? j.method(ctx, "getContentResolver", "()Landroid/content/ContentResolver;") : nullptr;
        cr = act && getCR && !j.exc() ? j.callObj(act, getCR, nullptr) : nullptr;
        JObj cvC = j.findClass("android/content/ContentValues");
        JObj cvNew = cvC ? j.method(cvC, "<init>", "()V") : nullptr;
        JObj put = cvC ? j.method(cvC, "put", "(Ljava/lang/String;Ljava/lang/String;)V") : nullptr;
        JObj putInt = cvC ? j.method(cvC, "put", "(Ljava/lang/String;Ljava/lang/Integer;)V") : nullptr;
        JObj intC = j.findClass("java/lang/Integer");
        JObj intOf = intC ? j.staticMethod(intC, "valueOf", "(I)Ljava/lang/Integer;") : nullptr;
        JObj media = j.findClass("android/provider/MediaStore$Images$Media");
        JObj uriF = media && !j.exc() ? j.staticField(media, "EXTERNAL_CONTENT_URI", "Landroid/net/Uri;") : nullptr;
        JObj uri = uriF && !j.exc() ? j.getStatic(media, uriF) : nullptr;
        JObj crC = j.findClass("android/content/ContentResolver");
        JObj insert = crC ? j.method(crC, "insert", "(Landroid/net/Uri;Landroid/content/ContentValues;)Landroid/net/Uri;") : nullptr;
        JObj update = crC ? j.method(crC, "update", "(Landroid/net/Uri;Landroid/content/ContentValues;Ljava/lang/String;[Ljava/lang/String;)I") : nullptr;
        del = crC ? j.method(crC, "delete", "(Landroid/net/Uri;Ljava/lang/String;[Ljava/lang/String;)I") : nullptr;
        JObj openOut = crC ? j.method(crC, "openOutputStream", "(Landroid/net/Uri;)Ljava/io/OutputStream;") : nullptr;
        JObj osC = j.findClass("java/io/OutputStream");
        JObj write = osC ? j.method(osC, "write", "([B)V") : nullptr;
        closeM = osC ? j.method(osC, "close", "()V") : nullptr;
        if (j.exc() || !cr || !cvNew || !put || !putInt || !intOf || !uri || !insert || !update || !del || !openOut || !write || !closeM) {
            snprintf(why, whyCap, "MediaStore classes");
            break;
        }
        JObj vals = j.newObject(cvC, cvNew, nullptr);
        const char* kv[3][2] = {{"_display_name", name}, {"mime_type", "image/png"}, {"relative_path", "Pictures/PhiMe"}};
        for (auto& p : kv) {
            JValue a[2];
            a[0].l = j.newString(p[0]);
            a[1].l = j.newString(p[1]);
            j.callVoid(vals, put, a);
        }
        JValue iv[1];
        iv[0].i = 1;
        JObj one = j.callStaticObj(intC, intOf, iv);
        JValue pa[2];
        pa[0].l = j.newString("is_pending");
        pa[1].l = one;
        if (one && !j.exc()) j.callVoid(vals, putInt, pa);
        JValue ia[2];
        ia[0].l = uri;
        ia[1].l = vals;
        item = j.exc() ? nullptr : j.callObj(cr, insert, ia);
        if (j.exc() || !item) {
            snprintf(why, whyCap, "MediaStore insert");
            break;
        }
        JValue oa[1];
        oa[0].l = item;
        os = j.callObj(cr, openOut, oa);
        if (j.exc() || !os) {
            snprintf(why, whyCap, "openOutputStream");
            break;
        }
        JObj arr = j.f<JObj (*)(void*, int)>(176)(j.e, n);  // NewByteArray
        if (!arr || j.exc()) {
            snprintf(why, whyCap, "byte array");
            break;
        }
        j.f<void (*)(void*, JObj, int, int, const void*)>(208)(j.e, arr, 0, n, data);  // SetByteArrayRegion
        JValue wa[1];
        wa[0].l = arr;
        j.callVoid(os, write, wa);
        bool wrote = !j.exc();
        j.callVoid(os, closeM, nullptr);
        os = nullptr;
        bool closed = !j.exc();
        if (!wrote || !closed) {
            snprintf(why, whyCap, "write");
            break;
        }
        JObj pub = j.newObject(cvC, cvNew, nullptr);
        iv[0].i = 0;
        JObj zero = j.callStaticObj(intC, intOf, iv);
        pa[0].l = j.newString("is_pending");
        pa[1].l = zero;
        if (pub && zero && !j.exc()) j.callVoid(pub, putInt, pa);
        JValue ua[4];
        ua[0].l = item;
        ua[1].l = pub;
        ua[2].l = nullptr;
        ua[3].l = nullptr;
        if (!j.exc()) j.callInt(cr, update, ua);
        ok = !j.exc();
        if (!ok) snprintf(why, whyCap, "MediaStore publish");
    } while (false);
    j.exc();
    if (os && closeM) {
        j.callVoid(os, closeM, nullptr);
        j.exc();
    }
    if (!ok && item && cr && del) {
        JValue da[3];
        da[0].l = item;
        da[1].l = nullptr;
        da[2].l = nullptr;
        j.callInt(cr, del, da);
        j.exc();
    }
    j.popFrame();
    return ok;
}
static void savePhoto() {
    Il2CppArray* png = (Il2CppArray*)g_prev.png.get();
    const char* nm = g_prev.path;
    for (const char* q = g_prev.path; *q; q++)
        if (*q == '/') nm = q + 1;
    char why[96] = "";
    if (png && mediaStore(nm, (const uint8_t*)arrayData(png), (int)png->max_length, why, sizeof why)) {
        LOG("b30: saved to Pictures/PhiMe/%s", nm);
        saveMessage(T("一览图", "Overview image"), T("已保存到相册（Pictures/PhiMe）。", "Saved to the gallery (Pictures/PhiMe)."));
        return;
    }
    LOG("b30: MediaStore save failed (%s), system save dialog instead", why);
    if (pickerAvailable() && pickerSave(g_prev.path, PICK_PNG, savedDone)) return;
    saveMessage(T("一览图", "Overview image"), T("保存失败。", "Could not save."));
}
#endif
static void saveTap(void*) { savePhoto(); }

static void showPreview(Obj* tex) {
    previewClose(nullptr);
    g_prev.tex.set(tex);
    Obj* root = overlayCanvas("PhiMeB30Preview", 32300);
    g_prev.root.set(root);
    Obj* dim = image(root, "dim", SPR_SOLID, Color{0.06f, 0.05f, 0.05f, 0.92f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
                     Vec2{100, 100}, 0, true);
    stretch(rt(dim), -20);
    Vec2 ss = screenSize();
    float cw = ss.y > 0 ? ss.x * canvasH() / ss.y : 1920, chh = canvasH();
    float W = (float)g_shot.W, H = (float)g_shot.H;
    // turned a quarter: its height runs along the screen's width (the user turns the device to read it)
    float s1 = (cw - 24) / H, s2 = (chh - 24) / W, s = s1 < s2 ? s1 : s2;
    Obj* raw = rawImage(root, "image", Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{W * s, H * s});
    if (raw && N.rawTex) {
        callm<void>(N.rawTex, raw, tex);
        setEuler(rt(raw), Vec3{0, 0, -90});
    }
    // buttons: top right, upright
    Obj* close = image(root, "close", SPR_ROUND, rgb(0xFFFFFF, 0.92f), Vec2{1, 1}, Vec2{-24 - 60, -24 - 26}, Vec2{120, 52},
                       14, true);
    text(rt(close), T("关闭", "Close"), 21, rgb(C_TEXT), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
         Vec2{0, 0}, Vec2{120, 50});
    onClick(gameObject(close), close, previewClose, nullptr);
    float sw = textWidth(T("保存到相册", "Save to Photos"), 21, true) + 40;
    Obj* save = image(root, "save", SPR_ROUND, rgb(C_CLAY), Vec2{1, 1}, Vec2{-24 - 120 - 12 - sw / 2, -24 - 26},
                      Vec2{sw, 52}, 14, true);
    text(rt(save), T("保存到相册", "Save to Photos"), 21, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f},
         Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{sw, 50});
    onClick(gameObject(save), save, saveTap, nullptr);
    text(root, T("把设备横过来看 ↻", "Turn the device to read it ↻"), 19, rgb(0xFFFFFF, 0.7f), MiddleLeft, false,
         Vec2{0, 1}, Vec2{0, 0.5f}, Vec2{24, -50}, Vec2{500, 30});
}

static void shotFrame(float dt) {
    if (!g_shot.stage) return;
    if (!alive((Obj*)g_shot.canvas.get()) || !alive((Obj*)g_shot.cam.get())) {
        shotFail("objects gone (scene change?)");
        return;
    }
    if (g_shot.stage == 1) {
        g_shot.t += dt;
        int loaded = 0;
        for (int i = 0; i < g_shot.nAil; i++) {
            Obj* a = (Obj*)g_shot.ail[i].get();
            if (!alive(a) || N.aiLoaded < 0 || fld<bool>(a, N.aiLoaded)) loaded++;
        }
        if (loaded < g_shot.nAil && g_shot.t < 6) return;
        LOG("b30: image covers %d / %d loaded after %.1f s", loaded, g_shot.nAil, g_shot.t);
        g_shot.stage = 2;
        g_shot.frames = 0;
        return;
    }
    if (++g_shot.frames < 3) return;  // the camera has drawn the finished canvas at least once
    Obj* rtex = (Obj*)g_shot.rtex.get();
    Obj* tex = il2cpp_object_new(N.Tex2D);
    int w = g_shot.W, h = g_shot.H, fmt = 3;  // RGB24
    bool mips = false;
    void* ta[] = {&w, &h, &fmt, &mips};
    if (!alive(rtex) || !invokeSafe(N.texCtor, tex, ta)) {
        shotFail("Texture2D");
        return;
    }
    Obj* prev = callm<Obj*>(N.rtActive);
    callm<void>(N.rtSetActive, rtex);
    Rect r{0, 0, (float)w, (float)h};
    int zero = 0;
    void* pa[] = {&r, &zero, &zero};
    bool ok = invokeSafe(N.readPixels, tex, pa);
    callm<void>(N.rtSetActive, prev);
    if (ok && N.texApply) ok = invokeSafe(N.texApply, tex);
    if (!ok) {
        destroy(tex);
        shotFail("ReadPixels");
        return;
    }
    // PNG next to the log
    void* ea[] = {tex};
    bool eok = false;
    Il2CppArray* png = (Il2CppArray*)invokeObj(N.png, nullptr, ea, &eok);
    char date[32];
    localDate(date, sizeof date, true);
    snprintf(g_prev.path, sizeof g_prev.path, "%s/B30%s-%s.png", modFolderPath(), g_course ? "-course" : "", date);
    bool wrote = false;
    if (eok && png && png->max_length > 0) {
        int fd = open(g_prev.path, PM_O_REPLACE, 0644);
        if (fd >= 0) {
            const uint8_t* p = (const uint8_t*)arrayData(png);
            size_t left = png->max_length;
            while (left > 0) {
                ssize_t k = write(fd, p, left > 1 << 20 ? 1 << 20 : left);
                if (k <= 0) break;
                p += k;
                left -= (size_t)k;
            }
            close(fd);
            wrote = left == 0;
        }
    }
    LOG("b30: image read back, PNG %d KB, %s %s", eok && png ? (int)(png->max_length / 1024) : -1, g_prev.path,
        wrote ? "written" : "NOT written");
    shotDrop();
    saveDialogClose();
    if (!wrote) {
        destroy(tex);
        saveMessage(T("一览图", "Overview image"), T("生成失败（日志里有原因）。", "Could not make the image (see the log)."));
        return;
    }
    showPreview(tex);
    g_prev.png.set(png);
}

static void b30Frame(void*) {
    float dt = unscaledDt();
    if (dt > 0.1f) dt = 0.1f;
    jumpFrame(dt);
    shotFrame(dt);
    if (g_photo) {
        int st = g_photo;
        g_photo = 0;
        LOG("b30: Photos: %s %s", st > 0 ? "saved" : "failed", g_photoErr);
        if (st > 0) saveMessage(T("一览图", "Overview image"), T("已保存到相册。", "Saved to Photos."));
        else saveMessage(T("一览图", "Overview image"), g_photoErr[0] ? g_photoErr : T("保存失败。", "Could not save."));
    }
    if (g_prev.root.h && !alive((Obj*)g_prev.root.get())) previewClose(nullptr);
    if (!g_root.h) return;
    if (!alive((Obj*)g_root.get())) {  // scene changed under us
        closePage(nullptr);
        return;
    }
    if (g_tab == 1) listScroll(false);
    if (g_openT >= 0) {
        g_openT += dt / 0.2f;
        float t = g_openT >= 1 ? 1 : g_openT, u = 1 - t, e = 1 - u * u * u;
        Obj* card = (Obj*)g_card.get();
        if (alive(card)) setScale(card, 0.97f + 0.03f * e);
        Obj* dim = (Obj*)g_dim.get();
        if (alive(dim)) setColor(dim, Color{0.08f, 0.07f, 0.06f, 0.45f * e});
        if (g_openT >= 1) g_openT = -1;
    }
    Obj* clawd = (Obj*)g_clawd.get();
    if (alive(clawd)) {
        g_clawdT += dt;
        setPos(rt(clawd), Vec2{g_cardW / 2 - 140, g_cardH / 2 + 36 + clawdHop(g_clawdT, 14)});
    }
}

static void pill(Obj* card, const char* label, float right, float y, float w, int bg, int fg, il2cpp::NativeCallback cb,
                 Handle* out = nullptr, Handle* outTx = nullptr, void* user = nullptr) {
    Obj* b = image(card, "button", SPR_ROUND, rgb(bg), Vec2{0.5f, 0.5f}, Vec2{right - w / 2, y}, Vec2{w, 52}, 14, true);
    Obj* t = text(rt(b), label, 21, rgb(fg), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 1},
                  Vec2{w - 8, 48});
    onClick(gameObject(b), b, cb, user);
    if (out) out->set(b);
    if (outTx) outTx->set(t);
}

static void openPage(bool course) {
    closePage(nullptr);
    g_course = course;
    if (!K.ok || !gather()) {
        saveMessage(T("B30 成绩", "Best 30"), T("读不到存档里的成绩（日志里有详细原因）。", "Could not read the records (see the log)."));
        return;
    }
    lookUp();
    sortList();
    onEveryFrame(b30Frame);
    Obj* root = overlayCanvas("PhiMeB30", 32100);
    g_root.set(root);
    Obj* dim = image(root, "dim", SPR_SOLID, Color{0.08f, 0.07f, 0.06f, 0}, Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{100, 100},
                     0, true);
    stretch(rt(dim), -20);
    onClick(gameObject(dim), nullptr, closePage, nullptr);
    g_dim.set(dim);

    Vec2 ss = screenSize();
    float cw = ss.y > 0 ? ss.x * canvasH() / ss.y : 1920;
    g_cardW = cw - 64 < 1760 ? cw - 64 : 1760;
    g_cardH = canvasH() - 96;
    Obj* card = newUI("card", root);
    place(card, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, -18}, Vec2{g_cardW, g_cardH});
    g_card.set(card);
    image(card, "border", SPR_ROUND, rgb(C_LINE), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_cardW + 4, g_cardH + 4}, 26);
    image(card, "bg", SPR_ROUND, rgb(C_IVORY), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{g_cardW, g_cardH}, 24, true);
    g_clawd.set(image(card, "clawd", SPR_CLAWD, rgb(0xFFFFFF), Vec2{0.5f, 0.5f}, Vec2{g_cardW / 2 - 140, g_cardH / 2 + 36},
                      Vec2{120, 68}));
    g_clawdT = 0;

    // header: title + tabs, RKS (ours + the game's), 一览图, 完成
    const float pad = 44, top = g_cardH / 2;
    const char* title = course ? T("课题 B30", "Course Best 30") : T("B30 成绩", "Best 30");
    text(card, title, 34, rgb(course ? C_COURSE : C_TEXT), MiddleLeft, true, Vec2{0.5f, 0.5f}, Vec2{0, 0.5f},
         Vec2{-g_cardW / 2 + pad, top - 50}, Vec2{400, 48});
    float tx = -g_cardW / 2 + pad + textWidth(title, 34, true) + 28;
    char all[48];
    snprintf(all, sizeof all, T("全部 %d", "All %d"), g_n);
    const char* tabs[2] = {"B30", all};
    for (int i = 0; i < 2; i++) {
        float w = textWidth(tabs[i], 20, true) + 40;
        Obj* b = image(card, "tab", SPR_ROUND, rgb(i == g_tab ? C_TEXT : C_LINE), Vec2{0.5f, 0.5f},
                       Vec2{tx + w / 2, top - 50}, Vec2{w, 44}, 12, true);
        Obj* t = text(rt(b), tabs[i], 20, rgb(i == g_tab ? 0xFFFFFF : C_BODY), MiddleCenter, true, Vec2{0.5f, 0.5f},
                      Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{w, 42});
        onClick(gameObject(b), b, tabTap, (void*)(intptr_t)i);
        g_tabs[i].set(b);
        g_tabTx[i].set(t);
        tx += w + 10;
    }
    text(card,
         course ? T("Best 27 + Phi 3，按课题模式判定的记录计算", "Best 27 + Phi 3 from the course-mode records")
                : T("Best 27 + Phi 3，按本机存档计算（云端的成绩请先同步）", "Best 27 + Phi 3 from this device's save (sync first for cloud records)"),
         19, rgb(C_MUTED), MiddleLeft, false, Vec2{0, 0.5f}, Vec2{0, 0.5f}, Vec2{pad, top - 92}, Vec2{900, 30});
    float right = g_cardW / 2 - pad;
    pill(card, T("完成", "Done"), right, top - 64, 130, C_CLAY, 0xFFFFFF, closePage);
    float iw = textWidth(T("生成一览图", "Make image"), 21, true) + 40;
    pill(card, T("生成一览图", "Make image"), right - 130 - 12, top - 64, iw, C_LINE, C_TEXT, shotStart);
    right -= 130 + 12 + iw + 24;
    char b[64];
    rks3(b, sizeof b, g_rks);
    text(card, b, 46, rgb(course ? C_COURSE : C_CLAY), MiddleRight, true, Vec2{0.5f, 0.5f}, Vec2{1, 0.5f},
         Vec2{right, top - 50}, Vec2{240, 56});
    text(card, "RKS", 19, rgb(C_MUTED), MiddleRight, true, Vec2{0.5f, 0.5f}, Vec2{1, 0.5f}, Vec2{right - textWidth(b, 46, true) - 10, top - 46},
         Vec2{80, 30});
    if (g_gameRks >= 0) {
        char g3[16];
        rks3(g3, sizeof g3, g_gameRks);
        snprintf(b, sizeof b, T("游戏内 %s", "in game %s"), g3);
        text(card, b, 18, rgb(C_MUTED), MiddleRight, false, Vec2{0.5f, 0.5f}, Vec2{1, 0.5f}, Vec2{right, top - 92},
             Vec2{240, 28});
    }
    image(card, "divider", SPR_SOLID, rgb(C_LINE), Vec2{0.5f, 0.5f}, Vec2{0, top - 116}, Vec2{g_cardW - 2 * pad, 2});
    buildBody();
    setScale(card, 0.97f);
    g_openT = 0;
    LOG("b30: page opened (%s, tab %d)", course ? "课题" : "常规", g_tab);
}

// 查分 first asks which records: the save's (常规) or the course-mode ones (课题, orange like the 课题 RKS)
static void openNormal() { openPage(false); }
static void openCourse() { openPage(true); }
void b30Open() {
    SaveDialog d = {};
    d.title = T("B30 查分", "Best 30");
    d.body = T("要看哪一份成绩？\n\n常规：游戏存档里的成绩。\n课题：课题模式判定下打出的成绩（橙色）。",
               "Which records?\n\nNormal: the game's save.\nCourse: the plays under course-mode judging (orange).");
    d.ok = T("常规 B30", "Normal");
    d.onOk = openNormal;
    d.extra = T("课题 B30", "Course");
    d.onExtra = openCourse;
    d.cancel = T("取消", "Cancel");
    saveDialog(d);
}

bool b30Install() {
    K.GI = findClass("", "GameInformation");
    Il2CppClass* SongBase = findClass("", "SongBase");
    Il2CppClass* Song = findClass("", "SongsItem");
    Il2CppClass* Rec = findClass("", "LevelRecord");
    if (!K.GI || !SongBase || !Song || !Rec) return false;
    K.allSongs = findMethod(SongBase, "get_AllSongsBypassLimitedAndOthers", 0);
    if (!K.allSongs) K.allSongs = findMethod(SongBase, "get_AllSongs", 0);
    K.getRec = findMethod(K.GI, "GetSongRecord", 2);
    K.getRks = findMethod(K.GI, "get_RankingScore", 0);
    K.giSong = fieldOffset(K.GI, "song");
    K.songId = fieldOffset(Song, "songsId");
    K.songName = fieldOffset(Song, "songsName");
    K.songLevels = fieldOffset(Song, "levels");
    K.songDiff = fieldOffset(Song, "difficulty");
    K.recS = fieldOffset(Rec, "s");
    K.recA = fieldOffset(Rec, "a");
    K.recC = fieldOffset(Rec, "c");
    FieldInfo* c = il2cpp_class_get_field_from_name(Rec, "c");
    K.recCBool = c && il2cpp_type_get_type(il2cpp_field_get_type(c)) == IL2CPP_TYPE_BOOLEAN;
    K.ok = K.allSongs && K.getRec && K.giSong >= 0 && K.songId >= 0 && K.songLevels >= 0 && K.songDiff >= 0 &&
           K.recS >= 0 && K.recA >= 0 && K.recC >= 0;
    // 所有歌曲's lock, read on the chapter select (ChapterSelector.Update)
    Il2CppClass* CS = findClass("", "ChapterSelector");
    Il2CppClass* CI = findClass("", "ChapterInfo");
    if (CS && CI) {
        g_csInfos = fieldOffset(CS, "_chapterInfos");
        g_ciCode = fieldOffset(CI, "chapterCode");
        g_ciLocked = fieldOffset(CI, "locked");
        const MethodInfo* up = findMethod(CS, "Update", 0);
        if (up && g_csInfos >= 0 && g_ciCode >= 0 && g_ciLocked >= 0) hookMethod(up, (void*)hk_CSU, &orig_CSU);
    }
    LOG("b30: %s, 所有歌曲 lock watch %s", K.ok ? "on" : "off (names missing)", orig_CSU ? "on" : "off");
    return K.ok;
}
