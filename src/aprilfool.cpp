// 愚人节曲包 (aprilfool.cpp): the April Fools SP charts of 2021..2026 as one more chapter, "PhiMeAprilFool", in the
// game's own chapter select (main and private builds: official charts, not 自制谱). Since 1.5.74 also the second
// chapter "PhiMeRemoved" (删除曲目: songs the game removed, from old builds; see Pack below) on the same machinery.
//
// Data: one zip embedded in the binary (assets.cpp aprilfoolPack, made by tools/aprilfool/make_pack.py):
//   index.txt  "phimeAprilFool 1", then per song "song\t<id>\t<year>\t<version>\t<name>\t<composer>\t<charter>\t
//              <illustrator>\t<orig songsId>\t<notes>\t<duration>\t<previewStart>\t<previewLen>"
//   <id>/chart.json (the chart as the old build had it), music.ogg, preview.ogg, cover.jpg 2048x1080, low.jpg 512x270,
//   blur.jpg 256x135; chapter.jpg + chapter_blur.jpg (the card).
// Game side (the way custom.cpp does it for 自制谱, see there for the FACTs):
//   - GameInformation.chapters gets our chapter, song.otherSongs our SongsItems ("<id>.AprilFool.0"), once and for
//     good (custom.cpp's custom mode snapshots the lists with ours in them). Each song has four level slots EZ / HD /
//     IN / SP: the chart is the 4th slot (where AT sits), named "SP" (the key is "Chart_" + level name + ".json"
//     (FACT asm SongsItem.GetLevelStartInfo) -> Chart_SP.json; the result screen's SetResultAudio switches on the
//     name and anything not EZ / HD / IN / AT gets iN's music (FACT asm 0x1d80698) = what the April Fools builds
//     played). EZ / HD / IN are placeholders (difficulty 999, start refused) so the game never hides the level we
//     need. Song select opens on SP (SaveManagement NowLevel).
//   - the chapter select gets a copy of an official card for our chapter (ChapterSelector.Start, before the original:
//     it collects the cards then), its texts and covers kept every frame.
//   - assets: loaded refs put into AssetStore.contents for our keys when the game's loaders ask (LoadImage / SetClip /
//     LevelControl.Start coroutines).
//   - levels run in the save sandbox (autoplay.cpp): no official record, no RKS. Our best per song goes to
//     <mod folder>/aprilfool_records.txt and into the cloud save as phime_aprilfool.txt (savedata.cpp), merged back
//     when a cloud save is loaded.
//   - the level's own special effects of each year: levelmod.cpp (aprilfoolLevelId()).
#include "mod.h"
#include "audiodec.h"
#include "record_logic.h"
#include "zip.h"

using namespace il2cpp;
using namespace unity;

const uint8_t* aprilfoolPack(size_t* n);  // assets.cpp
const uint8_t* removedPack(size_t* n);    // assets.cpp

// FACT (emulator, af2021 run): SongSelectorItem..ctor reads four levels; three slots threw IndexOutOfRange in
// SongSelector.Start and song select broke. So four slots, the chart in the last (user: SP where AT is).
static const int kSlots = 4, kSlotSp = 3;
static const float kPlaceholder = 999;

// Two packs, two chapters, the same machinery (user 2026-11-22: the removed songs "存档和愚人节同理"):
//   0 = 愚人节 (AF<year><name>, one SP chart in slot 4), 1 = 删除曲目 (RM<name>, the old EZ / HD / IN / AT charts;
//   a missing level = placeholder). The removed pack's zip: index.txt "phimeRemoved 1", per song
//   "song\t<id>\t<removed in>\t<version>\t<name>\t<composer>\t<illustrator>\t<orig songsId>\t<duration>\t
//   <previewStart>\t<previewLen>\t<lv0>|<diff0>|<charter0>|<notes0>\t... (4 slot columns, empty = no chart)",
//   files <id>/chart_<level>.json + the same media as the April Fools pack.
enum { P_AF, P_RM, kPacks };
struct Pack {
    const char *code, *prefix, *idSuffix, *header, *title, *subZh, *subEn;
    const uint8_t* (*data)(size_t*);
    ZipArchive zip;
    bool tried, ok;
    int n;
};
static Pack g_packs[kPacks] = {
    {"PhiMeAprilFool", "AF", ".AprilFool.0", "phimeAprilFool 1", "April Fools", "历年愚人节谱 · %d 首",
     "April Fools charts · %d songs", aprilfoolPack, {}, false, false, 0},
    {"PhiMeRemoved", "RM", ".Removed.0", "phimeRemoved 1", "Removed", "往年删除曲目 · %d 首",
     "Removed songs · %d songs", removedPack, {}, false, false, 0},
};

// ======================= the data =======================
struct AfSong {
    char id[40];       // AF2023Yukifuri / RMTerritoryBattles
    char songsId[64];  // AF2023Yukifuri.AprilFool.0
    char year[8], version[16], name[160], composer[128], charter[128], illustrator[128], orig[96];
    int pack, notes;
    float dur, prevStart, prevLen;
    char lv[kSlots][8], ch[kSlots][96];  // level names, charters
    float diff[kSlots];
    bool has[kSlots];  // a chart in that slot
};
static const int kMaxSongs = 48;
static AfSong g_songs[kMaxSongs];
static int g_n = 0;
static bool g_zipTried = false, g_zipOk = false;  // (any pack)

static bool startsWith(const char* s, const char* p) {
    while (*p)
        if (*s++ != *p++) return false;
    return true;
}
static double parseD(const char* s) {
    double v = 0, f = 0.1;
    bool neg = false, frac = false;
    if (*s == '-') neg = true, s++;
    for (; *s; s++) {
        if (*s == '.' && !frac) frac = true;
        else if (*s >= '0' && *s <= '9') {
            if (frac) v += (*s - '0') * f, f *= 0.1;
            else v = v * 10 + (*s - '0');
        } else break;
    }
    return neg ? -v : v;
}
static float parseF(const char* s) { return (float)parseD(s); }
static int zipIndex(const ZipArchive& z, const char* name) {
    size_t L = strlen(name);
    for (int i = 0; i < z.count; i++)
        if (z.entries[i].nameLen == L && !memcmp(z.entries[i].name, name, L)) return i;
    return -1;
}
// a file of a pack (malloc'd, NUL-terminated for text; the caller frees)
static bool packFile(int pk, const char* name, uint8_t** out, uint32_t* n) {
    *out = nullptr;
    *n = 0;
    if (pk < 0 || pk >= kPacks || !g_packs[pk].ok) return false;
    ZipArchive& z = g_packs[pk].zip;
    int i = zipIndex(z, name);
    if (i < 0) return false;
    char err[96];
    uint8_t* b;
    uint32_t len;
    if (!zipExtract(&z, i, &b, &len, err, sizeof err)) {
        LOG("aprilfool: %s: %s", name, err);
        return false;
    }
    uint8_t* t = (uint8_t*)malloc((size_t)len + 1);  // (+ a 0: text files can be used as C strings)
    if (t) memcpy(t, b, len);
    free(b);
    if (!t) return false;
    t[len] = 0;
    *out = t;
    *n = len;
    return true;
}
static void songFile(const AfSong& s, const char* f, char* out, int cap) { snprintf(out, cap, "%s/%s", s.id, f); }

static void slotCol(AfSong& s, int slot, char* c) {  // "<level>|<diff>|<charter>|<notes>" or ""
    char* f[4] = {c, nullptr, nullptr, nullptr};
    int k = 1;
    for (char* q = c; *q && k < 4; q++)
        if (*q == '|') *q = 0, f[k++] = q + 1;
    if (k < 4 || !c[0]) return;
    snprintf(s.lv[slot], sizeof s.lv[slot], "%s", f[0]);
    s.diff[slot] = parseF(f[1]);
    snprintf(s.ch[slot], sizeof s.ch[slot], "%s", f[2][0] ? f[2] : "-");
    s.notes += (int)parseF(f[3]);
    s.has[slot] = true;
}
static bool loadOne(int pk) {
    Pack& P = g_packs[pk];
    P.tried = true;
    size_t n = 0;
    const uint8_t* d = P.data(&n);
    if (!d || n < 22) {
        LOG("aprilfool: no %s data pack in this build: that chapter is left out", P.title);
        return false;
    }
    char err[96];
    if (!zipOpen(d, (uint32_t)n, &P.zip, err, sizeof err)) {
        LOG("aprilfool: %s data pack not readable: %s", P.title, err);
        return false;
    }
    P.ok = true;
    uint8_t* ix;
    uint32_t len;
    size_t hl = strlen(P.header);
    if (!packFile(pk, "index.txt", &ix, &len) || len < hl || memcmp(ix, P.header, hl)) {
        LOG("aprilfool: %s index.txt missing or of another version", P.title);
        free(ix);
        P.ok = false;
        return false;
    }
    int first = g_n;
    char* p = (char*)ix;
    while (*p) {
        char* e = p;
        while (*e && *e != '\n') e++;
        char save = *e;
        *e = 0;
        if (e > p && e[-1] == '\r') e[-1] = 0;
        char* f[16];
        int k = 0;
        f[k++] = p;
        for (char* c = p; *c && k < 16; c++)
            if (*c == '\t') *c = 0, f[k++] = c + 1;
        bool rowOk = !strcmp(f[0], "song") && g_n < kMaxSongs && (pk == P_AF ? k >= 13 : k >= 15) &&
                     startsWith(f[1], P.prefix);
        if (rowOk) {
            AfSong& s = g_songs[g_n];
            memset(&s, 0, sizeof s);
            s.pack = pk;
            snprintf(s.id, sizeof s.id, "%s", f[1]);
            snprintf(s.songsId, sizeof s.songsId, "%s%s", f[1], P.idSuffix);
            snprintf(s.year, sizeof s.year, "%s", f[2]);
            snprintf(s.version, sizeof s.version, "%s", f[3]);
            snprintf(s.name, sizeof s.name, "%s", f[4]);
            snprintf(s.composer, sizeof s.composer, "%s", f[5]);
            static const char* const kLv[kSlots] = {"EZ", "HD", "IN", "AT"};
            for (int i = 0; i < kSlots; i++) {
                snprintf(s.lv[i], sizeof s.lv[i], "%s", kLv[i]);
                snprintf(s.ch[i], sizeof s.ch[i], "-");
                s.diff[i] = kPlaceholder;
            }
            if (pk == P_AF) {
                snprintf(s.charter, sizeof s.charter, "%s", f[6][0] ? f[6] : "-");
                snprintf(s.illustrator, sizeof s.illustrator, "%s", f[7][0] ? f[7] : "-");
                snprintf(s.orig, sizeof s.orig, "%s", f[8]);
                s.notes = (int)parseF(f[9]);
                s.dur = parseF(f[10]);
                s.prevStart = parseF(f[11]);
                s.prevLen = parseF(f[12]);
                snprintf(s.lv[kSlotSp], sizeof s.lv[kSlotSp], "SP");
                snprintf(s.ch[kSlotSp], sizeof s.ch[kSlotSp], "%s", s.charter);
                s.diff[kSlotSp] = 1;  // (shows "?" in song select: songSelectFrame)
                s.has[kSlotSp] = true;
            } else {
                snprintf(s.illustrator, sizeof s.illustrator, "%s", f[6][0] ? f[6] : "-");
                snprintf(s.orig, sizeof s.orig, "%s", f[7]);
                s.dur = parseF(f[8]);
                s.prevStart = parseF(f[9]);
                s.prevLen = parseF(f[10]);
                for (int i = 0; i < kSlots; i++) slotCol(s, i, f[11 + i]);
            }
            bool any = false;
            for (int i = 0; i < kSlots; i++) any |= s.has[i];
            if (any) g_n++;
        }
        if (!save) break;
        p = e + 1;
    }
    free(ix);
    P.n = g_n - first;
    LOG("aprilfool: %s data pack %.1f MB, %d files, %d songs", P.title, n / 1048576.0, P.zip.count, P.n);
    return P.n > 0;
}
static bool loadPack() {
    if (g_zipTried) return g_zipOk;
    g_zipTried = true;
    for (int pk = 0; pk < kPacks; pk++) g_zipOk |= loadOne(pk);
    return g_zipOk;
}
static int songById(const char* songsId) {
    for (int i = 0; i < g_n; i++)
        if (!strcmp(g_songs[i].songsId, songsId)) return i;
    return -1;
}
static int slotOf(const AfSong& s, const char* level) {
    for (int i = 0; i < kSlots; i++)
        if (s.has[i] && !strcmp(s.lv[i], level)) return i;
    return -1;
}
static void recId(int si, int slot, char* out, int cap) {
    const AfSong& s = g_songs[si];
    if (s.pack == P_AF) snprintf(out, cap, "%s", s.id);
    else snprintf(out, cap, "%s.%d", s.id, slot);
}
static int packOfCode(const char* code) {
    for (int pk = 0; pk < kPacks; pk++)
        if (!strcmp(code, g_packs[pk].code)) return pk;
    return -1;
}

// ======================= records (ours, never the game's) =======================
// one record per April Fools song ("<id>") and per level of a removed song ("<id>.<slot>"); one file for both
static const int kMaxRecs = kMaxSongs * kSlots;
struct AfRec {
    char id[48];
    int score, perfect, good, bad, miss, combo, plays;
    double acc;
    bool fc;
    long long time;
};
static AfRec g_recs[kMaxRecs];
static int g_nRecs = 0;
static bool g_recLoaded = false;

static void recPath(char* out, int cap) { snprintf(out, cap, "%s/aprilfool_records.txt", modFolderPath()); }
static AfRec* recFind(const char* id) {
    for (int i = 0; i < g_nRecs; i++)
        if (!strcmp(g_recs[i].id, id)) return &g_recs[i];
    return nullptr;
}
enum ReadStatus { READ_OK, READ_MISSING, READ_ERR };
static ReadStatus readAllStatus(const char* path, char** out, uint32_t* n) {
    *out = nullptr;
    *n = 0;
    int fd = open(path, 0);
    if (fd < 0) return pm_errno() == PM_ENOENT ? READ_MISSING : READ_ERR;
    long len = lseek(fd, 0, 2);
    if (len < 0 || len > (1 << 20)) {
        close(fd);
        return READ_ERR;
    }
    char* b = (char*)malloc((size_t)len + 1);
    if (!b) {
        close(fd);
        return READ_ERR;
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
        return READ_ERR;
    }
    b[len] = 0;
    *out = b;
    *n = (uint32_t)len;
    return READ_OK;
}
// "rec\t<id>\t<score>\t<acc>\t<fc>\t<perfect>\t<good>\t<bad>\t<miss>\t<maxCombo>\t<plays>\t<time>" lines
static int recParse(char* b, AfRec* out, int cap, int* skipped = nullptr) {
    int n = 0, badCnt = 0;
    char* p = b;
    while (*p && n < cap) {
        char* e = p;
        while (*e && *e != '\n') e++;
        char save = *e;
        *e = 0;
        char* f[14];
        int k = 0;
        f[k++] = p;
        for (char* c = p; *c && k < 14; c++)
            if (*c == '\t' || *c == '\r') *c = 0, f[k++] = c + 1;
        if (k >= 12 && !strcmp(f[0], "rec") && f[1][0]) {
            AfRec r;
            memset(&r, 0, sizeof r);
            snprintf(r.id, sizeof r.id, "%s", f[1]);
            r.score = (int)parseD(f[2]);
            r.acc = parseD(f[3]);
            r.fc = f[4][0] == '1';
            r.perfect = (int)parseD(f[5]);
            r.good = (int)parseD(f[6]);
            r.bad = (int)parseD(f[7]);
            r.miss = (int)parseD(f[8]);
            r.combo = (int)parseD(f[9]);
            r.plays = (int)parseD(f[10]);
            r.time = (long long)parseD(f[11]);
            if (pmdata::validScoreAndAcc(r.score, r.acc) && r.perfect >= 0 && r.good >= 0 && r.bad >= 0 &&
                r.miss >= 0 && r.combo >= 0 && r.plays >= 0 && r.time >= 0) {
                out[n++] = r;
            } else {
                badCnt++;
            }
        }
        if (!save) break;
        p = e + 1;
    }
    if (skipped) *skipped = badCnt;
    return n;
}
static bool recLoad() {
    if (g_recLoaded) return true;
    char path[600];
    recPath(path, sizeof path);
    char* b;
    uint32_t n;
    ReadStatus st = readAllStatus(path, &b, &n);
    if (st == READ_MISSING) {
        g_nRecs = 0;
        g_recLoaded = true;
        return true;
    }
    if (st != READ_OK) {
        PM_ONCE("aprilfool: records file read failed, keeping retryable and refusing overwrite");
        LOG("aprilfool: failed to read %s (err %d), keeping retryable", path, pm_errno());
        return false;
    }
    static AfRec tmp[kMaxRecs];
    int skipped = 0;
    int cnt = recParse(b, tmp, kMaxRecs, &skipped);
    free(b);
    if (cnt > 0) memcpy(g_recs, tmp, sizeof(AfRec) * (size_t)cnt);
    g_nRecs = cnt;
    g_recLoaded = true;
    LOG("aprilfool: %d record(s) on this device%s", g_nRecs, skipped ? " (some invalid lines skipped)" : "");
    return true;
}
static bool writeAllFd(int fd, const char* s, int len) {
    int done = 0;
    while (done < len) {
        ssize_t w = write(fd, s + done, (size_t)(len - done));
        if (w <= 0) return false;
        done += (int)w;
    }
    return true;
}
static bool recWrite(const char* path) {
    char tmp[640];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, PM_O_REPLACE, 0644);
    if (fd < 0) return false;
    bool ok = true;
    char line[256];
    int L = snprintf(line, sizeof line, "phimeAprilFoolRecords 1\n");
    ok = ok && L > 0 && L < (int)sizeof line && writeAllFd(fd, line, L);
    for (int i = 0; ok && i < g_nRecs; i++) {
        const AfRec& r = g_recs[i];
        L = snprintf(line, sizeof line, "rec\t%s\t%d\t%.4f\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%lld\n", r.id, r.score, r.acc,
                     r.fc ? 1 : 0, r.perfect, r.good, r.bad, r.miss, r.combo, r.plays, r.time);
        ok = ok && L > 0 && L < (int)sizeof line && writeAllFd(fd, line, L);
    }
    if (close(fd) != 0) ok = false;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) unlink(tmp);
    return ok;
}
static bool recSave() {
    if (!g_recLoaded) {
        PM_ONCE("aprilfool: refusing to save before records loaded");
        return false;
    }
    char path[600];
    recPath(path, sizeof path);
    return recWrite(path);
}
static bool better(const AfRec& a, const AfRec& b) {
    return pmdata::afRecordBetter(a.acc, a.score, b.acc, b.score);
}
// one play / another device's best: kept if better (plays: the larger count)
static bool recMerge(const AfRec& r, bool onePlay) {
    AfRec* o = recFind(r.id);
    if (!o) {
        if (g_nRecs >= kMaxRecs) return false;
        g_recs[g_nRecs] = r;
        if (onePlay) g_recs[g_nRecs].plays = 1;
        g_nRecs++;
        return true;
    }
    int plays = onePlay ? o->plays + 1 : (o->plays > r.plays ? o->plays : r.plays);
    bool b = better(r, *o);
    if (b) *o = r;
    o->plays = plays;
    return b;
}

// cloud save (savedata.cpp): our records ride along as <save dir>/phime_aprilfool.txt
void aprilfoolCloudWrite(const char* saveDir) {
    if (!recLoad() || !g_nRecs) return;
    char path[600];
    snprintf(path, sizeof path, "%sphime_aprilfool.txt", saveDir);
    bool ok = recWrite(path);
    LOG("aprilfool: %d record(s) into the cloud save%s", g_nRecs, ok ? "" : " (NOT written)");
}
void aprilfoolCloudMerge(const char* saveDir) {
    char path[600];
    snprintf(path, sizeof path, "%sphime_aprilfool.txt", saveDir);
    char* b;
    uint32_t n;
    ReadStatus st = readAllStatus(path, &b, &n);
    if (st == READ_MISSING) return;
    if (st != READ_OK) {
        LOG("aprilfool: failed to read cloud file %s, skipping merge", path);
        return;
    }
    if (!recLoad()) {
        free(b);
        LOG("aprilfool: local records unreadable, skipping cloud merge to avoid overwrite");
        return;
    }
    static AfRec in[kMaxRecs];
    int skipped = 0;
    int k = recParse(b, in, kMaxRecs, &skipped), better_ = 0;
    free(b);
    if (skipped > 0) LOG("aprilfool: skipped %d invalid cloud record(s)", skipped);
    for (int i = 0; i < k; i++) better_ += recMerge(in[i], false);
    bool ok = k > 0 ? recSave() : true;
    LOG("aprilfool: cloud save's %d record(s) merged, %d better than ours%s", k, better_, ok ? "" : " (NOT saved)");
}

// ======================= the game: classes, fields, methods =======================
typedef bool (*MoveNextFn)(Obj*, const MethodInfo*);
typedef void (*VoidFn)(Obj*, const MethodInfo*);
static struct {
    bool ok, assets;
    Il2CppClass *GI, *SB, *SI, *Ch, *CSInfo, *CSItem, *CUnlock, *ChartUnlock, *LM, *JLI, *Str, *Single, *Byte,
        *LSongs, *LCSI, *LStr, *LLJLI, *LJLI, *LLM, *CS, *SS, *Item, *Record, *TextAsset, *Texture2D, *Sprite,
        *AudioClip, *RefText, *RefClip, *RefSprite, *Dict, *LRI, *SLI, *SM, *CI, *LC;
    FieldInfo *fMain, *fNowCode, *fContents;
    int giChapters, giSong, giLSI, giLRI;
    int sbOther, sbAll, sbB, sbBO, sbDirty;
    int siId, siKey, siName, siTitle, siDiff, siIll, siCharter, siComposer, siLevels, siPrev, siPrevEnd, siUnlock,
        siJLI, siLM;
    int chCode, chInfo, chUnlock, ciTitle, ciSub, ciBanner, ciSongs, ciBypass;
    int itId, itUT, itUI, itST, itSI;
    int crType, crInfo, lmList;
    int rKey, rCount, rObj, rDone, rFailed;
    int lsiId, lsiLevel, lsiChart, lsiMusic, lsiIll;
    int csPanel, ssNowSong, ssNowLevel, itemSong, itemRecords, itemUp, itemDown, recS, recA, recC;
    int liState, liCode, scState, scKey, lcState;
    int cardCode, cardSongInfo, cardUnlock, cardCover, cardBlur, cardTitle, cardSub, cardBanner, cardAll, cardCoverL, cardBlurL;
    int ailImage, lcLevel;
    int sliDiff, ssLevelBar, lbInfos, lvDiff, ssSlider, slDiff, ssLevelText;
    int lriPerfect, lriGood, lriBad, lriMiss, lriCombo;
    const MethodInfo *ssItems, *ssSetText, *dictSet, *dictRemove, *textCtor, *texCtor, *texW, *texH, *loadImage,
        *spriteCreate, *hideFlags, *clipCreate, *clipSetData, *setRating, *recCtor, *lriScore, *lriPercent, *lriFC,
        *saveInt, *loadString, *loadBool, *setParentKeep, *ailInit, *imgSetSprite, *imgGetSprite;
} G;

static Il2CppClass* fieldClass(Il2CppClass* k, const char* field) {
    FieldInfo* f = k ? il2cpp_class_get_field_from_name(k, field) : nullptr;
    return f ? il2cpp_class_from_type(il2cpp_field_get_type(f)) : nullptr;
}
static void* staticGet(FieldInfo* f) {
    void* v = nullptr;
    if (f) il2cpp_field_static_get_value(f, &v);
    return v;
}
static Obj* gameInfo() { return (Obj*)staticGet(G.fMain); }
static int seq(Obj* o, void*** out) {  // a List<T> or a T[] -> its items
    *out = nullptr;
    if (!o) return 0;
    Il2CppClass* k = il2cpp_object_get_class(o);
    FieldInfo* fi = il2cpp_class_get_field_from_name(k, "_items");
    FieldInfo* fs = il2cpp_class_get_field_from_name(k, "_size");
    if (fi && fs) {
        Il2CppArray* a = fld<Il2CppArray*>(o, (int)il2cpp_field_get_offset(fi));
        int n = fld<int>(o, (int)il2cpp_field_get_offset(fs));
        if (!a || n < 0 || (uintptr_t)n > a->max_length) return 0;
        *out = arrayData(a);
        return n;
    }
    const char* nm = il2cpp_class_get_name(k);
    size_t L = strlen(nm);
    if (L < 2 || nm[L - 2] != '[' || nm[L - 1] != ']') return 0;
    *out = arrayData((Il2CppArray*)o);
    return (int)((Il2CppArray*)o)->max_length;
}
// what we build for the game's lists stays for good (a few dozen objects): held by GC handles
static Obj* hold(Obj* o) {
    if (o) il2cpp_gchandle_new(o, false);
    return o;
}
static Obj* newObj(Il2CppClass* k) {
    Obj* o = il2cpp_object_new(k);
    const MethodInfo* c = findMethod(k, ".ctor", 0);
    if (o && c) invokeSafe(c, o);
    return hold(o);
}
static Obj* newList(Il2CppClass* listK, Il2CppClass* elemK, void* const* items, int n) {
    if (!listK || !elemK) return nullptr;
    Obj* l = newObj(listK);
    int oi = fieldOffset(listK, "_items"), os = fieldOffset(listK, "_size");
    if (!l || oi < 0 || os < 0) return nullptr;
    Il2CppArray* a = newArray(elemK, n > 4 ? n : 4);
    hold((Obj*)a);
    for (int i = 0; i < n; i++) arrayData(a)[i] = items[i];
    fld<Il2CppArray*>(l, oi) = a;
    fld<int>(l, os) = n;
    return l;
}
static Il2CppArray* strArray(const char* const* s, int n) {
    Il2CppArray* a = newArray(G.Str, n);
    hold((Obj*)a);
    for (int i = 0; i < n; i++) arrayData(a)[i] = str(s[i]);
    return a;
}
static void setStr(Obj* o, int off, const char* s) {
    if (o && off >= 0) fld<Il2CppString*>(o, off) = str(s ? s : "");
}
static Obj* keep(Obj* o) {  // ours, in no scene: kept across UnloadUnusedAssets
    if (o && G.hideFlags) callm<void>(G.hideFlags, o, 32);
    return o;
}

// ======================= our chapter + songs in the game's lists =======================
static Obj* buildSong(const AfSong& s) {
    Obj* o = newObj(G.SI);
    if (!o) return nullptr;
    setStr(o, G.siId, s.songsId);
    setStr(o, G.siKey, s.songsId);
    setStr(o, G.siName, s.name);
    setStr(o, G.siTitle, s.name);
    setStr(o, G.siIll, s.illustrator);
    setStr(o, G.siComposer, s.composer);
    Il2CppArray* diff = newArray(G.Single, kSlots);
    hold((Obj*)diff);
    float* df = (float*)arrayData(diff);
    const char *lv[kSlots], *ch[kSlots];
    void *unl[kSlots], *jli[kSlots], *lms[kSlots];
    for (int i = 0; i < kSlots; i++) {
        df[i] = s.diff[i];  // (placeholders 999 show "-", April Fools' SP "?": songSelectFrame)
        ch[i] = s.ch[i];
        lv[i] = s.lv[i];
        Obj* cu = newObj(G.ChartUnlock);
        if (cu) {
            if (G.crType >= 0) fld<int>(cu, G.crType) = -1;  // always unlocked
            if (G.crInfo >= 0) fld<Obj*>(cu, G.crInfo) = newList(G.LStr, G.Str, nullptr, 0);
        }
        unl[i] = cu;
        jli[i] = newList(G.LJLI, G.JLI, nullptr, 0);
        Obj* lm = newObj(G.LM);
        if (lm && G.lmList >= 0) fld<Obj*>(lm, G.lmList) = newList(G.LStr, G.Str, nullptr, 0);
        lms[i] = lm;
    }
    fld<Il2CppArray*>(o, G.siDiff) = diff;
    fld<Il2CppArray*>(o, G.siCharter) = strArray(ch, kSlots);
    fld<Il2CppArray*>(o, G.siLevels) = strArray(lv, kSlots);
    if (G.siPrev >= 0) fld<float>(o, G.siPrev) = 0;  // preview.ogg is the cut already
    if (G.siPrevEnd >= 0) fld<float>(o, G.siPrevEnd) = s.prevLen > 1 ? s.prevLen : 20;
    if (G.siUnlock >= 0) {
        Il2CppArray* a = newArray(G.ChartUnlock, kSlots);
        hold((Obj*)a);
        for (int i = 0; i < kSlots; i++) arrayData(a)[i] = unl[i];
        fld<Il2CppArray*>(o, G.siUnlock) = a;
    }
    if (G.siJLI >= 0) fld<Obj*>(o, G.siJLI) = newList(G.LLJLI, G.LJLI, jli, kSlots);
    if (G.siLM >= 0) fld<Obj*>(o, G.siLM) = newList(G.LLM, G.LM, lms, kSlots);
    return o;
}
static void packSub(int pk, char* out, int cap) {
    snprintf(out, cap, T(g_packs[pk].subZh, g_packs[pk].subEn), g_packs[pk].n);
}
static Obj* buildChapter(int pk) {
    Obj* ch = newObj(G.Ch);
    Obj* info = newObj(G.CSInfo);
    Obj* unlock = newObj(G.CUnlock);
    if (!ch || !info) return nullptr;
    void* items[kMaxSongs];
    int m = 0;
    for (int k = 0; k < g_n; k++) {
        if (g_songs[k].pack != pk) continue;
        Obj* it = newObj(G.CSItem);
        if (!it) continue;
        setStr(it, G.itId, g_songs[k].songsId);
        if (G.itUT >= 0) fld<int>(it, G.itUT) = -1;  // always unlocked
        if (G.itUI >= 0) fld<Obj*>(it, G.itUI) = newList(G.LStr, G.Str, nullptr, 0);
        if (G.itST >= 0) fld<int>(it, G.itST) = 0;  // always shown
        if (G.itSI >= 0) fld<Obj*>(it, G.itSI) = newList(G.LStr, G.Str, nullptr, 0);
        items[m++] = it;
    }
    Obj* songs = newList(G.LCSI, G.CSItem, items, m);
    char sub[96];
    packSub(pk, sub, sizeof sub);
    setStr(info, G.ciTitle, g_packs[pk].title);
    setStr(info, G.ciSub, sub);
    setStr(info, G.ciBanner, "");
    fld<Obj*>(info, G.ciSongs) = songs;
    if (G.ciBypass >= 0) fld<Obj*>(info, G.ciBypass) = songs;
    setStr(ch, G.chCode, g_packs[pk].code);
    fld<Obj*>(ch, G.chInfo) = info;
    if (G.chUnlock >= 0) fld<Obj*>(ch, G.chUnlock) = unlock;
    return ch;
}
static Obj* chapterObj(Obj* gi, const char* code) {
    Il2CppArray* ch = gi ? fld<Il2CppArray*>(gi, G.giChapters) : nullptr;
    for (uintptr_t i = 0; ch && i < ch->max_length; i++) {
        Obj* c = (Obj*)arrayData(ch)[i];
        char b[96];
        if (c && utf8(fld<Il2CppString*>(c, G.chCode), b, sizeof b) > 0 && !strcmp(b, code)) return c;
    }
    return nullptr;
}
static bool songListed(Obj* other) {
    void** items;
    int n = seq(other, &items);
    for (int i = 0; i < n; i++) {
        char id[64];
        if (items[i] && utf8(fld<Il2CppString*>((Obj*)items[i], G.siId), id, sizeof id) > 0 && songById(id) >= 0)
            return true;
    }
    return false;
}
// our chapter in GameInformation.chapters and our songs in song.otherSongs (again whenever a list lost them: a new
// GameInformation, or custom.cpp restoring an older snapshot)
static bool inject() {
    if (!G.ok || !loadPack()) return false;
    Obj* gi = gameInfo();
    if (!gi) return false;
    Obj* sb = fld<Obj*>(gi, G.giSong);
    Il2CppArray* chapters = fld<Il2CppArray*>(gi, G.giChapters);
    Obj* other = sb ? fld<Obj*>(sb, G.sbOther) : nullptr;
    if (!sb || !chapters || !other) return false;
    bool haveCh = true, haveSongs = songListed(other);
    for (int pk = 0; pk < kPacks; pk++)
        if (g_packs[pk].n > 0 && !chapterObj(gi, g_packs[pk].code)) haveCh = false;
    if (haveCh && haveSongs) return true;
    if (!haveSongs) {
        void** old;
        int no = seq(other, &old);
        void** items = (void**)malloc(sizeof(void*) * (no + g_n));
        if (!items) return false;
        int n = 0;
        for (int i = 0; i < no; i++) items[n++] = old[i];
        for (int i = 0; i < g_n; i++) {
            Obj* so = buildSong(g_songs[i]);
            if (so) items[n++] = so;
        }
        Obj* list = newList(G.LSongs, G.SI, items, n);
        free(items);
        if (!list) return false;
        fld<Obj*>(sb, G.sbOther) = list;
        if (G.sbAll >= 0) fld<Obj*>(sb, G.sbAll) = nullptr;
        if (G.sbB >= 0) fld<Obj*>(sb, G.sbB) = nullptr;
        if (G.sbBO >= 0) fld<Obj*>(sb, G.sbBO) = nullptr;
        if (G.sbDirty >= 0) fld<bool>(sb, G.sbDirty) = true;
    }
    for (int pk = 0; !haveCh && pk < kPacks; pk++) {
        chapters = fld<Il2CppArray*>(gi, G.giChapters);
        if (g_packs[pk].n <= 0 || chapterObj(gi, g_packs[pk].code)) continue;
        Obj* c = buildChapter(pk);
        if (!c) return false;
        Il2CppArray* arr = newArray(G.Ch, chapters->max_length + 1);
        hold((Obj*)arr);
        uintptr_t k = 0;
        for (; k < chapters->max_length; k++) arrayData(arr)[k] = arrayData(chapters)[k];
        arrayData(arr)[k] = c;
        fld<Il2CppArray*>(gi, G.giChapters) = arr;
    }
    LOG("aprilfool: chapters %s + %s, %d songs in the game's lists (chapters %s, songs %s)", g_packs[0].code,
        g_packs[1].code, g_n, haveCh ? "were there" : "added", haveSongs ? "were there" : "added");
    return true;
}
static void nowCode(char* out, int cap) {
    out[0] = 0;
    Il2CppString* s = (Il2CppString*)staticGet(G.fNowCode);
    if (s) utf8(s, out, cap);
}
static int nowPack() {  // our chapter open in song select: its pack, else -1
    char b[96];
    nowCode(b, sizeof b);
    return packOfCode(b);
}
static bool nowCodeOurs() { return nowPack() >= 0; }

// ======================= assets: loaded refs in AssetStore.contents =======================
enum { A_CHART, A_MUSIC, A_PREVIEW, A_FULL, A_LOW, A_BLUR, A_CHAPTER };
struct Asset {
    char key[200];
    int kind, song;
    Handle ref, obj, tex;
    unsigned stamp;
};
static const int kMaxAssets = 64;
static Asset g_as[kMaxAssets];
static int g_nAs = 0;
static unsigned g_stamp = 0;

static Obj* contents() { return G.fContents ? (Obj*)staticGet(G.fContents) : nullptr; }
static Obj* makeRef(Il2CppClass* refK, const char* key, Obj* asset) {
    Obj* r = il2cpp_object_new(refK);
    if (!r) return nullptr;
    fld<Il2CppString*>(r, G.rKey) = str(key);
    fld<int>(r, G.rCount) = 1;
    fld<Obj*>(r, G.rObj) = asset;
    fld<bool>(r, G.rDone) = true;
    fld<bool>(r, G.rFailed) = true;  // ReleaseResource returns at once: the game never "releases" ours
    return r;
}
static bool dictPut(const char* key, Obj* ref) {
    Obj* d = contents();
    if (!d || !G.dictSet) return false;
    void* a[] = {str(key), ref};
    return invokeSafe(G.dictSet, d, a);
}
static void dictDel(const char* key) {
    Obj* d = contents();
    if (!d || !G.dictRemove) return;
    void* a[] = {str(key)};
    bool ok;
    invokeObj(G.dictRemove, d, a, &ok);
}
static void assetDrop(int i) {
    Asset& a = g_as[i];
    dictDel(a.key);
    Obj* o = (Obj*)a.obj.get();
    Obj* t = (Obj*)a.tex.get();
    if (alive(o)) destroy(o);
    if (t && t != o && alive(t)) destroy(t);
    a.ref.clear(), a.obj.clear(), a.tex.clear();
    if (i != g_nAs - 1) {  // (Handles are moved by hand: copying one would leave two owners)
        Asset& l = g_as[g_nAs - 1];
        snprintf(a.key, sizeof a.key, "%s", l.key);
        a.kind = l.kind, a.song = l.song, a.stamp = l.stamp;
        a.ref.set(l.ref.get()), a.obj.set(l.obj.get()), a.tex.set(l.tex.get());
        l.ref.clear(), l.obj.clear(), l.tex.clear();
    }
    g_nAs--;
}
static int assetFind(const char* key) {
    for (int i = 0; i < g_nAs; i++)
        if (!strcmp(g_as[i].key, key)) return i;
    return -1;
}
static void assetTrim(int kind, int keepN, int protectSong = -1) {
    for (;;) {
        int n = 0, old = -1;
        for (int i = 0; i < g_nAs; i++)
            if (g_as[i].kind == kind) {
                n++;
                if (protectSong >= 0 && g_as[i].song == protectSong) continue;
                if (old < 0 || g_as[i].stamp < g_as[old].stamp) old = i;
            }
        if (n <= keepN || old < 0) return;
        assetDrop(old);
    }
}
static bool assetPut(const char* key, int kind, int song, Il2CppClass* refK, Obj* obj, Obj* tex) {
    if (!obj) return false;
    int i = assetFind(key);
    if (i >= 0) assetDrop(i);
    if (g_nAs >= kMaxAssets) assetTrim(A_LOW, 0);
    if (g_nAs >= kMaxAssets) assetTrim(A_FULL, 0);
    if (g_nAs >= kMaxAssets) return false;
    Obj* r = makeRef(refK, key, obj);
    if (!r || !dictPut(key, r)) {
        LOG("aprilfool: asset %s could not be put in AssetStore", key);
        return false;
    }
    Asset& a = g_as[g_nAs++];
    snprintf(a.key, sizeof a.key, "%s", key);
    a.kind = kind, a.song = song;
    a.ref.set(r), a.obj.set(obj), a.tex.set(tex);
    a.stamp = ++g_stamp;
    return true;
}
static bool assetFresh(const char* key) {
    int i = assetFind(key);
    if (i < 0 || !alive((Obj*)g_as[i].obj.get())) return false;
    g_as[i].stamp = ++g_stamp;
    return true;
}

// ---- making them ----
static Obj* makeTextAsset(const char* text) {
    if (!G.TextAsset || !G.textCtor) return nullptr;
    Obj* t = il2cpp_object_new(G.TextAsset);
    void* a[] = {str(text)};
    if (!invokeSafe(G.textCtor, t, a)) return nullptr;
    return keep(t);
}
static Obj* texFromJpg(int pk, const char* file, int* w, int* h) {
    uint8_t* b;
    uint32_t n;
    if (!packFile(pk, file, &b, &n)) return nullptr;
    Il2CppArray* arr = newArray(G.Byte, n);
    if (!arr) {
        free(b);
        return nullptr;
    }
    memcpy(arrayData(arr), b, n);
    free(b);
    Obj* tex = il2cpp_object_new(G.Texture2D);
    callm<void>(G.texCtor, tex, 2, 2);
    bool nonReadable = true;
    void* args[] = {tex, arr, &nonReadable};
    bool ok;
    Obj* r = invokeObj(G.loadImage, nullptr, args, &ok);
    if (!ok || !r || !*(bool*)((char*)r + sizeof(Il2CppObject))) {
        destroy(tex);
        return nullptr;
    }
    *w = callm<int>(G.texW, tex);
    *h = callm<int>(G.texH, tex);
    return keep(tex);
}
// the game's own world widths (custom.cpp FACT: Illustration 2048x1080 @ 50 ppu and IllustrationBlur 256x135 @ 6.25 =
// 40.96 units, IllustrationLowRes 512x270 @ 100 = 5.12; chapter covers 20.48)
static const float kIllW = 40.96f, kIllLowW = 5.12f, kChapterW = 20.48f;
static Obj* spriteOf(Obj* tex, int w, int h, float worldW) {
    float ppu = w / worldW;
    if (ppu < 0.01f) ppu = 0.01f;
    Obj* s = callm<Obj*>(G.spriteCreate, tex, Rect{0, 0, (float)w, (float)h}, Vec2{0.5f, 0.5f}, ppu, 0u, 0,
                         Vec4{0, 0, 0, 0});
    return keep(s);
}
static Obj* clipFromOgg(int pk, const char* file, const char* name) {
    uint8_t* b;
    uint32_t n;
    if (!packFile(pk, file, &b, &n)) return nullptr;
    PcmAudio a;
    AudioError e;
    char why[96];
    bool dec = audioDecodeLongOgg(b, n, 900, &a, &e, why, sizeof why);
    free(b);
    if (!dec) {
        LOG("aprilfool: %s not decoded: %s", file, why);
        return nullptr;
    }
    int frames = (int)a.frames, ch = a.channels, rate = a.rate;
    bool stream = false, ok;
    void* ca[] = {str(name), &frames, &ch, &rate, &stream};
    Obj* clip = invokeObj(G.clipCreate, nullptr, ca, &ok);
    if (!ok || !clip) {
        audioFree(&a);
        return nullptr;
    }
    const int chunk = 65536;  // frames per SetData (a small float[])
    Il2CppArray* f = newArray(G.Single, (uintptr_t)chunk * ch);
    bool good = f != nullptr;
    for (int done = 0; good && done < frames; done += chunk) {
        int k = frames - done < chunk ? frames - done : chunk;
        if (k < chunk) f = newArray(G.Single, (uintptr_t)k * ch);  // SetData writes the whole array
        if (!f) {
            good = false;
            break;
        }
        float* d = (float*)arrayData(f);
        const int16_t* src = a.samples + (size_t)done * ch;
        for (int i = 0; i < k * ch; i++) d[i] = src[i] * (1.f / 32768.f);
        int at = done;
        void* sa[] = {f, &at};
        invokeObj(G.clipSetData, clip, sa, &ok);
        if (!ok) good = false;
    }
    audioFree(&a);
    if (!good) {
        destroy(clip);
        return nullptr;
    }
    return keep(clip);
}

static bool inScene(Il2CppClass* k) { return k && findObjectOfType(k) != nullptr; }
static const char* kPre = "Assets/Tracks/";
// "Assets/Tracks/<songsId>/<file>" of one of our songs, or our chapter's cover -> its asset, made now (main thread)
static bool ensureKey(const char* key, bool level) {
    if (!startsWith(key, kPre) || !loadPack()) return false;
    const char* rest = key + strlen(kPre);
    if (startsWith(rest, "#ChapterCover/")) {
        const char* f = rest + 14;
        for (int pk = 0; pk < kPacks; pk++) {
            char a[64], b[64];
            snprintf(a, sizeof a, "%s.jpg", g_packs[pk].code);
            snprintf(b, sizeof b, "%sBlur.jpg", g_packs[pk].code);
            bool blur = !strcmp(f, b);
            if (!blur && strcmp(f, a)) continue;
            if (assetFresh(key)) return true;
            int w, h;
            Obj* tex = texFromJpg(pk, blur ? "chapter_blur.jpg" : "chapter.jpg", &w, &h);
            return tex && assetPut(key, A_CHAPTER, -1, G.RefSprite, spriteOf(tex, w, h, kChapterW), tex);
        }
        return false;
    }
    const char* slash = rest;
    while (*slash && *slash != '/') slash++;
    if (!*slash || slash - rest >= 64) return false;
    char id[64];
    memcpy(id, rest, slash - rest);
    id[slash - rest] = 0;
    int si = songById(id);
    if (si < 0) return false;
    const AfSong& s = g_songs[si];
    const char* file = slash + 1;
    char p[120];
    if (startsWith(file, "Chart_")) {
        if (assetFresh(key)) return true;
        Obj* ta = nullptr;
        char lvName[16];  // "Chart_<level>.json"
        snprintf(lvName, sizeof lvName, "%s", file + 6);
        for (char* q = lvName; *q; q++)
            if (*q == '.') *q = 0;
        int slot = slotOf(s, lvName);
        if (slot >= 0) {
            uint8_t* b;
            uint32_t n;
            char cf[32];
            if (s.pack == P_AF) snprintf(cf, sizeof cf, "chart.json");
            else snprintf(cf, sizeof cf, "chart_%s.json", lvName);
            songFile(s, cf, p, sizeof p);
            if (!packFile(s.pack, p, &b, &n)) {
                LOG("aprilfool: %s missing in the pack", p);
                return false;
            }
            ta = makeTextAsset((const char*)b);
            free(b);
        } else {  // a placeholder slot (never started: NormalStart refuses it)
            ta = makeTextAsset(
                "{\"formatVersion\":3,\"offset\":0,\"judgeLineList\":[{\"bpm\":1875,\"notesAbove\":[],\"notesBelow\":[],"
                "\"speedEvents\":[{\"startTime\":0,\"endTime\":1000000000,\"value\":1,\"floorPosition\":0}],"
                "\"judgeLineDisappearEvents\":[],\"judgeLineMoveEvents\":[],\"judgeLineRotateEvents\":[]}]}");
        }
        assetTrim(A_CHART, 1);
        bool ok = assetPut(key, A_CHART, si, G.RefText, ta, nullptr);
        LOG("aprilfool: chart %s %s", key, ok ? "ready" : "FAILED");
        return ok;
    }
    if (startsWith(file, "music")) {  // the whole song in a level, the cut preview in song select (the same key)
        int want = level ? A_MUSIC : A_PREVIEW;
        int i = assetFind(key);
        if (i >= 0 && g_as[i].kind == want && alive((Obj*)g_as[i].obj.get())) {
            g_as[i].stamp = ++g_stamp;
            dictPut(key, (Obj*)g_as[i].ref.get());
            return true;
        }
        songFile(s, level ? "music.ogg" : "preview.ogg", p, sizeof p);
        Obj* clip = clipFromOgg(s.pack, p, s.songsId);
        if (!clip) return false;
        assetTrim(want, want == A_MUSIC ? 0 : 4);
        bool ok = assetPut(key, want, si, G.RefClip, clip, nullptr);
        LOG("aprilfool: %s %s (%s)", level ? "music" : "preview", key, ok ? "ready" : "FAILED");
        return ok;
    }
    if (startsWith(file, "Illustration")) {
        if (assetFresh(key)) return true;
        bool low = startsWith(file + 12, "LowRes"), blur = startsWith(file + 12, "Blur");
        songFile(s, blur ? "blur.jpg" : low ? "low.jpg" : "cover.jpg", p, sizeof p);
        int w, h;
        Obj* tex = texFromJpg(s.pack, p, &w, &h);
        Obj* spr = tex ? spriteOf(tex, w, h, low ? kIllLowW : kIllW) : nullptr;
        if (!spr) {
            LOG("aprilfool: illustration %s could not be made", key);
            if (tex) destroy(tex);
            return false;
        }
        int kind = low ? A_LOW : blur ? A_BLUR : A_FULL;
        assetTrim(kind, kind == A_FULL ? 5 : 12);
        return assetPut(key, kind, si, G.RefSprite, spr, tex);
    }
    return false;
}
// one of our keys? ("Assets/Tracks/AF..." or our chapter's covers)
static bool ourKey(Il2CppString* s, char* out, int cap) {
    if (!s || !g_n) return false;
    int n = il2cpp_string_length(s);
    const uint16_t* c = il2cpp_string_chars(s);
    int pl = (int)strlen(kPre);
    if (n < pl + 3) return false;
    for (int i = 0; i < pl; i++)
        if (c[i] != (uint16_t)kPre[i]) return false;
    bool ours = (c[pl] == 'A' && c[pl + 1] == 'F' && c[pl + 2] >= '0' && c[pl + 2] <= '9') ||
                (c[pl] == 'R' && c[pl + 1] == 'M') ||
                (c[pl] == '#' && n > pl + 14 + 5 && c[pl + 14] == 'P' && c[pl + 15] == 'h' && c[pl + 17] == 'M');
    if (!ours) return false;
    utf8(s, out, cap);
    if (c[pl] == '#') {  // (custom.cpp's chapters are "PhiMe..." too)
        for (int pk = 0; pk < kPacks; pk++)
            if (startsWith(out + pl + 14, g_packs[pk].code)) return true;
        return false;
    }
    if (c[pl] == 'R') {  // ("RM..." may be someone else's id: only ours)
        const char* r = out + pl;
        const char* sl = r;
        while (*sl && *sl != '/') sl++;
        char id[64];
        int L = (int)(sl - r);
        if (L <= 0 || L >= 64) return false;
        memcpy(id, r, L);
        id[L] = 0;
        return songById(id) >= 0;
    }
    return true;
}

// ======================= the level =======================
static Obj* curLsi() {
    Obj* gi = gameInfo();
    return gi && G.giLSI >= 0 ? fld<Obj*>(gi, G.giLSI) : nullptr;
}
static int lsiSong(Obj* lsi) {
    if (!lsi || G.lsiId < 0 || !g_n) return -1;
    char id[64];
    if (utf8(fld<Il2CppString*>(lsi, G.lsiId), id, sizeof id) <= 0) return -1;
    if (!(id[0] == 'A' && id[1] == 'F') && !(id[0] == 'R' && id[1] == 'M')) return -1;
    return songById(id);
}
static int lsiSlot(Obj* lsi, int si) {
    char lv[16];
    if (si < 0 || G.lsiLevel < 0 || utf8(fld<Il2CppString*>(lsi, G.lsiLevel), lv, sizeof lv) <= 0) return -1;
    return slotOf(g_songs[si], lv);
}
bool aprilfoolLevelActive() { return G.ok && lsiSong(curLsi()) >= 0; }  // (either pack: own records, no RKS)
// the April Fools songs (their year shows) and a removed song's SP (Winter's: levelmod.cpp then shows "SP  Lv.?")
const char* aprilfoolLevelId() {
    Obj* lsi = G.ok ? curLsi() : nullptr;
    int si = lsiSong(lsi);
    if (si < 0) return nullptr;
    if (g_songs[si].pack == P_AF) return g_songs[si].id;
    int slot = lsiSlot(lsi, si);
    return slot >= 0 && !strcmp(g_songs[si].lv[slot], "SP") ? g_songs[si].id : nullptr;
}
static void levelAssets() {
    Obj* lsi = curLsi();
    int si = lsiSong(lsi);
    if (si < 0) return;
    char k[240];
    int offs[] = {G.lsiChart, G.lsiMusic, G.lsiIll};
    for (int off : offs) {
        if (off < 0) continue;
        Il2CppString* s = fld<Il2CppString*>(lsi, off);
        if (s && utf8(s, k, sizeof k) > 0 && !ensureKey(k, true)) LOG("aprilfool: level asset %s FAILED", k);
    }
    snprintf(k, sizeof k, "%s%s/IllustrationBlur.jpg", kPre, g_songs[si].songsId);
    ensureKey(k, true);
    snprintf(k, sizeof k, "%s%s/IllustrationLowRes.jpg", kPre, g_songs[si].songsId);
    ensureKey(k, true);
    LOG("aprilfool: level of '%s' (%s %s, %s)", g_songs[si].name, g_packs[g_songs[si].pack].title, g_songs[si].year,
        g_songs[si].version);
}

static MoveNextFn orig_LI, orig_SC, orig_LC;
static VoidFn orig_CS_Start, orig_NormalStart, orig_Random;
static bool hk_LI(Obj* self, const MethodInfo* m) {
    if (G.assets && fld<int>(self, G.liState) == 0) {
        char k[240];
        if (ourKey(fld<Il2CppString*>(self, G.liCode), k, sizeof k) && !ensureKey(k, false))
            LOG("aprilfool: image %s -> NONE", k);
    }
    return orig_LI(self, m);
}
static bool hk_SC(Obj* self, const MethodInfo* m) {
    if (G.assets && fld<int>(self, G.scState) == 0) {
        char k[240];
        if (ourKey(fld<Il2CppString*>(self, G.scKey), k, sizeof k)) ensureKey(k, !inScene(G.SS));
    }
    return orig_SC(self, m);
}
static bool hk_LC(Obj* self, const MethodInfo* m) {
    if (G.assets && !courseClean() && fld<int>(self, G.lcState) == 0) {
        static Handle seen;
        if (seen.get() != self) {
            seen.set(self);
            levelAssets();
        }
    }
    return orig_LC(self, m);
}

// ======================= song select =======================
static int currentSong(Obj* ss, int* slot) {
    *slot = -1;
    if (!alive(ss) || !G.ssItems || G.ssNowSong < 0 || G.itemSong < 0) return -1;
    void** items;
    int n = seq(callm<Obj*>(G.ssItems, ss), &items);
    int i = fld<int>(ss, G.ssNowSong);
    if (i < 0 || i >= n || !items[i]) return -1;
    Obj* song = fld<Obj*>((Obj*)items[i], G.itemSong);
    char id[64];
    if (!song || utf8(fld<Il2CppString*>(song, G.siId), id, sizeof id) <= 0) return -1;
    int si = songById(id);
    if (si >= 0) *slot = G.ssNowLevel >= 0 ? fld<int>(ss, G.ssNowLevel) : -1;
    return si;
}
static void hk_NormalStart(Obj* ss, const MethodInfo* m) {
    int slot;
    int si = currentSong(ss, &slot);
    if (si >= 0) {
        const AfSong& s = g_songs[si];
        if (slot < 0 || slot >= kSlots || !s.has[slot]) {
            LOG("aprilfool: start refused: '%s' slot %d is a placeholder", s.name, slot);
            if (s.pack == P_AF)
                saveMessage(T("这个难度没有谱面", "No chart at this level"),
                            T("愚人节谱只有 SP 一个难度（在最后一个难度格子里），换到它再开始吧。",
                              "April Fools charts have one level, SP (the last slot). Pick it and start again."));
            else
                saveMessage(T("这个难度没有谱面", "No chart at this level"),
                            T("这首歌被删除前没有这个难度，换一个难度吧。",
                              "This song had no chart at this level before it was removed. Pick another one."));
            return;
        }
        if (!sandboxReady()) {
            LOG("aprilfool: start refused for '%s': save sandbox unavailable (%s)", s.name, sandboxMissingHooks());
            sandboxRefuseDialog(s.pack == P_AF ? T("愚人节曲包", "April Fools") : T("删除曲目", "Removed songs"));
            return;
        }
        char k[240];  // made now, while the start animation plays: the level finds them ready
        snprintf(k, sizeof k, "%s%s/Chart_%s.json", kPre, s.songsId, s.lv[slot]);
        ensureKey(k, true);
        snprintf(k, sizeof k, "%s%s/music.wav", kPre, g_songs[si].songsId);
        ensureKey(k, true);
    }
    orig_NormalStart(ss, m);
}
static void hk_Random(Obj* ss, const MethodInfo* m) {
    if (nowCodeOurs()) {  // (it may pick a placeholder level)
        saveMessage(T("随机选曲", "Random"), T("这个曲包里不能随机选曲。", "Random is off in this chapter."));
        return;
    }
    orig_Random(ss, m);
}
static void applyRecords(Obj* ss) {
    if (g_cfg.course || !G.ssItems || G.itemRecords < 0 || G.recS < 0) return;
    recLoad();
    void** items;
    int n = seq(callm<Obj*>(G.ssItems, ss), &items), shown = 0;
    for (int i = 0; i < n; i++) {
        Obj* it = (Obj*)items[i];
        Obj* song = it ? fld<Obj*>(it, G.itemSong) : nullptr;
        char id[64];
        if (!song || utf8(fld<Il2CppString*>(song, G.siId), id, sizeof id) <= 0) continue;
        int si = songById(id);
        if (si < 0) continue;
        void** recs;
        int nr = seq(fld<Obj*>(it, G.itemRecords), &recs);
        for (int slot = 0; slot < kSlots && slot < nr; slot++) {
            if (!g_songs[si].has[slot]) continue;
            char rid[64];
            recId(si, slot, rid, sizeof rid);
            AfRec* r = recFind(rid);
            if (!r) continue;
            Obj* o = (Obj*)recs[slot];
            if (!o) {
                o = il2cpp_object_new(G.Record);
                if (G.recCtor) invokeSafe(G.recCtor, o);
                recs[slot] = o;
            }
            fld<int>(o, G.recS) = r->score;
            fld<float>(o, G.recA) = (float)r->acc;
            fld<int>(o, G.recC) = r->fc ? 1 : 0;
            shown++;
        }
    }
    if (G.ssSetText) invokeSafe(G.ssSetText, ss);
    if (G.setRating && G.itemUp >= 0 && G.itemDown >= 0 && G.ssNowLevel >= 0) {  // the list's rank letters
        int level = fld<int>(ss, G.ssNowLevel);
        for (int i = 0; i < n; i++) {
            Obj* it = (Obj*)items[i];
            if (!it) continue;
            void** recs;
            int nr = seq(fld<Obj*>(it, G.itemRecords), &recs);
            int l = level < nr ? level : nr - 1;
            Obj* rec = l >= 0 ? (Obj*)recs[l] : nullptr;
            int score = rec ? fld<int>(rec, G.recS) : 0;
            bool fc = rec && fld<int>(rec, G.recC) != 0;
            Obj* sides[2] = {fld<Obj*>(it, G.itemUp), fld<Obj*>(it, G.itemDown)};
            for (Obj* li : sides)
                if (alive(li)) {
                    void* a[] = {&score, &fc};
                    invokeSafe(G.setRating, li, a);
                }
        }
    }
    LOG("aprilfool: song select: %d record(s) shown", shown);
}
// SongSelector.Start (practice.cpp's hook): before the original, our lists in place and the SP slot chosen; after it,
// our records into the list
void aprilfoolSongSelectBefore(Obj*) {
    int pk = G.ok ? nowPack() : -1;
    if (pk < 0) return;
    inject();
    if (pk == P_AF && G.saveInt) {  // (removed songs: the level the player had)
        int lv = kSlotSp;
        void* a[] = {str("NowLevel"), &lv};
        invokeSafe(G.saveInt, nullptr, a);
    }
}
static Handle g_ss, g_q, g_dash;
void aprilfoolSongSelect(Obj* ss) {
    g_ss.clear();
    if (!G.ok || !nowCodeOurs()) return;
    g_ss.set(ss);
    applyRecords(ss);
}
// song select shows "?" for SP (the game has 1 for it) and "-" for the placeholder slots (999): the level tabs, the
// chosen level's big number, the song's box and every list item of ours (as custom.cpp does for its songs)
static Il2CppString* mark(int si, int slot) {  // null = the game's own number stays
    if (!g_q.get()) g_q.set(str("?"));
    if (!g_dash.get()) g_dash.set(str("-"));
    if (si < 0 || slot < 0 || slot >= kSlots) return nullptr;
    const AfSong& s = g_songs[si];
    if (!s.has[slot]) return (Il2CppString*)g_dash.get();
    return s.pack == P_AF || !strcmp(s.lv[slot], "SP") ? (Il2CppString*)g_q.get() : nullptr;  // (SP: no constant)
}
static void setMark(Obj* t, Il2CppString* m) {
    if (m && alive(t) && textStr(t) != m) setTextStr(t, m);
}
static void songSelectFrame() {
    Obj* ss = (Obj*)g_ss.get();
    if (!ss) return;
    if (!alive(ss)) {
        g_ss.clear();
        return;
    }
    int lvNow = G.ssNowLevel >= 0 ? fld<int>(ss, G.ssNowLevel) : -1;
    if (G.itemUp >= 0 && G.itemDown >= 0 && G.sliDiff >= 0 && G.itemSong >= 0) {  // the list (all ours here)
        void** items;
        int n = seq(callm<Obj*>(G.ssItems, ss), &items);
        for (int i = 0; i < n; i++) {
            Obj* song = items[i] ? fld<Obj*>((Obj*)items[i], G.itemSong) : nullptr;
            char id[64];
            int si;
            if (!song || utf8(fld<Il2CppString*>(song, G.siId), id, sizeof id) <= 0 || (si = songById(id)) < 0) continue;
            const int sides[2] = {G.itemUp, G.itemDown};
            for (int sd : sides) {
                Obj* li = fld<Obj*>((Obj*)items[i], sd);
                setMark(alive(li) ? fld<Obj*>(li, G.sliDiff) : nullptr, mark(si, lvNow));
            }
        }
    }
    int slot;
    int cur = currentSong(ss, &slot);
    if (cur < 0) return;
    Obj* lb = G.ssLevelBar >= 0 ? fld<Obj*>(ss, G.ssLevelBar) : nullptr;
    if (alive(lb) && G.lbInfos >= 0 && G.lvDiff >= 0) {  // the level tabs
        void** infos;
        int n = seq(fld<Obj*>(lb, G.lbInfos), &infos);
        for (int l = 0; l < n && l < kSlots; l++)
            setMark(infos[l] ? fld<Obj*>((Obj*)infos[l], G.lvDiff) : nullptr, mark(cur, l));
    }
    Obj* sl = G.ssSlider >= 0 ? fld<Obj*>(ss, G.ssSlider) : nullptr;  // the chosen level's big number
    if (alive(sl) && G.slDiff >= 0) setMark(fld<Obj*>(sl, G.slDiff), mark(cur, slot));
    if (G.ssLevelText >= 0) setMark(fld<Obj*>(ss, G.ssLevelText), mark(cur, slot));  // the song's box
}

// ======================= the chapter select cards =======================
struct Card {
    Handle ci, title, sub, banner;
};
static Card g_cards[kPacks];
static Handle g_cs;
static const char* kPrefer[] = {"Single", "MainStory1", "MainStory2", "MainStory3", "MainStory4", "MainStory5",
                                "MainStory6", "MainStory7"};
// a copy of an official card for each of our chapters. They go to the right end the player can reach (user, 1.5.73:
// April Fools rightmost; 删除曲目 just before it). FACT (asm ChapterSelector.Start 0x1d56264..0x1d562d8): the panel
// is sized for childCount cards, minus one while SaveManagement "GameCompleted" is "" and "chapter8Passed" is false:
// then the last child is out of reach and ours go just before it.
static void prepareCards(Obj* cs) {
    for (Card& c : g_cards) c.ci.clear();
    if (!G.CI || G.cardCode < 0 || G.csPanel < 0 || !inject()) return;
    Obj* panel = fld<Obj*>(cs, G.csPanel);
    if (!alive(panel)) return;
    int n = childCount(panel), rank = 1000, last = -1;
    Obj* tmpl = nullptr;
    char tcode[64] = "";
    for (int i = 0; i < n; i++) {
        Obj* t = childAt(panel, i);
        Obj* ci = t ? getComponent(gameObject(t), G.CI) : nullptr;
        if (!ci) continue;
        char code[64] = "";
        Il2CppString* s = fld<Il2CppString*>(ci, G.cardCode);
        if (s) utf8(s, code, sizeof code);
        if (packOfCode(code) >= 0) return;  // (already made: Start runs once per scene)
        last = i;
        int r = 500;
        for (int k = 0; k < 8; k++)
            if (!strcmp(code, kPrefer[k])) r = k;
        if (r < rank) rank = r, tmpl = t, snprintf(tcode, sizeof tcode, "%s", code);
    }
    if (!tmpl) {
        LOG("aprilfool: no chapter card to copy: the chapters are reached only through 所有歌曲");
        return;
    }
    int at = last + 1;
    bool short1 = false;
    if (G.loadString && G.loadBool) {
        Il2CppString* gc = callm<Il2CppString*>(G.loadString, (Obj*)str("GameCompleted"), (Obj*)str(""));
        bool passed = callm<bool>(G.loadBool, (Obj*)str("chapter8Passed"), false);
        char gcs[8];
        short1 = (!gc || utf8(gc, gcs, sizeof gcs) <= 0) && !passed;
        if (short1) at = childCount(panel) - 1;
    }
    for (int pk = 0; pk < kPacks; pk++) {  // each at the same index: the later pack ends up left of the earlier
        if (g_packs[pk].n <= 0) continue;
        const char* code = g_packs[pk].code;
        Obj* clone = instantiate(gameObject(tmpl), panel);
        Obj* tgo = gameObject(tmpl);
        Obj* cgo = clone && il2cpp_object_get_class(clone) == il2cpp_object_get_class(tgo) ? clone : gameObject(clone);
        if (!alive(cgo)) continue;
        setActive(cgo, true);
        Obj* ci = getComponent(cgo, G.CI);
        if (!ci) continue;
        setSiblingIndex(goTransform(cgo), at);
        setStr(ci, G.cardCode, code);
        char k[160];
        snprintf(k, sizeof k, "%s#ChapterCover/%s.jpg", kPre, code);
        setStr(ci, G.cardCover, k);
        snprintf(k, sizeof k, "%s#ChapterCover/%sBlur.jpg", kPre, code);
        setStr(ci, G.cardBlur, k);
        Obj* ch = chapterObj(gameInfo(), code);
        if (ch && G.cardSongInfo >= 0) fld<Obj*>(ci, G.cardSongInfo) = fld<Obj*>(ch, G.chInfo);
        if (ch && G.cardUnlock >= 0 && G.chUnlock >= 0) fld<Obj*>(ci, G.cardUnlock) = fld<Obj*>(ch, G.chUnlock);
        g_cards[pk].ci.set(ci);
        LOG("aprilfool: %s card made from %s's, at %d of %d (panel one short: %d)", g_packs[pk].title, tcode, at,
            childCount(panel), short1);
    }
}
static void cardText(Obj* ci, int off, Handle& h, const char* s) {
    Obj* t = off >= 0 ? fld<Obj*>(ci, off) : nullptr;
    if (!alive(t)) return;
    if (!h.get()) h.set(str(s));
    if (textStr(t) != (Il2CppString*)h.get()) setTextStr(t, (Il2CppString*)h.get());
}
static void coverFix(Obj* ci, int off, const char* key) {  // our sprite on the card's loader (every frame)
    Obj* l = off >= 0 ? fld<Obj*>(ci, off) : nullptr;
    if (!alive(l) || !G.ailInit || G.ailImage < 0 || !G.imgSetSprite || !G.imgGetSprite) return;
    callm<bool>(G.ailInit, l);
    Obj* img = fld<Obj*>(l, G.ailImage);
    if (!alive(img)) return;
    int i = assetFind(key);
    if (i < 0 && ensureKey(key, false)) i = assetFind(key);
    if (i < 0) return;
    Obj* spr = (Obj*)g_as[i].obj.get();
    if (alive(spr) && callm<Obj*>(G.imgGetSprite, img) != spr) callm<void>(G.imgSetSprite, img, spr);
}
static void cardFrame() {
    for (int pk = 0; pk < kPacks; pk++) {
        Card& c = g_cards[pk];
        Obj* ci = (Obj*)c.ci.get();
        if (!ci) continue;
        if (!alive(ci)) {
            c.ci.clear();
            continue;
        }
        const Pack& P = g_packs[pk];
        char sub[96], all[16];
        packSub(pk, sub, sizeof sub);
        cardText(ci, G.cardTitle, c.title, P.title);
        if (G.cardBanner >= 0) cardText(ci, G.cardBanner, c.banner, P.title);  // the folded card's vertical name
        cardText(ci, G.cardSub, c.sub, sub);
        Obj* t = G.cardAll >= 0 ? fld<Obj*>(ci, G.cardAll) : nullptr;
        snprintf(all, sizeof all, "%d", P.n);
        if (alive(t)) setText(t, all);
        char k1[160], k2[160];
        snprintf(k1, sizeof k1, "%s#ChapterCover/%s.jpg", kPre, P.code);
        snprintf(k2, sizeof k2, "%s#ChapterCover/%sBlur.jpg", kPre, P.code);
        coverFix(ci, G.cardCoverL, k1);
        coverFix(ci, G.cardBlurL, k2);
    }
}
static void hk_CS_Start(Obj* self, const MethodInfo* m) {
    if (G.ok && !courseClean()) prepareCards(self);
    orig_CS_Start(self, m);
    g_cs.set(self);
}

// ======================= result: our record =======================
static Handle g_resLoc;
static bool g_resPending = false;
static float g_resT0 = 0;
static Obj* objFieldOf(Obj* o, const char* name) {
    FieldInfo* f = o ? il2cpp_class_get_field_from_name(il2cpp_object_get_class(o), name) : nullptr;
    return f ? fld<Obj*>(o, (int)il2cpp_field_get_offset(f)) : nullptr;
}
void aprilfoolResultStart(Obj* loc) {
    g_resPending = false;
    if (!aprilfoolLevelActive() || autoplayLevelActive() || g_cfg.practice || replayLevelActive()) return;
    g_resLoc.set(loc);
    g_resPending = true;
    g_resT0 = timeSinceLevelLoad();
}
static void resultTick() {
    if (!g_resPending) return;
    Obj* loc = (Obj*)g_resLoc.get();
    if (!alive(loc)) {
        g_resPending = false;
        return;
    }
    float t = timeSinceLevelLoad() - g_resT0;
    Obj* lsi = objFieldOf(loc, "_levelStartInfo");
    Obj* lri = objFieldOf(loc, "levelResultInfo");
    if ((!lsi || !lri) && t < 1.5f) return;
    g_resPending = false;
    g_resLoc.clear();
    Obj* gi = gameInfo();
    if (!lsi) lsi = curLsi();
    if (!lri && gi && G.giLRI >= 0) lri = fld<Obj*>(gi, G.giLRI);
    int si = lsiSong(lsi);
    int slot = lsiSlot(lsi, si);
    if (si < 0 || slot < 0 || !lri) return;
    AfRec r;
    memset(&r, 0, sizeof r);
    recId(si, slot, r.id, sizeof r.id);
    r.score = G.lriScore ? callm<int>(G.lriScore, lri) : 0;
    r.acc = G.lriPercent ? (double)callm<float>(G.lriPercent, lri) : 0.0;
    r.fc = G.lriFC ? callm<bool>(G.lriFC, lri) : false;
    r.perfect = G.lriPerfect >= 0 ? fld<int>(lri, G.lriPerfect) : 0;
    r.good = G.lriGood >= 0 ? fld<int>(lri, G.lriGood) : 0;
    r.bad = G.lriBad >= 0 ? fld<int>(lri, G.lriBad) : 0;
    r.miss = G.lriMiss >= 0 ? fld<int>(lri, G.lriMiss) : 0;
    r.combo = G.lriCombo >= 0 ? fld<int>(lri, G.lriCombo) : 0;
    r.time = (long long)time(nullptr);
    if (r.perfect + r.good + r.bad + r.miss <= 0) {
        LOG("aprilfool: result has no judgements, not kept");
        return;
    }
    if (!recLoad()) {
        LOG("aprilfool: local records unreadable, refusing to overwrite with result");
        return;
    }
    bool b = recMerge(r, true);
    bool ok = recSave();
    LOG("aprilfool: result '%s' %s: %07d %.4f%% P%d G%d B%d M%d, %s%s", g_songs[si].name, g_songs[si].lv[slot], r.score, r.acc, r.perfect,
        r.good, r.bad, r.miss, b ? "new best" : "best unchanged", ok ? "" : " (NOT saved)");
}

// ======================= for the year modules (af20xx.cpp) =======================
bool aprilfoolPackFile(const char* name, uint8_t** out, uint32_t* n) {
    return loadPack() && packFile(P_AF, name, out, n);
}
Obj* aprilfoolTexture(const char* file, int* w, int* h) {
    int ww = 0, hh = 0;
    Obj* t = loadPack() ? texFromJpg(P_AF, file, &ww, &hh) : nullptr;
    if (w) *w = ww;
    if (h) *h = hh;
    return t;
}
Obj* aprilfoolSprite(const char* file, float ppu, float pivotX, float pivotY) {
    int w, h;
    Obj* tex = aprilfoolTexture(file, &w, &h);
    if (!tex || !G.spriteCreate) return nullptr;
    if (ppu < 0.01f) ppu = 100;
    Obj* s = callm<Obj*>(G.spriteCreate, tex, Rect{0, 0, (float)w, (float)h}, Vec2{pivotX, pivotY}, ppu, 0u, 0,
                         Vec4{0, 0, 0, 0});
    return keep(s);
}
Obj* aprilfoolClip(const char* file, const char* name) { return loadPack() ? clipFromOgg(P_AF, file, name) : nullptr; }
bool aprilfoolPlayedBefore(const char* afId) {
    recLoad();
    return afId && recFind(afId) != nullptr;
}
bool aprilfoolBestRecord(const char* songsId, const char* level, int* score, float* acc) {
    if (!G.ok || !songsId || !level || !g_n) return false;
    if (!(songsId[0] == 'A' && songsId[1] == 'F') && !(songsId[0] == 'R' && songsId[1] == 'M')) return false;
    int si = songById(songsId);
    if (si < 0) return false;
    if (score) *score = 0;
    if (acc) *acc = 0;
    int slot = slotOf(g_songs[si], level);
    if (slot < 0) return true;
    recLoad();
    char key[48];
    recId(si, slot, key, sizeof key);
    if (AfRec* r = recFind(key)) {
        if (score) *score = r->score;
        if (acc) *acc = r->acc;
    }
    return true;
}

// ---- the switch at the top of our song select: the shows outside the chart (result screens) and 2024's notes /
// HUD skin on / off (user: too much of a change to force). The other in-chart shows always run.
static const char* kExtrasPref = "PhiMeMod.afExtras";
bool aprilfoolExtras() { return prefGetInt(kExtrasPref, 1) != 0; }
static Handle g_swRoot, g_swPill, g_swText;
static void swPaint(bool snap) {
    Obj* pill = (Obj*)g_swPill.get();
    Obj* t = (Obj*)g_swText.get();
    if (!alive(pill) || !alive(t)) return;
    bool on = aprilfoolExtras();
    uiTint(pill, on ? rgb(0xD97757, 0.95f) : rgb(0xE8E6DC, 0.95f), snap);
    setText(t, on ? T("愚人节额外演出：开", "April Fools extras: on") : T("愚人节额外演出：关", "April Fools extras: off"));
    setColor(t, on ? rgb(0xFFFFFF) : rgb(0x3D3D3A));
}
static void swClick(void*) {
    prefSetInt(kExtrasPref, aprilfoolExtras() ? 0 : 1);
    swPaint(false);
    LOG("aprilfool: shows outside the chart %s", aprilfoolExtras() ? "on" : "off");
}
static void switchFrame() {
    bool want = g_ss.get() && alive((Obj*)g_ss.get()) && nowPack() == P_AF;
    Obj* root = (Obj*)g_swRoot.get();
    if (!want) {
        if (root) {
            if (alive(root)) uiFadeAway(root);
            g_swRoot.clear();
            g_swPill.clear();
            g_swText.clear();
        }
        return;
    }
    if (root && alive(root)) return;
    root = overlayCanvas("PhiMeAprilFoolSwitch", 30300);
    if (!root) return;
    const float w = 360, h = 56;
    // bottom-left corner (user, 1.5.73; it was centred at the top)
    Obj* pill = image(root, "pill", SPR_ROUND, rgb(0xE8E6DC, 0.95f), Vec2{0, 0}, Vec2{24 + w / 2, 24 + h / 2},
                      Vec2{w, h}, h / 2, true);
    Obj* t = text(rt(pill), "", 22, rgb(0x3D3D3A), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
                  Vec2{w - 24, h});
    g_swRoot.set(root);
    g_swPill.set(pill);
    g_swText.set(t);
    onClick(gameObject(pill), pill, swClick, nullptr);
    swPaint(true);
}

static void frame(void*) {
    cardFrame();
    songSelectFrame();
    switchFrame();
    resultTick();
}

// ======================= install =======================
bool aprilfoolInstall() {
    G.GI = findClass("", "GameInformation");
    G.SB = findClass("", "SongBase");
    G.SI = findClass("", "SongsItem");
    G.Ch = findClass("", "Chapter");
    G.CSInfo = findClass("", "ChapterSongInfo");
    G.CSItem = findClass("", "ChapterSongItem");
    G.CUnlock = findClass("", "ChapterSelectorUnlockInfo");
    G.ChartUnlock = findClass("", "ChartUnlock");
    G.LM = findClass("", "LevelMods");
    G.JLI = findClass("", "JudgeLineImage");
    G.Str = findClass("System", "String");
    G.Single = findClass("System", "Single");
    G.Byte = findClass("System", "Byte");
    G.CS = findClass("", "ChapterSelector");
    G.SS = findClass("", "SongSelector");
    G.Item = findClass("", "SongSelectorItem");
    G.Record = findClass("", "LevelRecord");
    G.TextAsset = findClass("UnityEngine", "TextAsset");
    G.Texture2D = findClass("UnityEngine", "Texture2D");
    G.Sprite = findClass("UnityEngine", "Sprite");
    G.AudioClip = findClass("UnityEngine", "AudioClip");
    G.LRI = findClass("", "LevelResultInfo");
    G.SLI = findClass("", "SongListItem");
    G.SM = findClass("", "SaveManagement");
    G.CI = findClass("", "ChapterInfo");
    G.LC = findClass("", "LevelControl");
    Il2CppClass* LSI = findClass("", "LevelStartInfo");
    Il2CppClass* AS = findClass("", "AssetStore");
    Il2CppClass* AAS = findClass("", "AddressableAudioSource");
    Il2CppClass* AIL = findClass("", "AddressableImageLoader");
    Il2CppClass* IC = findClass("UnityEngine", "ImageConversion");
    Il2CppClass* UObj = findClass("UnityEngine", "Object");
    Il2CppClass* Tex = findClass("UnityEngine", "Texture");
    Il2CppClass* Img = findClass("UnityEngine.UI", "Image");
    if (!G.GI || !G.SB || !G.SI || !G.Ch || !G.CSInfo || !G.CSItem || !G.Str || !G.Single || !G.CS || !G.SS || !LSI) {
        LOG("aprilfool: game classes missing");
        return false;
    }
    G.fMain = il2cpp_class_get_field_from_name(G.GI, "_main");
    G.fNowCode = il2cpp_class_get_field_from_name(G.GI, "nowChapterCode");
    G.giChapters = fieldOffset(G.GI, "chapters");
    G.giSong = fieldOffset(G.GI, "song");
    G.giLSI = fieldOffset(G.GI, "levelStartInfo");
    G.giLRI = fieldOffset(G.GI, "levelResultInfo");
    G.sbOther = fieldOffset(G.SB, "otherSongs");
    G.sbAll = fieldOffset(G.SB, "allSongs");
    G.sbB = fieldOffset(G.SB, "cachedBypassLimited");
    G.sbBO = fieldOffset(G.SB, "cachedBypassLimitedAndOthers");
    G.sbDirty = fieldOffset(G.SB, "isDirty");
    G.siId = fieldOffset(G.SI, "songsId");
    G.siKey = fieldOffset(G.SI, "songsKey");
    G.siName = fieldOffset(G.SI, "songsName");
    G.siTitle = fieldOffset(G.SI, "songsTitle");
    G.siDiff = fieldOffset(G.SI, "difficulty");
    G.siIll = fieldOffset(G.SI, "illustrator");
    G.siCharter = fieldOffset(G.SI, "charter");
    G.siComposer = fieldOffset(G.SI, "composer");
    G.siLevels = fieldOffset(G.SI, "levels");
    G.siPrev = fieldOffset(G.SI, "previewTime");
    G.siPrevEnd = fieldOffset(G.SI, "previewEndTime");
    G.siUnlock = fieldOffset(G.SI, "unlockInfo");
    G.siJLI = fieldOffset(G.SI, "judgeLineImages");
    G.siLM = fieldOffset(G.SI, "levelMods");
    G.chCode = fieldOffset(G.Ch, "chapterCode");
    G.chInfo = fieldOffset(G.Ch, "songInfo");
    G.chUnlock = fieldOffset(G.Ch, "unlockInfo");
    G.ciTitle = fieldOffset(G.CSInfo, "title");
    G.ciSub = fieldOffset(G.CSInfo, "subTitle");
    G.ciBanner = fieldOffset(G.CSInfo, "banner");
    G.ciSongs = fieldOffset(G.CSInfo, "songs");
    G.ciBypass = fieldOffset(G.CSInfo, "<songsBypassLimited>k__BackingField");
    G.itId = fieldOffset(G.CSItem, "songsId");
    G.itUT = fieldOffset(G.CSItem, "unlockType");
    G.itUI = fieldOffset(G.CSItem, "unlockInfo");
    G.itST = fieldOffset(G.CSItem, "secretType");
    G.itSI = fieldOffset(G.CSItem, "secretInfo");
    G.crType = G.ChartUnlock ? fieldOffset(G.ChartUnlock, "unlockType") : -1;
    G.crInfo = G.ChartUnlock ? fieldOffset(G.ChartUnlock, "unlockInfo") : -1;
    G.lmList = G.LM ? fieldOffset(G.LM, "levelMods") : -1;
    G.LSongs = fieldClass(G.SB, "otherSongs");
    G.LCSI = fieldClass(G.CSInfo, "songs");
    G.LStr = fieldClass(G.CSItem, "unlockInfo");
    G.LLJLI = fieldClass(G.SI, "judgeLineImages");
    G.LJLI = fieldClass(LSI, "judgeLineImages");
    G.LLM = fieldClass(G.SI, "levelMods");
    G.lsiId = fieldOffset(LSI, "songsId");
    G.lsiLevel = fieldOffset(LSI, "songsLevel");
    G.lsiChart = fieldOffset(LSI, "chartAddressableKey");
    G.lsiMusic = fieldOffset(LSI, "musicAddressableKey");
    G.lsiIll = fieldOffset(LSI, "illustrationKey");
    G.csPanel = fieldOffset(G.CS, "chapterPanel");
    G.ssNowSong = fieldOffset(G.SS, "nowSong");
    G.ssNowLevel = fieldOffset(G.SS, "nowLevel");
    G.ssItems = findMethod(G.SS, "get_SongItems", 0);
    G.ssSetText = findMethod(G.SS, "SetText", 0);
    G.itemSong = G.Item ? fieldOffset(G.Item, "songInfo") : -1;
    G.itemRecords = G.Item ? fieldOffset(G.Item, "records") : -1;
    G.itemUp = G.Item ? fieldOffset(G.Item, "selectorItemUpside") : -1;
    G.itemDown = G.Item ? fieldOffset(G.Item, "selectorItemDownside") : -1;
    G.recS = G.Record ? fieldOffset(G.Record, "s") : -1;
    G.recA = G.Record ? fieldOffset(G.Record, "a") : -1;
    G.recC = G.Record ? fieldOffset(G.Record, "c") : -1;
    G.recCtor = G.Record ? findMethod(G.Record, ".ctor", 0) : nullptr;
    G.setRating = G.SLI ? findMethod(G.SLI, "SetRatingWithScore", 2) : nullptr;
    G.saveInt = G.SM ? findMethod(G.SM, "SaveInt", 2) : nullptr;
    G.loadString = G.SM ? findMethod(G.SM, "LoadString", 2) : nullptr;
    G.loadBool = G.SM ? findMethod(G.SM, "LoadBool", 2) : nullptr;
    if (G.LRI) {
        G.lriScore = findMethod(G.LRI, "get_IntScore", 0);
        G.lriPercent = findMethod(G.LRI, "get_Percent", 0);
        G.lriFC = findMethod(G.LRI, "get_FullCombo", 0);
        G.lriPerfect = fieldOffset(G.LRI, "perfect");
        G.lriGood = fieldOffset(G.LRI, "good");
        G.lriBad = fieldOffset(G.LRI, "bad");
        G.lriMiss = fieldOffset(G.LRI, "miss");
        G.lriCombo = fieldOffset(G.LRI, "maxCombo");
    }
    G.textCtor = G.TextAsset ? findMethod(G.TextAsset, ".ctor", 1, IL2CPP_TYPE_STRING) : nullptr;
    G.texCtor = G.Texture2D ? findMethod(G.Texture2D, ".ctor", 2, IL2CPP_TYPE_I4) : nullptr;
    G.texW = Tex ? findMethod(Tex, "get_width", 0) : nullptr;
    G.texH = Tex ? findMethod(Tex, "get_height", 0) : nullptr;
    G.loadImage = IC ? findMethod(IC, "LoadImage", 3) : nullptr;
    G.spriteCreate = G.Sprite ? findMethod(G.Sprite, "Create", 7) : nullptr;
    G.hideFlags = UObj ? findMethod(UObj, "set_hideFlags", 1) : nullptr;
    G.clipCreate = G.AudioClip ? findMethod(G.AudioClip, "Create", 5) : nullptr;
    G.clipSetData = G.AudioClip ? findMethod(G.AudioClip, "SetData", 2, IL2CPP_TYPE_SZARRAY) : nullptr;
    G.fContents = AS ? il2cpp_class_get_field_from_name(AS, "contents") : nullptr;
    G.Dict = AS ? fieldClass(AS, "contents") : nullptr;
    G.RefClip = fieldClass(AAS, "assetRef");
    G.RefSprite = fieldClass(AIL, "_assetRef");
    Il2CppClass* LCS = G.LC ? findNestedPrefix(G.LC, "<Start>d__") : nullptr;
    G.RefText = fieldClass(LCS, "<chartAssetRef>5__4");
    G.dictSet = G.Dict ? findMethod(G.Dict, "set_Item", 2) : nullptr;
    G.dictRemove = G.Dict ? findMethod(G.Dict, "Remove", 1) : nullptr;
    if (G.RefSprite) {
        il2cpp_object_new(G.RefSprite);  // (initialises the class: its field offsets)
        G.rKey = fieldOffset(G.RefSprite, "key");
        G.rCount = fieldOffset(G.RefSprite, "refCount");
        G.rObj = fieldOffset(G.RefSprite, "obj");
        G.rDone = fieldOffset(G.RefSprite, "<IsDone>k__BackingField");
        G.rFailed = fieldOffset(G.RefSprite, "<IsFailed>k__BackingField");
    }
    bool sameLayout = true;
    Il2CppClass* refs[] = {G.RefText, G.RefClip};
    for (Il2CppClass* k : refs) {
        if (!k) continue;
        il2cpp_object_new(k);
        sameLayout &= fieldOffset(k, "key") == G.rKey && fieldOffset(k, "obj") == G.rObj &&
                      fieldOffset(k, "<IsFailed>k__BackingField") == G.rFailed;
    }
    G.assets = G.fContents && G.Dict && G.RefText && G.RefClip && G.RefSprite && G.dictSet && G.dictRemove &&
               G.rKey >= 0 && G.rCount >= 0 && G.rObj >= 0 && G.rDone >= 0 && G.rFailed >= 0 && sameLayout &&
               G.textCtor && G.texCtor && G.texW && G.texH && G.loadImage && G.spriteCreate && G.clipCreate &&
               G.clipSetData && G.Byte;
    if (G.CI) {
        G.cardCode = fieldOffset(G.CI, "chapterCode");
        G.cardSongInfo = fieldOffset(G.CI, "songInfo");
        G.cardUnlock = fieldOffset(G.CI, "unlockInfo");
        G.cardCover = fieldOffset(G.CI, "coverAssetCode");
        G.cardBlur = fieldOffset(G.CI, "coverBlurAssetCode");
        G.cardTitle = fieldOffset(G.CI, "title");
    G.cardBanner = fieldOffset(G.CI, "banner");
        G.cardSub = fieldOffset(G.CI, "subTitle");
        G.cardAll = fieldOffset(G.CI, "allSongNum");
        G.cardCoverL = fieldOffset(G.CI, "cover");
        G.cardBlurL = fieldOffset(G.CI, "coverBlur");
    } else
        G.cardCode = -1;
    {  // song select's level texts (custom.cpp / show.inc read the same fields)
        Il2CppClass* LBC = findClass("", "LevelBarController");
        Il2CppClass* LInfo = findClass("", "LevelInfo");
        Il2CppClass* LSC = findClass("", "LevelSliderController");
        G.sliDiff = G.SLI ? fieldOffset(G.SLI, "difficulty") : -1;
        G.ssLevelBar = fieldOffset(G.SS, "levelBarController");
        G.lbInfos = LBC ? fieldOffset(LBC, "levelInfos") : -1;
        G.lvDiff = LInfo ? fieldOffset(LInfo, "difficulty") : -1;
        G.ssSlider = fieldOffset(G.SS, "levelSliderController");
        G.slDiff = LSC ? fieldOffset(LSC, "difficultyText") : -1;
        G.ssLevelText = fieldOffset(G.SS, "difficulty");
    }
    G.ailImage = AIL ? fieldOffset(AIL, "_image") : -1;
    G.ailInit = AIL ? findMethod(AIL, "CheckInitialized", 0) : nullptr;
    G.imgSetSprite = Img ? findMethod(Img, "set_sprite", 1) : nullptr;
    G.imgGetSprite = Img ? findMethod(Img, "get_sprite", 0) : nullptr;
    // hooks (custom.cpp in private builds hooks the same coroutines: both pass on what is not theirs)
    Il2CppClass* LI = AIL ? findNestedPrefix(AIL, "<LoadImage>d__") : nullptr;
    Il2CppClass* SC = AAS ? findNestedPrefix(AAS, "<SetClip>d__") : nullptr;
    G.liState = LI ? fieldOffset(LI, "<>1__state") : -1;
    G.liCode = LI ? fieldOffset(LI, "thisCode") : -1;
    G.scState = SC ? fieldOffset(SC, "<>1__state") : -1;
    G.scKey = SC ? fieldOffset(SC, "key") : -1;
    G.lcState = LCS ? fieldOffset(LCS, "<>1__state") : -1;
    int need[] = {G.giChapters, G.giSong, G.giLSI, G.sbOther, G.siId, G.siName, G.siDiff, G.siCharter, G.siLevels,
                  G.chCode, G.chInfo, G.ciSongs, G.itId, G.lsiId, G.ssNowSong, G.liState, G.liCode, G.scState,
                  G.scKey, G.lcState};
    bool fields = true;
    for (int o : need) fields &= o >= 0;
    if (!fields || !G.fMain || !G.fNowCode || !G.LSongs || !G.LCSI || !G.LStr || !G.LLJLI || !G.LJLI || !G.LLM ||
        !G.ssItems || !G.assets) {
        LOG("aprilfool: NOT available (fields %d, lists %p %p %p, assets %d)", fields, (void*)G.LSongs, (void*)G.LCSI,
            (void*)G.LStr, G.assets);
        return false;
    }
    hookMethod(findMethod(LI, "MoveNext", 0), (void*)hk_LI, &orig_LI);
    hookMethod(findMethod(SC, "MoveNext", 0), (void*)hk_SC, &orig_SC);
    hookMethod(findMethod(LCS, "MoveNext", 0), (void*)hk_LC, &orig_LC);
    hookMethod(findMethod(G.CS, "Start", 0), (void*)hk_CS_Start, &orig_CS_Start);
    hookMethod(findMethod(G.SS, "NormalStart", 0), (void*)hk_NormalStart, &orig_NormalStart);
    hookMethod(findMethod(G.SS, "RandomSong", 0), (void*)hk_Random, &orig_Random);
    G.ok = orig_LI && orig_SC && orig_LC && orig_CS_Start && orig_NormalStart && orig_Random;
    if (G.ok) onEveryFrame(frame);
    LOG("aprilfool: %s (card %s)", G.ok ? "ready" : "hooks MISSING", G.CI && G.cardCode >= 0 ? "on" : "OFF");
    if (G.ok) {  // each year's shows (af20xx.cpp; a missing module = its weak stub)
        bool y21 = af2021Install(), y23 = af2023Install(), y24 = af2024Install(), y25 = af2025Install(),
             y26 = af2026Install();
        LOG("aprilfool: year shows 2021=%d 2023=%d 2024=%d 2025=%d 2026=%d", y21, y23, y24, y25, y26);
    }
    return G.ok;
}
// the year modules' installs; a module that is not in the build leaves its stub here
__attribute__((weak)) bool af2021Install() { return false; }
__attribute__((weak)) bool af2023Install() { return false; }
__attribute__((weak)) bool af2024Install() { return false; }
__attribute__((weak)) bool af2025Install() { return false; }
__attribute__((weak)) bool af2026Install() { return false; }
