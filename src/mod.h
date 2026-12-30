#pragma once
#include "unity.h"
#include "perf.h"

#define PM_VERSION "1.6.5"
#define PM_VERSION_NUM 106005 // major * 100000 + minor * 1000 + patch since 1.6.0 (PhiMe_Claim: the highest runs; the old * 10000 / * 100 made 1.6.118P 10718 > 1.7.0P)

struct ModConfig {
    bool loaded = false;
    bool autoplay = false;   // judge every note as Perfect (results are shown but never saved)
    bool practice = false;   // practice mode (toggle beside the mirror switch in song select)
    int practiceSpeed = 100; // percent, step 1
    bool practiceLoop = false;
    bool practiceKeepPitch = true;
    int practiceFlow = 100;  // practice note flow speed, percent of the chart's (50..2000, log slider in practice_ui)
    bool resumePreview = true;     // own prepare countdown after "continue", replaying the chart
    int resumePreviewTenths = 30;  // prepare time, 0..30 tenths of a second (0 = start at once)
    // in-level HUD (hud.cpp)
    bool accShow = false;   // accuracy line under the score
    int accMode = 0;        // 0 = live (judged notes only), 1 = best reachable (100% minus what is lost)
    bool accSwap = false;   // accuracy takes the big score slot, the score becomes the small line
    bool judgeShow = false; // Perfect / Good / Bad+Miss counts under the combo
    bool hideScore = false; // hide the score + combo corner (combo number, COMBO label, score, our accuracy / counts)
    bool offsetBar = false;        // timing bar with a pointer under the combo (hud.cpp)
    int offsetSize = 100;          // its size, 50..200 %
    bool offsetTrail = true;       // 视觉暂留: each hit leaves a small fading tick on the bar
    bool earlyLate = false;        // EARLY / LATE under the combo for Good / Bad
    bool earlyLatePerfect = false; // ... and for plain Perfects (outside the Critical window)
    bool fastLoad = true;   // shorter song loading screen (loading.cpp)
    bool fastResult = true; // the result screen right after the level's end animation (skip.cpp fastResult)
    bool critical = false;  // Critical Perfect (<= 40 ms) vs Perfect (critical.cpp)
    bool course = false;    // course (challenge) mode judging and scoring, records kept locally (course.cpp)
    int lang = 0;           // the mod's own UI: 0 = 中文, 1 = English (serif font)
    bool gameLang = false;  // the game's own UI follows `lang` (gamelang.cpp); off = the device language, as the game does
    bool gameSerif = false; // the game's Text components drawn in the UI serif (+ PhiMeCJK for CJK), gamelang.cpp
    bool correctSound = false;  // 正解音: every hit sound at the note's exact time (hitsound.cpp)
    bool resultAccBig = false;  // result screen: accuracy as the big number (its switch is on that screen)
    bool skin = false;          // Phira-format skin (skin.cpp); forces critical off
    int skinId = 0;             // which pack of the library (skins/<id>.zip)
    int volTap = 100, volDrag = 100, volFlick = 100;
    bool sketchNoise = false;   // experimental hand-drawn noise (sketch.cpp)
    bool maskOn = false;        // 上隐条 (mask.cpp)
    bool maskPause = false;     // 上隐条 switch in the pause menu (pausetools.cpp)
    int maskPct = 25;          // its height, 0..50 % of the screen from the top  // hit sound volume per note colour, 0..200 % (skinsound.cpp)
    int retryMode = 0;          // 自动重开 (retry.cpp): RETRY_OFF / FC / AP / ACC / PUSH / HP
    int retryAcc = 9900;        // the ACC limit, hundredths of a percent
    int retryHp = 100;          // 血量模式: the starting HP, 1..999
    int retryHpRule = 0;        // HP_STRICT / HP_NORMAL / HP_COMBO
    // developer mode (devmode.cpp): hidden until unlocked via 关于 -> 开发者模式
    bool devMode = false;
    bool devFps = false;        // corner FPS + mspf overlay everywhere
    bool devRec = false;        // recording mode (filming)
    bool devBgFps = true;       // big FPS + mspf text under the chart during play
    int devBgAlpha = 55;        // background FPS opacity percent: 30 / 55 / 80
    bool devStutter = true;     // full-screen red flash on frame stutter during play
    int devStutterMs = 0;       // stutter threshold in ms: 0 = auto (max(25, 2*median60)), else 20/33/50/100
    // cloud save version tools (cloudsync.cpp)
    bool cloudVersionBypass = false;  // bypass cloud > local version block + show gv/sv on SelectSavePopup
    bool cloudCustomVer = false;      // override uploaded CloudSaveSummary GameVersion / SaveVersion
    int cloudUploadGv = 4010;         // custom upload GameVersion (1..999999)
    int cloudUploadSv = 0;            // custom upload SaveVersion (0 = keep original, 1..255 = override)
};
enum { RETRY_OFF, RETRY_FC, RETRY_AP, RETRY_ACC, RETRY_PUSH, RETRY_HP };
// 血量模式 rules: 完美 (Critical 0, small P -1, Good -5, Bad / Miss -10), 一般 (Perfect 0, Good -3, Bad / Miss -5),
// 连击 (Bad / Miss -5 only)
enum { HP_STRICT, HP_NORMAL, HP_COMBO };

extern ModConfig g_cfg;
void configLoad();  // main thread
void configSave();  // main thread

// the mod's UI text in the chosen language: T("中文", "English")
inline const char* T(const char* zh, const char* en) { return g_cfg.lang == 1 ? en : zh; }
inline bool langEn() { return g_cfg.lang == 1; }

// log the first time a hook fires (helps confirm hooks work on a new device / game version)
#define PM_ONCE(msg)              \
    do {                          \
        static bool _done = false; \
        if (!_done) {             \
            _done = true;         \
            LOG("%s", msg);       \
        }                         \
    } while (0)

// Clawd's little hop: height in canvas units for time t (seconds). A quick hop, then a pause.
inline float clawdHop(float t, float height) {
    const float period = 1.1f, air = 0.38f;
    float p = t - (float)(int)(t / period) * period;
    if (p >= air) return 0;
    float u = p / air;
    return 4 * u * (1 - u) * height;
}

bool autoplayInstall();      // game hooks (any thread)
bool autoplayLevelActive();  // the current / last level was started with autoplay on
bool panelInstall();         // settings entry + panel hooks (any thread)
bool resultInstall();        // save sandbox + result-screen decorations (any thread)
bool practiceInstall();     // practice mode hooks (any thread)
void practiceLevelStart(Obj* progressControl);  // called from the ProgressControl.Start hook
void practiceTickFromUpdate();                  // backup per-frame driver (NoteUpdateManager.Update)
bool practiceLevelNow();                        // this level started as a practice / replay level
void practiceResultDiag();                      // one log line per result screen

// resume (resume.cpp): our own prepare time after "continue", with a chart replay
bool resumeInstall();
bool resumeBeforeNotes(Obj* noteUpdateManager);  // NoteUpdateManager.Update, before the original
void resumeAfterNotes();                         // ... and after it
bool resumeActive();                             // replay running: no touch judging at all
void resumeAbort();                              // put the real notes back now (practice seeks)

// in-level HUD (hud.cpp): accuracy line and judgement counts
bool hudInstall();
// faster chapter loading screen (loading.cpp)
bool loadingInstall();
// Critical Perfect (critical.cpp)
bool criticalInstall();
bool critEnabled();                 // switch on and hooks resolved
int critCount();                    // Criticals so far in this level
void critWindows(float* crit, float* perfect, float* good, float* bad);  // the judge windows now (seconds)
void hudOffsetHit(Obj* note, float offset);  // a tap / hold head judged this update, offset = note time - now (s)
// Runs NoteUpdateManager.Update (`orig`) so every Perfect gets its Critical / Perfect effect and count;
// false = mode off, the caller runs the original. counting = false during the resume replay (restored anyway).
void critResultStart(Obj* levelOverControl);  // result screen: split the Perfect count (LevelOverControl.Start)
bool critRunNotes(Obj* noteUpdateManager, void (*orig)(Obj*, const MethodInfo*), const MethodInfo* m,
                  bool counting);
int critResultCount(int perfect);  // Criticals of the level whose result has `perfect` Perfects, -1 = mode was off
// course mode (course.cpp): the game's own challenge-mode windows and score, records on this device only
bool courseInstall();
bool courseLevelActive();             // the current / last level runs in course mode
bool gameChallengeLevel();            // the current / last level is the game's own challenge mode
void courseLevelStart(Obj* pc);       // ProgressControl.Start, after the original
void courseSongSelect(Obj* ss);       // song select: show course or normal records (SongSelector.Start / toggle)
void courseResultStart(Obj* loc);     // LevelOverControl.Start: COURSE MODE label, best, local record
void prefSetStringRaw(const char* key, const char* value);  // result.cpp: a write the save sandbox lets through
// score details (details.cpp): 4-decimal accuracy and judgement counts in song select, a details card;
// judgement counts of the best play per chart kept in our own JSON file (this device only)
bool detailsInstall();
void detailsSongSelect(Obj* ss);    // SongSelector.Start (after the original)
void detailsResultStart(Obj* loc);  // LevelOverControl.Start: remember this play's judgements
// world x of the level tabs .. rank badge bar under the cover; *yMid = the tabs' vertical middle (world)
bool songBarSpan(Obj* ss, float* x0, float* x1, float* yMid = nullptr, bool* exact = nullptr);
// the PhiMe save file (phime.json inside the game's cloud save): judgement details + course records (merged)
bool detailsExportFile(const char* path, int* records, int* course);
bool detailsImportFile(const char* path, int* records, int* course);
// course records (course.cpp), for the PhiMe save file; courseRecFlush() persists merged records and returns success
bool courseRecGet(const char* id, const char* lv, int* s, float* a, bool* c);
bool courseRecMerge(const char* id, const char* lv, int s, float a, bool c);
bool courseRecFlush();
// 课题 RKS (rks.cpp / b30.cpp): the RKS of the course records, shown in orange while 课题模式判定 is on
float b30CourseRks(int* charts);  // -1 if the song list cannot be read
void rksCourseChanged();          // a course record changed: recompute it when next shown
void rksModeChanged();            // the switch was flipped: the RKS texts on screen show the other one
// savedata.cpp: PhiMe's data inside the game's cloud save, the dialog card, the first-run welcome (save import /
// export and the all-unlocked save were removed for the release: mod/disabled/saves)
bool savedataInstall();
void saveWipe(bool after);       // PlayerPrefs.DeleteAll outside the sandbox: keep PhiMe's keys, merge phime.json
bool detailsResultPending();     // details.cpp: this result's judgements are not recorded yet
bool titleInstall();  // title screen: PhiMe version next to the game's (title.cpp)
bool rksInstall();    // RKS with 3 decimals; count-up + "+0.012" on the result screen (rks.cpp)
// result accuracy (resacc.cpp): 4 decimals, [分数 | ACC] switch for the big number and its best line
bool resAccInstall();
// 正解音 (hitsound.cpp): the game's hit sounds muted, each note's sound played at its exact time
bool hitsoundInstall();
void hitsoundLevelStart(Obj* progressControl);  // ProgressControl.Start, after the original
// 冰冰冰模式 (egg.cpp): the 关于 easter egg, Petrichor's hit sounds as pitched 冰 (data: assets/egg/egg.bin, optional)
bool eggAvailable();                    // the build carries the data
bool eggOn();                           // the egg is on (its switch shows off)
bool eggDone();                         // Petrichor was finished with it: the switch is readable
void eggSetOn(bool on);
bool eggActive();                       // this level is Petrichor with the egg
void eggLevelStart();                   // ProgressControl.Start, after skinLevelStart
void eggBeforeSound(int index, float musicTime);  // hitsound.cpp, before each sound it plays
bool eggCue(float fromMusic, float toMusic);  // hitsound.cpp per frame: true = play slot 9 (the 1:48 clip)
void eggCueDone();                            // ... right after that call
void eggMusicFrame(Obj* progressControl, float musicTime);  // hitsound.cpp every frame: the song muted under the clip
void eggLevelEnd();                     // hitsound.cpp: the level is gone
void eggResultStart(Obj* loc);          // LevelOverControl.Start (egg result: music + ice cube grade)
// 回放 (replay.cpp): the last full play judged again note by note, with a seek bar, speed and pause
bool replayInstall();
bool replayLevelBegin();                       // ProgressControl.Start, first thing: is this level a replay?
bool replayLevelActive();                      // the current level is a replay
bool replayPlayCourse();                       // ... of a play made in course mode (course.cpp judges it so)
void replayLevelStart(Obj* progressControl);   // ProgressControl.Start, after the original (before practice)
bool replayBeforeNotes(Obj* num, bool resumeReplay);  // NoteUpdateManager.Update before the original: true = judged by the replay
void replayAfterNotes(Obj* num);               // ... and after it
void replayHit(Obj* control, float offset);    // from hudOffsetHit: a tap / hold head judged (offset = note time - now)
void replayResultStart(Obj* levelOverControl); // result screen: keep the play, show the 回放 button
void replaySongSelect();                       // song select opened
void critSetCount(int crit, int perfect);      // critical.cpp: Criticals after a replay seek
// 假键 (fake.cpp): notes on the chart's fake lines (custom charts: customFakeFirstLine, weak) are drawn, never judged
bool fakeInstall();
// 愚人节谱的界面演出 (levelmod.cpp): a known chart (customLevelChartSha, weak) gets its April Fools level UI back
// (雪降り SP: dream bar / note count, nightmare switch, kaomoji combo) - ProgressControl.Update hook
bool levelmodInstall();
// 愚人节曲包 (aprilfool.cpp): the April Fools SP charts as one more chapter (embedded data pack); save sandbox, own
// records (+ cloud save file)
bool aprilfoolInstall();
bool aprilfoolLevelActive();              // the level being played is one of ours
const char* aprilfoolLevelId();           // its pack id ("AF2023Yukifuri"), null when not ours
void aprilfoolSongSelectBefore(Obj* ss);  // SongSelector.Start, before the original
void aprilfoolSongSelect(Obj* ss);        // ... after it: our records into the list
void aprilfoolResultStart(Obj* loc);      // LevelOverControl.Start
void aprilfoolCloudWrite(const char* saveDir);  // the game fills <saveDir> for an upload
void aprilfoolCloudMerge(const char* saveDir);  // a downloaded cloud save is in <saveDir>
// for the year modules (af2021.cpp .. af2026.cpp, each installed from aprilfoolInstall, main thread only):
bool aprilfoolExtras();  // the song-select switch: result-screen shows + 2024's note / HUD skin. Other in-chart: always
bool aprilfoolPackFile(const char* name, uint8_t** out, uint32_t* n);  // a file of the pack, malloc'd (free it)
Obj* aprilfoolTexture(const char* file, int* w, int* h);  // a .png / .jpg of the pack -> Texture2D (kept, ours)
Obj* aprilfoolSprite(const char* file, float ppu, float pivotX, float pivotY);  // ... -> Sprite (kept)
Obj* aprilfoolClip(const char* file, const char* name);  // a .ogg of the pack -> AudioClip (kept)
bool aprilfoolPlayedBefore(const char* afId);           // a result of that song is in our records
bool aprilfoolBestRecord(const char* songsId, const char* level, int* score, float* acc);
// 调延迟 (calib.cpp): six "哒 哒 哒", tap on the third, the mean becomes the game's audio latency setting
bool calibInstall();
// 更新日志 (changelog.cpp): release builds (PM_RELEASE, main only) list what changed since the player's last version.
// EVERY version adds its entry to changelog.cpp kLog, in plain words for players.
bool changelogInstall();
void calibOpen();  // the card (PhiMe panel row, the button beside the settings screen's latency slider)
bool af2021Install();  // Spasmodic SP: judgeLineImages
bool af2023Install();  // 雪降り SP: result screen
bool af2024Install();  // Retribution SP: notes / hit effects / handwritten HUD, result ratings
bool af2025Install();  // Dlyrotz SP: result screen (50/50 score, ratings, music)
bool af2026Install();  // Oblivion: PHIN: pause button on the first play, result cards / music
bool gameLangInstall();     // gamelang.cpp: the game's language (Application.systemLanguage) + leftover translations + serif
void gameLangConfigured();  // after configLoad: the language the game sees (main thread)
void gameLangApply();       // the panel changed lang / gameLang / gameSerif (main thread)
void fakeBeforeNotes(Obj* num);                // NoteUpdateManager.Update before the original (first thing)
void fakeAfterNotes(Obj* num);                 // ... and right after it
bool noteIsFake(Obj* chartNote);
int fakeNoteCount();                           // fakes at the end of chartNoteSortByTime (set up at the first update)
int customFakeFirstLine();                     // the level's first fake line, -1 = none (custom.cpp in private builds)
// 延迟分析 (latency.cpp): hit offsets of the last 20 plays -> an audio latency suggestion
void latencyLevelStart(Obj* progressControl);   // ProgressControl.Start, after the original (not the game's course mode)
void latencyHit(Obj* note, float offset);       // from hudOffsetHit: offset = note time - now (s), + = early
const char* latencySummary();                   // one line for the panel row
// the hits as n bars over +-*rangeMs (early on the left), heights 0..1; *median in ms (+ = early); false = no hits
bool latencyHistogram(float* bars, int n, float* rangeMs, float* median);
void latencyOpen();                             // the analysis card
// skin.cpp: Phira-format skins (note sprites + hit effects)
bool skinInstall();
void skinLevelStart(Obj* progressControl);  // ProgressControl.Start, after the original
Obj* skinOriginalSprite(Obj* sprite);
bool skinActive();                          // on and a pack is loaded
// the panel's 皮肤 page: the library, the pack in use (0 = the game's own), switching / deleting
int skinLibCount();
bool skinLibEntry(int i, int* id, const char** name, const char** author);
int skinCurrent();
bool skinBroken(int id);
void skinUse(int id);
void skinAskDelete(int id);
void skinImport();                          // the panel's 导入 button: system picker, checks, keeps skin.zip
void skinOnClone(Obj* src, Obj* clone);     // critical.cpp's Instantiate hook: hit effects
void skinRefreshNotes();
void skinSettingStart(Obj* setting);   // the settings' delay preview (Setting.Start)
// the panel's 皮肤 preview: a pack's pictures as UI sprites (the pack in use shares the level's textures)
struct SkinLook {
    Obj* spr[6];      // tap, drag, flick, hold head, hold body, hold end (null = missing)
    float aspect[6];  // height / width of each
    int frameN, fxCols, fxRows;
    float fxDuration, fxScale, fxAspect;  // fxAspect: a hit effect frame's height / width
    bool fxTinted, keepHead, sounds;
    Color perfect, good;
    unsigned perfectHex, goodHex;  // RRGGBB
    const char *name, *author, *desc;
};
bool skinLookGet(int id, SkinLook* out);  // false: the game's own look (id 0) or a pack that cannot be read
Obj* skinLookFrame(int i);                // hit effect frame i of the pack last given by skinLookGet
void skinLookFree();                      // the panel closed: the preview's own textures go
struct SkinPack;
void skinSoundsLoad(const SkinPack& p);  // skinsound.cpp: decode a pack's hit sounds (kept as PCM)
void skinSoundsUnload();                 // skinsound.cpp: detach & release PhiMe's skin hit sounds
void skinSoundsApply(bool on, bool sketch = false);          // level start: SEPlayer's tap / drag / flick sounds -> the skin's (or back)
bool skinLineColors(Color out[2]);
bool skinJudgeHex(char perf[8], char good[8]);  // skin on: its Perfect / Good colours as RRGGBB      // skin on: its AP (colorPerfect) / FC (colorGood) judge line colours
void critTintRenderer(Obj* renderer, Color k);  // critical.cpp: a tinted copy of its material (cached)                    // practice.cpp after it recreated notes
const char* modFolderPath();
// 一键更新 (update.cpp, Android): pick a new libPhiMeMod .so, it is checked and saved as <mod folder>/libPhiMeMod.so
bool updateAvailable();
void updatePick();                // savedata.cpp: the PhiMeMod folder (absolute)
void panelRefresh();                        // panel.cpp: rebuild the open page (values changed elsewhere)
void panelRebuildCard();                    // panel.cpp: rebuild the whole card in place (e.g. sidebar changed)
// challenge.cpp: the game's own course mode is kept clean (no mod buttons, no mod level features)
bool challengeInstall();
void challengeSongSelectStart(Obj* songSelector);
void challengeSongSelectFrame();  // per frame
bool challengeUiActive();        // song select shows the 1st / 2nd / 3rd bar
bool challengeRunning();         // a level of the game's own course mode is being entered / played
bool courseClean();              // the game's own course mode: every mod hook passes straight through
void detailsSongSelectHide(bool hide);  // details.cpp: our song select overlay off / back
void courseCleanLevel(bool on);  // ProgressControl.Start: this level is (not) the game's course mode
bool maskInstall();
// 自动重开 (retry.cpp): FC / AP / ACC limit / 推分, checked when the judgement counts change
bool retryInstall();
void retryLevelStart();        // ProgressControl.Start, normal levels
void retryScore(Obj* scoreControl);  // ScoreControl.Update, after the game's own
void retryOpenPage();          // the settings card
bool retryPageOpen();
const char* retryModeName(int mode);                      // mask.cpp: 上隐条, a black band over the top of the chart
int retryPlaceUnderChart(Obj* root, const char* tag);     // retry.cpp: place a Canvas behind notes/lines on Camera.main
// 开发者模式 (devmode.cpp): hidden until unlocked; zero per-frame work while locked
bool devmodeInstall();
void devmodeConfigured();                  // main thread, after configLoad
void devmodeLevelStart(Obj* progressControl);
void devmodePromptUnlock();                // 关于 -> 开发者模式
void devmodePanelTick();                   // polled from panelTick while the panel is open
void devmodeCancelKeyboard();              // called when the panel closes
void maskLevelStart(Obj* progressControl);
bool maskPreviewPending();  // armed: the next level is the adjusting preview
bool maskPreviewActive();   // this level is it
bool maskPreviewLevel();    // this level is (or was, after 确认) the preview
void maskPreviewArm();     // the panel's 预览调整
void maskPreviewDisarm(const char* reason);
bool maskPreviewLevelBegin();  // ProgressControl.Start: true only if armed AND this level is Rrhar'il AT
bool maskPreviewStart();   // song select: select Rrhar'il AT and start it (false = by hand)
void panelCloseNow();      // panel.cpp
void practicePauseToLeave();  // practice.cpp: stop the loop, show the game's pause menu
bool practiceLeaveLevel();             // practice.cpp: the pause menu's 返回, invisibly (false = not found)
bool practiceLeaveLevelWith(Obj* pc);  // ... using an explicit ProgressControl (works before practiceLevelStart)
Obj* practiceBackIcon(Obj* parent, Vec2 pos, float size);  // practice_ui.cpp: the white '<' icon (RawImage)
bool skipInstall();                       // skip.cpp: SKIP pill for long intros and after the last note
void skipLevelStart(Obj* progressControl);  // ProgressControl.Start, after the original
void resAccStart(Obj* levelOverControl);  // LevelOverControl.Start, before the original
bool resAccOwnsBest();                    // the ACC best line is shown (course.cpp leaves the line alone)
bool resAccOldBest(float* acc);           // this result's record accuracy from before the play (false = unknown)
void levelBestSnapshot();                 // resacc.cpp: capture pre-play best record at ProgressControl.Start
bool levelBestGet(const char* songsId, const char* level, bool courseMode, int* score, float* acc, int* source = nullptr);
void prefSetIntRaw(const char* key, int v);  // result.cpp: past the autoplay save sandbox
void forEachChart(void (*cb)(const char* id, const char* level, void* user), void* user);  // every song, every level
enum { SAVE_OPEN_FOLDER, SAVE_SKIN_IMPORT, SAVE_MASK_PREVIEW, SAVE_LICENSE, SAVE_B30, SAVE_TUTORIAL, SAVE_LOGIN,
       SAVE_FORGET_LOGIN, SAVE_LOG_CHECK, SAVE_RETRY, SAVE_UPDATE, SAVE_LATENCY, SAVE_GUIDED };
const char* logLeastPath();  // main.cpp: this launch's log ("" if none)
const char* logFullPath();   // iOS: every launch's log; Android: the launch before this one
void logCheckOpen();         // logcheck.cpp: 分析日志 (a summary of what the log says, and export)
bool b30Install();  // b30.cpp: the in-game score checker (Best 27 + Phi 3, 推分)
void b30Open();
int allSongOpenState();  // b30.cpp: 1 = 所有歌曲 open (the story is done), 0 = locked, -1 = not seen yet
// 收藏夹 (favorite.cpp): official songs marked in song select, their own song list above 所有歌曲 on its card
bool favoriteInstall();
void favoriteSongSelectBefore();             // SongSelector.Start, before the original: our chapter in place
bool favoriteDockAvailable();                // song select: the 收藏 switch belongs in the dock here
bool favoriteSongNow(Obj* ss, char* id, int cap, bool* allowed);  // the song shown; allowed = an official song
bool favoriteHas(const char* songsId);
void favoriteToggle(Obj* ss);                // the dock's 收藏: the song shown in / out
const uint8_t* sketchBundle(size_t* n);
const uint8_t* gameFontBundle(size_t* n);  // null / 0 when the build has none
void sketchHit(Obj* note, float offset);  // tap / hold head timing, independent of HUD options
void sketchOnClone(Obj* src, Obj* clone);  // hide native hit renderers, including delayed particles
void sketchLevelStart(Obj* progressControl);  // clock notification; Unity work waits for the frame callback
bool sketchInstall();    // sketch.cpp: experimental hand-drawn noise
void sketchAfterNotes(Obj* manager);
void sketchBeforeNotes();  // restore sprite visibility before the game updates its note/line state
bool unityLogInstall();  // unitylog.cpp: Unity's own errors / exceptions into PhiMeMod.log
bool openFolder(const char* path);  // filepicker.cpp: the Files app (iOS) / a file manager (Android) at this folder
void saveAction(int action);       // the settings panel's buttons
const char* saveFolderHint();      // the mod folder, short form for the panel
// the save page's dialog card (760 x 470): `ok` primary on the right, `cancel` beside it, `extra` at the left edge;
// tapping outside = cancel unless modal; no buttons = a status card. decorate(card) adds own content
// (card-local coordinates, centre origin). The callbacks run after the card closed.
struct SaveDialog {
    const char *title, *body, *cancel, *ok, *extra;
    void (*onCancel)();
    void (*onOk)();
    void (*onExtra)();
    bool modal;
    float bodyW;  // 0 = full width
    void (*decorate)(Obj* card);
    float height;  // 0 = 470; taller cards get a taller text box
    float width;   // 0 = 760 (wider: room beside the text for decorate's own content)
};
void saveDialog(const SaveDialog& d);
bool saveDialogOpen();
void saveDialogClose();
void saveDialogBody(const char* body);  // new text for the open card
void saveMessage(const char* title, const char* body);  // a card with one "好"
bool saveTempFile(char* out, int cap, const char* dir, const char* file);  // "<game cache>/<dir>/<file>", dir emptied
// TapTap QR login (cloud.cpp + Java on Android, cloud_ios.cpp on iOS; the cloud pull was removed: mod/disabled/saves)
void cloudPoll();                    // per frame (savedata.cpp)
bool cloudAvailable();               // Android: the Java side loaded; iOS: always
// a TapTap login only (saved token or QR): onToken(sessionToken, nickname) on success; false = could not start
bool cloudLogin(void (*onToken)(const char* token, const char* nick));
void cloudForget();                  // delete the saved token
// the game's own account login where its TapTap login is refused (account.cpp): its sync / auto sync then work
bool accountInstall();
bool cloudsyncInstall();  // cloudsync.cpp: cloud save version overlay, cross-version bypass, custom upload version
bool accountLoggedIn();  // TapSDKWrapper.LoggedIn
bool accountLoginNow();  // start the login from anywhere (the first-run guide); false = could not start
bool accountModLogin();  // 登录 runs PhiMe's QR login: Android always, iOS when the bundle ID is not the official one
const char* accountBundleId();  // iOS: this install's bundle ID
const char* accountNick();      // the TapTap nickname after a PhiMe login in this session ("" = unknown)
void tutorialOpen();     // savedata.cpp: the first-run guide again (关于 → 新手引导)
const char* loginHelpText();  // savedata.cpp: how this install logs in, and why (guide page 5, the 账号 tab)
// the system file picker (filepicker.cpp): iOS UIDocumentPicker / Android Storage Access Framework
enum { PICK_ZIP, PICK_JSON, PICK_TEXT, PICK_ANY, PICK_PNG };  // PICK_ANY: any file (.pez has no system type)
// status 1 = done (open: `path` is a readable copy of the chosen file), 0 = cancelled, -1 = failed (`name` = why);
// `name` = the chosen file's name. Runs on the main thread, from pickerPoll().
typedef void (*PickDone)(int status, const char* path, const char* name);
bool pickerAvailable();
bool pickerOpen(int type, const char* copyTo, PickDone done);  // Android copies the file to copyTo
bool pickerSave(const char* path, int type, PickDone done);    // a copy of `path`, wherever the user puts it
void pickerPoll();                                             // per frame
// settings panel (panel.cpp): open it from anywhere (song select's entry button)
void panelOpen();
void panelGuidedChanged();    // panel.cpp: the red 强制退出 button and the row follow the state
// guided.cpp: 引导式访问 (Android screen pinning)
bool guidedInstall();
bool pausetoolsInstall();  // pausetools.cpp: pause menu pills 转板 (screen turned 180°) + 上隐条
bool guidedAvailable();
bool guidedOn();
void guidedToggle();          // asks / guides the first time
void guidedForceExit();
void guidedBeforeExternal();  // another app is about to open: pinning would block it
void guidedEnsureFrame();
void touchDiagLevel(Obj* progressControl);  // Android: logs fingers the system takes away during this level
// private builds (custom.cpp) fill these in; panel.cpp has weak stand-ins: the 游玩 page's 自制谱 row and the 关于
// page's fair-play paragraph (nullptr = the public one)
bool customPanelRow(const char** label, const char** desc, const char** button);
void customPanelClick();
const char* customFairText();
bool customBestRecord(const char* songsId, const char* level, int* score, float* acc);
bool panelIsOpen();
bool detailsCardOpen();  // the score details card (details.cpp)
// song select buttons (practice.cpp): repaint after the settings changed elsewhere
void songButtonsRepaint();
void songButtonsRelabel();  // language switched: the song select labels again
void detailsRelabel();      // ... and the 详情 pill (details.cpp)

// save sandbox (result.cpp): drop PlayerPrefs writes while an isolated run is on screen
void sandboxBegin(bool on);
void sandboxAddScene();
bool sandboxActive();
bool sandboxReady();
const char* sandboxMissingHooks();
void sandboxRefuseDialog(const char* modeName);

