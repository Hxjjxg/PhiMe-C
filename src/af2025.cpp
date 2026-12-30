// Dlyrotz SP (3.12.0) and Yukifuri SP (2.5.1) result screens.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

namespace {

struct Tier {
    const char* sprite;
    const char* audio;
    const char* clipName;
    Handle picture, clip;
};

#define AF_TIER(n) {"AF2025Dlyrotz/x/rating-" #n ".png", "AF2025Dlyrotz/x/LevelOver20250401-" #n ".ogg", \
                    "LevelOver20250401-" #n, {}, {}}
Tier g_tiers[] = {AF_TIER(25), AF_TIER(50), AF_TIER(75), AF_TIER(100)};
#undef AF_TIER

struct {
    int resultState, resultThis, noRetry, bossUnlock, retryButton, aas, inKey, clipKey;
    int resultInfo, intScore, perfect, good, bad, miss, ratings, difficulty;
    int playState, playThis, source, clipFile;
    Il2CppClass* image;
    const MethodInfo *getInteractable, *setInteractable, *hideFlags, *setClip;
} M;

using MoveNext = bool (*)(Obj*, const MethodInfo*);
MoveNext g_resultNext, g_playNext;
Handle g_musicSource;
int g_musicTier = -1;
bool g_dlyrotzReady;

// 3.12.0 CalculateScore at 0x1f00dbc: two float products, a separate add, then fcvtzs and Mathf.Min.
int aprilScore(int perfect, int good, int bad, int miss) {
#pragma clang fp contract(off)
    const int hit = perfect + good;
    const int total = hit + bad + miss;
    if (total == 0) return 0;
    float balance = 0;
    if (perfect && good && hit)
        balance = perfect < good ? (float)perfect / good : (float)good / perfect;
    const float raw = (0.2f * ((float)hit / total) + 0.8f * __builtin_sqrtf(balance)) * 1000000.f;
    const int score = (int)raw;
    return score < 1000000 ? score : 1000000;
}

// 3.12.0 SetRatingWithScore 0x1f00340..0x1f003ac and SetResultBgm 0x1f01004..0x1f01044.
int tierFor(int score) {
    if (score <= 500000) return 0;
    if (score <= 750000) return 1;
    if (score <= 999999) return 2;
    return 3;
}

void showRating(Obj* loc, Tier& tier) {
    Il2CppArray* ratings = fld<Il2CppArray*>(loc, M.ratings);
    // 4.0.1.2 SetRatingWithScore selects ratings[7] for Phi. Its level13 RectTransform matches
    // 3.12.0 Phi (1..4): stretches across Ratings with a centred pivot and zero insets.
    Obj* phi = ratings && ratings->max_length == 8 ? (Obj*)arrayData(ratings)[7] : nullptr;
    if (!alive(phi)) {
        PM_ONCE("af2025: Phi rating slot missing");
        return;
    }
    Obj* picture = (Obj*)tier.picture.get();
    if (!alive(picture)) {
        // 3.12.0 sharedassets13.assets Sprites 22, 17, 21, 19: 128x128, 100 PPU, centred.
        picture = aprilfoolSprite(tier.sprite, 100, 0.5f, 0.5f);
        if (!alive(picture)) {
            LOG("af2025: rating asset missing (%s)", tier.sprite);
            return;
        }
        tier.picture.set(picture);
    }

    // The old four are siblings of the built-in grades. Keep this grade outside the native array
    // so the autoplay decoration on that array cannot rotate the hand-drawn image.
    Obj* parent = parentOf(goTransform(phi));
    Obj* grade = alive(parent) ? instantiate(phi, parent) : nullptr;
    Obj* image = alive(grade) ? getComponent(grade, M.image) : nullptr;
    if (!alive(image)) {
        if (alive(grade)) destroy(grade);
        PM_ONCE("af2025: could not create the result rating Image");
        return;
    }
    callm<void>(M.hideFlags, grade, 32);
    setSprite(image, picture);
    for (uintptr_t i = 0; i < ratings->max_length; ++i) {
        Obj* other = (Obj*)arrayData(ratings)[i];
        if (alive(other)) setActive(other, false);
    }
    setActive(grade, true);
    static bool logged;
    if (!logged) {
        logged = true;
        Rect rect{};
        RectInfo layout{};
        rectOf(goTransform(grade), &rect);
        rectInfo(parent, &layout);
        LOG("af2025: rating slots %d, first rating %.2fx%.2f at %.2f,%.2f", (int)ratings->max_length,
            rect.w, rect.h, layout.pos.x, layout.pos.y);
    }
}

void prepareDlyrotz(Obj* loc) {
    Obj* result = fld<Obj*>(loc, M.resultInfo);
    if (!result) {
        PM_ONCE("af2025: result judgement counts missing");
        return;
    }
    const int p = fld<int>(result, M.perfect), g = fld<int>(result, M.good);
    const int b = fld<int>(result, M.bad), m = fld<int>(result, M.miss);
    const int score = aprilScore(p, g, b, m);
    const int index = tierFor(score);
    Tier& tier = g_tiers[index];
    // 3.12.0 MoveNext formats IntScore at 0x1f03c48 and exits at 0x1f04314
    // before SetAprilFoolScore. The base formatter supplies the same real score.
    Obj* difficulty = fld<Obj*>(loc, M.difficulty);
    if (alive(difficulty)) setText(difficulty, "SP  Lv.?");  // 3.12.0 MoveNext 0x1f03cc4 onward
    showRating(loc, tier);
    LOG("af2025: P%d G%d B%d M%d, real %07d, April Fools %07d, tier %s", p, g, b, m,
        fld<int>(result, M.intScore), score, tier.clipName);

    Obj* aas = fld<Obj*>(loc, M.aas);
    if (!alive(aas)) {
        PM_ONCE("af2025: result AddressableAudioSource missing");
        return;
    }
    if (!alive((Obj*)tier.clip.get())) tier.clip.set(aprilfoolClip(tier.audio, tier.clipName));
    if (!alive((Obj*)tier.clip.get())) {
        LOG("af2025: result music asset missing (%s)", tier.audio);
        return;
    }
    g_musicSource.set(aas);
    g_musicTier = index;
}

bool playNext(Obj* self, const MethodInfo* method) {
    if (g_musicTier >= 0 && fld<int>(self, M.playState) == 1) {
        Obj* aas = fld<Obj*>(self, M.playThis);
        if (aas == g_musicSource.get() && alive(aas)) {
            // 4.0.1.2 AudioSourcePlay 0x1db88e4 resumes after loadOver and calls AudioSource.Play.
            // Install the new clip before that call, using the scene's own loop, volume and fades.
            Tier& tier = g_tiers[g_musicTier];
            Obj* clip = (Obj*)tier.clip.get();
            Obj* source = fld<Obj*>(aas, M.source);
            void* args[] = {clip};
            if (alive(source) && alive(clip) && invokeSafe(M.setClip, source, args)) {
                fld<Obj*>(aas, M.clipFile) = clip;
                LOG("af2025: playing %s on the result AudioSource", tier.clipName);
            } else {
                PM_ONCE("af2025: could not set the result AudioSource clip");
            }
            g_musicTier = -1;
            g_musicSource.clear();
        }
    }
    return g_playNext(self, method);
}

bool skipCollection(Obj* self, const MethodInfo* method, Obj* loc, bool yukifuri) {
    // 4.0.1.2 result MoveNext state 1 plays BGM, then branches around GetCollection
    // at 0x1d83e48..0x1d83e60 when _canNotRetry is set. Undo the branch's only UI change
    // (DisableRetryButton at 0x1d80670) before the first result frame.
    bool& noRetry = fld<bool>(loc, M.noRetry);
    if (noRetry || fld<bool>(loc, M.bossUnlock)) return g_resultNext(self, method);
    Obj* retry = fld<Obj*>(loc, M.retryButton);
    if (!alive(retry)) {
        LOG("af%s: result retry button missing, collection bypass unavailable", yukifuri ? "2023" : "2025");
        return g_resultNext(self, method);
    }
    const bool interactable = callm<bool>(M.getInteractable, retry);
    noRetry = true;
    const bool next = g_resultNext(self, method);
    noRetry = false;
    if (interactable && alive(retry)) callm<void>(M.setInteractable, retry, true);
    if (yukifuri) {
        PM_ONCE("af2023: skipped GetCollection for Yukifuri SP");
    } else {
        PM_ONCE("af2025: skipped GetCollection for Dlyrotz SP");
    }
    return next;
}

bool resultNext(Obj* self, const MethodInfo* method) {
    const int state = fld<int>(self, M.resultState);
    if (state == 0) {
        g_musicTier = -1;
        g_musicSource.clear();
    }
    const char* id = courseClean() ? nullptr : aprilfoolLevelId();
    const bool yukifuri = id && !strcmp(id, "AF2023Yukifuri");
    const bool dlyrotz = id && !strcmp(id, "AF2025Dlyrotz");
    if ((!yukifuri && !dlyrotz) || !aprilfoolExtras()) return g_resultNext(self, method);
    Obj* loc = fld<Obj*>(self, M.resultThis);
    if (!alive(loc)) return g_resultNext(self, method);
    if (state == 1) return skipCollection(self, method, loc, yukifuri);

    const bool next = g_resultNext(self, method);
    if (state == 0 && next) {
        static bool loggedYukifuri;
        if (dlyrotz && g_dlyrotzReady) prepareDlyrotz(loc);
        if (yukifuri && !loggedYukifuri) {
            loggedYukifuri = true;
            // 2.5.1 MoveNext 0x21ad67c uses iN for SP. 4.0.1.2 SetResultAudio 0x1d80764
            // selects the same iN for the pack's IN slot, so keep the game's own clip.
            Obj* aas = fld<Obj*>(loc, M.aas);
            char key[128] = "", expected[128] = "";
            utf8(fld<Il2CppString*>(loc, M.inKey), expected, sizeof expected);
            if (alive(aas)) utf8(fld<Il2CppString*>(aas, M.clipKey), key, sizeof key);
            LOG("af2023: Yukifuri result BGM %s (iN %s)", key[0] ? key : "missing",
                key[0] && !strcmp(key, expected) ? "confirmed" : "mismatch");
        }
    }
    return next;
}

}  // namespace

bool af2023Install() {
    Il2CppClass* loc = findClass("", "LevelOverControl");
    Il2CppClass* aas = findClass("", "AddressableAudioSource");
    Il2CppClass* start = loc ? findNestedPrefix(loc, "<Start>d__") : nullptr;
    Il2CppClass* selectable = findClass("UnityEngine.UI", "Selectable");
    M.resultState = fieldOffset(start, "<>1__state");
    M.resultThis = fieldOffset(start, "<>4__this");
    M.noRetry = fieldOffset(loc, "_canNotRetry");
    M.bossUnlock = fieldOffset(loc, "_unlockBossSong");
    M.retryButton = fieldOffset(loc, "retryButton");
    M.aas = fieldOffset(loc, "audioSource");
    M.inKey = fieldOffset(loc, "iN");
    M.clipKey = fieldOffset(aas, "clipKey");
    M.getInteractable = findMethod(selectable, "get_interactable", 0);
    M.setInteractable = findMethod(selectable, "set_interactable", 1);
    const MethodInfo* next = findMethod(start, "MoveNext", 0);
    if (next && M.resultState >= 0 && M.resultThis >= 0 && M.noRetry >= 0 && M.bossUnlock >= 0 &&
        M.retryButton >= 0 && M.aas >= 0 && M.inKey >= 0 && M.clipKey >= 0 && M.getInteractable && M.setInteractable)
        hookMethod(next, (void*)resultNext, &g_resultNext);
    LOG("af2023: result coroutine %s", g_resultNext ? "ready" : "unavailable");
    return g_resultNext != nullptr;
}

bool af2025Install() {
    Il2CppClass* loc = findClass("", "LevelOverControl");
    Il2CppClass* result = findClass("", "LevelResultInfo");
    Il2CppClass* aas = findClass("", "AddressableAudioSource");
    Il2CppClass* play = aas ? findNestedPrefix(aas, "<AudioSourcePlay>d__") : nullptr;
    M.resultInfo = fieldOffset(loc, "levelResultInfo");
    M.ratings = fieldOffset(loc, "ratings");
    M.difficulty = fieldOffset(loc, "songsDifficulty");
    M.intScore = fieldOffset(result, "<IntScore>k__BackingField");
    M.perfect = fieldOffset(result, "perfect");
    M.good = fieldOffset(result, "good");
    M.bad = fieldOffset(result, "bad");
    M.miss = fieldOffset(result, "miss");
    M.image = findClass("UnityEngine.UI", "Image");
    M.hideFlags = findMethod(findClass("UnityEngine", "Object"), "set_hideFlags", 1);
    M.playState = fieldOffset(play, "<>1__state");
    M.playThis = fieldOffset(play, "<>4__this");
    M.source = fieldOffset(aas, "audioSource");
    M.clipFile = fieldOffset(aas, "clipFile");
    M.setClip = findMethod(findClass("UnityEngine", "AudioSource"), "set_clip", 1);
    const MethodInfo* next = findMethod(play, "MoveNext", 0);
    if (g_resultNext && next && M.resultInfo >= 0 && M.ratings >= 0 && M.difficulty >= 0 && M.intScore >= 0 &&
        M.perfect >= 0 && M.good >= 0 && M.bad >= 0 && M.miss >= 0 && M.image && M.hideFlags &&
        M.playState >= 0 && M.playThis >= 0 && M.source >= 0 && M.clipFile >= 0 && M.setClip)
        hookMethod(next, (void*)playNext, &g_playNext);
    g_dlyrotzReady = g_playNext != nullptr;
    LOG("af2025: result rating and music %s", g_dlyrotzReady ? "ready" : "unavailable");
    return g_dlyrotzReady;
}
