// Spasmodic (Haocore Mix) SP. The chart supplies the picture lines' alpha, movement and rotation.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

static const char kSong[] = "AF2021Spasmodic";
static constexpr int kFirstLine = 20, kLineCount = 4;
// 1.6.5 level20 SpecialStart #298 -> sharedassets20 sprites #4/#5, sharedassets4 sprite #128.
// The texture and mesh for #4 retain the full source pixel grid and original UV origin.
static const struct {
    const char* file;
    int width, height;
    Rect rect;
    float ppu;
} kPictures[] = {
    {"AF2021Spasmodic/x/line21.png", 1024, 1024, {}, 47.407406f},
    {"AF2021Spasmodic/x/line22.png", 512, 270, {0, 0, 512, 270}, 12.5f},
    {"AF2021Spasmodic/x/line23.png", 512, 270, {0, 0, 512, 270}, 12.5f},
};

static struct {
    Il2CppClass *imageClass, *listClass, *vector2, *uint16, *spriteRenderer;
    FieldInfo* gameMain;
    int gameStartInfo, images, imageIndex, imageSprite, listItems, listSize;
    int state, control, gameInfo, rawImage, judge, lines, lineItems, lineSize, showingPic, lineBar;
    const MethodInfo *spriteCreate, *overrideGeometry, *spriteVertices, *wrapMode, *hideFlags;
    const MethodInfo *getCanvas, *canvasLayer, *canvasOrder, *setCanvasOrder, *rendererLayer, *rendererOrder, *getSprite;
} A;
static bool (*origMoveNext)(Obj*, const MethodInfo*);
static Handle g_images, g_sprites[kLineCount - 1];

static Obj* createSprite(Obj* texture, Rect rect, float ppu) {
    return callm<Obj*>(A.spriteCreate, texture, rect, Vec2{0.5f, 0.5f}, ppu, 1u, 0, Vec4{});
}

static Obj* makeMeshSprite(Obj* texture, float ppu) {
    uint8_t* bytes;
    uint32_t size;
    if (!aprilfoolPackFile("AF2021Spasmodic/x/line21.mesh", &bytes, &size)) return nullptr;
    // The original m_RD has 289 Vector2 positions after conversion to rect space and 1035 uint16 indices.
    // 4.0.1.2 requires every point inside the runtime rect. The export encloses them around m_RD.uvTransform.yw.
    constexpr uint32_t vertices = 289, indices = 1035;
    struct { Rect rect; uint32_t vertices, indices; } header{};
    if (size >= sizeof header) memcpy(&header, bytes, sizeof header);
    Obj* sprite = nullptr;
    if (header.vertices == vertices && header.indices == indices &&
        size == sizeof header + vertices * sizeof(Vec2) + indices * sizeof(uint16_t)) {
        Il2CppArray* points = newArray(A.vector2, vertices);
        Il2CppArray* triangles = newArray(A.uint16, indices);
        if (points && triangles) {
            memcpy(arrayData(points), bytes + sizeof header, vertices * sizeof(Vec2));
            memcpy(arrayData(triangles), bytes + sizeof header + vertices * sizeof(Vec2), indices * sizeof(uint16_t));
            void* args[] = {points, triangles};
            sprite = createSprite(texture, header.rect, ppu);
            if (alive(sprite)) {
                auto* actual = invokeSafe(A.overrideGeometry, sprite, args)
                                   ? callm<Il2CppArray*>(A.spriteVertices, sprite) : nullptr;
                if (!actual || actual->max_length != vertices) {
                    destroy(sprite);
                    sprite = nullptr;
                }
            }
        }
    }
    free(bytes);
    return sprite;
}

static Obj* makeSprite(int index) {
    const auto& p = kPictures[index];
    int w, h;
    Obj* texture = aprilfoolTexture(p.file, &w, &h);
    if (!alive(texture)) return nullptr;
    if (w != p.width || h != p.height) {
        destroy(texture);
        return nullptr;
    }
    callm<void>(A.wrapMode, texture, 1);  // Clamp, as in all three 1.6.5 Texture2D.m_TextureSettings.
    Obj* sprite = index == 0 ? makeMeshSprite(texture, p.ppu) : createSprite(texture, p.rect, p.ppu);
    if (!alive(sprite)) {
        if (index == 0) LOG("af2021: line 21 original sprite mesh could not be applied");
        destroy(texture);
        return nullptr;
    }
    callm<void>(A.hideFlags, sprite, 32);
    return sprite;
}

static bool prepareImages() {
    if (g_images.get()) return true;
    for (int i = 0; i < kLineCount - 1; ++i) {
        if (alive((Obj*)g_sprites[i].get())) continue;
        Obj* sprite = makeSprite(i);
        if (!sprite) {
            LOG("af2021: could not load %s", kPictures[i].file);
            return false;
        }
        g_sprites[i].set(sprite);
    }
    Obj* list = il2cpp_object_new(A.listClass);
    Il2CppArray* items = newArray(A.imageClass, kLineCount);
    if (!list || !items) return false;
    for (int i = 0; i < kLineCount; ++i) {
        Obj* image = il2cpp_object_new(A.imageClass);  // 4.0.1.2 .ctor at 0x1cb827c only calls object::.ctor.
        if (!image) return false;
        fld<int>(image, A.imageIndex) = kFirstLine + i;
        fld<Obj*>(image, A.imageSprite) = i == 0 ? nullptr : (Obj*)g_sprites[i - 1].get();
        arrayData(items)[i] = image;
    }
    fld<Il2CppArray*>(list, A.listItems) = items;
    fld<int>(list, A.listSize) = kLineCount;
    g_images.set(list);
    return true;
}

static void checkRenderers(Obj* control) {
    Obj* judge = fld<Obj*>(control, A.judge);
    Obj* lines = alive(judge) ? fld<Obj*>(judge, A.lines) : nullptr;
    Il2CppArray* items = lines ? fld<Il2CppArray*>(lines, A.lineItems) : nullptr;
    int size = lines ? fld<int>(lines, A.lineSize) : 0;
    int bound = 0;
    int sortingLayer = 0, sortingOrder = 0;
    for (int i = 0; items && size >= kFirstLine + kLineCount &&
                    items->max_length >= kFirstLine + kLineCount && i < kLineCount; ++i) {
        Obj* line = (Obj*)arrayData(items)[kFirstLine + i];
        if (!alive(line) || !fld<bool>(line, A.showingPic)) continue;
        // JudgeLineControl.Start will cache the renderer later (0x1d7800c..0x1d78014).
        Obj* bar = fld<Obj*>(line, A.lineBar);
        Obj* renderer = alive(bar) ? getComponent(bar, A.spriteRenderer) : nullptr;
        Obj* sprite = i == 0 ? nullptr : (Obj*)g_sprites[i - 1].get();
        if (!alive(renderer) || callm<Obj*>(A.getSprite, renderer) != sprite) continue;
        ++bound;
        if (i == 1) {
            sortingLayer = callm<int>(A.rendererLayer, renderer);
            sortingOrder = callm<int>(A.rendererOrder, renderer);
        }
    }
    if (bound != kLineCount) {
        LOG("af2021: LevelControl bound %d/%d picture lines (%d chart lines)", bound, kLineCount, size);
        return;
    }

    // 4.0.1.2 level12 Canvas #117 contains both backdrop graphics and sorts at Background/1.
    // Move that scene-local canvas below Background/0 so the native picture lines remain below the bars.
    Obj* raw = fld<Obj*>(control, A.rawImage);
    Obj* canvas = alive(raw) ? callm<Obj*>(A.getCanvas, raw) : nullptr;
    if (!alive(canvas) || callm<int>(A.canvasLayer, canvas) != sortingLayer) {
        LOG("af2021: bound all 4 picture lines, backdrop canvas unavailable or on a different sorting layer");
        return;
    }
    int before = callm<int>(A.canvasOrder, canvas);
    if (before >= sortingOrder) callm<void>(A.setCanvasOrder, canvas, sortingOrder - 1);
    LOG("af2021: bound lines 20 (null), 21, 22, 23 at Background/%d, backdrop order %d -> %d",
        sortingOrder, before, callm<int>(A.canvasOrder, canvas));
}

static bool moveNext(Obj* self, const MethodInfo* method) {
    int state = fld<int>(self, A.state);
    // MoveNext's jump table at 0xc364ce: state 1 captures GameInformation and starts asset loading,
    // state 2 resumes after loading the backdrop, and state 3 resumes after loading the chart.
    // Any of these can reach the line loop at 0x1d7bf8c, which reads GameInformation.levelStartInfo at 0x1d7c190.
    if (state < 1 || state > 3) return origMoveNext(self, method);
    const char* id = aprilfoolLevelId();
    if (!id || strcmp(id, kSong)) return origMoveNext(self, method);
    if (courseClean() || challengeRunning()) {
        if (state == 1) LOG("af2021: skipped in clean course mode");
        return origMoveNext(self, method);
    }
    if (state == 1 && !prepareImages()) LOG("af2021: picture list unavailable");
    Obj* list = (Obj*)g_images.get();
    if (!list) return origMoveNext(self, method);

    Obj* gi = fld<Obj*>(self, A.gameInfo);
    if (state == 1) il2cpp_field_static_get_value(A.gameMain, &gi);
    Obj* startInfo = gi ? fld<Obj*>(gi, A.gameStartInfo) : nullptr;
    if (!startInfo) {
        LOG("af2021: LevelStartInfo unavailable in state %d", state);
        return origMoveNext(self, method);
    }
    // Replace the per-play list only while the official initializer runs. Retry and other songs keep their own info.
    Obj*& images = fld<Obj*>(startInfo, A.images);
    Handle saved;
    saved.set(images);
    images = list;
    bool more = origMoveNext(self, method);
    images = (Obj*)saved.get();
    saved.clear();
    Obj* control = fld<Obj*>(self, A.control);
    if (fld<int>(self, A.state) == 4 && alive(control)) checkRenderers(control);
    return more;
}

static Il2CppClass* fieldClass(Il2CppClass* klass, const char* name) {
    FieldInfo* field = klass ? il2cpp_class_get_field_from_name(klass, name) : nullptr;
    return field ? il2cpp_class_from_type(il2cpp_field_get_type(field)) : nullptr;
}

bool af2021Install() {
    Il2CppClass* gi = findClass("", "GameInformation");
    Il2CppClass* startInfo = findClass("", "LevelStartInfo");
    Il2CppClass* level = findClass("", "LevelControl");
    Il2CppClass* start = level ? findNestedPrefix(level, "<Start>d__") : nullptr;
    Il2CppClass* judge = findClass("", "JudgeControl");
    Il2CppClass* line = findClass("", "JudgeLineControl");
    Il2CppClass* lines = fieldClass(judge, "judgeLineControls");
    Il2CppClass* sprite = findClass("UnityEngine", "Sprite");
    Il2CppClass* canvas = findClass("UnityEngine", "Canvas");
    Il2CppClass* renderer = findClass("UnityEngine", "Renderer");

    A.imageClass = findClass("", "JudgeLineImage");
    A.listClass = fieldClass(startInfo, "judgeLineImages");
    A.vector2 = findClass("UnityEngine", "Vector2");
    A.uint16 = findClass("System", "UInt16");
    A.gameMain = gi ? il2cpp_class_get_field_from_name(gi, "_main") : nullptr;
    A.gameStartInfo = fieldOffset(gi, "levelStartInfo");
    A.images = fieldOffset(startInfo, "judgeLineImages");
    A.imageIndex = fieldOffset(A.imageClass, "judgeLineIndex");
    A.imageSprite = fieldOffset(A.imageClass, "image");
    A.listItems = fieldOffset(A.listClass, "_items");
    A.listSize = fieldOffset(A.listClass, "_size");
    A.state = fieldOffset(start, "<>1__state");
    A.control = fieldOffset(start, "<>4__this");
    A.gameInfo = fieldOffset(start, "<gameInformation>5__2");
    A.rawImage = fieldOffset(level, "backgroundRawImage");
    A.judge = fieldOffset(level, "judgeControl");
    A.lines = fieldOffset(judge, "judgeLineControls");
    A.lineItems = fieldOffset(lines, "_items");
    A.lineSize = fieldOffset(lines, "_size");
    A.showingPic = fieldOffset(line, "isShowingPic");
    A.lineBar = fieldOffset(line, "judgeLineDisappear");
    A.spriteCreate = findMethod(sprite, "Create", 7);
    A.overrideGeometry = findMethod(sprite, "OverrideGeometry", 2);
    A.spriteVertices = findMethod(sprite, "get_vertices", 0);
    A.wrapMode = findMethod(findClass("UnityEngine", "Texture"), "set_wrapMode", 1);
    A.hideFlags = findMethod(findClass("UnityEngine", "Object"), "set_hideFlags", 1);
    A.getCanvas = findMethod(findClass("UnityEngine.UI", "Graphic"), "get_canvas", 0);
    A.canvasLayer = findMethod(canvas, "get_sortingLayerID", 0);
    A.canvasOrder = findMethod(canvas, "get_sortingOrder", 0);
    A.setCanvasOrder = findMethod(canvas, "set_sortingOrder", 1);
    A.rendererLayer = findMethod(renderer, "get_sortingLayerID", 0);
    A.rendererOrder = findMethod(renderer, "get_sortingOrder", 0);
    A.spriteRenderer = findClass("UnityEngine", "SpriteRenderer");
    A.getSprite = findMethod(A.spriteRenderer, "get_sprite", 0);
    const MethodInfo* next = findMethod(start, "MoveNext", 0);
    bool ok = A.gameMain && (il2cpp_field_get_flags(A.gameMain) & 0x10) && A.vector2 && A.uint16;
    const int offsets[] = {A.gameStartInfo, A.images, A.imageIndex, A.imageSprite, A.listItems, A.listSize, A.state,
                           A.control, A.gameInfo, A.rawImage, A.judge, A.lines, A.lineItems, A.lineSize, A.showingPic,
                           A.lineBar};
    for (int offset : offsets) {
        ok &= offset >= 0;
    }
    const MethodInfo* methods[] = {next, A.spriteCreate, A.overrideGeometry, A.spriteVertices, A.wrapMode, A.hideFlags,
                                   A.getCanvas, A.canvasLayer, A.canvasOrder, A.setCanvasOrder, A.rendererLayer,
                                   A.rendererOrder, A.getSprite};
    for (const MethodInfo* m : methods) {
        ok &= m && m->methodPointer;
    }
    if (ok) hookMethod(next, (void*)moveNext, &origMoveNext);
    LOG("af2021: LevelControl picture binding %s (LevelStartInfo.judgeLineImages at 0x%x)",
        origMoveNext ? "ready" : "unavailable", A.images);
    return origMoveNext != nullptr;
}
