// 收藏夹 (1.6.5): official songs the player marks in song select (the dock's 收藏 switch), with a song list of their own.
//
// Where: a third button on the 所有歌曲 card of the chapter select, above 课题模式 / 所有歌曲 (so only once 所有歌曲 is
// unlocked, the main story done). Its grey band (MoreInfo/Infobar, Infobar (1)) and the buttons' soft shadow
// (MoreInfo/Shadow, a TrueShadow on a transparent polygon) grow up by one button row with it.
// FACT (level6 = the chapter select scene, UnityPy): AllSong/MoreInfo holds Infobar + Infobar (1) (Lean.Gui.LeanPolygon,
// black 50 %), Shadow (LeanPolygon + LeTai.TrueShadow), ClassMode (课题模式) at (-177, 121) and Play (所有歌曲) at
// (-204, 21.5), both 393 x 98 LeanPolygon + Button, pivot (1, 0) on the bottom right corner: one row up = (+27, +99.5),
// the card's 15 degree slant. A LeanPolygon's points are Vector4: xy a position in its rect (0..1), zw pixels on top.
// The list: one more chapter in GameInformation.chapters, "PhiMeFavorite" = the chapter the game makes for "AllSong"
// (GameInformation.GetChapterWithCode builds it on the fly; FACT asm: a code found in chapters is returned as it is,
// AllSong / ChallengeMode are built, anything else is null) with only the marked songs, in its order. The button runs
// ChapterSelector.LoadSongSelector("PhiMeFavorite") (FACT asm: nowChapterCode = code, StartNextScene "SongSelector"),
// so song select, levels, records and saves are all the game's own. Back from it the chapter select opens on 所有歌曲.
// Only official songs: not 愚人节 / 删除曲目 (".AprilFool.0" / ".Removed.0") nor 自制谱 ("PhiMe..."), and the dock
// has no 收藏 inside those chapters.
// Kept in <mod folder>/favorites.txt ("phimeFavorites 1", then one songsId per line): PlayerPrefs are wiped when a cloud
// save is loaded.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

static const char* kCode = "PhiMeFavorite";

// ======================= the list =======================
static const int kMax = 2048, kIdLen = 96;
static char (*g_ids)[kIdLen] = nullptr;
static int g_n = 0;
static bool g_loaded = false;

static void path(char* out, int cap, const char* suffix) {
    snprintf(out, cap, "%s/favorites.txt%s", modFolderPath(), suffix);
}
static void load() {
    if (g_loaded) return;
    g_loaded = true;
    if (!g_ids) g_ids = (char (*)[kIdLen])calloc(kMax, kIdLen);
    if (!g_ids) return;
    char p[512];
    path(p, sizeof p, "");
    int fd = open(p, 0);
    if (fd < 0) {
        LOG("favorite: no favorites.txt yet");
        return;
    }
    static char buf[kMax * kIdLen];
    int len = 0;
    for (;;) {
        ssize_t r = read(fd, buf + len, sizeof(buf) - 1 - len);
        if (r <= 0) break;
        len += (int)r;
        if (len >= (int)sizeof(buf) - 1) break;
    }
    close(fd);
    buf[len] = 0;
    int line = 0;
    for (char* s = buf; *s && g_n < kMax;) {
        char* e = s;
        while (*e && *e != '\n' && *e != '\r') e++;
        int L = (int)(e - s);
        if (line++ > 0 && L > 0 && L < kIdLen) {  // (line 0: the header)
            memcpy(g_ids[g_n], s, L);
            g_ids[g_n][L] = 0;
            g_n++;
        }
        while (*e == '\n' || *e == '\r') e++;
        s = e;
    }
    LOG("favorite: %d song(s) in favorites.txt", g_n);
}
static bool save() {
    char p[512], tmp[512];
    path(p, sizeof p, "");
    path(tmp, sizeof tmp, ".tmp");
    int fd = open(tmp, PM_O_REPLACE, 0644);
    if (fd < 0) return false;
    bool ok = write(fd, "phimeFavorites 1\n", 17) == 17;
    for (int i = 0; i < g_n && ok; i++) {
        size_t L = strlen(g_ids[i]);
        ok = write(fd, g_ids[i], L) == (ssize_t)L && write(fd, "\n", 1) == 1;
    }
    close(fd);
    if (!ok || rename(tmp, p) != 0) {
        unlink(tmp);
        LOG("favorite: favorites.txt NOT saved");
        return false;
    }
    return true;
}
static int indexOf(const char* id) {
    load();
    for (int i = 0; i < g_n; i++)
        if (!strcmp(g_ids[i], id)) return i;
    return -1;
}
bool favoriteHas(const char* id) { return id && id[0] && indexOf(id) >= 0; }

static bool endsWith(const char* s, const char* suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && !memcmp(s + a - b, suf, b);
}
// an official song of the game (not one of ours: 愚人节 / 删除曲目 / 自制谱)
static bool official(const char* id) {
    return id && id[0] && memcmp(id, "PhiMe", 5) && !endsWith(id, ".AprilFool.0") && !endsWith(id, ".Removed.0");
}

// ======================= the game =======================
static struct {
    bool ok, card;
    Il2CppClass *GI, *Ch, *CSInfo, *CSItem, *LCSI, *CS, *CI, *Poly, *SS, *Item, *SongK;
    FieldInfo *fMain, *fNowCode;
    int giChapters, chCode, chInfo, chUnlock, ciTitle, ciSub, ciBanner, ciSongs, ciBypass, itId;
    int csInfos, cardCode, cardLocked, cardMore, polyPoints, itemSong, songId, ssNowSong;
    const MethodInfo *getChapter, *loadSS, *dirty, *ssItems;
} F;

static Obj* gameInfo() {
    Obj* v = nullptr;
    if (F.fMain) il2cpp_field_static_get_value(F.fMain, &v);
    return v;
}
static bool nowCode(char* out, int cap) {
    out[0] = 0;
    Il2CppString* s = nullptr;
    if (F.fNowCode) il2cpp_field_static_get_value(F.fNowCode, &s);
    return s && utf8(s, out, cap) > 0;
}
static void setNowCode(const char* c) {
    if (F.fNowCode) il2cpp_field_static_set_value(F.fNowCode, str(c));
}
static int listView(Obj* list, Obj*** out) {
    *out = nullptr;
    if (!list) return 0;
    Il2CppClass* k = il2cpp_object_get_class(list);
    int oi = fieldOffset(k, "_items"), os = fieldOffset(k, "_size");
    if (oi < 0 || os < 0) return 0;
    Il2CppArray* a = fld<Il2CppArray*>(list, oi);
    int n = fld<int>(list, os);
    if (!a || n < 0 || (uintptr_t)n > a->max_length) return 0;
    *out = (Obj**)arrayData(a);
    return n;
}
static Obj* newObj(Il2CppClass* k) {
    Obj* o = k ? il2cpp_object_new(k) : nullptr;
    const MethodInfo* c = o ? findMethod(k, ".ctor", 0) : nullptr;
    if (c) invokeSafe(c, o);
    return o;
}
// a List<ChapterSongItem> of the marked songs of `src` (null stays null)
static Obj* filtered(Obj* src, int* n) {
    *n = 0;
    if (!src) return nullptr;
    Obj** e;
    int m = listView(src, &e);
    Il2CppClass* lk = il2cpp_object_get_class(src);
    Obj* l = newObj(lk);
    Il2CppArray* a = newArray(F.CSItem, m > 4 ? m : 4);
    int oi = fieldOffset(lk, "_items"), os = fieldOffset(lk, "_size");
    if (!l || !a || oi < 0 || os < 0) return nullptr;
    int k = 0;
    for (int i = 0; i < m; i++) {
        char id[kIdLen];
        if (e[i] && utf8(fld<Il2CppString*>(e[i], F.itId), id, sizeof id) > 0 && favoriteHas(id))
            arrayData(a)[k++] = e[i];
    }
    fld<Il2CppArray*>(l, oi) = a;
    fld<int>(l, os) = k;
    *n = k;
    return l;
}

// our chapter, made again from the game's AllSong chapter (the marks may have changed): the number of its songs, -1 =
// it could not be made
static int buildChapter() {
    Obj* gi = gameInfo();
    if (!F.ok || !gi) return -1;
    load();
    bool ok = false;
    void* a[] = {str("AllSong")};
    Obj* all = invokeObj(F.getChapter, gi, a, &ok);
    Obj* info = ok && all ? fld<Obj*>(all, F.chInfo) : nullptr;
    if (!info) {
        LOG("favorite: the game's AllSong chapter could not be made");
        return -1;
    }
    int n = 0, nb = 0;
    Obj* songs = filtered(fld<Obj*>(info, F.ciSongs), &n);
    Obj* bypass = F.ciBypass >= 0 ? filtered(fld<Obj*>(info, F.ciBypass), &nb) : nullptr;
    Obj* ch = newObj(F.Ch);
    Obj* mine = newObj(F.CSInfo);
    if (!songs || !ch || !mine) return -1;
    char sub[64];
    snprintf(sub, sizeof sub, T("%d 首", "%d songs"), n);
    fld<Il2CppString*>(mine, F.ciTitle) = str(T("收藏夹", "Favorites"));
    if (F.ciSub >= 0) fld<Il2CppString*>(mine, F.ciSub) = str(sub);
    if (F.ciBanner >= 0) fld<Il2CppString*>(mine, F.ciBanner) = fld<Il2CppString*>(info, F.ciBanner);
    fld<Obj*>(mine, F.ciSongs) = songs;
    if (F.ciBypass >= 0) fld<Obj*>(mine, F.ciBypass) = bypass ? bypass : songs;
    fld<Il2CppString*>(ch, F.chCode) = str(kCode);
    fld<Obj*>(ch, F.chInfo) = mine;
    if (F.chUnlock >= 0) fld<Obj*>(ch, F.chUnlock) = fld<Obj*>(all, F.chUnlock);
    // into GameInformation.chapters: in place of the last one of ours, else at the end
    Il2CppArray* chs = fld<Il2CppArray*>(gi, F.giChapters);
    uintptr_t len = chs ? chs->max_length : 0;
    for (uintptr_t i = 0; i < len; i++) {
        Obj* c = (Obj*)arrayData(chs)[i];
        char code[48];
        if (c && utf8(fld<Il2CppString*>(c, F.chCode), code, sizeof code) > 0 && !strcmp(code, kCode)) {
            arrayData(chs)[i] = ch;
            return n;
        }
    }
    Il2CppArray* bigger = newArray(F.Ch, len + 1);
    if (!bigger) return -1;
    for (uintptr_t i = 0; i < len; i++) arrayData(bigger)[i] = arrayData(chs)[i];
    arrayData(bigger)[len] = ch;
    fld<Il2CppArray*>(gi, F.giChapters) = bigger;
    return n;
}

// ======================= song select =======================
void favoriteSongSelectBefore() {
    char code[48];
    if (!F.ok || !nowCode(code, sizeof code) || strcmp(code, kCode)) return;
    int n = buildChapter();
    if (n > 0) {
        LOG("favorite: song select with %d song(s)", n);
        return;
    }
    setNowCode("AllSong");  // (no song left to show: an empty song list would leave song select broken)
    LOG("favorite: song select opened on 收藏夹 with %d songs: 所有歌曲 instead", n);
}

bool favoriteDockAvailable() {
    if (!F.ok || courseClean() || allSongOpenState() != 1) return false;
    char code[48];
    nowCode(code, sizeof code);
    return memcmp(code, "PhiMe", 5) || !strcmp(code, kCode);  // (none in 愚人节 / 删除曲目 / 自制谱 chapters)
}

bool favoriteSongNow(Obj* ss, char* id, int cap, bool* allowed) {
    id[0] = 0;
    *allowed = false;
    if (!F.ok || !alive(ss) || !F.ssItems) return false;
    Obj* o = callm<Obj*>(F.ssItems, ss);
    Obj** items = nullptr;
    int n = listView(o, &items);
    if (!items && o) {  // (a T[] rather than a List<T>)
        const char* nm = il2cpp_class_get_name(il2cpp_object_get_class(o));
        size_t L = strlen(nm);
        if (L > 2 && nm[L - 2] == '[' && nm[L - 1] == ']') {
            items = (Obj**)arrayData((Il2CppArray*)o);
            n = (int)((Il2CppArray*)o)->max_length;
        }
    }
    int i = fld<int>(ss, F.ssNowSong);
    if (i < 0 || i >= n || !items[i]) return false;
    Obj* song = fld<Obj*>(items[i], F.itemSong);
    if (!song || utf8(fld<Il2CppString*>(song, F.songId), id, cap) <= 0) return false;
    *allowed = official(id);
    return true;
}

void favoriteToggle(Obj* ss) {
    char id[kIdLen];
    bool allowed;
    if (!favoriteSongNow(ss, id, sizeof id, &allowed)) return;
    if (!allowed) {
        saveMessage(T("收藏", "Favorite"), T("只有游戏本身的歌曲可以收藏。", "Only the game's own songs can be favorites."));
        return;
    }
    load();
    if (!g_ids) return;
    int at = indexOf(id);
    if (at >= 0) {
        for (int k = at; k + 1 < g_n; k++) memcpy(g_ids[k], g_ids[k + 1], kIdLen);
        g_n--;
    } else if (g_n < kMax && strlen(id) < (size_t)kIdLen) {
        snprintf(g_ids[g_n++], kIdLen, "%s", id);
    }
    bool saved = save();
    LOG("favorite: %s %s (%d now)%s", id, at >= 0 ? "removed" : "added", g_n, saved ? "" : ", NOT saved");
}

// ======================= the chapter select: the button =======================
static Handle g_cs, g_btn, g_classMode, g_play;
static bool g_tapBusy = false;

static Obj* childNamed(Obj* t, const char* name) {
    int n = childCount(t);
    for (int i = 0; i < n; i++) {
        Obj* c = childAt(t, i);
        char b[64];
        if (c && objName(c, b, sizeof b) > 0 && !strcmp(b, name)) return c;
    }
    return nullptr;
}

// the top edge of a LeanPolygon up by (dx, dy): its top points get the offset in their pixel part (zw)
static bool raise(Obj* tr, float dx, float dy) {
    Obj* poly = tr && F.Poly ? getComponent(gameObject(tr), F.Poly) : nullptr;
    Rect r;
    if (!poly || !rectOf(tr, &r)) return false;
    Obj* pts = fld<Obj*>(poly, F.polyPoints);
    Il2CppClass* lk = pts ? il2cpp_object_get_class(pts) : nullptr;
    int oi = lk ? fieldOffset(lk, "_items") : -1, os = lk ? fieldOffset(lk, "_size") : -1;
    Il2CppArray* a = oi >= 0 ? fld<Il2CppArray*>(pts, oi) : nullptr;
    int n = os >= 0 && a ? fld<int>(pts, os) : 0;
    if (!a || n < 3 || (uintptr_t)n > a->max_length) return false;
    float* v = (float*)((char*)a + sizeof(Il2CppArray));  // Vector4[]: x y z w
    float top = -1e30f;
    for (int i = 0; i < n; i++) {
        float y = r.y + r.h * v[i * 4 + 1] + v[i * 4 + 3];
        if (y > top) top = y;
    }
    int moved = 0;
    for (int i = 0; i < n; i++) {
        float y = r.y + r.h * v[i * 4 + 1] + v[i * 4 + 3];
        if (y < top - 1) continue;
        v[i * 4 + 2] += dx;
        v[i * 4 + 3] += dy;
        moved++;
    }
    if (F.dirty) callm<void>(F.dirty, poly);
    char nm[48];
    objName(tr, nm, sizeof nm);
    LOG("favorite: %s: %d of %d points up by %.1f (rect %.0f x %.0f)", nm, moved, n, dy, r.w, r.h);
    return true;
}

static void onFavorites(void*) {
    Obj* cs = (Obj*)g_cs.get();
    if (!alive(cs) || g_tapBusy) return;
    load();
    if (g_n == 0) {
        saveMessage(T("收藏夹", "Favorites"),
                    T("还没有收藏的歌曲。\n在选歌界面点曲绘下方的「收藏」，就能把正在看的歌加进收藏夹。",
                      "No favorites yet.\nIn song select, tap \"Favorite\" under the cover to add the song shown."));
        return;
    }
    int n = buildChapter();
    if (n <= 0) {
        saveMessage(T("收藏夹", "Favorites"), n < 0 ? T("收藏夹打不开（日志里有原因）。", "Favorites could not be opened (see the log).")
                                                    : T("收藏的歌曲都不在所有歌曲里。", "None of the favorites is in All Songs."));
        return;
    }
    g_tapBusy = true;
    void* a[] = {str(kCode)};
    bool ok = invokeSafe(F.loadSS, cs, a);
    LOG("favorite: 收藏夹 opened (%d songs)%s", n, ok ? "" : ", LoadSongSelector FAILED");
    if (!ok) g_tapBusy = false;
}

static void makeButton(Obj* cs) {
    g_btn.clear(), g_classMode.clear(), g_play.clear();
    g_tapBusy = false;
    Obj** infos = nullptr;
    Il2CppArray* arr = fld<Il2CppArray*>(cs, F.csInfos);
    int n = arr ? (int)arr->max_length : 0;
    infos = arr ? (Obj**)arrayData(arr) : nullptr;
    Obj* card = nullptr;
    for (int i = 0; i < n; i++) {
        Obj* ci = infos[i];
        char code[32];
        if (alive(ci) && utf8(fld<Il2CppString*>(ci, F.cardCode), code, sizeof code) > 0 && !strcmp(code, "AllSong")) {
            card = ci;
            break;
        }
    }
    Obj* lk = card ? fld<Obj*>(card, F.cardLocked) : nullptr;
    if (!card || !activeInHierarchy(gameObject(card)) || (alive(lk) && activeSelf(lk))) {
        LOG("favorite: no 收藏夹 button: 所有歌曲 %s", !card ? "not on the chapter select" : "locked");
        return;
    }
    Obj* more = fld<Obj*>(card, F.cardMore);
    Obj* mt = alive(more) ? goTransform(more) : nullptr;
    Obj* cm = mt ? childNamed(mt, "ClassMode") : nullptr;
    Obj* pl = mt ? childNamed(mt, "Play") : nullptr;
    RectInfo a, b;
    if (!cm || !pl || !rectInfo(cm, &a) || !rectInfo(pl, &b)) {
        LOG("favorite: no 收藏夹 button: the card's buttons were not found (ClassMode %d, Play %d)", cm != nullptr,
            pl != nullptr);
        return;
    }
    float dx = a.pos.x - b.pos.x, dy = a.pos.y - b.pos.y;  // one row up (the slant included)
    if (dy < 20) {
        LOG("favorite: no 收藏夹 button: unexpected layout (row step %.1f, %.1f)", dx, dy);
        return;
    }
    Obj* clone = instantiate(gameObject(cm), mt);
    Obj* go = clone && il2cpp_object_get_class(clone) == il2cpp_object_get_class(gameObject(cm)) ? clone : gameObject(clone);
    if (!alive(go)) return;
    Obj* t = goTransform(go);
    setSiblingIndex(t, siblingIndex(cm) + 1);
    setPos(t, Vec2{a.pos.x + dx, a.pos.y + dy});
    // its label: the game's Text (and its localiser) off, ours on (the game's font may not have every character)
    Obj* gameText = childNamed(t, "Text");
    int fs = 0;
    Color col = rgb(0x333333);
    if (gameText) {
        Obj* tc = getComponent(gameObject(gameText), findClass("UnityEngine.UI", "Text"));
        if (tc) {
            fs = textFontSize(tc);
            col = getColor(tc);
        }
        setActive(gameObject(gameText), false);
    }
    if (fs <= 0) fs = 40;
    text(t, T("收藏夹", "Favorites"), fs, col, MiddleCenter, false, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
         Vec2{a.size.x, a.size.y});
    Obj* btn = getComponent(go, buttonClass());
    if (btn) rewireButton(btn, onFavorites, nullptr);
    g_btn.set(t), g_classMode.set(cm), g_play.set(pl);
    // the grey band and the shadow behind the buttons: one row taller
    const char* grow[] = {"Infobar", "Infobar (1)", "Shadow"};
    for (const char* g : grow) {
        Obj* c = childNamed(mt, g);
        if (!c || !raise(c, dx, dy)) LOG("favorite: %s not raised", g);
    }
    LOG("favorite: 收藏夹 button on the 所有歌曲 card (row step %.1f, %.1f, label %d px, %d favorites)", dx, dy, fs,
        (load(), g_n));
}

// the card's buttons may be moved by its animations: ours keeps one row above 课题模式
static void favFrame(void*) {
    Obj* t = (Obj*)g_btn.get();
    if (!t) return;
    Obj *cm = (Obj*)g_classMode.get(), *pl = (Obj*)g_play.get();
    if (!alive(t) || !alive(cm) || !alive(pl)) {
        g_btn.clear(), g_classMode.clear(), g_play.clear(), g_cs.clear();
        return;
    }
    RectInfo a, b, c;
    if (!rectInfo(cm, &a) || !rectInfo(pl, &b) || !rectInfo(t, &c)) return;
    Vec2 want{2 * a.pos.x - b.pos.x, 2 * a.pos.y - b.pos.y};
    if (c.pos.x != want.x || c.pos.y != want.y) setPos(t, want);
}

typedef void (*VoidFn)(Obj*, const MethodInfo*);
static VoidFn orig_CS_Start = nullptr;
static void hk_CS_Start(Obj* self, const MethodInfo* m) {
    char code[48];
    if (nowCode(code, sizeof code) && !strcmp(code, kCode)) setNowCode("AllSong");  // back from 收藏夹: its card
    orig_CS_Start(self, m);
    g_cs.set(self);
    if (!courseClean() && F.card) makeButton(self);
}

bool favoriteInstall() {
    F.GI = findClass("", "GameInformation");
    F.Ch = findClass("", "Chapter");
    F.CSInfo = findClass("", "ChapterSongInfo");
    F.CSItem = findClass("", "ChapterSongItem");
    F.CS = findClass("", "ChapterSelector");
    F.CI = findClass("", "ChapterInfo");
    F.Poly = findClass("Lean.Gui", "LeanPolygon");
    F.SS = findClass("", "SongSelector");
    F.Item = findClass("", "SongSelectorItem");
    F.SongK = findClass("", "SongsItem");
    if (!F.GI || !F.Ch || !F.CSInfo || !F.CSItem || !F.CS || !F.CI || !F.SS || !F.Item || !F.SongK) {
        LOG("favorite: game classes missing");
        return false;
    }
    F.fMain = il2cpp_class_get_field_from_name(F.GI, "_main");
    F.fNowCode = il2cpp_class_get_field_from_name(F.GI, "nowChapterCode");
    F.giChapters = fieldOffset(F.GI, "chapters");
    F.chCode = fieldOffset(F.Ch, "chapterCode");
    F.chInfo = fieldOffset(F.Ch, "songInfo");
    F.chUnlock = fieldOffset(F.Ch, "unlockInfo");
    F.ciTitle = fieldOffset(F.CSInfo, "title");
    F.ciSub = fieldOffset(F.CSInfo, "subTitle");
    F.ciBanner = fieldOffset(F.CSInfo, "banner");
    F.ciSongs = fieldOffset(F.CSInfo, "songs");
    F.ciBypass = fieldOffset(F.CSInfo, "<songsBypassLimited>k__BackingField");
    F.itId = fieldOffset(F.CSItem, "songsId");
    F.csInfos = fieldOffset(F.CS, "_chapterInfos");
    F.cardCode = fieldOffset(F.CI, "chapterCode");
    F.cardLocked = fieldOffset(F.CI, "locked");
    F.cardMore = fieldOffset(F.CI, "moreInfo");
    F.polyPoints = F.Poly ? fieldOffset(F.Poly, "points") : -1;
    F.itemSong = fieldOffset(F.Item, "songInfo");
    F.songId = fieldOffset(F.SongK, "songsId");
    F.ssNowSong = fieldOffset(F.SS, "nowSong");
    F.getChapter = findMethod(F.GI, "GetChapterWithCode", 1);
    F.loadSS = findMethod(F.CS, "LoadSongSelector", 1);
    F.ssItems = findMethod(F.SS, "get_SongItems", 0);
    F.dirty = graphicClass() ? findMethod(graphicClass(), "SetVerticesDirty", 0) : nullptr;
    int need[] = {F.giChapters, F.chCode, F.chInfo, F.ciTitle, F.ciSongs, F.itId, F.csInfos, F.cardCode, F.cardMore,
                  F.itemSong, F.songId, F.ssNowSong};
    bool fields = true;
    for (int o : need) fields &= o >= 0;
    F.ok = fields && F.fMain && F.fNowCode && F.getChapter && F.loadSS && F.ssItems;
    F.card = F.ok && F.polyPoints >= 0;
    if (!F.ok) {
        LOG("favorite: NOT available (fields %d, GetChapterWithCode %d, LoadSongSelector %d, SongItems %d)", fields,
            F.getChapter != nullptr, F.loadSS != nullptr, F.ssItems != nullptr);
        return false;
    }
    hookMethod(findMethod(F.CS, "Start", 0), (void*)hk_CS_Start, &orig_CS_Start);
    onEveryFrame(favFrame);
    LOG("favorite: ready (card button %s)", F.card ? "on" : "OFF: LeanPolygon not found");
    return orig_CS_Start != nullptr;
}
