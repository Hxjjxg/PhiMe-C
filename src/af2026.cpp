// Oblivion: PHIN, Phigros 3.19.0.1.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

namespace {

constexpr char kId[] = "AF2026Oblivion";
constexpr char kMusicKey[] = "TrackFile/LevelOverSP";
constexpr char kEverPlayed[] = "PhiMeMod.af2026.everPlayed";
constexpr char kPrevScore[] = "PhiMeMod.af2026.prevScore";
constexpr char kPlayCount[] = "PhiMeMod.af2026.playCount";
constexpr char kCond1Triggered[] = "PhiMeMod.af2026.cond1Triggered";
constexpr char kCond3Shown[] = "PhiMeMod.af2026.cond3Shown";
constexpr char kCond4Shown[] = "PhiMeMod.af2026.cond4Shown";
constexpr char kCond5Shown[] = "PhiMeMod.af2026.cond5Shown";
constexpr char kRandomMask[] = "PhiMeMod.af2026.randomMask";

using MoveNextFn = bool (*)(Obj*, const MethodInfo*);
MoveNextFn origResult;
Il2CppClass* g_imageClass;

struct {
    int state, owner, cover, result, good, miss, audio, inMusic, source, clipFile, clipKey, loadOver;
    int retry, noRetry, bossUnlock;
    const MethodInfo *score, *randomInt, *language, *getInteractable, *setInteractable, *setClip, *getTexture;
} R;

Handle g_clip, g_card;
int g_cardIndex = -1;

bool isOblivion() {
    const char* id = aprilfoolLevelId();
    return id && !strcmp(id, kId);
}

uint32_t rollMagnitude(int value) {
    return value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
}

int selectCard(Obj* loc, int score, int good, int miss, bool everPlayed, int prevScore, int count,
               const char** shownKey, int* randomBit) {
    *shownKey = nullptr;
    *randomBit = -1;

    // 0x1b0d0bc..0x1b0d1d4: condition 0 (SUS) = played outside 2026-04-01 (UTC+8), 26.41 %. User: no date checks,
    // every day counts as April 1st, so SUS never comes.

    // 0x1b0d210..0x1b0d650: GoldLegend / TooStrong, SoClose, TooStrong, TooHard, RandomCat.
    if (score >= 1000000) {
        if (prefGetInt(kCond1Triggered, 0) && !prefGetInt(kCond3Shown, 0)) {
            *shownKey = kCond3Shown;
            return 3;
        }
        *shownKey = kCond1Triggered;
        return 1;
    }
    if (miss == 1 || good == 1) return 2;
    if (score >= 970001 && !prefGetInt(kCond3Shown, 0)) {
        *shownKey = kCond3Shown;
        return 3;
    }
    if (everPlayed && prevScore <= 799999 && !prefGetInt(kCond4Shown, 0)) {
        *shownKey = kCond4Shown;
        return 4;
    }
    if (count == 6 && !prefGetInt(kCond5Shown, 0)) {
        *shownKey = kCond5Shown;
        return 5;
    }

    // 0x1b0d7b0..0x1b0d9c0: pool entries 6..11 use mask bits 0..5, weight 2 unseen or 1 seen.
    int mask = prefGetInt(kRandomMask, 0);
    int weights[6];
    int total = 0;
    for (int i = 0; i < 6; ++i) {
        weights[i] = (mask & (1 << i)) ? 1 : 2;
        total += weights[i];
    }
    // The original pool uses signed remainder after ARM64 cneg (INT32_MIN stays negative).
    int roll = (int32_t)rollMagnitude(callm<int>(R.randomInt, loc)) % total;
    for (int i = 0; i < 6; ++i) {
        if (roll < weights[i]) {
            *randomBit = i;
            return 6 + i;
        }
        roll -= weights[i];
    }
    return 8;  // Traveler fallback at 0x1b0da88.
}

Obj* cardSprite(int card, bool chinese) {
    Obj* previous = (Obj*)g_card.get();
    int key = card * 2 + (chinese ? 0 : 1);
    if (key == g_cardIndex && alive(previous)) return previous;
    char file[64];
    snprintf(file, sizeof file, "%s/x/%02d-%s.png", kId, card, chinese ? "cn" : "en");
    // Sprite PPU, pivot and full 2048x1080 rect from sharedassets13, recorded in manifest.txt.
    Obj* sprite = aprilfoolSprite(file, 50.0f, 0.5f, 0.5f);
    if (!alive(sprite)) {
        LOG("af2026: could not load card %s", file);
        return nullptr;
    }
    // The prior result scene has already unloaded. Bound the kept card textures to one.
    if (alive(previous)) {
        Obj* tex = callm<Obj*>(R.getTexture, previous);
        destroy(previous);
        if (alive(tex)) destroy(tex);
    }
    g_card.set(sprite);
    g_cardIndex = key;
    return sprite;
}

void showCard(Obj* loc) {
    Obj* result = fld<Obj*>(loc, R.result);
    if (!result) {
        PM_ONCE("af2026: LevelResultInfo missing, cannot select a card");
        return;
    }
    int score = callm<int>(R.score, result);
    int good = fld<int>(result, R.good), miss = fld<int>(result, R.miss);
    // 3.19.0.1 SetAprilFoolResult.MoveNext, 0x1b0cee8..0x1b0cfd8: read previous and write current play.
    bool everPlayed = prefGetInt(kEverPlayed, 0) != 0;
    int prevScore = prefGetInt(kPrevScore, 0);
    int count = (int)((uint32_t)prefGetInt(kPlayCount, 0) + 1u);
    prefSetIntRaw(kEverPlayed, 1);
    prefSetIntRaw(kPlayCount, count);
    prefSetIntRaw(kPrevScore, score);
    const char* shownKey = nullptr;
    int randomBit = -1;
    int card = selectCard(loc, score, good, miss, everPlayed, prevScore, count, &shownKey, &randomBit);
    // 3.19.0.1 0x1b0d710..0x1b0d78c selects CN for SystemLanguage 6, 40, 41.
    // Use the game's Application.systemLanguage, including PhiMe's optional game-language override.
    int lang = callm<int>(R.language);
    bool chinese = lang == 6 || lang == 40 || lang == 41;
    Obj* loader = fld<Obj*>(loc, R.cover);
    Obj* go = alive(loader) ? gameObject(loader) : nullptr;
    Obj* image = alive(go) ? getComponent(go, g_imageClass) : nullptr;
    if (!alive(image)) {
        PM_ONCE("af2026: result Cover Image missing");
        return;
    }
    Obj* sprite = cardSprite(card, chinese);
    if (!sprite) return;
    setSprite(image, sprite);
    if (shownKey) prefSetIntRaw(shownKey, 1);
    if (randomBit >= 0) prefSetIntRaw(kRandomMask, prefGetInt(kRandomMask, 0) | (1 << randomBit));
    // level13: Cover/SongInfo in 3.19.0.1, the same four children directly under Cover in 4.0.1.2.
    static const char* const names[] = {"shadow", "SongsName", "Level", "Difficulty"};
    Obj* tr = goTransform(go);
    int hidden = 0;
    for (int i = 0, n = childCount(tr); i < n; ++i) {
        Obj* child = childAt(tr, i);
        char name[40];
        if (!alive(child) || objName(child, name, sizeof name) <= 0) continue;
        for (const char* match : names) {
            if (strcmp(name, match)) continue;
            setActive(gameObject(child), false);
            ++hidden;
            break;
        }
    }
    RectInfo layout;
    if (rectInfo(tr, &layout)) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG("af2026: Cover %.1fx%.1f at (%.1f, %.1f)", layout.size.x, layout.size.y, layout.pos.x, layout.pos.y);
        }
    }
    LOG("af2026: result #%d, score=%d good=%d miss=%d, condition=%d %s, Cover labels hidden=%d/4",
        count, score, good, miss, card, chinese ? "CN" : "EN", hidden);
}

bool prepareMusic(Obj* loc, Obj* self, const MethodInfo* m) {
    Obj* aas = fld<Obj*>(loc, R.audio);
    Obj* source = alive(aas) ? fld<Obj*>(aas, R.source) : nullptr;
    if (!alive(source)) {
        PM_ONCE("af2026: result AudioSource missing");
        return origResult(self, m);
    }
    Obj* clip = (Obj*)g_clip.get();
    if (!alive(clip)) {
        clip = aprilfoolClip("AF2026Oblivion/x/LevelOverSP.ogg", "LevelOverSP");
        if (!alive(clip)) {
            PM_ONCE("af2026: LevelOverSP missing or undecodable, using normal result music");
            return origResult(self, m);
        }
        g_clip.set(clip);
    }

    // 4.0.1.2 SetResultAudio (0x1d80764..0x1d807e8) reads iN for this chart. An empty key cancels
    // the stock load, then we supply the completed clip for the game's own PlayResultBGM and fades.
    Handle oldKey;
    oldKey.set(fld<Il2CppString*>(loc, R.inMusic));
    fld<Il2CppString*>(loc, R.inMusic) = str("");
    bool more = origResult(self, m);
    fld<Il2CppString*>(loc, R.inMusic) = (Il2CppString*)oldKey.get();
    oldKey.clear();
    if (more && alive(aas) && alive(source)) {
        fld<Il2CppString*>(aas, R.clipKey) = str(kMusicKey);
        callm<void>(R.setClip, source, clip);
        fld<Obj*>(aas, R.clipFile) = clip;
        fld<bool>(aas, R.loadOver) = true;
        PM_ONCE("af2026: LevelOverSP assigned to the result AudioSource (178.636 s)");
    } else {
        PM_ONCE("af2026: result audio setup ended before LevelOverSP could be assigned");
    }
    return more;
}

bool resultNext(Obj* self, const MethodInfo* m) {
    if (courseClean() || !isOblivion()) return origResult(self, m);
    if (!aprilfoolExtras()) {
        PM_ONCE("af2026: extras off, normal result");
        return origResult(self, m);
    }
    Obj* loc = fld<Obj*>(self, R.owner);
    if (!alive(loc)) return origResult(self, m);
    int state = fld<int>(self, R.state);
    if (state == 0) return prepareMusic(loc, self, m);
    if (state != 1) return origResult(self, m);

    // State 1 follows the yielded Cover.LoadImage coroutine and is the last step before the first draw.
    showCard(loc);
    // GetCollection is a direct call (0x1d83f68). Use its caller's 0x1d83e48..0x1d83e60 bypass
    // just for this step. Restore Retry's prior state after the native branch's set_interactable(false).
    if (fld<bool>(loc, R.bossUnlock) || fld<bool>(loc, R.noRetry)) return origResult(self, m);
    Obj* retry = fld<Obj*>(loc, R.retry);
    if (!alive(retry)) {
        PM_ONCE("af2026: Retry button missing, native drop bypass unavailable");
        return origResult(self, m);
    }
    bool interactable = callm<bool>(R.getInteractable, retry);
    fld<bool>(loc, R.noRetry) = true;
    bool more = origResult(self, m);
    fld<bool>(loc, R.noRetry) = false;
    if (alive(retry) && interactable) callm<void>(R.setInteractable, retry, true);
    PM_ONCE("af2026: native collection drops bypassed, Retry restored");
    return more;
}

bool installResult() {
    Il2CppClass* loc = findClass("", "LevelOverControl");
    Il2CppClass* start = findNestedPrefix(loc, "<Start>d__");
    Il2CppClass* result = findClass("", "LevelResultInfo");
    Il2CppClass* aas = findClass("", "AddressableAudioSource");
    Il2CppClass* button = findClass("UnityEngine.UI", "Selectable");
    R.state = fieldOffset(start, "<>1__state");
    R.owner = fieldOffset(start, "<>4__this");
    R.cover = fieldOffset(loc, "cover");
    R.result = fieldOffset(loc, "levelResultInfo");
    R.retry = fieldOffset(loc, "retryButton");
    R.noRetry = fieldOffset(loc, "_canNotRetry");
    R.bossUnlock = fieldOffset(loc, "_unlockBossSong");
    R.good = fieldOffset(result, "good");
    R.miss = fieldOffset(result, "miss");
    R.audio = fieldOffset(loc, "audioSource");
    R.inMusic = fieldOffset(loc, "iN");
    R.source = fieldOffset(aas, "audioSource");
    R.clipFile = fieldOffset(aas, "clipFile");
    R.clipKey = fieldOffset(aas, "clipKey");
    R.loadOver = fieldOffset(aas, "loadOver");
    R.score = findMethod(result, "get_IntScore", 0);
    R.randomInt = findMethod(loc, "RandomInt", 0);
    R.language = findMethod(findClass("UnityEngine", "Application"), "get_systemLanguage", 0);
    R.getInteractable = findMethod(button, "get_interactable", 0);
    R.setInteractable = findMethod(button, "set_interactable", 1);
    R.setClip = findMethod(findClass("UnityEngine", "AudioSource"), "set_clip", 1);
    R.getTexture = findMethod(findClass("UnityEngine", "Sprite"), "get_texture", 0);
    const int fields[] = {R.state, R.owner, R.cover, R.result, R.retry, R.noRetry, R.bossUnlock, R.good, R.miss,
                          R.audio, R.inMusic, R.source, R.clipFile, R.clipKey, R.loadOver};
    for (int off : fields)
        if (off < 0) return false;
    const MethodInfo* methods[] = {R.score, R.randomInt, R.language, R.getInteractable, R.setInteractable,
                                   R.setClip, R.getTexture};
    for (const MethodInfo* method : methods)
        if (!method || !method->methodPointer) return false;
    const MethodInfo* next = findMethod(start, "MoveNext", 0);
    if (!next || !next->methodPointer || !g_imageClass) return false;
    hookMethod(next, (void*)resultNext, &origResult);
    return origResult != nullptr;
}

}  // namespace

bool af2026Install() {
    g_imageClass = findClass("UnityEngine.UI", "Image");
    // (the first play's dimmed pause button / canPause=false of 3.19.0.1 is left out: user's choice)
    bool result = installResult();
    LOG("af2026: result %s", result ? "ready" : "hook MISSING");
    return result;
}
