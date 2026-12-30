// 愚人节谱的界面演出 (level mods): what the game's April Fools builds did to the level UI for one chart, in code of
// their own that 4.0.1.2 no longer has. A chart is recognised by the SHA-256 of the chart file a private build serves
// (customLevelChartSha, custom.cpp; weak here: a public build has no custom charts, so nothing ever turns on).
//
// 雪降り SP (2.5.1, 2023-04-01, "今年も「雪降り、メリクリ」目指して頑張ります！！"): class YukifuriEffect, read from
// the 2.5.1 APK (tools/il2cpp/il2v24.py on its decrypted metadata, asm-2.5.1/.YukifuriEffect__*.asm). FACT:
//   Start: LevelControl.songsLevel = "lN  Lv.I2" (a fake "IN Lv.12"); ScoreControl OnMiss / OnBad -> judge 0,
//     OnGood -> 1, OnPerfect -> 2; once numOfNotes > 0: realCombo = numOfNotes, numOfNotes = 305 (dreamCombo).
//   Update (while realCombo >= 1), t = ProgressControl.nowTime:
//     trans = 1 - (1 - clamp01((t - 86.15385) / 0.8))^3                         (nightmareTime, ease-out cubic)
//     level = clip ? clamp01(log10(sqrt(mean(spec^2)) * 9 + 1) * 16) : 0       (GetSpectrumData 4096, ch 0, rect)
//     k = clamp01(1 / (1 + e^(2 - 6 * level)) * 1.3 - 0.15)
//     ProgressControl.DisplayProgressPatch = lerp(t / 112.9485, k, trans)       (dreamLength: the bar of a 113 s song,
//                                                                                then it jumps with the music)
//     numOfNotes = round(lerp(305, realCombo, trans))                            (score as if 305 notes, then real)
//     t > 86.15385 once: songsLevel = "SP  Lv.?" (and LevelStartInfo songsLevel "SP", songsDifficulty "?")
//     kaomoji: step = (int)((t - 167.17943) / 0.512825); from step 0 to 31 the combo NUMBER shows a face: step % 8
//       == 0 "(⊙o⊙)" (and the last judge is forgotten), == 1 "(⊙ω⊙)"; then each judge: Miss / Bad "(⊙﹏⊙;)",
//       Good "(＾ω＾)", Perfect "Ｏ(≧▽≦)Ｏ"; after step 31 the number again (ScoreControl.DisplayComboPatch = null).
// 2.5.1 had two hooks for this, both gone or changed in 4.0.1.2 (FACT, asm):
//   ProgressControl.DisplayProgressPatch (> -0.5 = the bar's progress) is gone: the bar is placed inside Update,
//     localPosition = ((p * 2 - 1) * (aspect < 16:9 ? aspect * 500 : 888.889), 500, 0) with p = nowTime /
//     _audioLength; we place it the same way with our p right after ProgressControl.Update.
//   ScoreControl.DisplayComboPatch became SetComboDisplayOverride(owner, Func<string> label, Func<string> value)
//     (ScoreControl.Update: comboText = label(), combo = value(); without one: "COMBO" + the number from combo 3,
//     else both ""): reused as it is, with native Func<string>s. Judges: ScoreControl's perfect / good / bad / miss
//     counters compared each frame (the Action events would need managed handlers).
// LevelStartInfo is left alone (PhiMe's records and the result screen of a custom song read it): only the level's
// own text changes.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

extern "C" double exp(double x);
extern "C" double log(double x);

__attribute__((weak)) bool customLevelChartSha(char out[65]) { (void)out; return false; }

namespace {

struct Known {
    const char* sha;   // a custom chart (private builds): its chart file's SHA-256
    const char* afId;  // the 愚人节曲包's song (aprilfool.cpp pack id)
    int mod;
};
enum { MOD_NONE, MOD_PLAIN, MOD_YUKIFURI };  // MOD_PLAIN: an April Fools level with no tricks of its own (yet)
const Known kKnown[] = {
    // 2.5.1 Chart_IN of 雪降りメリクリ.1 (the April Fools SP), as chartconv serves it (official v3: the same bytes)
    {"b2b87c2fb87b5289cff50f87d448b34d849c5ebb663e4017f44ec726791b6670", "AF2023Yukifuri", MOD_YUKIFURI},
};

struct {
    bool ok;
    Il2CppClass *PC, *LI, *SC, *LC, *AAS, *AS, *Float, *FuncStr;
    int pcNow, pcLen, pcAudio, pcBar, pcLI, pcSC;
    int liNotes, scPerfect, scGood, scBad, scMiss, scCombo, lcLevel, aasSource;
    const MethodInfo *setOverride, *clearOverride, *spectrum, *getClip, *pcUpdate;
} M;

typedef void (*VoidFn)(Obj*, const MethodInfo*);
VoidFn orig_PC_Update = nullptr;

// ---- the level now played
Handle g_pc, g_sc, g_lc, g_spec, g_label, g_value;
int g_mod = MOD_NONE;
bool g_checked = false;

// 雪降り state (the YukifuriEffect fields)
const int kDreamCombo = 305;
const float kDreamLength = 112.9485f, kNightmare = 86.153846f, kKaomojiStart = 167.17943f, kKaomojiStep = 0.512825f;
int g_real = 0;               // realCombo
float g_trans = 0;            // transProgress
int g_step = -1, g_judge = -1;  // kaomojiStep, kaomojiNowJudge
bool g_infoDone = false;      // songInfoUpdated
int g_last[4];                // perfect / good / bad / miss last frame
Handle g_face;                // the face shown (DisplayComboPatch); empty = the number
bool g_override = false;
Handle g_sCombo, g_sEmpty, g_sLevel0, g_sLevel1;
Handle g_faces[5];            // o, ω, ﹏ (miss / bad), ＾ω＾ (good), ≧▽≦ (perfect)
bool g_logSpec = false;

Il2CppString* keep(Handle& h, const char* s) {
    Il2CppString* v = (Il2CppString*)h.get();
    if (!v) {
        v = str(s);
        h.set(v);
    }
    return v;
}

float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

// Func<string> targets: ScoreControl.Update calls them directly (method pointer, target, method)
Il2CppString* labelFn(Il2CppObject*, const MethodInfo*) {
    Obj* sc = (Obj*)g_sc.get();
    int combo = sc ? fld<int>(sc, M.scCombo) : 0;
    return combo >= 3 ? keep(g_sCombo, "COMBO") : keep(g_sEmpty, "");
}
Il2CppString* valueFn(Il2CppObject*, const MethodInfo*) {
    Obj* sc = (Obj*)g_sc.get();
    int combo = sc ? fld<int>(sc, M.scCombo) : 0;
    Il2CppString* f = (Il2CppString*)g_face.get();
    if (combo < 3 || !f) return keep(g_sEmpty, "");
    return f;
}

// a delegate (any parameterless one, e.g. Func<string>) whose invocation calls fn(target, MethodInfo*) directly
Obj* makeFunc(Il2CppClass* k, void* fn, MethodInfo*& cache) {
    static const MethodInfo* tmpl = nullptr;
    if (!tmpl) tmpl = findMethod(findClass("UnityEngine", "MonoBehaviour"), "CancelInvoke", 0);
    const MethodInfo* ctor = k ? findMethod(k, ".ctor", 2) : nullptr;
    if (!ctor || !tmpl) return nullptr;
    if (!cache) {
        char* mem = (char*)calloc(1, PM_METHODINFO_SIZE + 16);  // process-lifetime metadata (one per fixed function)
        if (!mem) return nullptr;
        memcpy(mem, tmpl, PM_METHODINFO_SIZE);
        MethodInfo* fake = (MethodInfo*)mem;
        fake->methodPointer = fn;
        fake->virtualMethodPointer = fn;
        cache = fake;
    }
    Il2CppObject* del = il2cpp_object_new(k);
    Il2CppString* target = del ? str("PhiMeMod") : nullptr;
    if (!del || !target) return nullptr;
    callm<void>(ctor, del, (Il2CppObject*)target, (intptr_t)cache);
    return (Obj*)del;
}

void setFace(Obj* sc, int which) {  // which < 0 = the number again
    if (which < 0) {
        g_face.clear();
        if (g_override && M.clearOverride && alive(sc)) {
            callm<void>(M.clearOverride, sc, (Obj*)g_label.get());
            LOG("levelmod: 雪降り kaomoji over, the combo number again");
        }
        g_override = false;
        return;
    }
    static const char* const faces[5] = {"(⊙o⊙)", "(⊙ω⊙)", "(⊙﹏⊙;)", "(＾ω＾)", "Ｏ(≧▽≦)Ｏ"};
    g_face.set(keep(g_faces[which], faces[which]));
    if (!g_override && M.setOverride && alive(sc)) {
        static MethodInfo *g_labelMI = nullptr, *g_valueMI = nullptr;
        if (!g_label.get()) g_label.set(makeFunc(M.FuncStr, (void*)labelFn, g_labelMI));
        if (!g_value.get()) g_value.set(makeFunc(M.FuncStr, (void*)valueFn, g_valueMI));
        Obj* l = (Obj*)g_label.get();
        Obj* v = (Obj*)g_value.get();
        if (l && v) {
            callm<void>(M.setOverride, sc, l, l, v);  // owner = the label delegate (ClearComboDisplayOverride checks it)
            g_override = true;
            LOG("levelmod: 雪降り kaomoji on (step %d)", g_step);
        }
    }
}

void setLevelText(Handle& h, const char* s) {
    Obj* lc = (Obj*)g_lc.get();
    if (!alive(lc) || M.lcLevel < 0) return;
    Obj* t = fld<Obj*>(lc, M.lcLevel);
    if (!alive(t)) return;
    Il2CppString* want = keep(h, s);
    if (textStr(t) != want) setTextStr(t, want);
}

float spectrumLevel(Obj* pc) {
    if (M.pcAudio < 0 || M.aasSource < 0 || !M.spectrum || !M.getClip) return 0;
    Obj* aas = fld<Obj*>(pc, M.pcAudio);
    Obj* src = alive(aas) ? fld<Obj*>(aas, M.aasSource) : nullptr;
    if (!alive(src) || !alive(callm<Obj*>(M.getClip, src))) return 0;
    Il2CppArray* a = (Il2CppArray*)g_spec.get();
    if (!a) {
        a = newArray(M.Float, 4096);
        g_spec.set(a);
    }
    callm<void>(M.spectrum, src, a, 0, 0);  // channel 0, FFTWindow.Rectangular
    const float* s = (const float*)arrayData(a);
    double sum = 0;
    for (int i = 0; i < 4096; i++) sum += (double)s[i] * s[i];
    double v = __builtin_sqrt(sum / 4096);
    float level = clamp01((float)(log(v * 9 + 1) / 2.302585092994046 * 16));
    if (!g_logSpec && v > 0) {
        g_logSpec = true;
        LOG("levelmod: spectrum works (rms %.5f -> level %.3f)", v, level);
    }
    return level;
}

void placeBar(Obj* pc, float p) {
    if (M.pcBar < 0) return;
    Obj* bar = fld<Obj*>(pc, M.pcBar);
    if (!alive(bar)) return;
    Obj* t = goTransform(bar);
    if (!alive(t)) return;
    Vec2 s = screenSize();
    float aspect = s.y > 0 ? s.x / s.y : 16.f / 9;
    float half = aspect < 16.f / 9 ? aspect * 500 : 888.888794f;
    setLocalPos(t, Vec3{(p * 2 - 1) * half, 500, 0});
}

void yukifuriFrame(Obj* pc) {
    Obj* li = fld<Obj*>(pc, M.pcLI);
    Obj* sc = (Obj*)g_sc.get();
    if (!alive(li) || !alive(sc)) return;
    int& notes = fld<int>(li, M.liNotes);
    if (g_real < 1) {  // the coroutine's WaitUntil(numOfNotes > 0)
        if (notes <= 0) return;
        g_real = notes;
        notes = kDreamCombo;
        for (int k = 0; k < 4; k++) g_last[k] = fld<int>(sc, (&M.scPerfect)[k]);
        setLevelText(g_sLevel0, "lN  Lv.I2");
        LOG("levelmod: 雪降り on: %d notes shown as %d until %.2f s, bar of a %.1f s song", g_real, kDreamCombo,
            kNightmare, kDreamLength);
    }
    float t = fld<float>(pc, M.pcNow);
    float x = 1 - clamp01((t - kNightmare) / 0.8f);
    g_trans = 1 - x * x * x;
    float level = spectrumLevel(pc);
    float k = clamp01((float)(1 / (1 + exp(2 - 6 * (double)level))) * 1.3f - 0.15f);
    float dream = t / kDreamLength;
    placeBar(pc, dream + (k - dream) * g_trans);
    float n = kDreamCombo + (g_real - kDreamCombo) * g_trans;
    notes = (int)__builtin_floorf(n + 0.5f);

    if (!g_infoDone && t > kNightmare) {
        g_infoDone = true;
        LOG("levelmod: 雪降り nightmare at %.3f s", t);
    }
    setLevelText(g_infoDone ? g_sLevel1 : g_sLevel0, g_infoDone ? "SP  Lv.?" : "lN  Lv.I2");

    // judges since the last frame (the events' order inside one frame is unknown: Miss / Bad win)
    int now[4];
    for (int i = 0; i < 4; i++) now[i] = fld<int>(sc, (&M.scPerfect)[i]);
    if (now[0] > g_last[0]) g_judge = 2;
    if (now[1] > g_last[1]) g_judge = 1;
    if (now[2] > g_last[2] || now[3] > g_last[3]) g_judge = 0;
    for (int i = 0; i < 4; i++) g_last[i] = now[i];

    if (g_step > 31) return;
    float f = (t - kKaomojiStart) / kKaomojiStep;
    int step = f < -1e9f ? -1000000000 : (int)f;
    if (g_step < step) {
        g_step = step;
        if (step > 31)
            setFace(sc, -1);
        else if (step % 8 == 0) {
            setFace(sc, 0);
            g_judge = -1;
        } else if (step % 8 == 1)
            setFace(sc, 1);
    }
    if ((unsigned)g_step > 31 || g_judge < 0) return;
    setFace(sc, g_judge == 0 ? 2 : g_judge == 1 ? 3 : 4);
    g_judge = -1;
}

void startLevel(Obj* pc) {
    g_pc.set(pc);
    g_checked = true;
    g_mod = MOD_NONE;
    g_sc.clear();
    g_lc.clear();
    g_label.clear();
    g_value.clear();
    g_face.clear();
    g_override = false;
    g_real = 0;
    g_trans = 0;
    g_step = g_judge = -1;
    g_infoDone = false;
    if (courseClean()) return;
    char sha[65] = "";
    const char* af = aprilfoolLevelId();  // the 愚人节曲包's levels: by their pack id
    if (af) {
        g_mod = MOD_PLAIN;
        for (const Known& k : kKnown)
            if (k.afId && !strcmp(k.afId, af)) g_mod = k.mod;
    } else if (customLevelChartSha(sha)) {  // a custom chart: by its SHA-256
        for (const Known& k : kKnown)
            if (k.sha && !strcmp(k.sha, sha)) g_mod = k.mod;
    }
    if (g_mod == MOD_NONE) return;
    Obj* sc = fld<Obj*>(pc, M.pcSC);
    g_sc.set(sc);
    g_lc.set(findObjectOfType(M.LC));
    LOG("levelmod: %s%.12s: level mod %d on (score %d, level text %d)", af ? "April Fools pack song " : "chart ",
        af ? af : sha, g_mod, alive(sc), alive((Obj*)g_lc.get()));
}

void hk_PC_Update(Obj* self, const MethodInfo* m) {
    orig_PC_Update(self, m);
    if (!alive(self)) return;
    if (self != (Obj*)g_pc.get() || !g_checked) startLevel(self);
    if (g_mod == MOD_YUKIFURI) yukifuriFrame(self);
    else if (g_mod == MOD_PLAIN) setLevelText(g_sLevel1, "SP  Lv.?");  // as the April Fools builds showed them
}

}  // namespace

bool levelmodInstall() {
    M.PC = findClass("", "ProgressControl");
    M.LI = findClass("", "LevelInformation");
    M.SC = findClass("", "ScoreControl");
    M.LC = findClass("", "LevelControl");
    M.AAS = findClass("", "AddressableAudioSource");
    M.AS = findClass("UnityEngine", "AudioSource");
    M.Float = findClass("System", "Single");
    if (!M.PC || !M.LI || !M.SC || !M.LC) return false;
    M.pcNow = fieldOffset(M.PC, "nowTime");
    M.pcLen = fieldOffset(M.PC, "_audioLength");
    M.pcAudio = fieldOffset(M.PC, "audioSource");
    M.pcBar = fieldOffset(M.PC, "progresssBar");
    M.pcLI = fieldOffset(M.PC, "levelInformation");
    M.pcSC = fieldOffset(M.PC, "scoreControl");
    M.liNotes = fieldOffset(M.LI, "numOfNotes");
    M.scPerfect = fieldOffset(M.SC, "perfect");
    M.scGood = fieldOffset(M.SC, "good");
    M.scBad = fieldOffset(M.SC, "bad");
    M.scMiss = fieldOffset(M.SC, "miss");
    M.scCombo = fieldOffset(M.SC, "_combo");
    M.lcLevel = fieldOffset(M.LC, "songsLevel");
    M.aasSource = M.AAS ? fieldOffset(M.AAS, "audioSource") : -1;
    M.setOverride = findMethod(M.SC, "SetComboDisplayOverride", 3);
    M.clearOverride = findMethod(M.SC, "ClearComboDisplayOverride", 1);
    // (float[] samples, int channel, FFTWindow): fills our array. NOT the obsolete (int numSamples, ...) overload that
    // returns a new float[numSamples]: 1.5.68..1.5.72 got that one and passed the array pointer as the count -> a
    // multi-GB array every frame, GC on every frame, 5..25 fps in 雪降り SP (device log 2026-11-22).
    M.spectrum = M.AS ? findMethod(M.AS, "GetSpectrumData", 3, IL2CPP_TYPE_SZARRAY) : nullptr;
    M.getClip = M.AS ? findMethod(M.AS, "get_clip", 0) : nullptr;
    FieldInfo* fv = il2cpp_class_get_field_from_name(M.SC, "comboValueProvider");
    M.FuncStr = fv ? il2cpp_class_from_type(il2cpp_field_get_type(fv)) : nullptr;
    M.pcUpdate = findMethod(M.PC, "Update", 0);
    if (M.pcNow < 0 || M.pcLI < 0 || M.pcSC < 0 || M.liNotes < 0 || M.scPerfect < 0 || M.scGood < 0 ||
        M.scBad < 0 || M.scMiss < 0 || M.scCombo < 0 || !M.pcUpdate || !M.Float) {
        LOG("levelmod: fields missing, level mods off");
        return false;
    }
    if (!M.setOverride || !M.FuncStr) LOG("levelmod: no ScoreControl.SetComboDisplayOverride: combo faces off");
    if (!M.spectrum) LOG("levelmod: no AudioSource.GetSpectrumData: the bar will not follow the music");
    hookMethod(M.pcUpdate, (void*)hk_PC_Update, &orig_PC_Update);
    M.ok = orig_PC_Update != nullptr;
    return M.ok;
}
