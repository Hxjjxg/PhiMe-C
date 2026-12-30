// 调延迟 (audio latency calibration): six groups of "哒 哒 哒"; the player taps the screen on every third 哒 (tapping
// along with all three is fine: only the tap that belongs to the third counts). The mean of the valid taps becomes the
// game's 音频延迟 setting, rounded to its 5 ms steps; a wide spread (max - min) asks for a retest.
//
// Entry points: a pill beside the game's own latency slider (Setting scene, hooked Setting.Start) and a pill in
// PhiMe's panel (游玩 -> 成绩与分析 -> 延迟分析 row) -> calibOpen().
//
// The setting (FACT, asm Setting.ChangeOffset 0x1d98954): offsetSlider value v is in 5 ms steps;
// SaveManagement.SaveFloat("offset", v / 200) and GameInformation.offset (seconds) = v / 200. The game plays the chart
// at nowTime = music time - (chart offset + this delay) (latency.cpp): a player who hears a beat L seconds after the
// audio clock reaches it and taps then is centred by delay = L. So the setting = mean(tap - scheduled beat).
//
// The 哒 are the game's own (see kGameClipKey), our synthesized ones only when that clip cannot be had.
// Timing: all 18 哒 are one AudioClip played with AudioSource.PlayScheduled(dsp0): beat k sounds at dsp0 + t_k on the
// audio clock. A tap is read in the frame callback (touch began) and put on the same clock: dspTime only moves in
// whole mix buffers, so the clock offset (dspTime - realtimeSinceStartupAsDouble) is the largest one seen lately.
// No visual beat cue at all (it would pull the taps to the picture): only the group number and a ring per tap.
// While it runs everything else is silent: AudioListener.volume 0 (our source ignores it); in the settings scene the
// game's preview (Setting.Update: hit sounds on its own beat) is disabled too.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

namespace {

const int kGroups = 6;
// The sound is the game's own: its settings screen loops "TrackFile/SE/Calibration" (FACT, emulator probe: 2.0 s,
// 44.1 kHz stereo, DecompressOnLoad; knocks at 0 / 500 / 1000 ms, the third the loudest and the one its tip says to
// match; a pickup at ~1870 ms leads into the next loop; Setting.bPM 120). Six copies back to back, as the game loops
// it. Only when that clip cannot be had: our own synthesized 哒 (0.6 s beats, 2.4 s groups).
const double kGameBeat = 0.5, kSynthBeat = 0.6, kSynthGroup = 2.4;
double g_beat = kSynthBeat, g_groupLen = kSynthGroup;  // of the clip in use
const double kLead = 1.2;      // s before the first 哒
const char* kGameClipKey = "TrackFile/SE/Calibration";
const double kWinLo = -0.25, kWinHi = 0.35;  // a tap at third + d counts for the group when d is in here. With
// beats of 0.5 / 0.6 s the second 哒's tap (d - beat) can never fall inside together with the third's, nor the next
// group's first (d + 1.0 / 1.2): one candidate per group.
const int kMinValid = 4;
const float kSpreadWarnMs = 60;
const int kMinMs = -400, kMaxMs = 600;  // used when the settings slider is not there to tell its range

struct {
    bool ok, realF;
    Il2CppClass *AS, *Clip, *Single, *Setting, *Slider, *SM, *GI, *PC;
    const MethodInfo *dsp, *rate, *real, *clipCreate, *clipSetData, *setClip, *playSched, *stop, *ignoreVol,
        *setVolume, *listenerVol, *listenerVolGet, *saveFloat, *sliderGet, *sliderSet, *sliderMin, *sliderMax, *changeOffset,
        *settingStart, *clipFreq, *clipChannels, *clipSamples, *clipGetData, *tsl, *hideFlags;
    FieldInfo* giMain;
    int giOffset, setSlider, setValueText;
    Il2CppClass* AAS;  // AddressableAudioSource
    int aasKey, aasClip, setAudio1, setStart, setMono;
} C;

enum State { IDLE, RUNNING, RESULT };
State g_state = IDLE;
Handle g_root, g_card, g_src, g_clip, g_group, g_ring, g_dots[kGroups];
Handle g_loader;          // our AddressableAudioSource loading the game's clip (outside the settings screen)
bool g_clipIsGame = false;  // g_clip was made from the game's clip
double g_dsp0 = 0, g_clockOff = -1e9, g_clockAt = 0;
// the audio clock must run: on the emulator dspTime stood still while AudioListener.pause was on (no sound, the
// groups never came). Watch it: still after 0.5 s -> listener pause off again; still after 1.5 s -> give up.
double g_watchDsp = 0, g_watchReal = 0;
int g_watchStep = 0;
double g_taps[256];
int g_nTaps = 0;
float g_res[kGroups];    // ms, for the groups with g_resKind 1
int g_resKind[kGroups];  // 0 pending, 1 valid, 2 missed, 3 two taps
float g_ringT = 0;
int g_oldMs = 0, g_newMs = 0;
bool g_applied = false, g_settingOff = false;
char g_msg[600];

double realNow() { return !C.real ? 0 : C.realF ? (double)callm<float>(C.real) : callm<double>(C.real); }
double dspNow() { return C.dsp ? callm<double>(C.dsp) : 0; }

// the audio clock now, from the frame's real time (see the top)
double clockNow() {
    double r = realNow(), d = dspNow(), off = d - r;
    if (off > g_clockOff || r - g_clockAt > 2) {  // largest lately (re-taken every 2 s against drift)
        g_clockOff = off;
        g_clockAt = r;
    }
    return r + g_clockOff;
}

Obj* gameInfo() {
    Obj* gi = nullptr;
    if (C.giMain) il2cpp_field_static_get_value(C.giMain, &gi);
    return gi;
}
int settingMsNow() {
    Obj* gi = gameInfo();
    if (!gi || C.giOffset < 0) return 0;
    float s = fld<float>(gi, C.giOffset) * 1000;
    return (int)(s + (s < 0 ? -0.5f : 0.5f));
}
Obj* settingScreen() { return C.Setting ? findObjectOfType(C.Setting) : nullptr; }

// the setting to ms (5 ms steps): through the slider while the settings screen is open (its text and save follow),
// else SaveManagement + GameInformation as Setting.ChangeOffset does
int applyMs(int ms) {
    int lo = kMinMs, hi = kMaxMs;
    Obj* st = settingScreen();
    Obj* sl = st && C.setSlider >= 0 ? fld<Obj*>(st, C.setSlider) : nullptr;
    if (alive(sl) && C.sliderMin && C.sliderMax) {
        lo = (int)(callm<float>(C.sliderMin, sl) * 5);
        hi = (int)(callm<float>(C.sliderMax, sl) * 5);
    }
    int v = ms < 0 ? -((-ms + 2) / 5) : (ms + 2) / 5;  // nearest step
    if (v * 5 < lo) v = lo / 5;
    if (v * 5 > hi) v = hi / 5;
    if (alive(sl) && C.sliderSet && C.changeOffset) {
        callm<void>(C.sliderSet, sl, (float)v);
        callm<void>(C.changeOffset, st);
        LOG("calib: setting %+d ms through the settings slider (range %d..%d ms)", v * 5, lo, hi);
    } else {
        if (C.saveFloat) {
            void* a[] = {str("offset"), nullptr};
            float f = v / 200.f;
            a[1] = &f;
            invokeSafe(C.saveFloat, nullptr, a);
        }
        Obj* gi = gameInfo();
        if (gi && C.giOffset >= 0) fld<float>(gi, C.giOffset) = v / 200.f;
        LOG("calib: setting %+d ms saved (no settings screen open; kept in %d..%d ms)", v * 5, lo, hi);
    }
    return v * 5;
}

// ---- the sound: one clip with all 18 哒 ----
float beatTime(int g, int b) { return (float)(kLead + g * g_groupLen + b * g_beat); }

// the game's calibration clip: the settings screen's own (already loaded), else the one our loader brought in
Obj* gameClipNow() {
    if (!C.AAS || C.aasClip < 0) return nullptr;
    Obj* st = settingScreen();
    Obj* a = st && C.setAudio1 >= 0 ? fld<Obj*>(st, C.setAudio1) : nullptr;
    Obj* c = alive(a) ? fld<Obj*>(a, C.aasClip) : nullptr;
    if (alive(c)) return c;
    Obj* l = (Obj*)g_loader.get();
    c = alive(l) ? fld<Obj*>(l, C.aasClip) : nullptr;
    return alive(c) ? c : nullptr;
}
// outside the settings screen: an AddressableAudioSource of our own, its clipKey set while its GameObject is still
// inactive; activating it runs Awake, which loads that key (FACT asm Awake 0x1db7d20: clipKey != "" ->
// StartCoroutine(SetClip(clipKey)); playOnAwake false: it never plays)
void loadGameClip() {
    if (!C.AAS || C.aasKey < 0 || alive((Obj*)g_loader.get())) return;
    Obj* st = settingScreen();
    if (st && C.setAudio1 >= 0 && alive(fld<Obj*>(st, C.setAudio1))) return;  // the screen has it
    Obj* go = gameObject(newUI("PhiMeCalibClip", nullptr));
    if (!go) return;
    setActive(go, false);
    if (C.hideFlags) callm<void>(C.hideFlags, go, 32);
    Obj* a = addComponent(go, C.AAS);
    if (!a) {
        destroy(go);
        return;
    }
    fld<Il2CppString*>(a, C.aasKey) = str(kGameClipKey);
    setActive(go, true);
    g_loader.set(a);
    LOG("calib: loading the game's clip \"%s\"", kGameClipKey);
}
void dropLoader() {
    Obj* l = (Obj*)g_loader.get();
    if (alive(l)) destroy(gameObject(l));
    g_loader.clear();
}

// the game's clip six times back to back after kLead; false when it cannot be read
Obj* makeGameClip() {
    Obj* gc = gameClipNow();
    if (!gc || !C.clipFreq || !C.clipChannels || !C.clipSamples || !C.clipGetData || !C.clipCreate || !C.clipSetData)
        return nullptr;
    int f = callm<int>(C.clipFreq, gc), ch = callm<int>(C.clipChannels, gc), n = callm<int>(C.clipSamples, gc);
    if (f < 8000 || f > 192000 || ch < 1 || ch > 2 || n < f || n > f * 10) {
        LOG("calib: the game's clip looks odd (%d Hz, %d ch, %d samples): own ticks", f, ch, n);
        return nullptr;
    }
    Il2CppArray* src = newArray(C.Single, (uintptr_t)n * ch);
    bool ok = false;
    int at0 = 0;
    void* ga[] = {src, &at0};
    if (src) invokeObj(C.clipGetData, gc, ga, &ok);
    if (!ok) {
        LOG("calib: the game's clip cannot be read (GetData): own ticks");
        return nullptr;
    }
    int lead = (int)(kLead * f);
    int frames = lead + kGroups * n + f / 2;
    bool stream = false;
    void* ca[] = {str("PhiMeCalibGame"), &frames, &ch, &f, &stream};
    Obj* clip = invokeObj(C.clipCreate, nullptr, ca, &ok);
    if (!ok || !clip) return nullptr;
    Il2CppArray* arr = newArray(C.Single, (uintptr_t)frames * ch);
    if (!arr) return nullptr;
    float* d = (float*)arrayData(arr);
    const float* s = (const float*)arrayData(src);
    memset(d, 0, sizeof(float) * frames * ch);
    for (int g = 0; g < kGroups; g++) memcpy(d + (size_t)(lead + g * n) * ch, s, sizeof(float) * n * ch);
    int at = 0;
    void* sa[] = {arr, &at};
    invokeObj(C.clipSetData, clip, sa, &ok);
    if (!ok) return nullptr;
    g_beat = kGameBeat;
    g_groupLen = (double)n / f;
    LOG("calib: the game's clip x%d (%.3f s each, %d Hz, %d ch)", kGroups, g_groupLen, f, ch);
    return clip;
}

Obj* makeClip() {
    if (!C.clipCreate || !C.clipSetData) return nullptr;
    g_beat = kSynthBeat;
    g_groupLen = kSynthGroup;
    int sr = C.rate ? callm<int>(C.rate) : 44100;
    if (sr < 8000 || sr > 192000) sr = 44100;
    double len = beatTime(kGroups - 1, 2) + 1.0;
    int frames = (int)(len * sr), ch = 1;
    bool stream = false, ok;
    void* ca[] = {str("PhiMeCalib"), &frames, &ch, &sr, &stream};
    Obj* clip = invokeObj(C.clipCreate, nullptr, ca, &ok);
    if (!ok || !clip) return nullptr;
    Il2CppArray* arr = newArray(C.Single, frames);
    if (!arr) return nullptr;
    float* d = (float*)arrayData(arr);
    memset(d, 0, sizeof(float) * frames);
    // a 哒: a short pitched knock, sharp onset (the sample at the beat time is the attack), ~70 ms
    for (int g = 0; g < kGroups; g++)
        for (int b = 0; b < 3; b++) {
            int at = (int)(beatTime(g, b) * sr + 0.5);
            float f = b == 2 ? 1568.f : 1046.5f, amp = b == 2 ? 0.75f : 0.55f;  // the third: G6, louder
            int n = (int)(0.07f * sr);
            // (no sinf / expf in the build: sines by rotating a phasor, the decay by a constant factor per sample)
            const double mul[3] = {1, 2, 3.01}, gain[3] = {1, 0.35, 0.15};
            // (one struct per oscillator: a loop filling re[] with 1.0 became memset_pattern16, missing on iOS)
            struct Osc {
                double re, im, cr, ci;
            } o[3];
            for (int h = 0; h < 3; h++) {
                double w = 6.283185307179586 * f * mul[h] / sr;  // < 0.7 rad: the series is plenty
                double w2 = w * w;
                o[h].cr = 1 - w2 / 2 + w2 * w2 / 24 - w2 * w2 * w2 / 720;
                o[h].ci = w * (1 - w2 / 6 + w2 * w2 / 120 - w2 * w2 * w2 / 5040);
                o[h].re = o[h].cr;  // starts one step in: sin(w), cos(w)
                o[h].im = o[h].ci;
            }
            double env = 1, decay = 1 - 1.0 / (0.018 * sr);  // e^(-t / 18 ms), close enough per sample
            int attack = sr / 2000;
            for (int i = 0; i < n && at + i < frames; i++) {
                double s = 0;
                for (int h = 0; h < 3; h++) {
                    Osc& q = o[h];
                    s += gain[h] * q.im;
                    double r2 = q.re * q.cr - q.im * q.ci;
                    q.im = q.re * q.ci + q.im * q.cr;
                    q.re = r2;
                }
                double a = i < attack ? (double)i / attack : 1;
                d[at + i] += (float)(amp * a * env * s * 0.66);
                env *= decay;
            }
        }
    int at = 0;
    void* sa[] = {arr, &at};
    invokeObj(C.clipSetData, clip, sa, &ok);
    if (!ok) return nullptr;
    return clip;
}

// ---- UI ----
const int C_CLAY = 0xD97757, C_TEXT = 0x141413, C_MUTED = 0x87867F, C_LINE = 0xE8E6DC, C_CARD = 0xFAF9F5,
          C_OK = 0xD97757, C_BAD = 0xE3A08F, C_PEND = 0xDDDAD0;
const float kW = 920, kH = 600;

void build();
void closeCard(void*);
void onStart(void*);
void onStop(void*);
void onUndo(void*);

Obj* button(Obj* parent, const char* s, bool primary, Vec2 pos, float w, NativeCallback cb) {
    Obj* b = image(parent, "btn", SPR_ROUND, primary ? rgb(C_CLAY) : rgb(C_LINE), Vec2{0.5f, 0.5f}, pos, Vec2{w, 64},
                   32, true);
    text(rt(b), s, 24, primary ? rgb(0xFFFFFF) : rgb(C_TEXT), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f},
         Vec2{0, 0}, Vec2{w - 20, 64});
    onClick(gameObject(b), b, cb, nullptr);
    return b;
}

void paintDots() {
    for (int g = 0; g < kGroups; g++) {
        Obj* d = (Obj*)g_dots[g].get();
        if (!alive(d)) continue;
        int k = g_resKind[g];
        uiTint(d, rgb(k == 1 ? C_OK : k >= 2 ? C_BAD : C_PEND), false);
    }
}

void build() {
    Obj* root = (Obj*)g_root.get();
    if (!alive(root)) return;
    Obj* old = (Obj*)g_card.get();
    if (alive(old)) destroy(gameObject(old));
    for (auto& h : g_dots) h.clear();
    g_group.clear();
    g_ring.clear();
    Obj* card = image(root, "card", SPR_ROUND, rgb(C_CARD), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{kW, kH}, 28, true);
    g_card.set(card);
    Obj* c = rt(card);
    text(c, T("调延迟", "Latency calibration"), 34, rgb(C_TEXT), MiddleLeft, true, Vec2{0, 1}, Vec2{0, 1},
         Vec2{48, -40}, Vec2{kW - 96, 48});
    // the six groups
    float dx = 56, x0 = -dx * (kGroups - 1) / 2;
    for (int g = 0; g < kGroups; g++) {
        Obj* d = image(c, "dot", SPR_CIRCLE, rgb(C_PEND), Vec2{0.5f, 1}, Vec2{x0 + dx * g, -150}, Vec2{30, 30});
        g_dots[g].set(d);
    }
    paintDots();
    const float bodyY = -200, bodyH = 250;
    if (g_state == IDLE) {
        Obj* t = text(c,
                      T("点「开始」后会播放 6 组游戏设置里的「哒 哒 哒」，每组的第三声最重。\n请在每组第三声「哒」响起时点一下屏幕（哪里都行）。"
                        "跟着每一声都点也可以，只算第三下。\n\n请戴上平时打歌用的耳机，在安静的地方测。测完会自动把音频延迟设成 6 次的平均值。",
                        "Start plays 6 groups of the game's own \"tick tick TICK\"; the third is the strongest.\nTap the screen "
                        "(anywhere) on every third tick. Tapping along with all three is fine: only the third counts.\n\nUse "
                        "the headphones you play with, somewhere quiet. The audio latency is then set to the mean of the 6 taps."),
                      23, rgb(C_TEXT), UpperLeft, false, Vec2{0.5f, 1}, Vec2{0.5f, 1}, Vec2{0, bodyY}, Vec2{kW - 96, bodyH});
        setTextWrap(t, true);
        button(c, T("取消", "Cancel"), false, Vec2{-150, -kH / 2 + 60}, 240, closeCard);
        button(c, T("开始", "Start"), true, Vec2{150, -kH / 2 + 60}, 240, onStart);
    } else if (g_state == RUNNING) {
        Obj* ring = image(c, "ring", SPR_CIRCLE, rgb(C_CLAY, 0), Vec2{0.5f, 0.5f}, Vec2{0, -40}, Vec2{150, 150});
        g_ring.set(ring);
        Obj* gt = text(c, "", 40, rgb(C_TEXT), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, -40},
                       Vec2{kW - 96, 60});
        g_group.set(gt);
        text(c, T("在第三声「哒」时点击屏幕", "Tap on the third tick"), 24, rgb(C_MUTED), MiddleCenter, false,
             Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, -140}, Vec2{kW - 96, 40});
        button(c, T("停止", "Stop"), false, Vec2{0, -kH / 2 + 60}, 240, onStop);
    } else {
        Obj* t = text(c, g_msg, 23, rgb(C_TEXT), UpperLeft, false, Vec2{0.5f, 1}, Vec2{0.5f, 1}, Vec2{0, bodyY},
                      Vec2{kW - 96, bodyH});
        setTextWrap(t, true);
        if (g_applied) {
            button(c, T("撤销", "Undo"), false, Vec2{-270, -kH / 2 + 60}, 220, onUndo);
            button(c, T("重测", "Again"), false, Vec2{0, -kH / 2 + 60}, 220, onStart);
            button(c, T("完成", "Done"), true, Vec2{270, -kH / 2 + 60}, 220, closeCard);
        } else {
            button(c, T("关闭", "Close"), false, Vec2{-150, -kH / 2 + 60}, 240, closeCard);
            button(c, T("重测", "Again"), true, Vec2{150, -kH / 2 + 60}, 240, onStart);
        }
    }
}

int g_gapCheck = -1;  // frame at which to log how far the settings preview's clock is from where it pulls to
double g_gapBefore = 0;
// how far Setting.nowTime is behind the time it is pulled to (see quietOn); -1e9 when it cannot be read
double previewGap() {
    Obj* st = settingScreen();
    int oNow = C.Setting ? fieldOffset(C.Setting, "nowTime") : -1, oLast = C.Setting ? fieldOffset(C.Setting, "_lastFrameDspTime") : -1;
    if (!alive(st) || oNow < 0 || oLast < 0 || C.setMono < 0 || !C.tsl) return -1e9;
    return fld<double>(st, oLast) + (callm<float>(C.tsl) - fld<double>(st, C.setMono)) - fld<double>(st, oNow);
}
void gapCheck() {
    if (g_gapCheck < 0 || frameCount() < g_gapCheck) return;
    g_gapCheck = -1;
    double g = previewGap();
    if (g > -1e8)
        LOG("calib: settings preview clock %.3f s behind its target after resuming, %.3f s before the pause (before "
            "1.5.86 it gained the whole paused time)", g, g_gapBefore);
}

void quietOn(bool on) {
    // everything else silent: the listener's volume to 0 (our source ignores it). NOT AudioListener.pause: on the
    // emulator that stopped the audio clock (dspTime) itself.
    static float saved = -1;
    if (on && C.listenerVol && C.listenerVolGet && saved < 0) {
        saved = callm<float>(C.listenerVolGet);
        callm<void>(C.listenerVol, 0.f);
    } else if (!on && C.listenerVol && saved >= 0) {
        callm<void>(C.listenerVol, saved);
        saved = -1;
    }
    // The settings screen's preview (hit sounds on its own beat) is switched off, and its clock frozen with it. FACT
    // asm Setting.PlayFx 0x1d98168: dspTime(field) = AudioSettings.dspTime - _startTime; nowTime += deltaTime, then
    // pulled towards _lastFrameDspTime + (timeSinceLevelLoad - _lastFrameMonoTime) by min(deltaTime * 0.192, 1) of
    // the gap; numOfBeat / naTime (PlayNaFx) move one beat per frame. Left alone, the paused seconds made a gap: the
    // preview raced and slowed down, and hit sounds came one per frame until it caught up (1.5.85). So on resume
    // _startTime and _lastFrameMonoTime move by the paused time: every clock it reads goes on where it stopped.
    static double offDsp = 0;
    static float offMono = 0;
    Obj* st = settingScreen();
    if (on && alive(st)) {
        g_gapBefore = previewGap();
        setEnabled(st, false);
        g_settingOff = true;
        offDsp = dspNow();
        offMono = C.tsl ? callm<float>(C.tsl) : 0;
    } else if (!on && g_settingOff) {
        if (alive(st)) {
            double dd = dspNow() - offDsp;
            double dm = C.tsl ? callm<float>(C.tsl) - offMono : dd;
            if (C.setStart >= 0 && dd > 0 && fld<double>(st, C.setStart) > -99) fld<double>(st, C.setStart) += dd;
            if (C.setMono >= 0 && dm > 0) fld<double>(st, C.setMono) += dm;
            setEnabled(st, true);
            g_gapCheck = frameCount() + 5;
            LOG("calib: settings preview back, its clock moved on by %.2f s (audio) / %.2f s (frames)", dd, dm);
        }
        g_settingOff = false;
    }
}

void stopSound() {
    Obj* s = (Obj*)g_src.get();
    if (alive(s) && C.stop) callm<void>(C.stop, s);
}

void onStart(void*) {
    Obj* src = (Obj*)g_src.get();
    Obj* clip = (Obj*)g_clip.get();
    if (!alive(clip) || !g_clipIsGame) {  // the game's clip whenever it is there (it may load after the first try)
        Obj* gclip = makeGameClip();
        if (gclip) {
            clip = gclip;
            g_clipIsGame = true;
            g_clip.set(clip);
        } else if (!alive(clip)) {
            clip = makeClip();
            g_clipIsGame = false;
            if (clip) g_clip.set(clip);
            LOG("calib: own ticks (the game's clip is not there%s)", alive((Obj*)g_loader.get()) ? " yet" : "");
        }
    }
    if (!alive(src) || !alive(clip) || !C.playSched) {
        LOG("calib: cannot play (source %d, clip %d, PlayScheduled %d)", alive(src), alive(clip), C.playSched != nullptr);
        saveMessage(T("调延迟", "Latency calibration"), T("播放不了提示音，没法测。", "The ticks cannot be played here."));
        return;
    }
    for (int g = 0; g < kGroups; g++) g_resKind[g] = 0;
    g_nTaps = 0;
    g_applied = false;
    quietOn(true);
    callm<void>(C.setClip, src, clip);
    g_clockOff = -1e9;
    clockNow();
    g_dsp0 = dspNow() + 0.35;
    g_watchDsp = dspNow();
    g_watchReal = realNow();
    g_watchStep = 0;
    callm<void>(C.playSched, src, g_dsp0);
    g_state = RUNNING;
    build();
    LOG("calib: started (dsp %.3f, clock offset %.4f)", g_dsp0, g_clockOff);
}

void finish() {
    stopSound();
    quietOn(false);
    float v[kGroups];
    int n = 0, missed = 0, doubled = 0;
    for (int g = 0; g < kGroups; g++) {
        double third = g_dsp0 + beatTime(g, 2);
        int cand = 0;
        double d = 0;
        for (int i = 0; i < g_nTaps; i++) {
            double x = g_taps[i] - third;
            if (x >= kWinLo && x <= kWinHi) {
                cand++;
                d = x;
            }
        }
        if (cand == 1) {
            g_resKind[g] = 1;
            g_res[g] = (float)(d * 1000);
            v[n++] = g_res[g];
        } else if (cand == 0) {
            g_resKind[g] = 2;
            missed++;
        } else {
            g_resKind[g] = 3;
            doubled++;
        }
    }
    int m = 0;
    char list[160] = "";
    for (int g = 0; g < kGroups; g++) {
        if (g_resKind[g] == 1) m += snprintf(list + m, sizeof list - m, m ? " / %+.0f" : "%+.0f", g_res[g]);
        else m += snprintf(list + m, sizeof list - m, m ? " / %s" : "%s", g_resKind[g] == 2 ? T("漏", "miss") : T("多", "2x"));
        if (m >= (int)sizeof list) break;
    }
    g_state = RESULT;
    g_oldMs = settingMsNow();
    if (n < kMinValid) {
        snprintf(g_msg, sizeof g_msg,
                 T("有效的只有 %d 次（漏点 %d 组，同一组点了两下 %d 组），至少要 %d 次，请重测。\n\n每组：%s ms",
                   "Only %d valid taps (%d groups missed, %d tapped twice); %d are needed: please try again.\n\nGroups: %s ms"),
                 n, missed, doubled, kMinValid, list);
        LOG("calib: %d valid (%d missed, %d doubled): not applied; groups %s", n, missed, doubled, list);
        build();
        return;
    }
    float sum = 0, lo = v[0], hi = v[0];
    for (int i = 0; i < n; i++) {
        sum += v[i];
        lo = v[i] < lo ? v[i] : lo;
        hi = v[i] > hi ? v[i] : hi;
    }
    float mean = sum / n, spread = hi - lo;
    g_newMs = applyMs((int)(mean + (mean < 0 ? -0.5f : 0.5f)));
    g_applied = true;
    int k = snprintf(g_msg, sizeof g_msg,
                     T("%d 次有效，平均 %+.1f ms，极差 %.0f ms。\n音频延迟已从 %+d ms 改为 %+d ms。\n\n每组：%s ms",
                       "%d valid taps, mean %+.1f ms, spread %.0f ms.\nAudio latency changed from %+d ms to %+d ms.\n\nGroups: %s ms"),
                     n, mean, spread, g_oldMs, g_newMs, list);
    if (spread > kSpreadWarnMs && k < (int)sizeof g_msg)
        snprintf(g_msg + k, sizeof g_msg - k,
                 T("\n\n极差偏大（超过 %.0f ms），几次点得不太一致，建议重测一次。", "\n\nThe spread is wide (over %.0f ms): the taps "
                   "were not very even, a retest is suggested."),
                 kSpreadWarnMs);
    LOG("calib: %d valid, mean %+.1f ms, spread %.0f ms, groups %s; setting %+d -> %+d ms", n, mean, spread, list,
        g_oldMs, g_newMs);
    build();
}

void onStop(void*) {
    stopSound();
    quietOn(false);
    g_state = IDLE;
    build();
    LOG("calib: stopped by the player");
}
void onUndo(void*) {
    int back = applyMs(g_oldMs);
    g_applied = false;
    snprintf(g_msg, sizeof g_msg, T("已改回 %+d ms。", "Back to %+d ms."), back);
    build();
}
void closeCard(void*) {
    stopSound();
    if (g_state == RUNNING) quietOn(false);
    g_state = IDLE;
    Obj* root = (Obj*)g_root.get();
    if (alive(root)) uiFadeAway(root);
    g_root.clear();
    g_card.clear();
    g_src.clear();
    dropLoader();
}

void frame(void*) {
    gapCheck();
    Obj* root = (Obj*)g_root.get();
    if (!root) return;
    if (!alive(root)) {  // the scene went away under us
        if (g_settingOff || g_state == RUNNING) quietOn(false);
        dropLoader();
        g_root.clear();
        g_state = IDLE;
        return;
    }
    if (g_state != RUNNING) return;
    if (g_watchStep < 2) {  // the audio clock watch (see g_watchDsp)
        double d = dspNow(), r = realNow();
        if (d > g_watchDsp + 0.001) {
            if (g_watchStep >= 0) LOG("calib: audio clock runs (%.3f s after start)", r - g_watchReal);
            g_watchStep = 2;
        } else if (g_watchStep == 0 && r - g_watchReal > 0.5) {
            g_watchStep = 1;
            LOG("calib: audio clock stands still 0.5 s after start");
        } else if (g_watchStep == 1 && r - g_watchReal > 1.5) {
            g_watchStep = 2;
            LOG("calib: audio clock (dspTime %.3f) does not run at all: stopped", d);
            stopSound();
            quietOn(false);
            g_state = RESULT;
            g_applied = false;
            snprintf(g_msg, sizeof g_msg, "%s",
                     T("这台设备的音频时钟没有在走，没法测。请把日志发给作者。",
                       "The audio clock of this device does not run, so it cannot measure. Please send the log."));
            build();
            return;
        }
    }
    double now = clockNow();
    TouchInfo t[10];
    int n = touches(t, 10);
    for (int i = 0; i < n; i++)
        if (t[i].phase == 0 && g_nTaps < 256) {
            g_taps[g_nTaps++] = now;
            g_ringT = 0.25f;
        }
    Obj* ring = (Obj*)g_ring.get();
    if (alive(ring)) {
        g_ringT = g_ringT > 0 ? g_ringT - 1 / 60.f : 0;
        setColor(ring, rgb(C_CLAY, g_ringT > 0 ? g_ringT * 1.6f : 0));
    }
    // the group number: the group whose first 哒 is next or sounding (no beat cue)
    double t0 = now - g_dsp0;
    int g = (int)((t0 - kLead + 0.5) / g_groupLen);
    g = g < 0 ? 0 : g >= kGroups ? kGroups - 1 : g;
    Obj* gt = (Obj*)g_group.get();
    char b[48];
    snprintf(b, sizeof b, T("第 %d / %d 组", "Group %d / %d"), g + 1, kGroups);
    if (alive(gt)) setText(gt, b);
    // groups whose window is over: their dot
    for (int k = 0; k < kGroups; k++) {
        if (g_resKind[k] || t0 < beatTime(k, 2) + kWinHi + 0.05) continue;
        double third = g_dsp0 + beatTime(k, 2);
        int cand = 0;
        for (int i = 0; i < g_nTaps; i++) {
            double x = g_taps[i] - third;
            cand += x >= kWinLo && x <= kWinHi;
        }
        g_resKind[k] = cand == 1 ? 1 : cand == 0 ? 2 : 3;
        paintDots();
    }
    if (t0 > beatTime(kGroups - 1, 2) + kWinHi + 0.3) finish();
}

typedef void (*SettingStartFn)(Obj*, const MethodInfo*);
SettingStartFn orig_SettingStart;
Handle g_setBtn;
void onSettingBtn(void*) { calibOpen(); }
void hk_SettingStart(Obj* self, const MethodInfo* m) {
    orig_SettingStart(self, m);
    // a pill to the LEFT of the latency value ("+5ms" text, right-aligned in its 200-wide rect), in the free space
    // after the "Chart Offset" label (emulator screenshot: right of the value the panel's slanted mask cuts it off)
    Obj* vt = C.setValueText >= 0 ? fld<Obj*>(self, C.setValueText) : nullptr;
    if (!alive(vt)) {
        LOG("calib: settings screen without its latency text: no button there");
        return;
    }
    Obj* p = rt(vt);
    const char* s = T("自动测", "Calibrate");
    float w = textWidth(s, 26, true) + 44;
    Obj* b = image(p, "PhiMeCalib", SPR_ROUND, rgb(C_CLAY), Vec2{0, 0.5f}, Vec2{-16 - w / 2, 0}, Vec2{w, 54}, 27, true);
    text(rt(b), s, 26, rgb(0xFFFFFF), MiddleCenter, true, Vec2{0.5f, 0.5f}, Vec2{0.5f, 0.5f}, Vec2{0, 0},
         Vec2{w, 54});
    onClick(gameObject(b), b, onSettingBtn, nullptr);
    g_setBtn.set(b);
    Rect r{0, 0, 0, 0};
    rectOf(p, &r);
    LOG("calib: settings button made beside the latency text (%.0fx%.0f)", r.w, r.h);
}

}  // namespace

void calibOpen() {
    if (!C.ok) {
        saveMessage(T("调延迟", "Latency calibration"), T("这个版本的游戏里用不了。", "Not available in this game version."));
        return;
    }
    if (C.PC && findObjectOfType(C.PC)) {
        saveMessage(T("调延迟", "Latency calibration"), T("打歌时不能调，请退出关卡再来。", "Not during a level."));
        return;
    }
    if (alive((Obj*)g_root.get())) return;
    Obj* root = overlayCanvas("PhiMeCalib", 32500, kH + 80);
    if (!root) return;
    g_root.set(root);
    image(root, "dim", SPR_SOLID, rgb(0x000000, 0.45f), Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{4000, 4000}, 0, true);
    Obj* go = gameObject(root);
    Obj* src = C.AS ? addComponent(go, C.AS) : nullptr;
    if (alive(src)) {
        if (C.ignoreVol) callm<void>(C.ignoreVol, src, true);
        if (C.setVolume) callm<void>(C.setVolume, src, 1.f);
        g_src.set(src);
    }
    g_state = IDLE;
    build();
    loadGameClip();  // (while the player reads the card)
    LOG("calib: opened (setting %+d ms, settings screen %d)", settingMsNow(), settingScreen() != nullptr);
}

bool calibInstall() {
    C.AS = findClass("UnityEngine", "AudioSource");
    C.Clip = findClass("UnityEngine", "AudioClip");
    C.Single = findClass("System", "Single");
    C.Setting = findClass("", "Setting");
    C.Slider = findClass("UnityEngine.UI", "Slider");
    C.SM = findClass("", "SaveManagement");
    C.GI = findClass("", "GameInformation");
    C.PC = findClass("", "ProgressControl");
    Il2CppClass* AS = findClass("UnityEngine", "AudioSettings");
    Il2CppClass* AL = findClass("UnityEngine", "AudioListener");
    Il2CppClass* Time = findClass("UnityEngine", "Time");
    C.dsp = AS ? findMethod(AS, "get_dspTime", 0) : nullptr;
    C.rate = AS ? findMethod(AS, "get_outputSampleRate", 0) : nullptr;
    C.real = Time ? findMethod(Time, "get_realtimeSinceStartupAsDouble", 0) : nullptr;
    if (!C.real && Time) {  // stripped in some builds: the float one (60 us steps after 1000 s: fine here)
        C.real = findMethod(Time, "get_realtimeSinceStartup", 0);
        C.realF = C.real != nullptr;
    }
    C.clipCreate = C.Clip ? findMethod(C.Clip, "Create", 5) : nullptr;
    C.clipSetData = C.Clip ? findMethod(C.Clip, "SetData", 2, IL2CPP_TYPE_SZARRAY) : nullptr;
    C.setClip = C.AS ? findMethod(C.AS, "set_clip", 1) : nullptr;
    C.playSched = C.AS ? findMethod(C.AS, "PlayScheduled", 1) : nullptr;
    C.stop = C.AS ? findMethod(C.AS, "Stop", 0) : nullptr;
    C.ignoreVol = C.AS ? findMethod(C.AS, "set_ignoreListenerVolume", 1) : nullptr;
    C.setVolume = C.AS ? findMethod(C.AS, "set_volume", 1) : nullptr;
    C.listenerVol = AL ? findMethod(AL, "set_volume", 1) : nullptr;
    C.listenerVolGet = AL ? findMethod(AL, "get_volume", 0) : nullptr;
    C.saveFloat = C.SM ? findMethod(C.SM, "SaveFloat", 2) : nullptr;
    C.sliderGet = C.Slider ? findMethod(C.Slider, "get_value", 0) : nullptr;
    C.sliderSet = C.Slider ? findMethod(C.Slider, "set_value", 1) : nullptr;
    C.sliderMin = C.Slider ? findMethod(C.Slider, "get_minValue", 0) : nullptr;
    C.sliderMax = C.Slider ? findMethod(C.Slider, "get_maxValue", 0) : nullptr;
    C.changeOffset = C.Setting ? findMethod(C.Setting, "ChangeOffset", 0) : nullptr;
    C.settingStart = C.Setting ? findMethod(C.Setting, "Start", 0) : nullptr;
    C.giMain = C.GI ? il2cpp_class_get_field_from_name(C.GI, "_main") : nullptr;
    C.giOffset = C.GI ? fieldOffset(C.GI, "offset") : -1;
    C.setSlider = C.Setting ? fieldOffset(C.Setting, "offsetSlider") : -1;
    C.setValueText = C.Setting ? fieldOffset(C.Setting, "OffsetValueText") : -1;
    C.setAudio1 = C.Setting ? fieldOffset(C.Setting, "audioSource1") : -1;
    C.setStart = C.Setting ? fieldOffset(C.Setting, "_startTime") : -1;
    C.setMono = C.Setting ? fieldOffset(C.Setting, "_lastFrameMonoTime") : -1;
    C.AAS = findClass("", "AddressableAudioSource");
    C.aasKey = C.AAS ? fieldOffset(C.AAS, "clipKey") : -1;
    C.aasClip = C.AAS ? fieldOffset(C.AAS, "clipFile") : -1;
    C.clipFreq = C.Clip ? findMethod(C.Clip, "get_frequency", 0) : nullptr;
    C.clipChannels = C.Clip ? findMethod(C.Clip, "get_channels", 0) : nullptr;
    C.clipSamples = C.Clip ? findMethod(C.Clip, "get_samples", 0) : nullptr;
    C.clipGetData = C.Clip ? findMethod(C.Clip, "GetData", 2, IL2CPP_TYPE_SZARRAY) : nullptr;
    C.tsl = Time ? findMethod(Time, "get_timeSinceLevelLoad", 0) : nullptr;
    C.hideFlags = findMethod(findClass("UnityEngine", "Object"), "set_hideFlags", 1);
    C.ok = C.dsp && C.real && C.clipCreate && C.clipSetData && C.setClip && C.playSched && C.AS && C.Single &&
           C.giMain && C.giOffset >= 0;
    if (C.ok) onEveryFrame(frame);
    if (C.ok && C.settingStart) hookMethod(C.settingStart, (void*)hk_SettingStart, &orig_SettingStart);
    LOG("calib: %s (dsp %d real %d%s clip %d/%d source %d/%d single %d gi %d/%d; listener volume %d, save %d, slider "
        "%d, settings button %d)",
        C.ok ? "ready" : "NOT available", C.dsp != nullptr, C.real != nullptr, C.realF ? " (float)" : "",
        C.clipCreate != nullptr, C.clipSetData != nullptr, C.setClip != nullptr, C.playSched != nullptr,
        C.Single != nullptr, C.giMain != nullptr, C.giOffset, C.listenerVol && C.ignoreVol, C.saveFloat != nullptr,
        C.sliderSet != nullptr, orig_SettingStart != nullptr);
    return C.ok;
}
