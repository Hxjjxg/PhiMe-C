// 游戏语言与字体 (通用 → 语言与字体): the game's own UI in the mod's language, and optionally in the UI serif.
//
// FACT (asm, 4.0.1.2): the game is fully localised (简 / 繁 / English / 日本語 / 한국어) and picks by
// Application.systemLanguage: MultiLanguageTextString.get_LocaleText switches on it every call (6 / 40 Chinese,
// 41 traditional, 22 Japanese, 23 Korean, else English), MultiLanguageManager.currentLanguage = PlayerPrefs
// "Language" (default systemLanguage) drives the MultiLanguageText components (SetLanguage saves it + updates them).
// So the language switch = the systemLanguage icall answers 40 / 10, and MultiLanguageManager is set to match.
// Texts baked into scenes with only Chinese (TapTap login / anti-addiction panels, some setting labels that the
// code overwrites anyway) are translated here from a table while the game AND the mod are in English: Text.OnEnable
// (scene texts) and Text.set_text (code) see every string; a CJK one with no entry is logged once.
//
// The serif: Unity draws only fonts it imported (a Font made from a file at runtime draws nothing on the iPad), so
// the font comes in an AssetBundle (build_gamefont.ps1): the UI serif with PhiMeCJK-Regular as its fallback. Every
// game Text gets it at OnEnable (and every live one when switched on); the old font is remembered per Text so
// switching off puts it back. Icon / retro fonts (TapTap icons, Perfect DOS VGA) are left alone.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

namespace unity { const char* serifFontName(); }

namespace {

bool has(const char* s, const char* sub) {  // (no strstr in the freestanding build)
    size_t k = strlen(sub);
    for (; *s; s++)
        if (!memcmp(s, sub, k)) return true;
    return false;
}

enum { SL_ENGLISH = 10, SL_CHS = 40 };
typedef int (*LangFn)();
typedef bool (*BoolFn)();
typedef void (*VoidFn)(Obj*, const MethodInfo*);
typedef void (*SetTextFn)(Obj*, Il2CppString*, const MethodInfo*);

LangFn orig_lang = nullptr;
BoolFn g_isMain = nullptr;
VoidFn orig_textEnable = nullptr, orig_mltEnable = nullptr;
SetTextFn orig_setText = nullptr;
const MethodInfo* g_setTextM = nullptr;

int g_forced = -1;     // what Application.systemLanguage answers now (-1 = the device's)
bool g_tr = false;     // translate the leftovers (game and mod in English)
bool g_inLoad = false;
bool g_sync = false;   // MultiLanguageManager to be set on the next frame
bool g_serif = false;  // the serif is in use

struct {
    Il2CppClass *Text, *MLM, *Bundle, *Font, *Byte;
    const MethodInfo *setLang, *getLang, *setFont, *findAll, *load, *loadAsset, *asset, *hideFlags, *activeEnabled;
    int text = -1, fontData = -1, font = -1;
} P;

Handle g_bundle, g_font;

// ---- the table: scene / code strings with only Chinese. '^' = prefix (the rest of the string is kept) ----
struct Tr { const char* zh; const char* en; };
const Tr kTr[] = {
    // TapTap login, anti-addiction (Chinese-only SDK panels)
    {"发生未知错误，请从 TapTap 客户端重新启动游戏", "An unknown error occurred. Please restart the game from the TapTap app."},
    {"我知道了", "Got it"},
    {"我还没有安装TapTap，点击前往下载安装", "I don't have TapTap yet - tap to download it"},
    {"游戏启动异常提示", "Startup problem"},
    {"返回游戏", "Back to the game"},
    {"健康游戏提醒", "Healthy gaming reminder"},
    {"游戏健康提醒", "Healthy gaming reminder"},
    {"账号登录", "Account login"},
    {"使用 TapTap 账号登录", "Log in with TapTap"},
    {"信息确认", "Confirm information"},
    {"重试中...", "Retrying..."},
    {"重试", "Retry"},
    {"已登录", "Logged in"},
    {"获得您的 TapTap 头像、昵称", "Your TapTap avatar and nickname"},
    {"点击下方按钮前往网页浏览器，\n授权 TapTap 账号，完成后将自动返回游戏。",
     "Tap the button below to open your web browser\nand authorize your TapTap account; the game comes back by itself."},
    {"使用网页浏览器完成授权", "Authorize in a web browser"},
    {"登录授权后 原神 将获得您 TapTap 账号以下信息：", "Once authorized, the game receives from your TapTap account:"},
    {"跳转至 TapTap", "Open TapTap"},
    {"安全扫码登录", "Secure QR login"},
    {"请使用 TapTap 客户端扫描二维码 登录 & 授权", "Scan the QR code with the TapTap app to log in & authorize"},
    {"授权 TapTap 账号，完成后将自动返回游戏。", "Authorize your TapTap account; the game comes back by itself."},
    {"您已取消此次登录，请重新扫码", "Login canceled. Please scan again."},
    {"切换账号", "Switch account"},
    {"退出游戏", "Quit game"},
    {"去使用", "Use it"},
    {"不使用", "Don't use"},
    {"已通过防沉迷校验，祝您游戏愉快！", "Age check passed. Enjoy the game!"},
    {"进入游戏", "Enter the game"},
    {"提交成功", "Submitted"},
    {"真实姓名", "Real name"},
    {"游戏实名认证", "Real-name verification"},
    {"真实身份证号码", "ID card number"},
    {"提交", "Submit"},
    {"跳转到外部应用", "Open another app"},
    // settings / account (the game's own English words)
    {"设置", "Settings"},
    {"选择背景", "Select Background"},
    {"选择头像", "Select Avatar"},
    {"游玩记录", "Play Records"},
    {"开源许可证", "Open-source Licenses"},
    {"其他", "Others"},
    {"删除账号", "Remove Account"},
    {"彻底删除账号", "Permanently Remove Account"},
    {"前往注销页面", "Go to the account removal page"},
    {"游玩", "Play"},
    {"登出", "Logout"},
    {"音频问题疑难解答", "Audio Troubleshooting"},
    {"隐私政策", "Privacy Policy"},
    {"账号与统计", "Account & Statistics"},
    {"玩家信息", "Player Info"},
    {"编辑玩家信息", "Editing Profile"},
    {"登录以使用云存档功能", "Login to use cloud save"},
    {"观看教学", "Tutorial"},
    {"关于我们", "About Us"},
    {"编辑", "Edit"},
    {"自动同步", "Auto Sync"},
    {"立即同步", "Sync Now"},
    {"取消同步", "Cancel Sync"},
    {"已同步", "Synced"},
    {"未同步", "Not synced"},
    {"同步中", "Syncing"},
    {"同步中...", "Syncing..."},
    {"同步成功", "Synced successfully"},
    {"同步失败", "Sync failed"},
    {"登录失败", "Login Failed"},
    {"上次同步", "Last sync"},
    {"^上次同步：", "Last sync: "},
    {"本地存档", "Local Save"},
    {"云端存档", "Cloud Save"},
    {"存档冲突", "Save Conflict"},
    {"确定保留本地存档？", "Continue with Local Save?"},
    {"确定保留云端存档？", "Continue with Cloud Save?"},
    {"云端存档和本地存档存在冲突，请选择想要保留的存档。", "Cloud save has conflicts with local save, please select the save file to keep"},
    {"云端存档与本地存档存在冲突，请选择想要保留的存档", "Cloud save has conflicts with local save, please select the save file to keep"},
    {"点击“确定”后云端存档将被彻底删除", "Your Cloud Save will be permanently removed after you click \"Continue\""},
    {"点击“确定”后本地存档将被彻底删除", "Your Local Save will be permanently removed after you click \"Continue\""},
    {"注意：同步完成后另一份存档将被彻底删除", "Warning: The other save file will be permanently removed after syncing!"},
    {"云端存档版本高于当前的游戏版本，请先将游戏更新至最新版本", "The cloud save is from a newer game version. Please update the game first."},
    {"无法连接到服务器", "Unable to connect to the server"},
    {"请检查网络连接", "Please check your network connection"},
    {"遇到了未知错误", "Unknown error"},
    {"正在加载", "Loading"},
    {"正在启动...", "Starting..."},
    {"正在读取崩溃日志", "Loading crash log"},
    {"游戏将重启以应用设置", "The game will restart to apply the settings"},
    {"低分辨率模式", "Low Resolution Mode"},
    {"背景亮度", "Background Brightness"},
    {"音乐音量", "Music Volume"},
    {"界面音效音量", "UI Sound Volume"},
    {"打击音效音量", "Hitsound Volume"},
    {"开启打击音效", "Enable Hitsound"},
    {"开启多押辅助", "Enable Multi-note Assist"},
    {"开启FC/AP指示器", "Enable FC/AP Indicator"},
    {"按键缩放", "Note Size"},
    {"播放音频", "Play audio"},
    {"默认", "Default"},
    {"确定", "OK"},
    {"取消", "Cancel"},
    {"关闭", "Close"},
    {"使用", "Use"},
    {"是", "Yes"},
    {"否", "No"},
    {"完成", "Done"},
    {"提示", "Notice"},
    {"警告", "Warning"},
    {"余额不足", "Not enough Data"},
    // song select / collections / chapters
    {"排序方式", "Sort by"},
    {"难度", "Difficulty"},
    {"随机", "Random"},
    {"曲名", "Song Name"},
    {"成绩", "Score"},
    {"等级", "Level"},
    {"全部歌曲", "All Songs"},
    {"过去的章节", "Legacy Chapters"},
    {"外传章节", "Side Story"},
    {"额外章节", "Chapter EX"},
    {"课题模式", "Challenge Mode"},
    {"收集品", "Collections"},
    {"收集品总完成度", "Collection total completion"},
    {"收集品已解锁", "Collection Item Unlocked"},
    {"收集时间", "Collected on"},
    {"保管单位", "Kept by"},
    {"已获得", "Obtained"},
    {"^完成度", "Completion"},
    {"^已解锁", "Unlocked"},
    {"[key缺失，请在主线章节内寻找线索。]", "[Key missing. Look for clues in the main chapters.]"},
    {"[key缺失，请在其他主线章节内寻找线索。]", "[Key missing. Look for clues in the other main chapters.]"},
    {"线索缺失，游玩其他支线以窥见联系", "The clues are missing; explore other Side Story Chapters to uncover the connections"},
    {"访问被拒绝 需要通行密钥来继续", "Access denied. A passkey is needed to continue."},
    {"系外幻象", "Exoplanetary Mirage"},
    {"混沌入口", "Entrance to the Chaos"},
    {"破译：Implexrough", "[Decipher] Implexrough"},
    {"破译：Implexrough·线索一", "[Decipher] Implexrough - Clue I"},
    {"破译：About The Universe", "[Decipher] About The Universe"},
    {"破译：About The Universe·线索一", "[Decipher] About The Universe - Clue I"},
    {"破译：About The Universe·线索二", "[Decipher] About The Universe - Clue II"},
    {"破译：Evanescent", "[Decipher] Evanescent"},
    {"破译：Evanescent·线索一", "[Decipher] Evanescent - Clue I"},
    {"破译·辟径", "[Decipher] Pathfinding"},
    {"破译·噪域", "[Decipher] Noise Zone"},
    {"行与憩", "Travel and Rest"},
    {"归零", "Back to Zero"},
    {"收获", "Harvest"},
    {"来信", "A Letter"},
    {"再见", "Goodbye"},
    {"现实", "Reality"},
    // life limit, 重演, content warning
    {"在选曲界面点击生命值标记可切换生命值限制", "Select Life Limit by tapping Life indicator on song selection"},
    {"出现非Perfect判定时 -1 /// Life耗尽时强制结束游戏", "-1 for any judgement but Perfect /// The play ends when Life runs out"},
    {"出现Bad/Miss判定时 -1 /// Life耗尽时强制结束游戏", "-1 for Bad / Miss /// The play ends when Life runs out"},
    {"已解锁生命值限制", "Life Limit Unlocked"},
    {"点击屏幕以继续", "Tap to continue"},
    {"重演", "Replay"},
    {"开启“重演”后，可以在主线章节中达成条件或选择歌曲后重演部分异常场景。\n在“重演”时产生的成绩不会被计入玩家数据。\n“重演”或 Phigros 关闭后，在“重演”中做出的修改会被删除。\n\n要开启“重演”吗？",
     "With Replay on, some anomaly scenes of the main chapters play again when you meet their conditions or pick their "
     "songs.\nScores made during Replay are not added to your records.\nWhat changes during Replay is undone when Replay "
     "or Phigros is closed.\n\nTurn Replay on?"},
    {"内容警告", "Content Warning"},
    {"接下来的内容包含可能令人不适的图像/声音内容。", "What follows contains images / sounds that may be disturbing."},
    {"你可以选择点击“是”后将其放置3分钟，仍可跳过内容且不影响接下来的游戏进程。",
     "You can tap \"Yes\" and leave it for 3 minutes: the content is skipped and the rest of the game is not affected."},
    {"迈出这一步，就再也不能反悔了。", "Once you take this step, there is no going back."},
    {"要继续吗？", "Continue?"},
    {"点击“是”后游戏将继续。", "The game goes on after you tap \"Yes\"."},
    {"^再次感谢所有为Phigros提供帮助的个人或团体！", "Thanks again to everyone who has helped Phigros!"},
};

bool isCjk(uint16_t c) {
    return (c >= 0x3040 && c <= 0x30FF) || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF);
}
bool hasCjk(Il2CppString* s) {
    if (!s) return false;
    int n = il2cpp_string_length(s);
    const uint16_t* c = il2cpp_string_chars(s);
    for (int i = 0; i < n; i++)
        if (isCjk(c[i])) return true;
    return false;
}

uint32_t g_logged[96];
int g_loggedN = 0;
void logMissing(const char* s) {
    if (g_loggedN >= 96) return;
    uint32_t h = 2166136261u;
    for (const char* p = s; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    for (int i = 0; i < g_loggedN; i++)
        if (g_logged[i] == h) return;
    g_logged[g_loggedN++] = h;
    LOG("gamelang: no translation for \"%.160s\"", s);
}

// the English for a game string, or null
const int kTrN = (int)(sizeof kTr / sizeof kTr[0]);
Handle g_trStr[kTrN];          // each exact entry's English, made once (set_text may run every frame)
Il2CppString* g_miss[64];       // strings seen without an entry (by object): skipped next time
int g_missAt = 0;

Il2CppString* translate(Il2CppString* s) {
    if (!g_tr || !s) return nullptr;
    for (Il2CppString* m : g_miss)
        if (m == s) return nullptr;
    if (!hasCjk(s)) return nullptr;
    static char raw[4096], b[4096];
    utf8(s, raw, sizeof raw);
    int n = 0;  // without \r, trimmed
    for (const char* p = raw; *p && n < (int)sizeof b - 1; p++)
        if (*p != '\r') b[n++] = *p;
    b[n] = 0;
    char* t = b;
    while (*t == ' ' || *t == '\n' || *t == '\t') t++;
    while (n > 0 && (b[n - 1] == ' ' || b[n - 1] == '\n' || b[n - 1] == '\t')) b[--n] = 0;
    for (int i = 0; i < kTrN; i++) {
        if (kTr[i].zh[0] == '^' || strcmp(kTr[i].zh, t)) continue;
        if (!g_trStr[i].get()) g_trStr[i].set(str(kTr[i].en));
        return (Il2CppString*)g_trStr[i].get();
    }
    for (const Tr& e : kTr) {
        if (e.zh[0] != '^') continue;
        size_t k = strlen(e.zh + 1);
        if (strlen(t) >= k && !memcmp(t, e.zh + 1, k)) {
            static char out[4200];
            snprintf(out, sizeof out, "%s%s", e.en, t + k);
            return str(out);
        }
    }
    logMissing(t);
    g_miss[g_missAt++ & 63] = s;
    return nullptr;
}

struct TrRec { Handle text, orig, en; };
TrRec* g_trRecs = nullptr;
int g_trN = 0, g_trCap = 0;

bool sameStr(Il2CppString* a, Il2CppString* b) {
    if (a == b) return true;
    if (!a || !b) return false;
    static char sa[4096], sb[4096];
    utf8(a, sa, sizeof sa);
    utf8(b, sb, sizeof sb);
    return !strcmp(sa, sb);
}

void recordTr(Obj* t, Il2CppString* orig, Il2CppString* en) {
    for (int i = 0; i < g_trN; i++) {
        if ((Obj*)g_trRecs[i].text.get() == t) {
            g_trRecs[i].orig.set(orig);
            g_trRecs[i].en.set(en);
            return;
        }
    }
    if (g_trN == g_trCap) {
        int k = 0;
        for (int i = 0; i < g_trN; i++) {
            if (alive((Obj*)g_trRecs[i].text.get())) {
                if (k != i) {
                    g_trRecs[k].text.set(g_trRecs[i].text.get());
                    g_trRecs[k].orig.set(g_trRecs[i].orig.get());
                    g_trRecs[k].en.set(g_trRecs[i].en.get());
                }
                k++;
            }
        }
        for (int i = k; i < g_trN; i++) {
            g_trRecs[i].text.clear();
            g_trRecs[i].orig.clear();
            g_trRecs[i].en.clear();
        }
        g_trN = k;
        if (g_trN > g_trCap * 3 / 4 || !g_trCap) {
            int cap = g_trCap ? g_trCap * 2 : 128;
            TrRec* r = (TrRec*)calloc(cap, sizeof(TrRec));
            if (!r) return;
            if (g_trRecs) {
                memcpy(r, g_trRecs, g_trN * sizeof(TrRec));
                free(g_trRecs);
            }
            g_trRecs = r;
            g_trCap = cap;
        }
    }
    g_trRecs[g_trN].text.set(t);
    g_trRecs[g_trN].orig.set(orig);
    g_trRecs[g_trN].en.set(en);
    g_trN++;
}

// ---- the serif ----
struct Rec { Handle text, font; };
Rec* g_recs = nullptr;
int g_recN = 0, g_recCap = 0;
void record(Obj* t, Obj* f) {
    if (g_recN == g_recCap) {  // drop the destroyed ones first, then grow
        int k = 0;
        for (int i = 0; i < g_recN; i++) {
            if (alive((Obj*)g_recs[i].text.get())) {
                if (k != i) {
                    g_recs[k].text.set(g_recs[i].text.get());
                    g_recs[k].font.set(g_recs[i].font.get());
                }
                k++;
            }
        }
        for (int i = k; i < g_recN; i++) { g_recs[i].text.clear(); g_recs[i].font.clear(); }
        g_recN = k;
        if (g_recN > g_recCap * 3 / 4 || !g_recCap) {
            int cap = g_recCap ? g_recCap * 2 : 1024;
            Rec* r = (Rec*)calloc(cap, sizeof(Rec));
            if (!r) return;
            if (g_recs) {
                memcpy(r, g_recs, g_recN * sizeof(Rec));  // (a Handle is just its id)
                free(g_recs);
            }
            g_recs = r;
            g_recCap = cap;
        }
    }
    g_recs[g_recN].text.set(t);
    g_recs[g_recN].font.set(f);
    g_recN++;
}

struct FontKind { Obj* f; bool swap; };
FontKind g_kinds[24];
int g_kindN = 0;
bool swappable(Obj* f) {
    for (int i = 0; i < g_kindN; i++)
        if (g_kinds[i].f == f) return g_kinds[i].swap;
    char n[128] = "";
    objName(f, n, sizeof n);
    bool swap = !has(n, "taptap") && !has(n, "icomoon") && !has(n, "DOS") && !has(n, "PhiMe");
    LOG("gamelang: font '%s' -> %s", n, swap ? "serif" : "kept");
    if (g_kindN < 24) g_kinds[g_kindN++] = {f, swap};
    return swap;
}

Obj* loadFont() {
    Obj* f = (Obj*)g_font.get();
    if (alive(f)) return f;
    size_t n = 0;
    const uint8_t* data = gameFontBundle(&n);
    if (!data || !n || !P.load || !P.loadAsset || !P.asset) {
        PM_ONCE("gamelang: this build has no font bundle");
        return nullptr;
    }
    bool ok = false;
    if (!alive((Obj*)g_bundle.get())) {
        Il2CppArray* arr = il2cpp_array_new(P.Byte, n);
        if (!arr) return nullptr;
        memcpy(arrayData(arr), data, n);
        void* a[] = {arr};
        Obj* b = invokeObj(P.load, nullptr, a, &ok);
        if (!ok || !alive(b)) {
            LOG("gamelang: font bundle did not load (%lu bytes)", (unsigned long)n);
            return nullptr;
        }
        g_bundle.set(b);
        int flags = 32;  // DontUnloadUnusedAsset
        void* h[] = {&flags};
        invokeSafe(P.hideFlags, b, h);
    }
    void* a[] = {str("assets/gamefont/serif.ttf"), typeObject(P.Font)};
    Obj* req = invokeObj(P.loadAsset, g_bundle.get(), a, &ok);
    f = ok && req ? invokeObj(P.asset, req, nullptr, &ok) : nullptr;
    if (!ok || !alive(f)) {
        LOG("gamelang: serif font not in the bundle");
        return nullptr;
    }
    int flags = 32;
    void* h[] = {&flags};
    invokeSafe(P.hideFlags, f, h);
    g_font.set(f);
    LOG("gamelang: serif font loaded (%s, bundle %lu bytes)", serifFontName(), (unsigned long)n);
    return f;
}

// A Text not on screen (being enabled, or inactive) just gets the field: its OnEnable tracks the font and redraws
// once. set_font (untrack + track + everything dirty) only for one already drawn. 1.5.54 called set_font on every
// Text, inactive ones too, which put them all into the font's rebuild list (FontUpdateTracker).
bool liveText(Obj* t) { return P.activeEnabled && callm<bool>(P.activeEnabled, t); }
void putFont(Obj* t, Obj* font, bool live) {
    if (live) callm<void>(P.setFont, t, font);
    else if (Obj* fd = fld<Obj*>(t, P.fontData)) fld<Obj*>(fd, P.font) = font;  // (fonts stay alive: assets + our handle)
}
void serifText(Obj* t, bool live) {
    Obj* ours = (Obj*)g_font.get();
    Obj* fd = fld<Obj*>(t, P.fontData);
    Obj* f = fd ? fld<Obj*>(fd, P.font) : nullptr;
    if (!ours || !f || f == ours || !swappable(f)) return;
    record(t, f);
    putFont(t, ours, live);
}

void prep(Obj* self) {
    if (g_tr) {
        Il2CppString* cur = fld<Il2CppString*>(self, P.text);
        Il2CppString* en = translate(cur);
        if (en) {
            recordTr(self, cur, en);
            orig_setText(self, en, g_setTextM);
        }
    }
    if (g_serif) serifText(self, false);  // (before the game's OnEnable: it tracks + draws with ours)
}
void hk_textEnable(Obj* self, const MethodInfo* m) {
    prep(self);
    orig_textEnable(self, m);
}
void hk_mltEnable(Obj* self, const MethodInfo* m) {
    prep(self);
    orig_mltEnable(self, m);
}
void hk_setText(Obj* self, Il2CppString* v, const MethodInfo* m) {
    if (g_tr) {
        Il2CppString* en = translate(v);
        if (en) {
            recordTr(self, v, en);
            v = en;
        }
    }
    orig_setText(self, v, m);
}

// the device's language (also before the hook is in: configLoad may run first on the main thread)
int realLang() {
    if (orig_lang) return orig_lang();
    static LangFn native = (LangFn)il2cpp_resolve_icall("UnityEngine.Application::get_systemLanguage");
    return native ? native() : -1;
}

int hk_lang() {
    if (!g_cfg.loaded && !g_inLoad && g_isMain && g_isMain()) {
        g_inLoad = true;  // (configLoad asks the language itself)
        configLoad();
        g_inLoad = false;
    }
    return g_forced >= 0 ? g_forced : orig_lang();
}

Il2CppArray* allTexts() {
    if (!P.findAll) return nullptr;
    bool inactive = true, ok = false;
    void* a[] = {typeObject(P.Text), &inactive};
    Obj* r = invokeObj(P.findAll, nullptr, a, &ok);
    return ok ? (Il2CppArray*)r : nullptr;
}

void update() {
    int real = realLang();
    g_forced = g_cfg.gameLang ? (g_cfg.lang == 1 ? SL_ENGLISH : SL_CHS) : -1;
    int now = g_forced >= 0 ? g_forced : real;
    g_tr = now == SL_ENGLISH && g_cfg.lang == 1;
    g_sync = true;
    LOG("gamelang: device language %d, game language %d (%s), leftovers translated %d, serif %d", real, now,
        g_cfg.gameLang ? "follows the mod" : "the device's", g_tr, g_cfg.gameSerif);
}

// ---- diagnostics: how often fonts redraw their glyph textures (each one makes every Text of that font rebuild) ----
typedef void (*RebuiltFn)(Obj*, const MethodInfo*);
RebuiltFn orig_rebuilt = nullptr;
int g_rebuiltAll = 0, g_rebuiltOurs = 0, g_rebuiltLogs = 0;
float g_rebuiltT = 0;
void hk_rebuilt(Obj* font, const MethodInfo* m) {
    g_rebuiltAll++;
    if (font && font == (Obj*)g_font.get()) g_rebuiltOurs++;
    orig_rebuilt(font, m);
}
void rebuildHookInstall() {
    Il2CppClass* F = findClass("UnityEngine", "Font");
    const MethodInfo* m = F ? findMethod(F, "InvokeTextureRebuilt_Internal", 1) : nullptr;
    if (m) hookMethod(m, (void*)hk_rebuilt, &orig_rebuilt);
}
void rebuildLog() {
    g_rebuiltT += unscaledDt();
    if (g_rebuiltT < 10) return;
    if ((g_rebuiltAll || g_rebuiltOurs) && g_rebuiltLogs < 40) {
        g_rebuiltLogs++;
        LOG("gamelang: font textures rebuilt %d times in %.0f s (%d of them the serif's), serif %d", g_rebuiltAll,
            g_rebuiltT, g_rebuiltOurs, g_serif);
    }
    g_rebuiltT = 0;
    g_rebuiltAll = g_rebuiltOurs = 0;
}

void frame(void*) {
    rebuildLog();
    static bool tried = false;  // the config was read inside the language icall (no Unity loads there): the font now
    if (g_cfg.gameSerif && !g_serif && !tried) {
        tried = true;
        g_serif = loadFont() != nullptr;
    }
    if (!g_sync || !P.getLang || !P.setLang) return;
    g_sync = false;
    int want = g_forced >= 0 ? g_forced : realLang();
    bool ok = false;
    Obj* r = invokeObj(P.getLang, nullptr, nullptr, &ok);
    int cur = ok && r ? *(int*)il2cpp_object_unbox(r) : -1;
    if (want < 0 || cur == want) return;
    void* a[] = {&want};
    if (invokeSafe(P.setLang, nullptr, a)) LOG("gamelang: MultiLanguageManager %d -> %d", cur, want);
}

}  // namespace

void gameLangConfigured() {
    int pref = prefGetInt("PhiMeMod.gameLang", -1);
    if (pref < 0) {  // first time: on only where it changes nothing yet (the device's language = the mod's)
        int real = realLang();
        bool zh = real == 6 || real == SL_CHS;
        g_cfg.gameLang = (zh && g_cfg.lang == 0) || (real == SL_ENGLISH && g_cfg.lang == 1);
        prefSetInt("PhiMeMod.gameLang", g_cfg.gameLang ? 1 : 0);
    } else {
        g_cfg.gameLang = pref != 0;
    }
    g_cfg.gameSerif = prefGetInt("PhiMeMod.gameSerif", 0) != 0;
    update();
    g_serif = g_cfg.gameSerif && !g_inLoad && loadFont();
}

void gameLangApply() {
    bool wasTr = g_tr;
    update();
    if (g_cfg.gameSerif && !g_serif) {
        g_serif = loadFont() != nullptr;
        if (g_serif) {
            Il2CppArray* a = allTexts();
            int n = a ? (int)a->max_length : 0;
            for (int i = 0; i < n; i++)
                if (alive((Obj*)arrayData(a)[i])) serifText((Obj*)arrayData(a)[i], liveText((Obj*)arrayData(a)[i]));
            LOG("gamelang: serif on, %d texts", n);
        }
    } else if (!g_cfg.gameSerif && g_serif) {
        g_serif = false;
        Obj* ours = (Obj*)g_font.get();
        int back = 0;
        for (int i = 0; i < g_recN; i++) {
            Obj* t = (Obj*)g_recs[i].text.get();
            Obj* f = (Obj*)g_recs[i].font.get();
            Obj* fd = alive(t) ? fld<Obj*>(t, P.fontData) : nullptr;
            if (fd && f && fld<Obj*>(fd, P.font) == ours) {
                putFont(t, f, liveText(t));
                back++;
            }
            g_recs[i].text.clear();
            g_recs[i].font.clear();
        }
        g_recN = 0;
        LOG("gamelang: serif off, %d texts back to their fonts", back);
    }
    if (g_tr && !wasTr) {  // what is on screen now
        Il2CppArray* a = allTexts();
        int n = a ? (int)a->max_length : 0, done = 0;
        for (int i = 0; i < n; i++) {
            Obj* t = (Obj*)arrayData(a)[i];
            Il2CppString* cur = alive(t) ? fld<Il2CppString*>(t, P.text) : nullptr;
            Il2CppString* en = cur ? translate(cur) : nullptr;
            if (en) {
                recordTr(t, cur, en);
                orig_setText(t, en, g_setTextM);
                done++;
            }
        }
        LOG("gamelang: %d texts on screen translated", done);
    } else if (!g_tr && wasTr) {
        int back = 0;
        for (int i = 0; i < g_trN; i++) {
            Obj* t = (Obj*)g_trRecs[i].text.get();
            Il2CppString* orig = (Il2CppString*)g_trRecs[i].orig.get();
            Il2CppString* en = (Il2CppString*)g_trRecs[i].en.get();
            if (alive(t) && orig && en) {
                Il2CppString* cur = fld<Il2CppString*>(t, P.text);
                if (sameStr(cur, en)) {
                    orig_setText(t, orig, g_setTextM);
                    back++;
                }
            }
            g_trRecs[i].text.clear();
            g_trRecs[i].orig.clear();
            g_trRecs[i].en.clear();
        }
        g_trN = 0;
        LOG("gamelang: %d translated texts restored", back);
    }
}

bool gameLangInstall() {
    Il2CppClass* App = findClass("UnityEngine", "Application");
    Il2CppClass* UObj = findClass("UnityEngine", "Object");
    P.Text = findClass("UnityEngine.UI", "Text");
    Il2CppClass* MLT = findClass("UnityEngine.UI", "MultiLanguageText");
    P.MLM = findClass("", "MultiLanguageManager");
    P.Bundle = findClass("UnityEngine", "AssetBundle");
    P.Font = findClass("UnityEngine", "Font");
    P.Byte = findClass("System", "Byte");
    Il2CppClass* FD = findClass("UnityEngine.UI", "FontData");
    if (!App || !UObj || !P.Text || !FD) return false;
    P.text = fieldOffset(P.Text, "m_Text");
    P.fontData = fieldOffset(P.Text, "m_FontData");
    P.font = fieldOffset(FD, "m_Font");
    P.setFont = findMethod(P.Text, "set_font", 1);
    g_setTextM = findMethod(P.Text, "set_text", 1);
    static const char* const findSig[] = {"Type", "Boolean"};
    P.findAll = findMethodSig(UObj, "FindObjectsOfType", 2, findSig);
    P.activeEnabled = findMethod(findClass("UnityEngine", "Behaviour"), "get_isActiveAndEnabled", 0);
    rebuildHookInstall();
    P.hideFlags = findMethod(UObj, "set_hideFlags", 1);
    if (P.MLM) {
        P.setLang = findMethod(P.MLM, "SetLanguage", 1);
        P.getLang = findMethod(P.MLM, "GetCurrentLanguage", 0);
    }
    if (P.Bundle) {
        P.load = findMethod(P.Bundle, "LoadFromMemory", 1);
        static const char* const sig[] = {"String", "Type"};
        P.loadAsset = findMethodSig(P.Bundle, "LoadAssetAsync", 2, sig);
        P.asset = findMethod(findClass("UnityEngine", "AssetBundleRequest"), "get_asset", 0);
    }
    if (P.text < 0 || P.fontData < 0 || P.font < 0 || !P.setFont || !g_setTextM) return false;
    g_isMain = (BoolFn)il2cpp_resolve_icall("UnityEngine.Object::CurrentThreadIsMainThread");
    hookIcall(findMethod(App, "get_systemLanguage", 0), "UnityEngine.Application::get_systemLanguage",
              (void*)hk_lang, &orig_lang);
    // set_text: the vtables of Text and MultiLanguageText (code calls it virtually), then the MethodInfo
    if (MLT) hookVirtual(MLT, g_setTextM, (void*)hk_setText, &orig_setText);
    hookVirtual(P.Text, g_setTextM, (void*)hk_setText, &orig_setText);
    hookMethod(g_setTextM, (void*)hk_setText, &orig_setText);
    hookMethod(findMethod(P.Text, "OnEnable", 0), (void*)hk_textEnable, &orig_textEnable);
    if (MLT) hookMethod(findMethod(MLT, "OnEnable", 0), (void*)hk_mltEnable, &orig_mltEnable);
    onEveryFrame(frame);
    LOG("gamelang: language hook %d, main-thread check %d, set_text %d, OnEnable %d/%d, find %d, bundle api %d",
        orig_lang != nullptr, g_isMain != nullptr, orig_setText != nullptr, orig_textEnable != nullptr,
        orig_mltEnable != nullptr, P.findAll != nullptr, P.load && P.loadAsset && P.asset);
    return orig_lang && orig_setText && orig_textEnable;
}
