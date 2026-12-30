#include "mod.h"
#include "unity.h"

using namespace il2cpp;
using namespace unity;

namespace {

constexpr char kId[] = "AF2024Retribution";
constexpr char kClassic[] = "LevelMod/100UiChange";
constexpr int kFrames = 42;  // 3.5.2 100Perfect / 100Good: 60 Hz, clip length .70 s, DestroyThis .60 s
constexpr Vec2 kCenter{.5f, .5f};
constexpr Color kWhite{1, 1, 1, 1};
constexpr float kHudPPU = 85.762146f;  // Result_4.1 sprite import settings

enum { TAP, DRAG, FLICK, HEAD, BODY, END, TAP_HL, DRAG_HL, FLICK_HL, HEAD_HL, BODY_HL, NOTE_COUNT };
enum { QUESTION = 10, COMBO_LABEL, WOW, SP, LV, TITLE, HUD_SPRITE_COUNT };
enum { PAUSE, SCORE, NAME, LEVEL, COMBO, COMBO_TEXT, HUD_COUNT };
constexpr const char* kNoteFields[] = {"Click", "Drag", "Flick", "Hold"};
constexpr const char* kChordFields[] = {"ClickHL", "DragHL", "FlickHL", "HoldHL0", "HoldHL1"};
constexpr const char* kHudFields[] = {"pause", "score", "songsName", "songsLevel", "combo", "comboText"};
constexpr const char* kGrades[] = {"F", "C", "B", "A", "S", "V", "FC", "AP"};

struct Bindings {
    Il2CppClass *sprite, *renderer, *animator, *image, *string, *list, *notes[4];
    FieldInfo* gameMain;
    int currentInfo, levelMods, listItems, listSize, startOwner, startState;
    int prefabs[4], chords[5], noteImage[4], holdHead, holdEnd, noteBad, perfect, good;
    int hud, scoreControl, hudObjects[HUD_COUNT], score, combo, ratings;
    const MethodInfo *listCtor, *hide, *makeSprite, *setSprite, *getSprite, *setLocalScale;
    const MethodInfo *getController, *getMaterial, *setMaterial, *preserveAspect, *getLayer, *setLayer;
} M;

using VoidFn = void (*)(Obj*, const MethodInfo*);
using MoveNextFn = bool (*)(Obj*, const MethodInfo*);
using StartFn = Obj* (*)(Obj*, const MethodInfo*);
VoidFn origAwake, origProgressStart, origDestroyUpdate;
MoveNextFn origLevelStart;
StartFn origResultStart;

Handle g_level, g_info, g_originalMods, g_tempMods;
Handle g_note[NOTE_COUNT], g_hudSprite[HUD_SPRITE_COUNT], g_rating[8], g_frames[2][kFrames];
Handle g_beforeClassic;
bool g_notesReady, g_hudAttempted;
Handle g_result, g_autoRating;
int g_shownRating = -1;

struct Effect {
    Handle owner, renderer;
    int kind;
    Obj* applied;  // cached frame identity, rooted in g_frames
};
Handle g_controller[2], g_material[2], g_nativeFrames[2][kFrames];
Effect g_effects[128];
int g_effectCount;
bool g_fxLogged[2];

struct Digits {
    Handle row, slots[10];
    int last;
};
struct Hud {
    Handle root, title, level, comboLabel;
    Handle originals[HUD_COUNT];
    Digits score, combo;
    Vec2 screen;
    bool placed;
} H;

Obj* object(const Handle& h) { return (Obj*)h.get(); }

bool isRetribution() {
    const char* id = aprilfoolLevelId();
    return id && !strcmp(id, kId);
}

void keep(Obj* o) {
    if (alive(o)) callm<void>(M.hide, o, 32);
}

Obj* art(Handle& cache, const char* path, float ppu, float pivotY = .5f, const Rect* rect = nullptr,
         const Handle* texture = nullptr) {
    if (alive(object(cache))) return object(cache);
    char name[128];
    snprintf(name, sizeof name, "%s/x/%s.png", kId, path);
    Obj* sprite;
    if (!rect) {
        sprite = aprilfoolSprite(name, ppu, .5f, pivotY);
    } else {
        Obj* tex = texture ? object(*texture) : aprilfoolTexture(name, nullptr, nullptr);
        sprite = alive(tex) ? callm<Obj*>(M.makeSprite, tex, *rect, Vec2{.5f, pivotY}, ppu, 0u, 0,
                                         Vec4{0, 0, 0, 0}) : nullptr;
        keep(sprite);
    }
    if (alive(sprite)) cache.set(sprite);
    else LOG("af2024: could not load %s", name);
    return sprite;
}

bool loadNotes() {
    if (alive(object(g_note[BODY_HL]))) return true;
    const char* plain[] = {"notes/tap", "notes/drag", "notes/flick"};
    const char* chord[] = {"notes/tap_hl", "notes/drag_hl", "notes/flick_hl"};
    for (int i = 0; i < 3; i++) {
        if (!alive(art(g_note[TAP + i], plain[i], 100)) || !alive(art(g_note[TAP_HL + i], chord[i], 100))) return false;
    }
    // AprilFoolUiChange's Hold2 and Hold2HL sprite rects and pivots. Both chord PNGs
    // keep row 97 so the shared boundary remains at its original fractional coordinate.
    static Handle holdTexture;
    if (!alive(object(holdTexture))) holdTexture.set(aprilfoolTexture("AF2024Retribution/x/notes/hold.png", nullptr, nullptr));
    const Rect hold[] = {{0, 0, 989, 50}, {0, 50, 989, 1900}, {0, 1950, 989, 50}};
    for (int i = 0; i < 3; i++)
        if (!alive(art(g_note[HEAD + i], "notes/hold", 100, i == 0 ? 1.f : 0.f, &hold[i], &holdTexture))) return false;
    const Rect hlHead{0, 0, 1062, 97.5238113f}, hlBody{0, .52381134f, 1062, 1852.95239f};
    return alive(art(g_note[HEAD_HL], "notes/hold_hl_head", 97.5206604f, 1, &hlHead)) &&
           alive(art(g_note[BODY_HL], "notes/hold_hl_body", 97.5206604f, 0, &hlBody));
}

bool loadHud() {
    const char* names[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "question_mark", "combo", "new", "sp", "lv",
                           "retribution sp"};
    for (int i = 0; i < HUD_SPRITE_COUNT; i++) {
        char path[48];
        snprintf(path, sizeof path, "hud/%s", names[i]);
        if (!alive(art(g_hudSprite[i], path, i == TITLE ? 100.f : kHudPPU))) return false;
    }
    return true;
}

Obj* currentInfo() {
    Obj* game = nullptr;
    il2cpp_field_static_get_value(M.gameMain, &game);
    return game ? fld<Obj*>(game, M.currentInfo) : nullptr;
}

void restoreMods() {
    Obj* info = object(g_info);
    if (info && fld<Obj*>(info, M.levelMods) == object(g_tempMods))
        fld<Obj*>(info, M.levelMods) = object(g_originalMods);
    g_tempMods.clear();
    g_originalMods.clear();
    g_info.clear();
}

bool addClassic() {
    Obj* info = currentInfo();
    if (!info) return false;
    Obj* mods = fld<Obj*>(info, M.levelMods);
    Il2CppArray* items = mods ? fld<Il2CppArray*>(mods, M.listItems) : nullptr;
    int count = mods ? fld<int>(mods, M.listSize) : 0;
    if (count < 0 || (count && (!items || (uintptr_t)count > items->max_length))) return false;
    for (int i = 0; i < count; i++) {
        char key[64];
        utf8((Il2CppString*)arrayData(items)[i], key, sizeof key);
        if (!strcmp(key, kClassic)) return true;
    }

    // LevelControl.Awake instantiates each list entry. Its Start wait predicate (4.0.1.2 0x1d7b17c)
    // compares levelModCount to the current list size. Keep the temporary list through that wait.
    Obj* copy = il2cpp_object_new(M.list);
    Handle pending;
    pending.set(copy);
    Il2CppArray* entries = copy && invokeSafe(M.listCtor, copy) ? newArray(M.string, (uintptr_t)count + 1) : nullptr;
    bool ok = entries != nullptr;
    if (ok) {
        fld<Il2CppArray*>(copy, M.listItems) = entries;
        for (int i = 0; i < count; i++) arrayData(entries)[i] = arrayData(items)[i];
        arrayData(entries)[count] = str(kClassic);
        fld<int>(copy, M.listSize) = count + 1;
        g_info.set(info);
        g_originalMods.set(mods);
        g_tempMods.set(copy);
        fld<Obj*>(info, M.levelMods) = copy;
    }
    pending.clear();
    return ok;
}

Obj* makeRoot(const char* name, Obj* parent) {
    Obj* root = newUI(name, parent);
    if (alive(root)) {
        Obj* go = gameObject(root);
        keep(go);
        callm<void>(M.setLayer, go, callm<int>(M.getLayer, gameObject(parent)));
    }
    return root;
}

void rendererSprite(Obj* go, Obj* sprite) {
    Obj* renderer = getComponent(go, M.renderer);
    // The classic and April 2024 prefabs build note renderers from the serialized
    // noteImage(s) fields. Set the renderer too when a base prefab has one already.
    if (alive(renderer)) callm<void>(M.setSprite, renderer, sprite);
}

bool applyNotes(Obj* level) {
    Obj* holder = makeRoot("AF2024 Note Templates", rt(level));
    if (!alive(holder)) return false;
    setActive(gameObject(holder), false);

    Obj* prefabs[4]{}, *controls[4]{};
    bool ok = true;
    for (int i = 0; i < 4; i++) {
        prefabs[i] = instantiate(fld<Obj*>(level, M.prefabs[i]), holder);
        controls[i] = getComponent(prefabs[i], M.notes[i]);
        if (!alive(controls[i])) ok = false;
    }
    Obj* bad = ok ? instantiate(fld<Obj*>(controls[TAP], M.noteBad), holder) : nullptr;
    Obj* badRenderer = getComponent(bad, M.renderer);
    Obj* head = ok ? fld<Obj*>(controls[3], M.holdHead) : nullptr;
    Obj* end = ok ? fld<Obj*>(controls[3], M.holdEnd) : nullptr;
    Il2CppArray* parts = ok ? newArray(M.sprite, 3) : nullptr;
    if (!alive(badRenderer) || !alive(head) || !alive(end) || !parts) {
        destroy(gameObject(holder));
        return false;
    }
    for (int i = 0; i < 4; i++) {
        keep(prefabs[i]);
        // AprilFoolUiChange note Transform prefab values. CreateNote multiplies by the game's noteScale.
        callm<void>(M.setLocalScale, rt(prefabs[i]), Vec3{.22f, .22f, 1});
        setLocalPos(rt(prefabs[i]), {0, 0, 50});
        if (i == 3) continue;
        fld<Obj*>(controls[i], M.noteImage[i]) = object(g_note[i]);
        rendererSprite(prefabs[i], object(g_note[i]));
    }
    for (int i = 0; i < 3; i++) arrayData(parts)[i] = object(g_note[HEAD + i]);
    fld<Il2CppArray*>(controls[3], M.noteImage[3]) = parts;
    rendererSprite(head, object(g_note[HEAD]));
    rendererSprite(prefabs[3], object(g_note[BODY]));
    rendererSprite(end, object(g_note[END]));
    keep(bad);
    callm<void>(M.setSprite, badRenderer, object(g_note[TAP]));
    // ClickBad is otherwise identical in both bundles: original tint, sorting order 3,
    // .18 prefab scale, the 25/60 s CilckBad alpha curve and .8 s DestroyThis lifetime.
    fld<Obj*>(controls[TAP], M.noteBad) = bad;
    for (int i = 0; i < 4; i++) fld<Obj*>(level, M.prefabs[i]) = prefabs[i];
    for (int i = 0; i < 5; i++) fld<Obj*>(level, M.chords[i]) = object(g_note[TAP_HL + i]);
    LOG("af2024: 4 crayon prefabs, 5 chord sprites and ClickBad ready");
    return true;
}

bool loadEffects(Obj* level) {
    Obj* prefabs[] = {fld<Obj*>(level, M.perfect), fld<Obj*>(level, M.good)};
    for (int kind = 0; kind < 2; kind++) {
        Obj* renderer = getComponent(prefabs[kind], M.renderer);
        Obj* animator = getComponent(prefabs[kind], M.animator);
        if (!alive(renderer) || !alive(animator)) return false;
        g_material[kind].set(callm<Obj*>(M.getMaterial, renderer));
        g_controller[kind].set(callm<Obj*>(M.getController, animator));
        g_nativeFrames[kind][0].set(callm<Obj*>(M.getSprite, renderer));
        if (!g_material[kind].h || !g_controller[kind].h || !g_nativeFrames[kind][0].h) return false;
        for (int i = 0; i < kFrames; i++) {
            char path[32];
            snprintf(path, sizeof path, "fx/%s_%05d", kind == 0 ? "perfect" : "great", 79 + i);
            if (!alive(art(g_frames[kind][i], path, 62.7450981f))) return false;
        }
    }
    return true;
}

void clearEffects() {
    for (int i = 0; i < g_effectCount; i++) {
        g_effects[i].owner.clear();
        g_effects[i].renderer.clear();
    }
    g_effectCount = 0;
    for (int kind = 0; kind < 2; kind++) {
        g_controller[kind].clear();
        g_material[kind].clear();
        for (Handle& frame : g_nativeFrames[kind]) frame.clear();
        g_fxLogged[kind] = false;
    }
}

void hkDestroyUpdate(Obj* self, const MethodInfo* method) {
    origDestroyUpdate(self, method);
    if (!g_notesReady || !g_controller[1].h || !alive(self) || courseClean()) return;
    for (int i = 0; i < g_effectCount; i++)
        if (g_effects[i].owner.get() == self) return;
    Obj* go = gameObject(self);
    Obj* anim = getComponent(go, M.animator);
    if (!alive(anim)) return;
    Obj* controller = callm<Obj*>(M.getController, anim);
    int kind = controller == object(g_controller[0]) ? 0 : controller == object(g_controller[1]) ? 1 : -1;
    if (kind < 0 || g_effectCount == 128) return;
    Obj* renderer = getComponent(go, M.renderer);
    if (!alive(renderer)) return;
    // Critical may choose a tinted clone. Use the classic prefab's shared material on this instance.
    Obj* material = object(g_material[kind]);
    if (callm<Obj*>(M.getMaterial, renderer) != material) callm<void>(M.setMaterial, renderer, material);
    Effect& fx = g_effects[g_effectCount++];
    fx.owner.set(self);
    fx.renderer.set(renderer);
    fx.kind = kind;
    fx.applied = nullptr;
}

int frameIndex(Obj* native, int kind) {
    for (int i = 0; i < kFrames; i++)
        if (g_nativeFrames[kind][i].get() == native) return i;
    char name[32];
    int len = objName(native, name, sizeof name);
    const char* prefix = kind == 0 ? "perfect_" : "great_";
    int digits = (int)strlen(prefix);
    if (len != digits + 5 || memcmp(name, prefix, digits)) return -1;
    int frame = 0;
    for (int i = digits; i < len; i++) {
        if (name[i] < '0' || name[i] > '9') return -1;
        frame = frame * 10 + name[i] - '0';
    }
    frame -= 79;
    if ((unsigned)frame >= kFrames) return -1;
    g_nativeFrames[kind][frame].set(native);
    return frame;
}

void paintEffects() {
    for (int i = 0; i < g_effectCount;) {
        Effect& fx = g_effects[i];
        Obj* renderer = object(fx.renderer);
        if (!alive(renderer)) {
            fx.owner.clear();
            fx.renderer.clear();
            fx = g_effects[--g_effectCount];
            g_effects[g_effectCount] = {};
            continue;
        }
        Obj* previous = callm<Obj*>(M.getSprite, renderer);
        if (previous && previous != fx.applied) {
            // The native Animator still sets the frame and DestroyThis still sets the lifetime.
            // Use the 3.5.2 pixels because the new Android bundle's RGB compression differs.
            int index = frameIndex(previous, fx.kind);
            if (index >= 0) {
                fx.applied = object(g_frames[fx.kind][index]);
                callm<void>(M.setSprite, renderer, fx.applied);
                if (!g_fxLogged[fx.kind]) {
                    g_fxLogged[fx.kind] = true;
                    LOG("af2024: first %s square effect, frame %d/42", fx.kind == 0 ? "Perfect" : "Good", index + 1);
                }
            }
        }
        ++i;
    }
}

Obj* picture(Obj* parent, const char* label, Obj* sprite, Vec2 pos, Vec2 size, Vec2 pivot = kCenter) {
    Obj* img = image(parent, label, SPR_SOLID, kWhite, kCenter, pos, size);
    if (!alive(img)) return nullptr;
    Obj* go = gameObject(img);
    keep(go);
    callm<void>(M.setLayer, go, callm<int>(M.getLayer, gameObject(parent)));
    keep(img);
    setSprite(img, sprite);
    Obj* t = rt(img);
    if (pivot.x != .5f || pivot.y != .5f) place(t, kCenter, pivot, pos, size);
    return img;
}

bool makeDigits(Digits& digits, Obj* parent, const char* label, int count) {
    Obj* row = makeRoot(label, parent);
    if (!alive(row)) return false;
    place(row, kCenter, kCenter, {0, 0}, {400, 100});  // level12 ScoreAprilFool / ComboAprilFool
    digits.row.set(row);
    digits.last = -1;
    for (int i = 0; i < count; i++) {
        Obj* slot = picture(row, "Digit", object(g_hudSprite[0]), {0, 0}, {39.3f, 43.4f});
        if (!alive(slot)) return false;
        digits.slots[i].set(slot);
    }
    return true;
}

void paintDigits(Digits& digits, int value, int paddedCount) {
    if (digits.last == value) return;
    digits.last = value;
    int sequence[10], count = 0, left = value;
    float width = 0;
    constexpr float widths[] = {39.3f, 21.3f, 32.7f, 32.7f, 32.7f, 32.7f, 32.7f, 32.7f, 32.7f, 32.7f};
    // 3.5.2 ScoreRender 0x1fcdb2c and ComboRender 0x1fcca18 append n % 10 first.
    while (paddedCount ? count < paddedCount : left > 0) {
        int n = left % 10;
        sequence[count++] = n;
        width += widths[n];
        left /= 10;
    }
    float x = paddedCount ? 200 - width : -width * .5f;
    for (int i = 0; i < (paddedCount ? paddedCount : 10); i++) {
        Obj* slot = object(digits.slots[i]);
        setActive(gameObject(slot), i < count);
        if (i >= count) continue;
        int n = sequence[i];
        setSprite(slot, object(g_hudSprite[n]));
        // HWComponentManager NumberProvider Image prefabs. Layout groups have zero spacing and padding.
        Obj* t = rt(slot);
        setPos(t, {x + widths[n] * .5f, 0});
        setSize(t, {widths[n], n == 1 ? 42.7f : 43.4f});
        x += widths[n];
    }
}

void clearHud() {
    H.root.clear();
    H.title.clear();
    H.level.clear();
    H.comboLabel.clear();
    for (Handle& original : H.originals) original.clear();
    Digits* rows[] = {&H.score, &H.combo};
    for (Digits* row : rows) {
        row->row.clear();
        for (Handle& slot : row->slots) slot.clear();
    }
    H.placed = false;
}

bool makeHud(Obj* level) {
    Obj* hud = fld<Obj*>(level, M.hud);
    if (!alive(hud) || !loadHud()) return false;
    Obj* native[HUD_COUNT];
    for (int i = 0; i < HUD_COUNT; i++) {
        native[i] = fld<Obj*>(hud, M.hudObjects[i]);
        if (!alive(native[i])) return false;
    }
    Obj* pause = getComponent(native[PAUSE], M.image);
    RectInfo pauseRect;
    if (!alive(pause) || !rectInfo(rt(pause), &pauseRect)) return false;
    Obj* root = makeRoot("AF2024 Handwritten HUD", rt(hud));
    if (!alive(root)) return false;
    stretch(root);
    H.root.set(root);
    H.comboLabel.set(picture(root, "COMBO", object(g_hudSprite[COMBO_LABEL]), {0, 405}, {209.4524f, 50}));
    // HWComponentManager/SongsNameAprilFool > RetributionSp: a 460 x 46 image with a bottom-left pivot.
    H.title.set(picture(root, "Retribution SP", object(g_hudSprite[TITLE]), {0, 0}, {460, 46}, {0, 0}));
    Obj* difficulty = makeRoot("SongsLevelAprilFool", root);
    H.level.set(difficulty);
    bool ok = alive(difficulty) && H.comboLabel.h && H.title.h && makeDigits(H.score, root, "ScoreAprilFool", 7) &&
              makeDigits(H.combo, root, "ComboAprilFool", 10);
    if (ok) {
        // level12 SongsLevelAprilFool: 699.5 x 100, middle right. ShowLevel 0x1fcd498 inserts an invisible LV.
        place(difficulty, kCenter, kCenter, {0, 0}, {699.5f, 100});
        constexpr float label = 77.29f, question = 32.7f;
        float left = 699.5f * .5f - 3 * label - question;
        ok = picture(difficulty, "SP", object(g_hudSprite[SP]), {left + label * .5f, 0}, {label, 43.4f}) &&
             picture(difficulty, "Lv", object(g_hudSprite[LV]), {left + label * 2.5f, 0}, {label, 43.4f}) &&
             picture(difficulty, "?", object(g_hudSprite[QUESTION]), {699.5f * .5f - question * .5f, 0}, {question, 43.4f});
    }
    if (!ok) {
        destroy(gameObject(root));
        clearHud();
        return false;
    }
    setSprite(pause, object(g_hudSprite[WOW]));
    setSize(rt(pause), {95, pauseRect.size.y});  // HandWritingComponentManager.Start 0x1fcd010
    for (int i = 0; i < HUD_COUNT; i++) {
        H.originals[i].set(native[i]);
        if (i == PAUSE) continue;
        // Keep the game's HUD visibility state, including the replay/pause paths. Neither Text.set_text
        // nor score updates can make a child of this transparent group draw (including levelmod's SP text).
        Obj* group = addCanvasGroup(native[i]);
        keep(group);
        setGroupAlpha(group, 0);
        setBlocksRaycasts(group, false);
    }
    return true;
}

void show(Obj* go, bool enabled) {
    if (alive(go) && activeSelf(go) != enabled) setActive(go, enabled);
}

void paintHud(Obj* level) {
    Obj* score = fld<Obj*>(level, M.scoreControl);
    if (!alive(score)) return;
    int combo = fld<int>(score, M.combo);
    float points = fld<float>(score, M.score);
    paintDigits(H.score, points > 0 && points < 10000000.f ? (int)points : 0, 7);
    if (combo >= 3) paintDigits(H.combo, combo, 0);  // HandWritingComponentManager.Update 0x1fcd84c
    show(gameObject(object(H.score.row)), activeSelf(object(H.originals[SCORE])));
    show(gameObject(object(H.combo.row)), combo >= 3 && activeSelf(object(H.originals[COMBO])));
    show(gameObject(object(H.comboLabel)), combo >= 3 && activeSelf(object(H.originals[COMBO_TEXT])));
    show(gameObject(object(H.title)), activeSelf(object(H.originals[NAME])));
    show(gameObject(object(H.level)), activeSelf(object(H.originals[LEVEL])));

    Vec2 screen = screenSize();
    if (screen.y <= 0 || (screen.x == H.screen.x && screen.y == H.screen.y && H.placed)) return;
    H.screen = screen;
    // HandWritingComponentManager.Update 0x1fcd918..0x1fcd9f8. LevelUICont.Update 0x24ea58c
    // uses (50.5887985 - halfW, 444.299988) before adding the handwritten pause offset (39.3, 0).
    float aspect = screen.x / screen.y;
    float half = aspect < 1.77777779f ? aspect * 500.f : 888.888916f;
    const Vec3 pausePos{50.5887985f - half + 39.3f, 444.299988f, 0};
    setLocalPos(rt(object(H.originals[PAUSE])), pausePos);
    setLocalPos(object(H.score.row), {half - 237.388794f, 445.700012f, 0});
    setLocalPos(object(H.combo.row), {0, 452, 0});
    setLocalPos(rt(object(H.title)), {40.f - half, -473.200012f, 0});
    setLocalPos(object(H.level), {half - 397.388794f, -473.200012f, 0});
    if (!H.placed)
        LOG("af2024: HUD ready, half-width %.2f; WOW %.2f/%.2f, score %.2f/445.70, level %.2f/-473.20",
            half, pausePos.x, pausePos.y, half - 237.388794f, half - 397.388794f);
    H.placed = true;
}

void resetLevel() {
    restoreMods();
    clearEffects();
    clearHud();
    g_level.clear();
    g_beforeClassic.clear();
    g_notesReady = g_hudAttempted = false;
}

void hkAwake(Obj* self, const MethodInfo* method) {
    resetLevel();
    if (!courseClean() && isRetribution()) {
        if (aprilfoolExtras()) {
            g_level.set(self);
            g_beforeClassic.set(fld<Obj*>(self, M.perfect));
            if (!loadNotes() || !addClassic()) LOG("af2024: classic prefab request skipped (notes or level mod list missing)");
        } else {
            LOG("af2024: extras off for this level");
        }
    }
    origAwake(self, method);
}

bool hkLevelStart(Obj* self, const MethodInfo* method) {
    Obj* level = fld<Obj*>(self, M.startOwner);
    // State 1 resumes after the levelMods WaitUntil, before SetInformation copies prefabs to the judge lines.
    if (g_level.h && g_level.get() == level && fld<int>(self, M.startState) == 1) {
        restoreMods();
        if (!courseClean()) {
            Obj* classic = fld<Obj*>(level, M.perfect);
            if (!alive(classic) || g_beforeClassic.get() == classic) {
                LOG("af2024: 100UiChange did not replace the level's prefabs");
            } else if (loadNotes()) {
                g_notesReady = applyNotes(level);
                if (!g_notesReady) {
                    LOG("af2024: crayon prefab clone failed");
                } else {
                    sketchLevelStart(nullptr);  // ProgressControl.Start may already have run while Addressables loaded.
                    if (loadEffects(level)) LOG("af2024: 100UiChange animation ready, 42 original frames per grade at 60 fps");
                    else {
                        clearEffects();
                        LOG("af2024: original frame substitution unavailable, using the game's 100UiChange frames");
                    }
                }
            }
        }
        g_beforeClassic.clear();
    }
    return origLevelStart(self, method);
}

void hkProgressStart(Obj* self, const MethodInfo* method) {
    origProgressStart(self, method);
    if (g_notesReady && alive(object(g_level)) && !courseClean()) {
        // The sketch renderer replaces the native notes and squares. Detach its level clock for
        // this chart; the normal ProgressControl.Start hook attaches it again in other levels.
        sketchLevelStart(nullptr);
    }
}

void paintAutoRating() {
    if (!g_result.h) return;
    Obj* loc = object(g_result);
    Obj* img = object(g_autoRating);
    if (!alive(loc) || !alive(img)) {
        g_result.clear();
        g_autoRating.clear();
        g_shownRating = -1;
        return;
    }
    Il2CppArray* ratings = fld<Il2CppArray*>(loc, M.ratings);
    int selected = -1;
    for (unsigned i = 0; ratings && i < 8 && i < ratings->max_length; i++) {
        if (activeSelf((Obj*)arrayData(ratings)[i])) {
            selected = (int)i;
            break;
        }
    }
    if (selected == g_shownRating) return;
    g_shownRating = selected;
    if (selected >= 0) setSprite(img, object(g_rating[selected]));
    show(gameObject(img), selected >= 0);
}

void frame(void*) {
    paintAutoRating();
    if (!g_level.h) return;
    Obj* level = object(g_level);
    if (!alive(level)) {
        resetLevel();
        return;
    }
    if (courseClean()) return;
    if (!g_hudAttempted) {
        g_hudAttempted = true;
        if (!makeHud(level)) LOG("af2024: handwritten HUD unavailable (canvas, fields or sprites missing)");
    }
    if (alive(object(H.root))) paintHud(level);
    paintEffects();
}

bool makeAutoRating(Obj* loc, Obj* const* native) {
    // PhiMe's autoplay result rotates the original rating and attaches Clawd to it. Draw the
    // 3.5.2 artwork as a sibling so it follows the Ratings animation and keeps its own orientation.
    Obj* parent = parentOf(rt(native[0]));
    if (!alive(parent)) return false;
    Obj* img = picture(parent, "AF2024 Rating", object(g_rating[0]), {0, 0}, {0, 0});
    if (!alive(img)) return false;
    stretch(rt(img));
    setActive(gameObject(img), false);
    for (int i = 0; i < 8; i++) {
        Obj* group = addCanvasGroup(gameObject(native[i]));
        keep(group);
        setGroupAlpha(group, 0);  // keep the existing ShareScore buttons interactive
    }
    g_result.set(loc);
    g_autoRating.set(img);
    g_shownRating = -1;
    return true;
}

Obj* hkResultStart(Obj* self, const MethodInfo* method) {
    // SetRating is called directly from Start.MoveNext (0x1d83ee8 -> 0x1d8106c), so it is
    // the stock Start message we can hook. Replace all eight Images before it selects one.
    if (!courseClean() && isRetribution() && aprilfoolExtras()) {
        Il2CppArray* ratings = fld<Il2CppArray*>(self, M.ratings);
        Obj* images[8];
        bool ok = ratings && ratings->max_length >= 8;
        for (int i = 0; ok && i < 8; i++) {
            images[i] = getComponent((Obj*)arrayData(ratings)[i], M.image);
            char path[32];
            snprintf(path, sizeof path, "ratings/%s", kGrades[i]);
            ok = alive(images[i]) && alive(art(g_rating[i], path, kHudPPU));
        }
        if (ok && !(autoplayLevelActive() && makeAutoRating(self, images))) {
            for (int i = 0; i < 8; i++) {
                setSprite(images[i], object(g_rating[i]));
                // 3.5.2 level13 Ratings (1) and 4.0.1.2 Ratings have the same stretched child rects
                // in a 219.897736 x 232.782379 container. The old Image used preserveAspect=false.
                callm<void>(M.preserveAspect, images[i], false);
            }
        }
        LOG("af2024: %s", ok ? "handwritten result images installed (F C B A S V FC AP)" :
                              "handwritten result images unavailable (ratings array, Image or sprite missing)");
    }
    return origResultStart(self, method);
}

}  // namespace

bool af2024OwnsNotes() { return g_notesReady && alive(object(g_level)) && !courseClean(); }

bool af2024Install() {
    auto lc = findClass("", "LevelControl");
    auto lcs = lc ? findNestedPrefix(lc, "<Start>d__") : nullptr;
    auto pc = findClass("", "ProgressControl");
    auto gi = findClass("", "GameInformation");
    auto info = findClass("", "LevelStartInfo");
    auto hud = findClass("", "LevelUICont");
    auto score = findClass("", "ScoreControl");
    auto result = findClass("", "LevelOverControl");
    auto expiry = findClass("", "DestroyThis");
    auto unityObject = findClass("UnityEngine", "Object");
    auto go = findClass("UnityEngine", "GameObject");
    auto baseRenderer = findClass("UnityEngine", "Renderer");
    M.sprite = findClass("UnityEngine", "Sprite");
    M.renderer = findClass("UnityEngine", "SpriteRenderer");
    M.animator = animatorClass();
    M.image = findClass("UnityEngine.UI", "Image");
    M.string = findClass("System", "String");
    if (!lc || !lcs || !pc || !gi || !info || !hud || !score || !result || !expiry || !unityObject || !go ||
        !baseRenderer || !M.sprite || !M.renderer || !M.animator || !M.image || !M.string) {
        LOG("af2024: required classes missing");
        return false;
    }
    const char* controls[] = {"ClickControl", "DragControl", "FlickControl", "HoldControl"};
    for (int i = 0; i < 4; i++) {
        M.notes[i] = findClass("", controls[i]);
        M.prefabs[i] = fieldOffset(lc, kNoteFields[i]);
        M.noteImage[i] = fieldOffset(M.notes[i], i == 3 ? "noteImages" : "noteImage");
        if (M.prefabs[i] < 0 || M.noteImage[i] < 0) return false;
    }
    for (int i = 0; i < 5; i++) {
        M.chords[i] = fieldOffset(lc, kChordFields[i]);
        if (M.chords[i] < 0) return false;
    }
    for (int i = 0; i < HUD_COUNT; i++) {
        M.hudObjects[i] = fieldOffset(hud, kHudFields[i]);
        if (M.hudObjects[i] < 0) return false;
    }
    M.gameMain = il2cpp_class_get_field_from_name(gi, "_main");
    M.currentInfo = fieldOffset(gi, "levelStartInfo");
    M.levelMods = fieldOffset(info, "levelMods");
    FieldInfo* list = il2cpp_class_get_field_from_name(info, "levelMods");
    M.list = list ? il2cpp_class_from_type(il2cpp_field_get_type(list)) : nullptr;
    M.listItems = fieldOffset(M.list, "_items");
    M.listSize = fieldOffset(M.list, "_size");
    M.startOwner = fieldOffset(lcs, "<>4__this");
    M.startState = fieldOffset(lcs, "<>1__state");
    M.holdHead = fieldOffset(M.notes[3], "holdHead");
    M.holdEnd = fieldOffset(M.notes[3], "holdEnd");
    M.noteBad = fieldOffset(M.notes[TAP], "noteBad");
    M.perfect = fieldOffset(lc, "perfectJudge");
    M.good = fieldOffset(lc, "goodJudge");
    M.hud = fieldOffset(lc, "levelUICont");
    M.scoreControl = fieldOffset(lc, "scoreControl");
    M.score = fieldOffset(score, "_score");
    M.combo = fieldOffset(score, "_combo");
    M.ratings = fieldOffset(result, "ratings");

    M.listCtor = findMethod(M.list, ".ctor", 0);
    M.hide = findMethod(unityObject, "set_hideFlags", 1);
    M.makeSprite = findMethod(M.sprite, "Create", 7);
    M.getSprite = findMethod(M.renderer, "get_sprite", 0);
    M.setSprite = findMethod(M.renderer, "set_sprite", 1);
    M.setLocalScale = findMethod(transformClass(), "set_localScale", 1);
    M.getController = findMethod(M.animator, "get_runtimeAnimatorController", 0);
    M.getMaterial = findMethod(baseRenderer, "get_sharedMaterial", 0);
    M.setMaterial = findMethod(baseRenderer, "set_material", 1);
    M.preserveAspect = findMethod(M.image, "set_preserveAspect", 1);
    M.getLayer = findMethod(go, "get_layer", 0);
    M.setLayer = findMethod(go, "set_layer", 1);
    auto awake = findMethod(lc, "Awake", 0);
    auto levelStart = findMethod(lcs, "MoveNext", 0);
    auto progressStart = findMethod(pc, "Start", 0);
    auto resultStart = findMethod(result, "Start", 0);
    auto destroyUpdate = findMethod(expiry, "Update", 0);
    const int offsets[] = {M.currentInfo, M.levelMods, M.listItems, M.listSize, M.startOwner, M.startState, M.holdHead,
                           M.holdEnd, M.noteBad, M.perfect, M.good, M.hud, M.scoreControl, M.score, M.combo, M.ratings};
    const MethodInfo* methods[] = {M.listCtor, M.hide, M.makeSprite, M.getSprite, M.setSprite, M.setLocalScale,
                                   M.getController, M.getMaterial, M.setMaterial, M.preserveAspect, M.getLayer,
                                   M.setLayer, awake, levelStart, progressStart, resultStart, destroyUpdate};
    bool valid = M.gameMain && (il2cpp_field_get_flags(M.gameMain) & 0x10);
    for (int off : offsets) valid = valid && off >= 0;
    for (auto method : methods) valid = valid && method && method->methodPointer;
    if (!valid) {
        LOG("af2024: required fields or methods missing");
        return false;
    }
    hookMethod(awake, (void*)hkAwake, &origAwake);
    hookMethod(levelStart, (void*)hkLevelStart, &origLevelStart);
    hookMethod(progressStart, (void*)hkProgressStart, &origProgressStart);
    hookMethod(destroyUpdate, (void*)hkDestroyUpdate, &origDestroyUpdate);
    hookMethod(resultStart, (void*)hkResultStart, &origResultStart);
    onEveryFrame(frame);
    LOG("af2024: level, HUD and result hooks ready");
    return true;
}
