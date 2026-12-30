// 冰冰冰模式: the 1.6.0 easter egg. 关于 ends with a garbled switch (only 模 readable) that shows on; it shakes back
// when tapped, three quick taps turn it off = the egg ON. Then in Petrichor every hit sound is a 冰 at the pitch of
// the song's main line at that note (tap / hold / drag; a flick plays the wow as it is). A finished play of Petrichor
// with the egg (the result screen) makes the switch readable for good.
//
// Data (tools/egg/make_egg.py, embedded by assets.cpp when assets/egg/egg.bin exists, never in git): the main line's
// onsets (ms, MIDI pitch) from the fan MIDI by Uaaaaak / 으엑희 aligned to the song, and the three 冰 samples.
// Sounds: one AudioClip (+ NativeAudio pointer) per sample and semitone, made once at the first egg level; right
// before hitsound.cpp plays a note's sound, its slot of SEPlayer's tables is pointed at the clip of that pitch
// (skinsound.cpp). The game's own 7 / 8 / 9 calls are dropped while the egg runs (hitsound.cpp), as for 正解音.
// 1.5.61: the game's 打击音效 is forced on at full volume for the level, and the main line's 3 s gap at 1:48 plays a
// clip the user picked (sped up to fit), through slot 9 like a hit sound.
#include "mod.h"
#include "practice.h"
#include "audiodec.h"

using namespace il2cpp;
using namespace unity;

const uint8_t* eggData(size_t* n);  // assets.cpp
Obj* skinSoundMakeClip(const char* name, const float* samples, int frames, int rate, Obj** ptrOut);
bool skinSoundSlotSet(int index, Obj* clip, Obj* ptr);
bool skinSoundSlotsRefresh();
void skinSoundSlotsRestore();

static const int kLo = 0, kHi = 128;  // the main line's own pitches, as they are (no octave folding)

static struct {
    bool parsed, ok;
    int n;
    const uint8_t* notes;  // n x {u32 ms, u8 midi, pad}
    float base[3];
    int rate[3], frames[3];
    const short* pcm[3];
    const short* cue;  // optional: a clip played once at cueMs (song time)
    int cueMs, cueRate, cueFrames;
    const uint8_t* ice;  // optional: 3 x iceW x iceH RGBA (bottom row first): white (V..F), blue (FC), gold (AP)
    int iceW, iceH;
} D;

static Handle g_clip[3][kHi - kLo], g_ptr[3][kHi - kLo], g_cueClip, g_cuePtr;
// the game's 打击音效 switch and volume (GameInformation._main.hitFxIsOn / HitFXVol, read by SEPlayer.PlayHit /
// PlayUnityFx on every hit sound: FACT asm 4.0.1.2) are forced on and to full for an egg level, then put back
static bool g_fxSaved = false, g_fxWasOn = false;
static float g_fxWasVol = 1;
static void cueVolume(bool cue);
static bool g_built = false, g_active = false, g_level = false;
static int g_sounded = 0;

static uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static bool parse() {
    if (D.parsed) return D.ok;
    D.parsed = true;
    size_t size = 0;
    const uint8_t* b = eggData(&size);
    if (!b || size < 16 || memcmp(b, "PMEGG1", 6)) return false;
    const uint8_t *p = b + 8, *end = b + size;
    D.n = (int)rd32(p);
    p += 4;
    if (D.n <= 0 || (size_t)(end - p) < (size_t)D.n * 8) return false;
    D.notes = p;
    p += (size_t)D.n * 8;
    for (int i = 0; i < 3; i++) {
        if (end - p < 12) return false;
        uint32_t f = rd32(p);
        memcpy(&D.base[i], &f, 4);
        D.rate[i] = (int)rd32(p + 4);
        D.frames[i] = (int)rd32(p + 8);
        p += 12;
        if (D.frames[i] <= 0 || D.rate[i] < 8000 || (size_t)(end - p) < (size_t)D.frames[i] * 2) return false;
        D.pcm[i] = (const short*)p;  // (2-aligned: everything before is a multiple of 4)
        p += (size_t)D.frames[i] * 2;
    }
    if (end - p >= 16 && !memcmp(p, "CUE1", 4)) {  // the clip for the main line's gap at 1:48
        D.cueMs = (int)rd32(p + 4);
        D.cueRate = (int)rd32(p + 8);
        D.cueFrames = (int)rd32(p + 12);
        p += 16;
        if (D.cueRate >= 8000 && D.cueFrames > 0 && (size_t)(end - p) >= (size_t)D.cueFrames * 2) {
            D.cue = (const short*)p;
            p += (size_t)D.cueFrames * 2;
        }
    }
    if (end - p >= 12 && !memcmp(p, "ICE1", 4)) {  // the result grade: white / blue / gold ice cubes, RGBA
        int w = (int)rd32(p + 4), h = (int)rd32(p + 8);
        p += 12;
        if (w > 0 && h > 0 && w <= 1024 && h <= 1024 && (size_t)(end - p) >= (size_t)w * h * 4 * 3)
            D.iceW = w, D.iceH = h, D.ice = p;
    }
    D.ok = true;
    LOG("egg: %d main-line notes, samples %d / %d / %d frames, cue %s at %d ms, ice grade %s", D.n, D.frames[0],
        D.frames[1], D.frames[2], D.cue ? "yes" : "no", D.cueMs, D.ice ? "yes" : "no");
    return true;
}

bool eggAvailable() { return parse(); }
bool eggOn() { return prefGetInt("PhiMeMod.iceEgg", 0) != 0; }
bool eggDone() { return prefGetInt("PhiMeMod.iceDone", 0) != 0; }
void eggSetOn(bool on) {
    prefSetInt("PhiMeMod.iceEgg", on ? 1 : 0);
    prefSave();
    LOG("egg: %s", on ? "on" : "off");
}
bool eggActive() { return g_active; }

// the main line's pitch at song time t (s), exactly as transcribed: the last onset at or before t + 25 ms (egg.bin's
// onsets are on the charts' grid; 80 % of the notes land within 8 ms of one, the rest between two: the one sounding)
static int pitchAt(float t) {
    int ms = (int)(t * 1000) + 25;
    int lo = 0, hi = D.n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if ((int)rd32(D.notes + (size_t)mid * 8) <= ms) lo = mid + 1;
        else hi = mid;
    }
    int i = lo > 0 ? lo - 1 : 0;
    return D.notes[(size_t)i * 8 + 4] & 127;
}

static bool build() {
    if (g_built) return true;
    int made = 0, needHits = 0, haveHits = 0, maxFrames = 0;
    bool used[kHi - kLo] = {};  // only the pitches the main line has (30 .. 105 for Petrichor)
    for (int i = 0; i < D.n; i++) used[D.notes[(size_t)i * 8 + 4] & 127] = true;
    for (int s = 0; s < 3; s++) {
        int f = D.rate[s] * 3 / 2;  // a low pitch stretches the sample: every clip is cut at 1.5 s (faded out)
        if (f > maxFrames) maxFrames = f;
    }
    float* buf = (float*)malloc(sizeof(float) * maxFrames);
    if (!buf) {
        LOG("egg: clip buffer allocation failed (%d frames)", maxFrames);
        return false;
    }
    static const char* const names[3] = {"PhiMeIceTap", "PhiMeIceDrag", "PhiMeIceFlick"};
    // (user, 1.5.60: tap / hold AND drag (the sigh before) = the 冰 at the main line's pitch; flick = the wow at its
    // own pitch: sample 0 for every pitch, sample 2 once as it is, sample 1 unused)
    for (int s = 0; s < 3; s += 2) {
        for (int p = kLo; p < kHi; p++) {
            if (s == 0 ? !used[p - kLo] : p != kLo) continue;
            needHits++;
            if (g_clip[s][p - kLo].h && alive((Obj*)g_clip[s][p - kLo].get())) {
                haveHits++;
                continue;
            }
            // pitch by resampling: read the sample `ratio` times faster
            float semis = s == 0 ? p - D.base[s] : 0;
            float ratio = 1;
            // 2^(semis / 12) without libm: whole octaves, then a 12th-root table
            static const float kSemi[12] = {1.f, 1.0594631f, 1.1224620f, 1.1892071f, 1.2599210f, 1.3348399f,
                                            1.4142136f, 1.4983071f, 1.5874011f, 1.6817928f, 1.7817974f, 1.8877486f};
            int whole = (int)(semis < 0 ? semis - 1 : semis);  // floor
            float frac = semis - whole;
            while (whole >= 12) ratio *= 2, whole -= 12;
            while (whole < 0) ratio *= 0.5f, whole += 12;
            ratio *= kSemi[whole] * (1 + frac * 0.0594631f);  // (frac < 1 semitone: linear is close enough)
            int out = (int)((D.frames[s] - 1) / ratio);
            bool cut = out > D.rate[s] * 3 / 2;
            if (cut) out = D.rate[s] * 3 / 2;
            for (int k = 0; k < out; k++) {
                float x = k * ratio;
                int i = (int)x;
                float a = D.pcm[s][i] / 32768.f, b = i + 1 < D.frames[s] ? D.pcm[s][i + 1] / 32768.f : 0;
                buf[k] = (a + (b - a) * (x - i)) * 0.9f;
            }
            int fade = cut ? D.rate[s] / 4 : 64;  // no click at the end (a cut clip fades over its last 0.25 s)
            for (int k = 0; k < fade && k < out; k++) buf[out - 1 - k] *= (float)k / fade;
            char nm[48];
            snprintf(nm, sizeof nm, "%s%d", names[s], p);
            Obj* ptr = nullptr;
            Obj* clip = skinSoundMakeClip(nm, buf, out, D.rate[s], &ptr);
            if (clip) {
                g_clip[s][p - kLo].set(clip);
                if (ptr) g_ptr[s][p - kLo].set(ptr);
                made++;
                haveHits++;
            }
        }
    }
    free(buf);
    if (D.cue && !(g_cueClip.h && alive((Obj*)g_cueClip.get()))) {
        float* c = (float*)malloc(sizeof(float) * D.cueFrames);
        if (c) {
            for (int k = 0; k < D.cueFrames; k++) c[k] = D.cue[k] / 32768.f;
            Obj* ptr = nullptr;
            Obj* clip = skinSoundMakeClip("PhiMeIceCue", c, D.cueFrames, D.cueRate, &ptr);
            if (clip) g_cueClip.set(clip), made++;
            if (ptr) g_cuePtr.set(ptr);
            free(c);
        }
    }
    bool cueOk = !D.cue || (g_cueClip.h && alive((Obj*)g_cueClip.get()));
    if (haveHits == needHits && needHits > 0 && cueOk) g_built = true;
    LOG("egg: %d clips made (%d/%d hits, cue %s)", made, haveHits, needHits, cueOk ? "ok" : "MISSING");
    return haveHits > 0;
}

static Obj* gameInfo(Il2CppClass** cls) {
    static Il2CppClass* GI = nullptr;
    if (!GI) GI = findClass("", "GameInformation");
    *cls = GI;
    FieldInfo* f = GI ? il2cpp_class_get_field_from_name(GI, "_main") : nullptr;
    Obj* gi = nullptr;
    if (f) il2cpp_field_static_get_value(f, &gi);
    return gi;
}
static void forceHitFx(bool on) {
    Il2CppClass* GI;
    Obj* gi = gameInfo(&GI);
    static int fOn = -2, fVol = -1;
    if (fOn == -2) {
        fOn = GI ? fieldOffset(GI, "hitFxIsOn") : -1;
        fVol = GI ? fieldOffset(GI, "HitFXVol") : -1;
    }
    if (!gi || fOn < 0 || fVol < 0) return;
    if (on) {
        if (!g_fxSaved) g_fxWasOn = fld<bool>(gi, fOn), g_fxWasVol = fld<float>(gi, fVol), g_fxSaved = true;
        fld<bool>(gi, fOn) = true;
        fld<float>(gi, fVol) = 1;
        LOG("egg: 打击音效 forced on at full volume (was %s, %.2f)", g_fxWasOn ? "on" : "off", g_fxWasVol);
    } else if (g_fxSaved) {
        fld<bool>(gi, fOn) = g_fxWasOn;
        fld<float>(gi, fVol) = g_fxWasVol;
        g_fxSaved = false;
    }
}

static bool petrichorLevel() {
    static Il2CppClass* GI = nullptr;
    static int fLsi = -2, fId = -1;
    if (fLsi == -2) {
        GI = findClass("", "GameInformation");
        Il2CppClass* LSI = findClass("", "LevelStartInfo");
        fLsi = GI ? fieldOffset(GI, "levelStartInfo") : -1;
        fId = LSI ? fieldOffset(LSI, "songsId") : -1;
    }
    FieldInfo* f = GI ? il2cpp_class_get_field_from_name(GI, "_main") : nullptr;
    Obj* gi = nullptr;
    if (f) il2cpp_field_static_get_value(f, &gi);
    Obj* lsi = gi && fLsi >= 0 ? fld<Obj*>(gi, fLsi) : nullptr;
    char id[96] = "";
    if (lsi && fId >= 0) utf8(fld<Il2CppString*>(lsi, fId), id, sizeof id);
    return !memcmp(id, "Petrichor.", 10);
}

// ProgressControl.Start, after skinLevelStart (its sounds are in the tables by then)
static bool g_resEgg = false;  // the level now playing / just finished is an egg level (its result screen is ours)
void eggLevelStart() {
    g_active = false;
    g_level = false;
    g_resEgg = false;
    g_sounded = 0;
    if (!eggOn() || !parse() || courseClean() || !petrichorLevel()) return;
    if (!skinSoundSlotsRefresh()) {
        LOG("egg: Petrichor, but SEPlayer's sound tables were not found");
        return;
    }
    if (!build()) {
        LOG("egg: Petrichor, but hit clips failed to build");
        return;
    }
    forceHitFx(true);
    g_active = true;
    g_resEgg = true;
    g_level = !g_prac.replay;
    LOG("egg: Petrichor with 冰冰冰模式");
}
// hitsound.cpp, right before it plays a note's sound (index 7 tap / hold, 8 drag, 9 flick) at song time t
void eggBeforeSound(int index, float t) {
    if (!g_active || index < 7 || index > 9) return;
    int s = index == 9 ? 2 : 0, p = index == 9 ? 0 : pitchAt(t) - kLo;  // flick: the wow, as it is
    Obj* clip = (Obj*)g_clip[s][p].get();
    Obj* ptr = g_ptr[s][p].h ? (Obj*)g_ptr[s][p].get() : nullptr;
    if (g_sounded == 0) LOG("egg: first 冰 at music time %.3f s, pitch %d", t, p + kLo);
    if (clip && skinSoundSlotSet(index, clip, ptr)) g_sounded++;
}
// hitsound.cpp, every frame of normal play (not after a jump): the music went from `from` to `to` (s). True = the
// 1:48 clip is due: slot 9 now holds it, the caller plays 9 (a flick right after puts the wow back itself).
bool eggCue(float from, float to) {
    if (!g_active || !g_cueClip.h || !alive((Obj*)g_cueClip.get())) return false;
    float t = D.cueMs / 1000.f;
    if (!(from < t && to >= t)) return false;
    Obj* ptr = g_cuePtr.h ? (Obj*)g_cuePtr.get() : nullptr;
    bool ok = skinSoundSlotSet(9, (Obj*)g_cueClip.get(), ptr);
    if (ok) cueVolume(true);  // (eggCueDone after the call puts the hit sound volume back)
    LOG("egg: the 1:48 clip at music time %.3f s%s", to, ok ? "" : " - no sound table");
    return ok;
}
// The clip at the music's own loudness: its level (+1.8 LU over the song there) is baked in, so it plays at the
// player's music volume (GameInformation.musicVol), not the forced hit sound volume; back to full after it
static void cueVolume(bool cue) {
    Il2CppClass* GI;
    Obj* gi = gameInfo(&GI);
    static int fVol = -2, fMusic = -1;
    if (fVol == -2) {
        fVol = GI ? fieldOffset(GI, "HitFXVol") : -1;
        fMusic = GI ? fieldOffset(GI, "musicVol") : -1;
    }
    if (!gi || fVol < 0 || fMusic < 0) return;
    float m = fld<float>(gi, fMusic);
    fld<float>(gi, fVol) = cue ? (m >= 0 && m <= 1 ? m : 1) : 1;
}
void eggCueDone() {
    if (g_active) cueVolume(false);
}

// The song itself is silent while the clip plays: its AudioSource's volume ramps to 0 over 30 ms at the clip's start
// and back at its end (ProgressControl.audioSource = AddressableAudioSource -> .audioSource, UnityEngine.AudioSource)
static Handle g_src;
static bool g_muted = false;
static float g_srcVol = 1;
static Obj* musicSource(Obj* pc) {
    static int fAas = -2, fSrc = -1;
    static const MethodInfo *getVol = nullptr, *setVol = nullptr;
    if (fAas == -2) {
        Il2CppClass* PC = findClass("", "ProgressControl");
        Il2CppClass* AAS = findClass("", "AddressableAudioSource");
        Il2CppClass* AS = findClass("UnityEngine", "AudioSource");
        fAas = PC ? fieldOffset(PC, "audioSource") : -1;
        fSrc = AAS ? fieldOffset(AAS, "audioSource") : -1;
        getVol = AS ? findMethod(AS, "get_volume", 0) : nullptr;
        setVol = AS ? findMethod(AS, "set_volume", 1) : nullptr;
        LOG("egg: music source %s", fAas >= 0 && fSrc >= 0 && getVol && setVol ? "found" : "NOT found (no muting)");
    }
    if (fAas < 0 || fSrc < 0 || !getVol || !setVol || !pc) return nullptr;
    Obj* aas = fld<Obj*>(pc, fAas);
    Obj* src = aas ? fld<Obj*>(aas, fSrc) : nullptr;
    return alive(src) ? src : nullptr;
}
static void setMusicVol(Obj* src, float v) {
    static const MethodInfo* setVol = nullptr;
    if (!setVol) {
        Il2CppClass* AS = findClass("UnityEngine", "AudioSource");
        setVol = AS ? findMethod(AS, "set_volume", 1) : nullptr;
    }
    if (setVol && alive(src)) callm<void>(setVol, src, v);
}
static void unmute() {
    if (!g_muted) return;
    g_muted = false;
    setMusicVol((Obj*)g_src.get(), g_srcVol);
    g_src.clear();
}
// hitsound.cpp, every frame of the level (seeks included): the music is at `t` (s)
void eggMusicFrame(Obj* pc, float t) {
    if (!g_active || !D.cue || !g_cueClip.h || !alive((Obj*)g_cueClip.get())) return;
    float c0 = D.cueMs / 1000.f, c1 = c0 + (float)D.cueFrames / D.cueRate;
    if (!(t > c0 && t < c1)) {
        unmute();
        return;
    }
    Obj* src = musicSource(pc);
    if (!src) return;
    if (!g_muted) {
        static const MethodInfo* getVol = nullptr;
        if (!getVol) getVol = findMethod(findClass("UnityEngine", "AudioSource"), "get_volume", 0);
        g_srcVol = getVol ? callm<float>(getVol, src) : 1;
        g_src.set(src);
        g_muted = true;
        LOG("egg: song muted for the 1:48 clip (its volume %.2f)", g_srcVol);
    }
    float d = t - c0 < c1 - t ? t - c0 : c1 - t;
    float f = d / 0.03f;
    setMusicVol(src, g_srcVol * (1 - (f > 1 ? 1 : f)));
}

// hitsound.cpp: the level is gone
void eggLevelEnd() {
    if (!g_active) return;
    unmute();
    g_active = false;
    skinSoundSlotsRestore();
    forceHitFx(false);
    LOG("egg: level over, %d 冰", g_sounded);
}
// ---------------- the result screen of an egg level ----------------
// Music: LevelOverControl.audioSource (AddressableAudioSource; Start's PlayResultBGM = set_Clip(eZ / hD / iN / aT
// key) + Play, FACT asm 4.0.1.2). Once the game's own AudioSource plays, it is muted and ours (on the same
// GameObject, gone with the scene) loops assets/egg/result_bgm.ogg at the game's volume, frame by frame (its fades).
// Grade: LevelOverControl.ratings[i] is the shown grade (SetRating(i) = only that one active; SetRatingWithScore:
// 7 = 1000000 (AP / phi), 6 = FC below that, else 5 V >= 960000, 4 S, 3 A, 2 B, 1 C, 0 F). Its own graphics are
// turned off every frame (its animation may turn them back) and an ice cube is shown in it, tilted 45 degrees: white
// for V..F, blue for FC, gold for AP (one picture, hue only; make_egg.py's ICE1 block - the user's pick is Apple's 🧊,
// not for release builds, release_pack.ps1 checks; tools/egg/make_ice.py = our own drawing for those).
const uint8_t* eggBgm(size_t* n);  // assets.cpp
static Handle g_loc, g_bgmSrc, g_bgmClip, g_iceRaw;
static Pixels g_icePx;
static int g_iceShown = -1;
static float g_resT = 0;
static bool g_bgmFailed = false;

static struct {
    bool init, ok;
    Il2CppClass *AS, *Single;
    int fAas, fSrc, fRatings;
    const MethodInfo *getVol, *setVol, *setMute, *setClip, *setLoop, *play, *create, *setData, *hide;
} R;
static bool resolveResult() {
    if (R.init) return R.ok;
    R.init = true;
    Il2CppClass* LOC = findClass("", "LevelOverControl");
    Il2CppClass* AAS = findClass("", "AddressableAudioSource");
    Il2CppClass* Clip = findClass("UnityEngine", "AudioClip");
    R.AS = findClass("UnityEngine", "AudioSource");
    R.Single = findClass("System", "Single");
    if (!LOC || !AAS || !Clip || !R.AS || !R.Single) return false;
    R.fAas = fieldOffset(LOC, "audioSource");
    R.fRatings = fieldOffset(LOC, "ratings");
    R.fSrc = fieldOffset(AAS, "audioSource");
    R.getVol = findMethod(R.AS, "get_volume", 0);
    R.setVol = findMethod(R.AS, "set_volume", 1);
    R.setMute = findMethod(R.AS, "set_mute", 1);
    R.setClip = findMethod(R.AS, "set_clip", 1);
    R.setLoop = findMethod(R.AS, "set_loop", 1);
    R.play = findMethod(R.AS, "Play", 0);
    R.create = findMethod(Clip, "Create", 5);
    R.setData = findMethod(Clip, "SetData", 2);
    R.hide = findMethod(findClass("UnityEngine", "Object"), "set_hideFlags", 1);
    R.ok = R.fAas >= 0 && R.fSrc >= 0 && R.getVol && R.setVol && R.setMute && R.setClip && R.setLoop && R.play &&
           R.create && R.setData;
    LOG("egg: result screen music %s, grade %s", R.ok ? "ready" : "MISSING methods", R.fRatings >= 0 ? "found" : "MISSING");
    return R.ok;
}

// the embedded music as an AudioClip, made once (kept: hideFlags 32)
static Obj* bgmClip() {
    if (g_bgmClip.h) return (Obj*)g_bgmClip.get();
    if (g_bgmFailed) return nullptr;
    g_bgmFailed = true;  // (one try)
    size_t n = 0;
    const uint8_t* ogg = eggBgm(&n);
    if (!ogg || !n) {
        LOG("egg: no result music in this build");
        return nullptr;
    }
    PcmAudio a;
    AudioError e;
    char why[96];
    if (!audioDecodeLongOgg(ogg, (uint32_t)n, 300, &a, &e, why, sizeof why)) {
        LOG("egg: result music not decoded: %s", why);
        return nullptr;
    }
    int frames = (int)a.frames, ch = a.channels, rate = a.rate;
    Il2CppArray* f = newArray(R.Single, (uintptr_t)frames * ch);
    if (!f) {
        audioFree(&a);
        return nullptr;
    }
    float* dst = (float*)arrayData(f);
    for (size_t i = 0; i < (size_t)frames * ch; i++) dst[i] = a.samples[i] / 32768.f;
    audioFree(&a);
    bool stream = false, ok;
    void* args[] = {str("PhiMeIceResult"), &frames, &ch, &rate, &stream};
    Obj* clip = invokeObj(R.create, nullptr, args, &ok);
    if (!ok || !clip) return nullptr;
    int offset = 0;
    void* sargs[] = {f, &offset};
    invokeObj(R.setData, clip, sargs, &ok);
    if (!ok) {
        destroy(clip);
        return nullptr;
    }
    if (R.hide) callm<void>(R.hide, clip, 32);
    g_bgmClip.set(clip);
    g_bgmFailed = false;
    LOG("egg: result music %.1f s, %d ch, %d Hz", (float)frames / rate, ch, rate);
    return clip;
}

static void resultMusic(Obj* loc) {
    Obj* aas = fld<Obj*>(loc, R.fAas);
    Obj* gs = alive(aas) ? fld<Obj*>(aas, R.fSrc) : nullptr;
    if (!alive(gs)) return;
    Obj* ours = g_bgmSrc.h ? (Obj*)g_bgmSrc.get() : nullptr;
    if (!alive(ours)) {
        if (!audioPlaying(gs)) return;  // ours starts with the game's own result music
        Obj* clip = bgmClip();
        if (!clip) return;
        ours = addComponent(gameObject(loc), R.AS);
        if (!ours) return;
        callm<void>(R.setClip, ours, clip);
        callm<void>(R.setLoop, ours, true);
        callm<void>(R.setVol, ours, callm<float>(R.getVol, gs));
        callm<void>(R.play, ours);
        g_bgmSrc.set(ours);
        LOG("egg: result music playing (the game's at volume %.2f muted)", callm<float>(R.getVol, gs));
    }
    callm<void>(R.setMute, gs, true);
    callm<void>(R.setVol, ours, callm<float>(R.getVol, gs));
}

static void resultIce(Obj* loc) {
    if (!D.ice || R.fRatings < 0) return;
    Il2CppArray* arr = fld<Il2CppArray*>(loc, R.fRatings);
    if (!arr) return;
    Obj** gos = (Obj**)arrayData(arr);
    int shown = -1;
    for (int i = 0; i < (int)arr->max_length; i++)
        if (alive(gos[i]) && activeSelf(gos[i])) shown = i;
    if (shown < 0) return;  // not set yet
    Obj* go = gos[shown];
    // the grade's own graphics off (every frame: its animation may enable them again); ours stays
    Obj* raw = g_iceRaw.h ? (Obj*)g_iceRaw.get() : nullptr;
    if (Il2CppArray* gr = componentsInChildren(go, graphicClass())) {
        Obj** g = (Obj**)arrayData(gr);
        for (int i = 0; i < (int)gr->max_length; i++)
            if (alive(g[i]) && g[i] != raw) setEnabled(g[i], false);
    }
    if (alive(raw) && g_iceShown == shown) return;
    if (alive(raw)) destroy(gameObject(raw));
    RectInfo ri;
    float s = 200;
    if (rectInfo(rt(go), &ri)) s = ri.size.x < ri.size.y ? ri.size.x : ri.size.y;
    if (s < 40) s = 200;
    s *= 0.9f;  // (turned 45 degrees: its corners reach a little further)
    raw = rawImage(rt(go), "PhiMeIce", Vec2{0.5f, 0.5f}, Vec2{0, 0}, Vec2{s, s});
    if (!raw) return;
    setEuler(rt(raw), Vec3{0, 0, 45});  // user: the cube tilted 45 degrees
    int kind = shown == 7 ? 2 : shown == 6 ? 1 : 0;
    uint8_t* px = pixelsBegin(g_icePx, D.iceW, D.iceH);
    if (!px) return;
    memcpy(px, D.ice + (size_t)kind * D.iceW * D.iceH * 4, (size_t)D.iceW * D.iceH * 4);
    pixelsEnd(g_icePx, raw);
    g_iceRaw.set(raw);
    g_iceShown = shown;
    LOG("egg: result grade %d shown as the %s ice cube (%.0f units)", shown, kind == 2 ? "gold" : kind == 1 ? "blue" : "white", s);
}

static void resultFrame(void*) {
    Obj* loc = g_loc.h ? (Obj*)g_loc.get() : nullptr;
    if (!loc) return;
    if (!alive(loc)) {  // left the result screen
        g_loc.clear(), g_bgmSrc.clear(), g_iceRaw.clear();
        pixelsFree(g_icePx);
        g_iceShown = -1;
        return;
    }
    g_resT += unscaledDt();
    resultMusic(loc);
    if (g_resT < 20) resultIce(loc);
}

// the result screen (LevelOverControl.Start). Of a Petrichor level played with the egg: 冰冰冰模式 is readable from
// now on, and this screen gets the egg's music and the ice cube grade
void eggResultStart(Obj* loc) {
    bool egg = g_resEgg;
    g_resEgg = false;
    if (g_level && !eggDone()) {
        g_level = false;
        prefSetIntRaw("PhiMeMod.iceDone", 1);
        prefSave();
        LOG("egg: Petrichor finished with 冰冰冰模式, the switch is readable now");
    }
    if (!egg || !loc || !resolveResult()) return;
    g_loc.set(loc);
    g_bgmSrc.clear(), g_iceRaw.clear();
    g_iceShown = -1;
    g_resT = 0;
    static bool registered = false;
    if (!registered) {
        registered = true;
        onEveryFrame(resultFrame);
    }
    LOG("egg: result screen of an egg level");
}
