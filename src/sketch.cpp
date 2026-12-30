// PhiSketch paper renderer. Native world-space UI renders between the two camera buffers.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

static struct {
    Il2CppClass *BR, *PC, *Preview, *Mat, *Shader, *RT, *Tex2D, *Byte, *Bundle, *CB, *RTI;
    Il2CppClass *Renderer, *Graphic, *Component, *GO, *Event, *Builtin;
    const MethodInfo *load, *loadAsset, *asset, *matCtor, *hideFlags, *black;
    const MethodInfo *setFloat, *setVector, *setTexture, *setColor;
    const MethodInfo *rtCtor, *rtCtorLinear, *create, *release, *active, *mips, *filter, *wrap;
    const MethodInfo *blit, *copy, *texW, *texH, *screenW, *screenH;
    const MethodInfo *cbCtor, *cbBlit, *cbClear, *cbName, *cbSize, *refreshCommands, *addCB, *removeCB, *rtiTex, *rtiBuiltin;
    const MethodInfo *findAllInactive, *materials, *material, *shader;
    const MethodInfo *rendererOn, *rendererSet, *forceOff, *setForceOff;
    const MethodInfo *graphicMat, *graphicRenderMat, *graphicOn, *graphicSet;
    const MethodInfo *fxCount, *fxItem, *hasBlocks, *gpuType, *gpuCompute, *colorSpace;
    int normal, subtract, camera, fx, pcNow, brOff, cmdOff;
    bool ready;
} P;

enum Target { PAR, JFA_A, JFA_B, DIST, WIDTH, FIELD, CELLS, HALF_A, HALF_B, NAT, NAT_B, MASK, ERODED, RT_COUNT };
enum Property {
    VSize, Work, Native, Normal, Subtract, CovMask, CovFlipY, VNoise, Tau, Grow, Step, Aux, Sigma,
    Grain, GrainSize, Rad, Ink, Game, Gain, RimOff, RimColor, Vignette, TouchMask, Linear, PROP_COUNT
};
static const char* const kProps[] = {
    "_VSize", "_Work", "_Native", "_Normal", "_Subtract", "_CovMask", "_CovFlipY", "_VNoise", "_Tau", "_Grow",
    "_Step", "_Aux", "_Sigma", "_Grain", "_GrainSize", "_Rad", "_Ink", "_Game", "_Gain", "_RimOff", "_RimColor", "_Vignette", "_TouchMask", "_Linear"
};
static Handle g_bundle, g_shader, g_mat, g_black, g_ink[3], g_grain[3], g_paper, g_noise, g_prop[PROP_COUNT];
static Handle g_rt[RT_COUNT], g_br, g_pc, g_preview, g_camera, g_cmd, g_preCmd;
static int g_w = 0, g_h = 0, g_vw = 0, g_workW = 0, g_event = 0, g_preEvent = 0, g_target = 0;
static int g_scene = 0, g_levels = 0;
static int g_commandKey = -1;
static int g_colorSpace = 0;
static bool g_loaded = false, g_failed = false, g_attached = false, g_preAttached = false, g_running = false, g_rtLogged = false;
static bool g_sketchKeys = false;
static bool g_levelReset = false, g_fxLogged = false;
static int g_scanMatches = 0;
static double g_nextScan = 0;
static double g_scanTime = 0;
static bool g_hideFailed = false;
static bool g_hideAvailable = false;
static bool g_gameCmdHidden = false, g_gameCmdLogged = false;
static bool g_noiseBuilt = false;
static int g_noiseBoil = -1;
static unsigned long g_noiseVersion = 0;
static void fxInstall();
static void fxLoaded();
static void fxStop();
static void fxResize();
static void fxFrame(Obj* br, Obj* camera, double t);
static bool fxCommand();
static Obj* fxGame();
static bool fullCommand();
static void fullInstall();
static void fullLoaded(int passes);
static void fullStop();
static bool hideWorld(Obj* camera);
static void fullResize();
static bool fullFrame(Obj* br, Obj* camera, double t);
static bool fullActive();
static void drawHits(double t);
static void fullFallback(const char* reason);
static void resetChartHistory();
static bool uploadPen();
static void shardDiagnostics(double t);

struct Root : Handle {
    ~Root() { clear(); }
};
static Obj* object(const Handle& h) { return (Obj*)h.get(); }
static Obj* target(Target t) { return object(g_rt[t]); }
static bool isA(Obj* o, Il2CppClass* base) {
    if (!o || !base) return false;
    for (Il2CppClass* k = il2cpp_object_get_class(o); k; k = il2cpp_class_get_parent(k))
        if (k == base) return true;
    return false;
}
static const char* className(Obj* o) { return o ? il2cpp_class_get_name(il2cpp_object_get_class(o)) : "null"; }
static const MethodInfo* method(Il2CppClass* k, const char* name, int argc, int first = -1) {
    const MethodInfo* m = findMethod(k, name, argc, first);
    if (m && m->methodPointer) return m;
    LOG("sketch: API missing %s.%s/%d", k ? il2cpp_class_get_name(k) : "?", name, argc);
    return nullptr;
}
static const MethodInfo* signature(Il2CppClass* k, const char* name, int argc, const char* const* sig) {
    const MethodInfo* m = findMethodSig(k, name, argc, sig);
    if (m && m->methodPointer) return m;
    LOG("sketch: API missing %s.%s/%d (signature)", k ? il2cpp_class_get_name(k) : "?", name, argc);
    return nullptr;
}

static bool run(const MethodInfo* m, void* self, void** args = nullptr) {
    if (m && invokeSafe(m, self, args)) return true;
    LOG("sketch: call failed: %s", m ? m->name : "missing method");
    return false;
}
static Obj* get(const MethodInfo* m, void* self = nullptr, void** args = nullptr, bool* success = nullptr) {
    bool ok = false;
    Obj* o = invokeObj(m, self, args, &ok);
    if (!ok) LOG("sketch: getter failed: %s", m ? m->name : "missing method");
    if (success) *success = ok;
    return ok ? o : nullptr;
}
static bool value(const MethodInfo* m, void* self, void* out, int n) {
    Obj* box = get(m, self);
    if (!box) return false;
    memcpy(out, il2cpp_object_unbox(box), n);
    return true;
}
static bool setInt(const MethodInfo* m, Obj* o, int i) {
    void* args[] = {&i};
    return run(m, o, args);
}
static bool setBool(const MethodInfo* m, Obj* o, bool b) {
    void* args[] = {&b};
    return run(m, o, args);
}
static bool retain(Handle& h, Obj* o) {
    h.set(o);
    return alive(o) && setInt(P.hideFlags, o, 32);
}
static bool setF(Property p, float f) {
    void* args[] = {g_prop[p].get(), &f};
    return run(P.setFloat, g_mat.get(), args);
}
static bool setV(Property p, Vec4 v) {
    void* args[] = {g_prop[p].get(), &v};
    return run(P.setVector, g_mat.get(), args);
}
static bool setT(Property p, Obj* t) {
    if (!alive(t)) return false;
    void* args[] = {g_prop[p].get(), t};
    return run(P.setTexture, g_mat.get(), args);
}
static bool blit(Obj* src, Target dst, int pass) {
    Obj* mat = object(g_mat);
    Obj* rt = target(dst);
    if ((src && !alive(src)) || !alive(rt) || !alive(mat)) return false;
    void* args[] = {src, rt, mat, &pass};
    return run(P.blit, nullptr, args);
}
static bool copy(Obj* src, Target dst) {
    void* args[] = {src, target(dst)};
    return alive(src) && alive(target(dst)) && run(P.copy, nullptr, args);
}
static bool clearTarget(Target t) {
    return copy(object(g_black), t);  // R8 takes the black texture's red channel (zero).
}
static bool resetActive() {
    void* args[] = {nullptr};
    return run(P.active, nullptr, args);
}

// A named measurement without changing the shared perf slot table outside this task's allowed files.
namespace sketch {
struct PerfScope : ::PerfScope {
    PerfScope() : ::PerfScope(-1) {}
    ~PerfScope() {
        static uint64_t start = 0, sum = 0, worst = 0;
        static int frames = 0;
        uint64_t now = perfNow(), dt = now >= t0 ? now - t0 : 0;
        if (!now || dt >= 10000000000ull) return;
        if (!start) start = now;
        sum += dt;
        if (dt > worst) worst = dt;
        frames++;
        if (now - start < 10000000000ull) return;
        LOG("perf: sketch %d frames, avg/max us per frame %d/%d", frames, (int)(sum / frames / 1000),
            (int)(worst / 1000));
        start = now;
        sum = worst = 0;
        frames = 0;
    }
};
}

struct Hidden {
    Handle obj;
    Obj* key;
    int mode;  // 0: enabled, 1: forceRenderingOff, 2: sprite enabled between note updates.
    bool graphic = false, enabled = false, hidden = false;
};
static Hidden* g_hidden = nullptr;
static int g_hiddenCount = 0, g_hiddenCap = 0;

static bool detach() {
    g_commandKey = -1;
    if (!g_attached && !g_preAttached) return true;
    bool ok = true;
    Obj* camera = object(g_camera);
    if (alive(camera)) {
        void* args[] = {&g_event, g_cmd.get()}, *pre[] = {&g_preEvent, g_preCmd.get()};
        if (g_attached) ok = run(P.removeCB, camera, args);
        if (g_preAttached) ok = run(P.removeCB, camera, pre) && ok;
    }
    // Clear even if RemoveCommandBuffer threw: a retained buffer must never draw a stale mask.
    if (g_cmd.get()) ok = run(P.cbClear, g_cmd.get()) && ok;
    if (g_preCmd.get()) ok = run(P.cbClear, g_preCmd.get()) && ok;
    if (ok) {
        g_attached = false;
        g_preAttached = false;
        g_camera.clear();
        LOG("sketch: command buffer removed");
    }
    return ok;
}
static void resetSketchHud();
static bool restore() {
    resetSketchHud();
    bool ok = true;
    for (int i = 0; i < g_hiddenCount; i++) {
        Hidden& h = g_hidden[i];
        Obj* o = object(h.obj);
        bool restored = !alive(o) || (h.mode == 2 && !h.hidden) ||
            setBool(h.mode == 1 ? P.setForceOff : h.graphic ? P.graphicSet : P.rendererSet,o,h.enabled);
        if (!restored) {
            ok = false;
            continue;
        }
        h.obj.clear();
    }
    if (ok) {
        if (g_hiddenCount) LOG("sketch: renderers restored (%d)", g_hiddenCount);
        g_hiddenCount = 0;
    }
    return ok;
}
static bool restoreGameCommands() {
    if (!g_gameCmdHidden) return true;
    Obj* br = object(g_br);
    if (!alive(br)) { g_gameCmdHidden = false; return true; }
    bool ok = run(P.refreshCommands, br);
    if (ok) g_gameCmdHidden = false;
    LOG("sketch: BlockRender.RefreshSceneColorCommands on stop: %s", ok ? "restored" : "FAILED");
    return ok;
}
static bool hideGameCommands(Obj* br) {
    Obj* cmd = fld<Obj*>(br, P.cmdOff);
    if (!cmd) return true;  // CommandBuffer is managed, not a UnityEngine.Object; it is created lazily.
    char name[160] = "unavailable";
    int bytes = -1;
    if (!g_gameCmdLogged) {
        if (P.cbName) utf8((Il2CppString*)get(P.cbName, cmd), name, sizeof name);
        if (P.cbSize) value(P.cbSize, cmd, &bytes, sizeof bytes);
    }
    g_gameCmdHidden = true;  // Restore even if Clear only partially succeeds.
    if (!run(P.cbClear, cmd)) return false;
    if (!g_gameCmdLogged) {
        LOG("sketch: game cmd cleared: '%s', sizeInBytes %d before first clear", name, bytes);
        g_gameCmdLogged = true;
    }
    return true;
}
static void logLeftOut();
static bool stop() {
    bool detached = detach(), restored = restore(), commands = restoreGameCommands();
    fxStop();
    if (g_sketchKeys) { skinSoundsApply(!courseClean() && skinActive()); g_sketchKeys = false; }
    if (detached && restored && commands) {
        if (g_running) { logLeftOut(); LOG("sketch: level stop (%d)", g_levels); }
        g_running = false;
        g_br.clear();
        g_preview.clear();
        g_rtLogged = false;
        g_fxLogged = false;
        g_nextScan = 0;
        g_scanTime = 0;
        g_hideFailed = false;
        g_gameCmdLogged = false;
    }
    return detached && restored && commands;
}
static void fail(const char* step) {
    LOG("sketch: FAILED %s; disabled for this session", step);
    g_failed = true;
    stop();
}

// Only keep the clock here. All Unity work, including cleanup, waits for sketchFrame.
void sketchLevelStart(Obj* pc) {
    g_pc.set(pc);
    g_levelReset = true;
}

static bool enumValue(Il2CppClass* k, const char* name, int* out) {
    FieldInfo* f = k ? il2cpp_class_get_field_from_name(k, name) : nullptr;
    if (!f || !(il2cpp_field_get_flags(f) & 0x10)) {
        LOG("sketch: enum MISSING %s.%s", k ? il2cpp_class_get_name(k) : "?", name);
        return false;
    }
    il2cpp_field_static_get_value(f, out);
    LOG("sketch: enum %s.%s = %d", il2cpp_class_get_name(k), name, *out);
    return true;
}
static bool loadAsset(const char* name, Il2CppClass* type, Handle& dst) {
    Root request;
    void* args[] = {str(name), typeObject(type)};
    request.set(get(P.loadAsset, g_bundle.get(), args));
    if (!request.get()) {  // AssetBundleRequest is an AsyncOperation, not a UnityEngine.Object.
        LOG("sketch: asset request FAILED %s", name);
        return false;
    }
    Obj* o = get(P.asset, request.get());
    if (!isA(o, type) || !retain(dst, o)) {
        LOG("sketch: asset FAILED %s (%s)", name, className(o));
        return false;
    }
    LOG("sketch: asset found %s", name);
    return true;
}
static bool load() {
    if (g_loaded) return true;
    LOG("sketch: loading embedded bundle");
    size_t n = 0;
    const uint8_t* data = sketchBundle(&n);
    if (!data || !n || n > 0x7fffffff) return false;
    Root bytes;
    Il2CppArray* arr = il2cpp_array_new(P.Byte, n);
    if (!arr) return false;
    bytes.set(arr);
    memcpy(arrayData(arr), data, n);
    void* args[] = {arr};
    g_bundle.set(get(P.load, nullptr, args));
    if (!alive(object(g_bundle))) return false;
    LOG("sketch: bundle loaded (%lu bytes)", (unsigned long)n);
    if (!setInt(P.hideFlags, object(g_bundle), 32) ||
        !enumValue(P.Event, "BeforeForwardAlpha", &g_preEvent) ||
        !enumValue(P.Event, "AfterForwardAlpha", &g_event) || !enumValue(P.Builtin, "CameraTarget", &g_target)) return false;
    if (!loadAsset("assets/sketch/shaders/sketchnoise.shader", P.Shader, g_shader)) return false;
    char name[100];
    for (int i = 0; i < 3; i++) {
        snprintf(name, sizeof name, "assets/sketch/textures/ink%d.png", i);
        if (!loadAsset(name, P.Tex2D, g_ink[i])) return false;
        snprintf(name, sizeof name, "assets/sketch/textures/grain%d.png", i);
        if (!loadAsset(name, P.Tex2D, g_grain[i])) return false;
    }
    if (!loadAsset("assets/sketch/textures/paper.png", P.Tex2D, g_paper) ||
        !loadAsset("assets/sketch/textures/vnoise.asset", P.Tex2D, g_noise)) return false;
    if (!setInt(P.filter, object(g_noise), 0)) return false;
    g_black.set(get(P.black));
    if (!alive(object(g_black))) return false;
    g_mat.set(il2cpp_object_new(P.Mat));
    if (!g_mat.get()) return false;
    void* ma[] = {g_shader.get()};
    if (!run(P.matCtor, g_mat.get(), ma) || !retain(g_mat, object(g_mat))) return false;
    for (int i = 0; i < PROP_COUNT; i++) {
        g_prop[i].set(str(kProps[i]));
        if (!g_prop[i].get()) return false;
    }
    if (!setF(Linear, g_colorSpace == 1 ? 1.f : 0.f)) return false;
    LOG("sketch: material made");
    fxLoaded();
    g_loaded = true;
    return true;
}
static bool assetsAlive() {
    if (!alive(object(g_bundle)) || !alive(object(g_shader)) || !alive(object(g_mat)) ||
        !alive(object(g_noise)) || !alive(object(g_paper)) || !alive(object(g_black))) return false;
    for (int i = 0; i < 3; i++)
        if (!alive(object(g_ink[i])) || !alive(object(g_grain[i]))) return false;
    return true;
}
static bool releaseTargets() {
    bool ok = true;
    for (Handle& h : g_rt) {
        Obj* o = object(h);
        if (alive(o)) {
            if (!run(P.release, o)) ok = false;
            destroy(o);
        }
        h.clear();
    }
    g_w = g_h = 0;
    return ok;
}
static bool make(Target t, int w, int h, int format, bool linear) {
    g_rt[t].set(il2cpp_object_new(P.RT));
    Obj* rt = target(t);
    if (!rt) return false;
    int depth = 0, readWrite = 1;  // RenderTextureReadWrite.Linear
    void* args[] = {&w, &h, &depth, &format, &readWrite};
    // R8 and float RTs have no sRGB variant; the four-argument ctor is equivalent for these formats.
    if (!run(P.rtCtorLinear ? P.rtCtorLinear : P.rtCtor, rt, args) || !retain(g_rt[t], rt) ||
        !setInt(P.filter, rt, linear ? 1 : 0) || !setInt(P.wrap, rt, 1) || !setBool(P.mips, rt, false)) return false;
    bool created = false;
    if (!value(P.create, rt, &created, sizeof created) || !created) return false;
    LOG("sketch: RT %d %dx%d format %d", (int)t, w, h, format);
    return true;
}
static int roundEven(float f) {
    int lo = (int)__builtin_floorf(f);
    float frac = f - lo;
    return lo + (frac > 0.5f || (frac == 0.5f && (lo & 1)) ? 1 : 0);
}
static bool resize(int w, int h) {
    if (w == g_w && h == g_h) {
        for (Handle& rt : g_rt) if (!alive(object(rt))) return false;
        return true;
    }
    if (!detach() || !releaseTargets()) return false;
    g_noiseBuilt = false;
    g_vw = roundEven(1080.f * w / h);
    g_workW = g_vw / 4;
    if (g_workW < 2) return false;
    if (!make(PAR, g_workW, 270, 16, false) || !make(JFA_A, g_workW, 270, 11, false) ||
        !make(JFA_B, g_workW, 270, 11, false) || !make(DIST, g_workW, 270, 12, false) ||
        !make(WIDTH, g_workW, 270, 14, false) || !make(FIELD, g_workW, 270, 16, false) ||
        !make(CELLS, g_workW / 2, 135, 16, true) || !make(HALF_A, g_vw / 2, 540, 16, false) ||
        !make(HALF_B, g_vw / 2, 540, 16, false) || !make(NAT, w, h, 16, false) ||
        !make(NAT_B, w, h, 16, false) || !make(MASK, w, h, 16, true) || !make(ERODED, w, h, 16, true)) return false;
    g_w = w;
    g_h = h;
    fxResize();
    LOG("sketch: RT sizes native %dx%d virtual %dx1080 work %dx270", w, h, g_vw, g_workW);
    return true;
}
static bool blur(Target src, Target tmp, Target dst, float sigma) {
    return setF(Sigma, sigma) && blit(target(src), tmp, 7) && blit(target(tmp), dst, 8);
}
static bool build(Obj* normal, Obj* subtract, float tau, int boil) {
    if (!setV(VSize, Vec4{(float)g_vw, 1080, 1.f / g_vw, 1.f / 1080}) ||
        !setV(Work, Vec4{(float)g_workW, 270, 1.f / g_workW, 1.f / 270}) ||
        !setV(Native, Vec4{(float)g_w, (float)g_h, 1.f / g_w, 1.f / g_h}) ||
        !setT(Normal, normal) || !setT(Subtract, alive(subtract) ? subtract : object(g_black)) ||
        !setV(CovMask, Vec4{1, 1, 1, 0}) || !setF(CovFlipY, 0) || !setT(VNoise, object(g_noise)) ||
        !setF(Tau, tau) || !setF(Grow, 1.18f) || !blit(nullptr, PAR, 0) || !blit(target(PAR), JFA_A, 1)) return false;
    int power = 1, biggest = g_workW > 270 ? g_workW : 270;
    while (power < biggest) power *= 2;
    Target a = JFA_A, b = JFA_B;
    for (int step = power / 2; step >= 1; step /= 2) {
        if (!setF(Step, (float)step) || !blit(target(a), b, 2)) return false;
        Target tmp = a; a = b; b = tmp;
    }
    if (!setF(Step, 1) || !blit(target(a), b, 2)) return false;  // JFA+1
    a = b;
    if (!setT(Aux, target(PAR)) || !blit(target(a), DIST, 3) || !blit(target(DIST), WIDTH, 4) ||
        !setT(Aux, target(WIDTH)) || !blit(target(DIST), FIELD, 5) || !blit(target(FIELD), CELLS, 6) ||
        !copy(target(CELLS), HALF_A) || !blur(HALF_A, HALF_B, HALF_A, 1.6f)) return false;
    Obj* grain = object(g_grain[boil / 2 % 3]);
    int gw = 0, gh = 0;
    if (!value(P.texW, grain, &gw, sizeof gw) || !value(P.texH, grain, &gh, sizeof gh) ||
        !setT(Grain, grain) || !setV(GrainSize, Vec4{(float)gw, (float)gh, 0, 0}) ||
        !setInt(P.filter, target(HALF_B), 1) || !blit(target(HALF_A), HALF_B, 9) ||
        !blit(target(HALF_B), NAT, 10) || !setInt(P.filter, target(HALF_B), 0)) return false;
    float s = g_h / 1080.f;
    int radius = roundEven(2 * s);
    return blur(NAT, NAT_B, MASK, 0.6f * s) && setF(Rad, (float)(radius < 1 ? 1 : radius)) &&
        blit(target(MASK), NAT_B, 11) && blit(target(NAT_B), ERODED, 12);
}
static double hsh(long a, long b = 0, long c = 0) {
    uint32_t x = (uint32_t)((uint64_t)a * 374761393ull + (uint64_t)b * 668265263ull +
                           (uint64_t)c * 2246822519ull + 0x9E3779B9ull);
    x = (x ^ (x >> 13)) * 1274126177u;
    return (x ^ (x >> 16)) / 4294967296.0;
}
static bool composite(float tau, int boil) {
    float s = g_h / 1080.f;
    int ox = (int)(hsh(boil, 1) * 3) - 1, oy = (int)(hsh(boil, 2) * 3) - 1;
    Obj* game = fxGame();
    return setT(Ink, object(g_ink[boil / 2 % 3])) && setT(Aux, target(ERODED)) && setT(Game, game ? game : object(g_black)) &&
        setF(Gain, game ? 1 : 0) && setF(Tau, tau) && setV(RimOff, Vec4{(float)roundEven(ox * s), (float)roundEven(oy * s), 0, 0}) &&
        setV(RimColor, Vec4{228 / 255.f, 60 / 255.f, 56 / 255.f, 1}) &&
        setV(Native, Vec4{(float)g_w, (float)g_h, 1.f / g_w, 1.f / g_h});
}
static bool attach(Obj* camera) {
    if (g_attached && camera == object(g_camera)) {
        if (!fullActive() || fullCommand()) return true;
        fullFallback("command recording failed");
    }
    if (!detach()) return false;
    if (!g_cmd.get()) {
        g_cmd.set(il2cpp_object_new(P.CB));
        if (!g_cmd.get() || !run(P.cbCtor, g_cmd.get())) return false;
    }
    if (fullActive()) {
        if (!g_preCmd.get()) {
            g_preCmd.set(il2cpp_object_new(P.CB));
            if (!g_preCmd.get() || !run(P.cbCtor,g_preCmd.get())) return false;
        }
        if (fullCommand()) {
            g_camera.set(camera); g_attached = true;
            g_preAttached = true;
            void* args[] = {&g_event,g_cmd.get()}, *pre[] = {&g_preEvent,g_preCmd.get()};
            return run(P.addCB,camera,pre) && run(P.addCB,camera,args);
        }
        fullFallback("command recording failed");
    }
    Root src, dst;
    src.set(il2cpp_object_new(P.RTI));
    dst.set(il2cpp_object_new(P.RTI));
    if (!src.get() || !dst.get()) return false;
    void* s = il2cpp_object_unbox(object(src));
    void* d = il2cpp_object_unbox(object(dst));
    void* sa[] = {target(MASK)};
    void* da[] = {&g_target};
    int pass = 13;
    void* ba[] = {s, d, g_mat.get(), &pass};
    if (!run(P.cbClear, g_cmd.get()) || !run(P.rtiTex, s, sa) || !run(P.rtiBuiltin, d, da) ||
        !run(P.cbBlit, g_cmd.get(), ba)) return false;
    fxCommand();  // A missing FX API must not stop the original noise composite.
    g_camera.set(camera);
    // Set before invoking: cleanup also removes a partially successful AddCommandBuffer.
    g_attached = true;
    void* args[] = {&g_event, g_cmd.get()};
    if (!run(P.addCB, camera, args)) return false;
    LOG("sketch: command buffer added (camera event %d, target %d, pass 13)", g_event, g_target);
    return true;
}

static bool matches(Obj* mat, Obj*) {
    if (!alive(mat)) return false;
    Obj* shader = get(P.shader, mat);
    if (!alive(shader)) return false;
    char name[128];
    objName(shader, name, sizeof name);
    const char* names[] = {"Unlit/ActiveBlock", "Unlit/DisabledBlock", "Unlit/ReadyBlock", "Unlit/TouchEffect", "Unlit/EdgeMask"};
    for (const char* n : names) if (!strcmp(name, n)) return true;
    return false;
}
// Routine per-object lines are written for the first kLogEach of a level only (a level used to write ~4000 of
// them: every hit effect and note clone); the rest are counted and summed up at level stop.
static const int kLogEach = 40;
static int g_logHide, g_logCamera, g_logShard;
static bool logEach(int& n) { return n++ < kLogEach; }
static void logLeftOut() {
    int h = g_logHide - kLogEach, c = g_logCamera - kLogEach, s = g_logShard - kLogEach;
    if (h > 0 || c > 0 || s > 0)
        LOG("sketch: left out of the log: %d 'hiding', %d 'main camera', %d 'shard disappearance' line(s)",
            h > 0 ? h : 0, c > 0 ? c : 0, s > 0 ? s : 0);
    g_logHide = g_logCamera = g_logShard = 0;
}
static void logMaterial(Obj* mat) {
    char mn[120], sn[120];
    objName(mat, mn, sizeof mn);
    Obj* shader = alive(mat) ? get(P.shader, mat) : nullptr;
    objName(shader, sn, sizeof sn);
    LOG("sketch:   material '%s', shader '%s'", mn, sn);
}
static bool remember(Obj* o, bool graphic, Obj* mat) {
    g_scanMatches++;
    for (int i = 0; i < g_hiddenCount; i++) if (g_hidden[i].obj.h && g_hidden[i].key == o) return true;
    if (g_hiddenCount == g_hiddenCap) {
        int cap = g_hiddenCap ? g_hiddenCap * 2 : 128;
        Hidden* next = (Hidden*)calloc(cap, sizeof(Hidden));
        if (!next) return false;
        if (g_hidden) { memcpy(next, g_hidden, g_hiddenCount * sizeof(Hidden)); free(g_hidden); }
        g_hidden = next;
        g_hiddenCap = cap;
    }
    Hidden& h = g_hidden[g_hiddenCount++];
    h.obj.set(o);
    h.key = o;
    h.graphic = graphic;
    h.mode = !graphic && P.forceOff && P.setForceOff ? 1 :
        !graphic && !strcmp(className(o),"SpriteRenderer") ? 2 : 0;
    h.hidden = false;
    if (!value(h.mode == 1 ? P.forceOff : graphic ? P.graphicOn : P.rendererOn, o, &h.enabled, sizeof h.enabled)) {
        h.obj.clear();
        g_hiddenCount--;
        return false;
    }
    if (logEach(g_logHide)) {
        char name[120];
        objName(gameObject(o), name, sizeof name);
        LOG("sketch: hiding %s GameObject '%s' (mode %d, original flag %d)", className(o), name, h.mode, h.enabled);
        if (mat) logMaterial(mat);
    }
    if (h.mode == 2) return true;  // Hide only after all parts of this frame have been read.
    return setBool(h.mode == 1 ? P.setForceOff : graphic ? P.graphicSet : P.rendererSet,o,h.mode == 1);
}
static bool inspectRenderer(Obj* o, Obj* br, bool log) {
    bool graphic = isA(o, P.Graphic), renderer = isA(o, P.Renderer);
    if ((!graphic && !renderer) || !alive(o)) return true;
    if (log) {
        char name[120];
        objName(gameObject(o), name, sizeof name);
        LOG("sketch:   %s GameObject '%s'", className(o), name);
    }
    if (graphic) {
        if (!P.graphicMat || !P.graphicRenderMat || !P.graphicSet || !P.graphicOn) return false;
        bool ok = false;
        Obj* mat = get(P.graphicMat, o, nullptr, &ok);
        if (!ok) return false;
        Obj* rendered = get(P.graphicRenderMat, o, nullptr, &ok);
        if (log && alive(mat)) logMaterial(mat);
        if (log && rendered != mat && alive(rendered)) logMaterial(rendered);
        return ok && (matches(rendered, br) ? remember(o, true, rendered) :
                      !matches(mat, br) || remember(o, true, mat));
    }
    bool ok = false;
    if (P.materials) {
        Il2CppArray* mats = (Il2CppArray*)get(P.materials, o, nullptr, &ok);
        if (!ok) return false;
        for (uintptr_t i = 0; mats && i < mats->max_length; i++) {
            Obj* mat = (Obj*)arrayData(mats)[i];
            if (log && alive(mat)) logMaterial(mat);
            if (matches(mat, br)) return remember(o, false, mat);
        }
    } else {
        Obj* mat = get(P.material, o, nullptr, &ok);
        if (!ok) return false;
        if (log && alive(mat)) logMaterial(mat);
        if (matches(mat, br)) return remember(o, false, mat);
    }
    return true;
}
static bool inspectComponents(Obj* go, Obj* br, bool log) {
    if (!alive(go)) return true;
    if (log) {
        char name[120];
        objName(go, name, sizeof name);
        LOG("sketch: fx GameObject '%s'", name);
    }
    Il2CppClass* types[] = {P.Renderer, P.Graphic};
    for (Il2CppClass* type : types) {
        if (!type) continue;
        Il2CppArray* comps = componentsInChildren(go, type);
        for (uintptr_t i = 0; comps && i < comps->max_length; i++)
            if (!inspectRenderer((Obj*)arrayData(comps)[i], br, log)) return false;
    }
    return true;
}
static bool inspectFx(Obj* entry, Obj* br, bool log) {
    if (!entry) return true;
    if (log) LOG("sketch: fx element %s", className(entry));
    if (isA(entry, P.Component)) {
        if (!alive(entry)) return true;
        return inspectComponents(gameObject(entry), br, log);
    }
    if (isA(entry, P.GO)) return inspectComponents(entry, br, log);
    // Lists may hold a record/boxed struct rather than a Component. Only follow component/GO fields.
    for (Il2CppClass* k = il2cpp_object_get_class(entry); k; k = il2cpp_class_get_parent(k)) {
        void* iter = nullptr;
        while (FieldInfo* f = il2cpp_class_get_fields(k, &iter)) {
            if (il2cpp_field_get_flags(f) & 0x10) continue;
            const Il2CppType* type = il2cpp_field_get_type(f);
            if (il2cpp_type_get_type(type) != IL2CPP_TYPE_CLASS) continue;
            int off = fieldOffset(k, il2cpp_field_get_name(f));
            if (off < (int)sizeof(Il2CppObject)) continue;
            Obj* child = fld<Obj*>(entry, off);
            if (log && isA(child, P.Mat) && alive(child)) logMaterial(child);
            if (isA(child, P.Component) && alive(child)) {
                if (!inspectComponents(gameObject(child), br, log)) return false;
            } else if (isA(child, P.GO)) {
                if (!inspectComponents(child, br, log)) return false;
            }
        }
    }
    return true;
}
static bool scan(Obj* br) {
    int before = g_hiddenCount;
    g_scanMatches = 0;
    Obj* list = P.fx >= 0 ? fld<Obj*>(br, P.fx) : nullptr;
    int count = 0;
    if (list && P.fxCount && P.fxItem) {
        if (!value(P.fxCount, list, &count, sizeof count) || count < 0) return false;
        if (!g_fxLogged) LOG("sketch: fxRenderList %s count %d", className(list), count);
        for (int i = 0; i < count; i++) {
            void* args[] = {&i};
            bool ok = false;
            Root entry;
            entry.set(get(P.fxItem, list, args, &ok));
            if (!ok || !inspectFx(object(entry), br, !g_fxLogged)) return false;
        }
        g_fxLogged = true;
    } else if (!g_fxLogged) {
        LOG("sketch: fxRenderList unavailable; retry in 10s");
        g_fxLogged = true;
    }
    LOG("sketch: native renderers hidden %d (+%d), fx-list scan matches %d", g_hiddenCount, g_hiddenCount - before, g_scanMatches);
    return true;
}
static bool keepHidden() {
    for (int i = 0; i < g_hiddenCount; i++) {
        Hidden& h = g_hidden[i];
        Obj* o = object(h.obj);
        if (!alive(o)) {
            h.obj.clear();
            h = g_hidden[--g_hiddenCount];
            g_hidden[g_hiddenCount].obj.h = 0;
            --i;
        } else if (h.mode == 2) {
            if (!h.hidden) h.enabled = callm<bool>(P.rendererOn,o);
            if (!setBool(P.rendererSet,o,false)) return false;
            h.hidden = true;
        } else if (h.mode == 0 && !setBool(h.graphic ? P.graphicSet : P.rendererSet,o,false)) return false;
    }
    return true;
}
void sketchBeforeNotes() {
    for (int i = 0; i < g_hiddenCount; i++) {
        Hidden& h = g_hidden[i]; Obj* o = object(h.obj);
        if (h.mode != 2 || !h.hidden || !alive(o)) continue;
        if (!setBool(P.rendererSet,o,h.enabled)) { fail("restore sprite before note update"); return; }
        h.hidden = false;
    }
}
static bool nativeRendererEnabled(Obj* o) {
    // Canvas.willRenderCanvases can run more than once after the same NUM.Update.
    for (int i = 0; i < g_hiddenCount; i++) {
        const Hidden& h = g_hidden[i];
        if (h.key == o && h.mode == 2 && h.hidden) return h.enabled;
    }
    return callm<bool>(P.rendererOn,o);
}
// Optional step-3 parts share the base material, but fail independently.
static struct {
    Il2CppClass *Block, *Mesh, *V3, *V2, *C32, *I32, *Cam, *Canvas, *SR, *Notes[5];
    const MethodInfo *passes, *layer, *setLayer, *sprite, *bounds, *localBounds, *flipX, *flipY;
    const MethodInfo *point, *screen, *meshCtor, *dynamic, *clear, *vertices, *colors, *uv, *triangles, *indexFormat, *draw;
    const MethodInfo *near, *far;
    const MethodInfo *sortLayer, *sortOrder, *canvasMode, *canvasCamera, *canvasLayer, *canvasOrder, *distance, *rawTexture;
    const MethodInfo *renderMode, *texCtor, *loadRaw, *apply;
    int index, renderer, info, areaTime[3], timeType[3], subtract;
    int blocks, blockItems, blockCount, noteOff[5][3];
    bool infoValue, blocksArray, track, mesh, wash;
} X;
struct XY { double x, y; };
struct Quad { XY p[4]; };
struct Bounds { Vec3 center, extents; };
struct Sample { double t; Quad q; };
struct Area {
    Handle block, sprite;
    Bounds bounds;
    int index, samples, head, shardCrowd, rateCrowd;
    bool sub, active, wash, quadValid, rateFixed, boundsValid, shardLogged, held;
    double appear, enable, disappear, rate, rateTime;
    long shardMoment;
    Quad q, rateQuad;
    Sample history[80];  // >= 2.5 s at 30 Hz, plus transition samples.
};
struct NoteRef { Handle renderer; bool note; };
struct ByteColor { uint8_t r, g, b, a; };
static Area* g_areas = nullptr;
static int g_areaCount = 0, g_areaCap = 0;
static int* g_drawOrder = nullptr;
static int g_drawCap = 0, g_drawCount = 0;
static NoteRef* g_noteRefs = nullptr;
static int g_noteCount = 0, g_noteCap = 0;
static Handle g_mesh, g_vertices, g_colors, g_uv, g_indices;
static Handle g_gameRT, g_washRoot, g_washImage, g_washRT[3];
static Handle g_washTexture, g_washBytes;
static uint8_t* g_washPixels = nullptr;
static bool g_washUploaded = false, g_washEmpty = false, g_washLogged = false;
static Handle g_areaTexture, g_areaBytes, g_blockList;
static uint8_t* g_areaPixels = nullptr;
static bool g_areaUploaded = false, g_areaNoiseOff = false, g_crowdsDirty = false;
static bool g_collapsedDiag = false;
static int g_noiseInput = -1, g_blockListCount = -1, g_timesLogged = 0;
static unsigned long g_heldFrames = 0, g_missingFrames = 0, g_areaUploads = 0;
static unsigned long g_areaFrames = 0, g_fallbackFrames = 0;
static double g_nextBlocks = 0;
static int g_vertexCap = 0, g_indexCap = 0, g_vertexCount = 0, g_indexCount = 0;
static int g_peakChips = 0, g_peakShards = 0, g_noteLayer = 0, g_noteOrder = 0, g_noteObjectLayer = 0;
static double g_lastTime = -1e30, g_nextNotes = -1e30;
static bool g_passes = false, g_trackOff = false, g_meshOff = false, g_gameOff = false, g_washOff = false;
static bool g_gameReady = false, g_notesReady = false, g_schemaLogged = false, g_countsLogged = false;
static bool g_meshBad = false, g_fxAdded = false;
static Handle* g_pendingBlocks = nullptr;
static int g_pendingCount = 0, g_pendingCap = 0;
static void (*g_blockAwake)(Obj*, const MethodInfo*) = nullptr;
static void (*g_blockEnable)(Obj*, const MethodInfo*) = nullptr;
static void (*g_blockStart)(Obj*, const MethodInfo*) = nullptr;
static bool g_blockObserver = false, g_pendingFailed = false, g_blocksScanned = false;

// Python round(t, 2): round the exact binary double, before multiplying can lose a half-cent bit.
static long hundredth(double t) {
    uint64_t bits = 0;
    memcpy(&bits, &t, sizeof bits);
    int exponent = (int)((bits >> 52) & 2047);
    uint64_t mantissa = bits & 0xfffffffffffffull;
    if (exponent) mantissa |= 1ull << 52;
    else exponent = 1;
    uint64_t n = mantissa * 25, rounded = 0;
    int shift = 1073 - exponent;  // t * 100 = mantissa * 25 * 2^(exponent - 1073).
    if (shift > 0 && shift < 64) {
        rounded = n >> shift;
        uint64_t remainder = n & ((1ull << shift) - 1), half = 1ull << (shift - 1);
        if (remainder > half || (remainder == half && (rounded & 1))) ++rounded;
    } else if (shift <= 0) {
        rounded = -shift < 63 && n <= (0x7fffffffffffffffull >> -shift) ? n << -shift : 0x7fffffffffffffffull;
    }
    return bits >> 63 ? -(long)rounded : (long)rounded;
}

static double minD(double a, double b) { return a < b ? a : b; }
static double maxD(double a, double b) { return a > b ? a : b; }
static double clampD(double x, double a = 0, double b = 1) { return minD(b, maxD(a, x)); }
static double smoothD(double x) { x = clampD(x); return x * x * (3 - 2 * x); }
static double lengthD(double x, double y) { return __builtin_sqrt(x * x + y * y); }
static double perimeter(const Quad& q) {
    double p = 0;
    for (int i = 0; i < 4; i++) p += lengthD(q.p[i].x - q.p[(i + 1) % 4].x, q.p[i].y - q.p[(i + 1) % 4].y);
    return p;
}
static bool usableQuad(const Quad& q) {
    double area = 0;
    for (int i = 0; i < 4; i++) {
        const XY &a = q.p[i], &b = q.p[(i+1)%4];
        area += a.x*b.y-b.x*a.y;
    }
    return __builtin_fabs(area) > 1e-6 && perimeter(q) >= 1;
}
static void destroyHandle(Handle& h) {
    if (alive(object(h))) destroy(object(h));
    h.clear();
}
static void releaseRT(Handle& h) {
    if (alive(object(h))) run(P.release, h.get());
    destroyHandle(h);
}
static void clearAreas() {
    for (int i = 0; i < g_areaCount; i++) {
        g_areas[i].block.clear();
        g_areas[i].sprite.clear();
    }
    g_areaCount = 0;
    g_drawCount = 0;
    for (int i = 0; i < g_pendingCount; i++) g_pendingBlocks[i].clear();
    g_pendingCount = 0;
    g_pendingFailed = false;
    g_blocksScanned = false;
    g_blockList.clear();
    g_blockListCount = -1;
    g_crowdsDirty = false;
    g_timesLogged = 0;
    g_nextBlocks = 0;
    if (alive(object(g_mesh))) run(X.clear, g_mesh.get());
}
static void resetAreaHistory() {
    for (int i = 0; i < g_areaCount; i++) {
        Area& ar = g_areas[i];
        ar.samples = ar.head = 0;
        ar.quadValid = ar.rateFixed = ar.boundsValid = ar.active = ar.wash = ar.shardLogged = ar.held = false;
        ar.rate = 0;
    }
    g_blocksScanned = false;  // Rediscover seek-created components without dropping the chart-area input.
    g_nextBlocks = 0;
}
static void releaseAreaMask() {
    destroyHandle(g_areaTexture);
    g_areaBytes.clear();
    free(g_areaPixels);
    g_areaPixels = nullptr;
    g_areaUploaded = false;
}
static void releaseWash() {
    destroyHandle(g_washTexture);
    g_washBytes.clear();
    free(g_washPixels);
    g_washPixels = nullptr;
    g_washUploaded = g_washEmpty = false;
    for (Handle& h : g_washRT) releaseRT(h);
}
static void fxStop() {
    if (!g_countsLogged && g_running) {
        LOG("sketch: FX peak chips %d shards %d", g_peakChips, g_peakShards);
        int subtract = 0, held = 0;
        for (int i = 0; i < g_areaCount; i++) { subtract += g_areas[i].sub; held += g_areas[i].held; }
        LOG("sketch: areas %d normal %d subtract %d; last quad held %lu area-frames across %d areas; missing quad %lu area-frames",
            g_areaCount, g_areaCount - subtract, subtract, g_heldFrames, held, g_missingFrames);
        LOG("sketch: noise frames areas %lu game RTs (fallback) %lu; R8 uploads %lu", g_areaFrames, g_fallbackFrames, g_areaUploads);
        g_countsLogged = true;
    }
    shardDiagnostics(g_lastTime+0.02);
    fullStop();
    clearAreas();
    for (int i = 0; i < g_noteCount; i++) g_noteRefs[i].renderer.clear();
    g_noteCount = 0;
    destroyHandle(g_washRoot);
    g_washImage.clear();
    releaseRT(g_gameRT);
    releaseWash();
    releaseAreaMask();
    g_washLogged = false;
    destroyHandle(g_mesh);
    g_vertices.clear(); g_colors.clear(); g_uv.clear(); g_indices.clear();
    g_vertexCap = g_indexCap = g_vertexCount = g_indexCount = 0;
    g_fxAdded = false;
    g_notesReady = g_gameReady = false;
    g_trackOff = g_meshOff = g_gameOff = g_washOff = false;
    g_nextNotes = -1e30;
    g_lastTime = -1e30;
    g_peakChips = g_peakShards = 0;
    g_countsLogged = false;
    g_areaNoiseOff = false;
    g_noiseBuilt = false;
    g_noiseInput = -1;
    g_heldFrames = g_missingFrames = g_areaUploads = g_areaFrames = g_fallbackFrames = 0;
}
static void fxLoaded() {
    int n = 0;
    g_passes = X.passes && value(X.passes, g_mat.get(), &n, sizeof n) && n >= 17;
    fullLoaded(n);
    LOG("sketch: shader passes %d; step 3 %s (requires 17)", n, g_passes ? "available" : "off; rebuild bundles");
}
static void fxResize() {
    g_gameReady = false;
    fullResize();
    releaseRT(g_gameRT);
    releaseWash();
    releaseAreaMask();
    resetAreaHistory();
    destroyHandle(g_washRoot);
    g_washImage.clear();
}
static bool makeExtraRT(Handle& h, int w, int height, int format, bool linear, int depth = 0) {
    if (alive(object(h))) return true;
    g_commandKey = -1;
    h.set(il2cpp_object_new(P.RT));
    int rw = 1;
    void* a[] = {&w, &height, &depth, &format, &rw};
    bool created = false;
    return h.get() && run(P.rtCtorLinear ? P.rtCtorLinear : P.rtCtor, h.get(), a) && retain(h, object(h)) &&
        setInt(P.filter, object(h), linear ? 1 : 0) && setInt(P.wrap, object(h), 1) &&
        setBool(P.mips, object(h), false) && value(P.create, h.get(), &created, sizeof created) && created;
}
static Il2CppArray* all(Il2CppClass* type) {
    if (!type || !P.findAllInactive) return nullptr;
    bool inactive = true;
    void* a[] = {typeObject(type), &inactive};
    return (Il2CppArray*)get(P.findAllInactive, nullptr, a);
}
static bool growAreas() {
    if (g_areaCount < g_areaCap) return true;
    int cap = g_areaCap ? g_areaCap * 2 : 64;
    Area* next = (Area*)calloc(cap, sizeof(Area));
    if (!next) return false;
    if (g_areas) { memcpy(next, g_areas, sizeof(Area) * g_areaCount); free(g_areas); }
    g_areas = next;
    g_areaCap = cap;
    return true;
}
static void queueBlock(Obj* b) {
    if (!g_cfg.sketchNoise || !g_passes || g_failed || g_trackOff) return;
    for (int i = 0; i < g_pendingCount; i++) if (g_pendingBlocks[i].get() == b) return;
    if (g_pendingCount == g_pendingCap) {
        int cap = g_pendingCap ? g_pendingCap * 2 : 32;
        Handle* next = (Handle*)calloc(cap, sizeof(Handle));
        if (!next) { g_pendingFailed = true; return; }
        if (g_pendingBlocks) { memcpy(next, g_pendingBlocks, g_pendingCount * sizeof(Handle)); free(g_pendingBlocks); }
        g_pendingBlocks = next;
        g_pendingCap = cap;
    }
    g_pendingBlocks[g_pendingCount++].set(b);
}
static void blockAwake(Obj* b, const MethodInfo* m) { g_blockAwake(b, m); queueBlock(b); }
static void blockEnable(Obj* b, const MethodInfo* m) { g_blockEnable(b, m); queueBlock(b); }
static void blockStart(Obj* b, const MethodInfo* m) { g_blockStart(b, m); queueBlock(b); }
static bool registerBlock(Obj* b) {
    if (!alive(b)) return true;
    int index = fld<int>(b, X.index);
    void* info = X.infoValue ? (void*)((char*)b + X.info) : (void*)fld<Obj*>(b, X.info);
    if (index < 0 || !info) return true;  // Awake can run before the chart has assigned blockInfo.
    double times[3] = {};
    for (int i = 0; i < 3; i++) {
        if (X.timeType[i] == IL2CPP_TYPE_R4) {
            float f = 0;
            memcpy(&f, (char*)info + X.areaTime[i], sizeof f);
            times[i] = f;
        } else memcpy(&times[i], (char*)info + X.areaTime[i], sizeof(double));
        if (!__builtin_isfinite(times[i])) return false;
    }
    bool sub = fld<bool>(info, X.subtract);
    for (int j = 0; j < g_areaCount; j++) if (g_areas[j].index == index) {
        Area& ar = g_areas[j];
        if (ar.block.get() != b) {
            ar.block.set(b);
            ar.sprite.clear();
            ar.boundsValid = false;
        }
        return true;
    }
    if (!growAreas()) return false;
    Area& ar = g_areas[g_areaCount++];
    memset(&ar, 0, sizeof ar);
    ar.block.set(b);
    ar.index = index;
    ar.sub = sub;
    ar.appear = times[0]; ar.enable = times[1]; ar.disappear = times[2];
    ar.shardMoment = hundredth(ar.disappear);
    g_crowdsDirty = true;
    if (g_timesLogged < 3) {
        LOG("sketch: area index=%d sub=%d appear=%.9f enable=%.9f disappear=%.9f",
            ar.index, ar.sub, ar.appear, ar.enable, ar.disappear);
        ++g_timesLogged;
    }
    return true;
}
static void logSchema() {
    if (g_schemaLogged) return;
    g_schemaLogged = true;
    const char* names[] = {"lastPhase", "blockInfo"};
    for (const char* name : names) {
        FieldInfo* f = X.Block ? il2cpp_class_get_field_from_name(X.Block, name) : nullptr;
        Il2CppClass* k = f ? il2cpp_class_from_type(il2cpp_field_get_type(f)) : nullptr;
        LOG("sketch: %s type %s", name, k ? il2cpp_class_get_name(k) : "missing");
        void* it = nullptr;
        while (k && (f = il2cpp_class_get_fields(k, &it))) {
            Il2CppClass* ft = il2cpp_class_from_type(il2cpp_field_get_type(f));
            LOG("sketch:   %s.%s : %s", il2cpp_class_get_name(k), il2cpp_field_get_name(f),
                ft ? il2cpp_class_get_name(ft) : "?");
            if (!strcmp(name, "lastPhase") && (il2cpp_field_get_flags(f) & 0x10)) {
                int v = 0;
                il2cpp_field_static_get_value(f, &v);
                LOG("sketch:   phase %s = %d", il2cpp_field_get_name(f), v);
            }
        }
    }
}
static bool discoverBlocks() {
    Root root;
    Obj* preview = object(g_preview);
    Obj* list = alive(preview) && X.blocks >= 0 ? fld<Obj*>(preview, X.blocks) : nullptr;
    Il2CppArray* items = nullptr;
    int count = 0;
    if (list) {
        items = X.blocksArray ? (Il2CppArray*)list : fld<Il2CppArray*>(list, X.blockItems);
        count = X.blocksArray ? (int)items->max_length : fld<int>(list, X.blockCount);
        if (count < 0 || (items && (uintptr_t)count > items->max_length)) return false;
    }
    g_blockList.set(list);
    g_blockListCount = count;
    if (items && count > 0) {
        root.set(items);
    } else {
        root.set(all(X.Block));
        items = (Il2CppArray*)root.get();
        count = items ? (int)items->max_length : 0;
    }
    Il2CppArray* arr = (Il2CppArray*)root.get();
    if (!arr) return false;
    int before = g_areaCount;
    bool complete = count > 0;
    for (int i = 0; i < count; i++) {
        Obj* b = (Obj*)arrayData(arr)[i];
        if (!alive(b) || fld<int>(b, X.index) < 0 || (!X.infoValue && !fld<Obj*>(b, X.info))) complete = false;
        if (!registerBlock(b)) return false;
    }
    g_blocksScanned = complete && g_areaCount > 0;
    if (g_areaCount != before) LOG("sketch: chart areas %d (+%d), discovery %s, complete %d",
        g_areaCount, g_areaCount - before, list && count > 0 ? "previewBlocks" : "inactive scan", g_blocksScanned);
    return true;
}
static bool quadAtRenderer(Area& ar, Obj* renderer, Obj* camera) {
    Obj* sprite = callm<Obj*>(X.sprite, renderer);
    bool spriteBounds = alive(sprite) && X.bounds;
    if (ar.sprite.get() != sprite) {
        ar.sprite.set(sprite);
        ar.boundsValid = false;
    }
    if (spriteBounds) {
        if (!ar.boundsValid) {
            ar.bounds = callm<Bounds>(X.bounds, sprite);
            ar.boundsValid = true;
        }
    } else {
        ar.boundsValid = false;
        if (!X.localBounds) return false;
        ar.bounds = callm<Bounds>(X.localBounds, renderer);
    }
    const Bounds& b = ar.bounds;
    bool fx = false, fy = false;
    if (spriteBounds) {
        if (X.flipX) fx = callm<bool>(X.flipX, renderer);
        if (X.flipY) fy = callm<bool>(X.flipY, renderer);
    }
    Obj* tr = rt(renderer);
    if (!alive(tr)) return false;
    Quad q;
    for (int i = 0; i < 4; i++) {
        Vec3 p{b.center.x + ((i == 0 || i == 3) ? -b.extents.x : b.extents.x),
               b.center.y + (i < 2 ? -b.extents.y : b.extents.y), b.center.z};
        if (fx) p.x = -p.x;
        if (fy) p.y = -p.y;
        Vec3 world = callm<Vec3>(X.point, tr, p);
        Vec3 px = callm<Vec3>(X.screen, camera, world);
        if (!__builtin_isfinite(px.x) || !__builtin_isfinite(px.y)) return false;
        q.p[i] = XY{px.x * 1080.0 / g_h, (g_h - px.y) * 1080.0 / g_h};
    }
    ar.q = q;
    ar.quadValid = usableQuad(q);
    if (!ar.quadValid && !g_collapsedDiag) {
        LOG("sketch: area %d collapsed; recording zero geometry instead of holding its previous mask",ar.index);
        g_collapsedDiag = true;
    }
    return true;
}
static void sampleArea(Area& ar, double t, bool force = false) {
    if (ar.samples && !force && t - ar.history[(ar.head + 79) % 80].t < 1.0 / 30) return;
    ar.history[ar.head] = Sample{t, ar.q};
    ar.head = (ar.head + 1) % 80;
    if (ar.samples < 80) ++ar.samples;
}
static Quad sampleQuad(const Area& ar, double t) {
    if (!ar.samples) return ar.q;
    const Sample* before = nullptr;
    for (int i = 0; i < ar.samples; i++) {
        const Sample& s = ar.history[(ar.head + 80 - ar.samples + i) % 80];
        if (s.t >= t) {
            if (!before || s.t <= before->t) return s.q;
            Quad q;
            double f = clampD((t - before->t) / (s.t - before->t));
            for (int j = 0; j < 4; j++) q.p[j] = XY{before->q.p[j].x + (s.q.p[j].x - before->q.p[j].x) * f,
                                                   before->q.p[j].y + (s.q.p[j].y - before->q.p[j].y) * f};
            return q;
        }
        before = &s;
    }
    return before ? before->q : ar.q;
}
extern "C" void qsort(void* base,size_t count,size_t width,int (*compare)(const void*,const void*));
static int compareTime(const void* lhs,const void* rhs) {
    double a=*(const double*)lhs, b=*(const double*)rhs;
    return (a>b)-(a<b);
}
// Number of event times before (or equal to) t, in an already sorted array.
static int timeRank(const double* times,int count,double t,bool inclusive) {
    int lo=0,hi=count;
    while (lo<hi) {
        int mid=lo+(hi-lo)/2;
        if (times[mid]<t || (inclusive && times[mid]==t)) lo=mid+1;
        else hi=mid;
    }
    return lo;
}
static bool areaCrowds() {
    if (!g_crowdsDirty || !g_areaCount) return true;
    double* times=(double*)malloc(sizeof(double)*3*g_areaCount);
    if (!times) return false;
    double *starts=times,*ends=starts+g_areaCount,*moments=ends+g_areaCount;
    int n=0;
    for (int i=0;i<g_areaCount;i++) {
        const Area& ar=g_areas[i];
        if (ar.enable<ar.disappear) {
            starts[n]=ar.enable; ends[n]=ar.disappear; moments[n++]=ar.shardMoment;
        }
    }
    qsort(starts,n,sizeof(double),compareTime);
    qsort(ends,n,sizeof(double),compareTime);
    qsort(moments,n,sizeof(double),compareTime);
    for (int i=0;i<g_areaCount;i++) {
        Area& ar=g_areas[i];
        ar.rateTime=minD(ar.appear+.6,ar.disappear-.01);
        ar.rateCrowd=timeRank(starts,n,ar.rateTime,true)-timeRank(ends,n,ar.rateTime,true);
        ar.shardCrowd=timeRank(moments,n,ar.shardMoment,true)-timeRank(moments,n,ar.shardMoment,false);
        ar.rateFixed=false;
    }
    free(times); g_crowdsDirty=false;
    return true;
}
static bool trackBlocks(Obj* camera, double t) {
    logSchema();
    Obj* preview = object(g_preview);
    Obj* list = alive(preview) && X.blocks >= 0 ? fld<Obj*>(preview, X.blocks) : nullptr;
    int count = list ? (X.blocksArray ? (int)((Il2CppArray*)list)->max_length : fld<int>(list, X.blockCount)) : 0;
    // Retry lazy lists; a practice seek can recreate the components without changing chart indices.
    if ((!g_blocksScanned && g_scanTime >= g_nextBlocks) || list != g_blockList.get() || count != g_blockListCount) {
        if (!discoverBlocks()) return false;
        g_nextBlocks = g_scanTime + 0.1;
    }
    if (g_pendingFailed) return false;
    for (int i = 0; i < g_pendingCount; i++) {
        if (!registerBlock(object(g_pendingBlocks[i]))) return false;
        g_pendingBlocks[i].clear();
    }
    g_pendingCount = 0;
    if (!areaCrowds()) return false;
    for (int i = 0; i < g_areaCount; i++) {
        Area& ar = g_areas[i];
        bool visible = ar.appear <= t && t < ar.disappear;
        ar.active = visible && ar.enable <= t;
        ar.wash = visible && t < ar.enable;
        if (!visible) continue;
        Obj* block = object(ar.block);
        bool tracked = false;
        if (alive(block) && fld<int>(block, X.index) == ar.index) {
            Obj* ren = fld<Obj*>(block, X.renderer);
            if (alive(ren) && activeInHierarchy(gameObject(ren)) && callm<bool>(P.rendererOn, ren)) {
                tracked = quadAtRenderer(ar, ren, camera);
            }
        } else ar.block.clear();
        if (ar.active && !tracked) {
            if (ar.quadValid) { ++g_heldFrames; ar.held = true; }
            else ++g_missingFrames;
        }
        if (tracked || ar.quadValid) sampleArea(ar, t);
    }
    for (int i = 0; i < g_areaCount; i++) {
        Area& ar = g_areas[i];
        if (ar.quadValid && !ar.rateFixed) {
            ar.rateQuad = sampleQuad(ar, ar.rateTime);
            ar.rate = clampD(3.5 + perimeter(ar.rateQuad) / 85, 3.5, 30) / maxD(1, ar.rateCrowd / 8.0);
            if (t >= ar.rateTime) ar.rateFixed = true;
        }
    }
    return true;
}

static bool growMeshArrays(int nv, int ni) {
    if (nv > 65532 && !X.indexFormat) return false;
    if (nv > g_vertexCap) {
        int cap = g_vertexCap ? g_vertexCap : 256;
        while (cap < nv) cap *= 2;
        if (!X.indexFormat && cap > 65532) cap = 65532;
        Root v, c, u;
        v.set(il2cpp_array_new(X.V3, cap)); c.set(il2cpp_array_new(X.C32, cap)); u.set(il2cpp_array_new(X.V2, cap));
        if (!v.get() || !c.get() || !u.get()) return false;
        if (g_vertexCount) {
            memcpy(arrayData((Il2CppArray*)v.get()), arrayData((Il2CppArray*)g_vertices.get()), g_vertexCount * sizeof(Vec3));
            memcpy(arrayData((Il2CppArray*)c.get()), arrayData((Il2CppArray*)g_colors.get()), g_vertexCount * sizeof(ByteColor));
            memcpy(arrayData((Il2CppArray*)u.get()), arrayData((Il2CppArray*)g_uv.get()), g_vertexCount * sizeof(Vec2));
        }
        g_vertices.set(v.get()); g_colors.set(c.get()); g_uv.set(u.get());
        g_vertexCap = cap;
    }
    if (ni > g_indexCap) {
        int cap = g_indexCap ? g_indexCap : 768;
        while (cap < ni) cap *= 2;
        Root a;
        a.set(il2cpp_array_new(X.I32, cap));
        if (!a.get()) return false;
        if (g_indexCount) memcpy(arrayData((Il2CppArray*)a.get()), arrayData((Il2CppArray*)g_indices.get()), g_indexCount * sizeof(int));
        g_indices.set(a.get());
        g_indexCap = cap;
    }
    return true;
}
static void vertex(XY p, ByteColor c, Vec2 uv) {
    Vec3* v = (Vec3*)arrayData((Il2CppArray*)g_vertices.get());
    ByteColor* colors = (ByteColor*)arrayData((Il2CppArray*)g_colors.get());
    Vec2* u = (Vec2*)arrayData((Il2CppArray*)g_uv.get());
    v[g_vertexCount] = Vec3{(float)(p.x / (1080.0 * g_w / g_h) * 2 - 1), (float)(1 - p.y / 1080 * 2), 0};
    colors[g_vertexCount] = c;
    u[g_vertexCount++] = uv;
}
static void triangle(int a, int b, int c) {
    int* indices = (int*)arrayData((Il2CppArray*)g_indices.get());
    indices[g_indexCount++] = a; indices[g_indexCount++] = b; indices[g_indexCount++] = c;
}
static void polygon(const XY* p, int n, int tone, double fade, double alpha, double width, bool hollow = false) {
    if (g_meshBad) return;
    int nv = (hollow ? 0 : n) + 4 * n, ni = (hollow ? 0 : (n - 2) * 3) + 6 * n;
    if (!growMeshArrays(g_vertexCount + nv, g_indexCount + ni)) { g_meshBad = true; return; }
    static const ByteColor tones[] = {{122,28,36,0}, {104,22,30,0}, {140,36,42,0}, {96,18,26,0}};
    ByteColor fill = tones[(tone % 4 + 4) % 4], rim{228,60,56,(uint8_t)(255 * fade)};
    fill.a = (uint8_t)(alpha * fade);
    if (!hollow) {
        int base = g_vertexCount;
        for (int i = 0; i < n; i++) vertex(p[i], fill, Vec2{1000, 0});
        for (int i = 1; i < n - 1; i++) triangle(base, base + i, base + i + 1);
    }
    double half = width / 2;
    float nativeHalf = (float)(half * g_h / 1080 * (fullActive() ? 2 : 1));
    for (int i = 0; i < n; i++) {
        XY a = p[i], b = p[(i + 1) % n];
        double dx = b.x - a.x, dy = b.y - a.y, len = lengthD(dx, dy);
        if (len < 1e-9) continue;
        dx /= len; dy /= len;
        // Extend the ends by half a line width so adjacent edge quads meet.
        a.x -= dx * half; a.y -= dy * half;
        b.x += dx * half; b.y += dy * half;
        int base = g_vertexCount;
        vertex(XY{a.x - dy * half, a.y + dx * half}, rim, Vec2{nativeHalf, -1});
        vertex(XY{b.x - dy * half, b.y + dx * half}, rim, Vec2{nativeHalf, -1});
        vertex(XY{b.x + dy * half, b.y - dx * half}, rim, Vec2{nativeHalf, 1});
        vertex(XY{a.x + dy * half, a.y - dx * half}, rim, Vec2{nativeHalf, 1});
        triangle(base, base + 1, base + 2); triangle(base, base + 2, base + 3);
    }
}
static int chips(const Area& ar, double t) {
    double rate = ar.rate;
    if (rate <= 0) return 0;
    long k0 = (long)__builtin_ceil(maxD(ar.enable, t - 2.2) * rate);
    long k1 = (long)__builtin_floor(minD(t, ar.disappear - 1e-3) * rate);
    int count = 0;
    for (long k = k0; k <= k1; k++) {
        double ts = k / rate, life = 0.8 + 1.4 * hsh(ar.index, k, 1), age = t - ts;
        if (age < 0 || age > life) continue;
        if (ts < ar.appear || !ar.samples || ts < ar.history[(ar.head + 80 - ar.samples) % 80].t) continue;
        Quad q = sampleQuad(ar, ts);
        if (!usableQuad(q)) continue;
        int e = (int)(hsh(ar.index, k, 2) * 4);
        double f = hsh(ar.index, k, 3);
        XY a = q.p[e], b = q.p[(e + 1) % 4];
        double px = a.x + (b.x - a.x) * f, py = a.y + (b.y - a.y) * f;
        double cx = 0, cy = 0;
        for (XY p : q.p) { cx += p.x / 4; cy += p.y / 4; }
        double ox = px - cx, oy = py - cy, len = lengthD(ox, oy);
        if (!len) len = 1;
        ox /= len; oy /= len;
        double sp = 28 + 95 * hsh(ar.index, k, 4), drift = (hsh(ar.index, k, 5) - 0.5) * 60;
        double mv = sp * __builtin_pow(age, 0.75);
        double x = px + ox * mv - oy * drift * age, y = py + oy * mv + ox * drift * age - 10 * age;
        double fade = 1 - smoothD((age - life * 0.5) / (life * 0.5));
        if (fade <= 0.03 || x <= -20 || x >= 1080.0 * g_w / g_h + 20 || y <= -20 || y >= 1100) continue;
        double rad = 2.5 + 6.5 * __builtin_pow(hsh(ar.index, k, 6), 1.6);
        long seed = (long)ar.index * 7919 + k;
        int n = 4 + (int)(hsh(seed, 5) * 3);
        XY p[6];
        for (int j = 0; j < n; j++) {
            double angle = 6.283185307179586 * j / n + hsh(seed, j) * 0.7;
            double rr = rad * (0.55 + 0.75 * hsh(seed, j, 9));
            p[j] = XY{x + rr * __builtin_cos(angle), y + rr * __builtin_sin(angle)};
        }
        polygon(p, n, (int)(k % 4), fade, 235, rad < 6 ? 1.8 : 2.4, hsh(ar.index, k, 7) < 0.4);
        ++count;
    }
    return count;
}
static int shardBudget(const Area& ar, int crowd) {
    if (!ar.quadValid || perimeter(ar.q) < 1) return 0;
    return (int)(clampD(perimeter(ar.q)/110,3,14)/maxD(1,crowd/6.0));
}
static void shardDiagnostics(double t) {
    for (int i = 0; i < g_areaCount; i++) {
        Area& first = g_areas[i];
        if (first.shardLogged || !first.quadValid || t < first.disappear || first.enable >= first.disappear) continue;
        long moment = first.shardMoment;
        int count = 0,total = 0;
        double last = first.disappear;
        for (int j = 0; j < g_areaCount; j++) {
            const Area& ar = g_areas[j];
            if (ar.enable < ar.disappear && ar.shardMoment == moment) { ++count; last = maxD(last, ar.disappear); }
        }
        if (t < last) continue;
        for (int j = 0; j < g_areaCount; j++) {
            Area& ar = g_areas[j];
            if (ar.enable < ar.disappear && ar.shardMoment == moment) {
                ar.shardLogged = true; total += shardBudget(ar,count);
            }
        }
        if (logEach(g_logShard))
            LOG("sketch: shard disappearance t=%.2f count=%d crowd=%d spawned=%d first perimeter=%.3f units",
                moment/100.0,count,count,total,perimeter(first.q));
    }
}
static int shards(const Area& ar, double age) {
    const Quad& q = ar.q;
    int crowd = ar.shardCrowd;
    int n = shardBudget(ar,crowd);
    double cx = 0, cy = 0;
    for (XY p : q.p) { cx += p.x / 4; cy += p.y / 4; }
    int count = 0;
    for (int k = 0; k < n; k++) {
        double a = hsh(ar.index, k, 40), b = hsh(ar.index, k, 41);
        double sx = q.p[0].x + (q.p[1].x - q.p[0].x) * a + (q.p[3].x - q.p[0].x) * b;
        double sy = q.p[0].y + (q.p[1].y - q.p[0].y) * a + (q.p[3].y - q.p[0].y) * b;
        double dx = sx - cx, dy = sy - cy, len = lengthD(dx, dy);
        if (!len) len = 1;
        dx /= len; dy /= len;
        double sp = 160 + 340 * hsh(ar.index, k, 42);
        double x = sx + dx * sp * age, y = sy + dy * sp * age + 420 * age * age;
        double life = 0.45 + 0.35 * hsh(ar.index, k, 43);
        if (age > life || x <= -40 || x >= 1080.0 * g_w / g_h + 40 || y <= -40 || y >= 1120) continue;
        double fade = 1 - smoothD((age - life * 0.4) / (life * 0.6));
        double size = (9 + 16 * hsh(ar.index, k, 44)) * (1 - 0.4 * age / life);
        double rot = hsh(ar.index, k, 45) * 6.3 + age * (hsh(ar.index, k, 46) - 0.5) * 14;
        int m = 3 + (int)(hsh(ar.index, k, 47) * 2);
        XY p[4];
        for (int j = 0; j < m; j++) {
            double r = size * (0.55 + 0.6 * hsh(ar.index, k, 60 + j)), angle = rot + j * 6.283185307179586 / m;
            p[j] = XY{x + r * __builtin_cos(angle), y + r * __builtin_sin(angle)};
        }
        polygon(p, m, k, fade, 240, 2.2);
        ++count;
    }
    return count;
}
static bool meshFrame(double t) {
    if (!alive(object(g_mesh))) {
        g_commandKey = -1;
        g_mesh.set(il2cpp_object_new(X.Mesh));
        if (!g_mesh.get() || !run(X.meshCtor, g_mesh.get()) || !retain(g_mesh, object(g_mesh)) ||
            !run(X.dynamic, g_mesh.get()) || (X.indexFormat && !setInt(X.indexFormat, object(g_mesh), 1))) return false;
    }
    g_vertexCount = g_indexCount = 0;
    g_meshBad = false;
    if (g_drawCount != g_areaCount) {
        if (g_areaCount > g_drawCap) {
            int cap = g_drawCap ? g_drawCap : 64;
            while (cap < g_areaCount) cap *= 2;
            int* next = (int*)calloc(cap, sizeof(int));
            if (!next) return false;
            free(g_drawOrder);
            g_drawOrder = next;
            g_drawCap = cap;
        }
        for (int i = 0; i < g_areaCount; i++) {
            int j = i;
            while (j > 0 && g_areas[g_drawOrder[j - 1]].index > g_areas[i].index) {
                g_drawOrder[j] = g_drawOrder[j - 1];
                --j;
            }
            g_drawOrder[j] = i;
        }
        g_drawCount = g_areaCount;
    }
    int nc = 0, ns = 0;
    // Stable chart-index order, per area chips then shards (task's explicit mesh order).
    for (int i = 0; i < g_areaCount; i++) {
        const Area& ar = g_areas[g_drawOrder[i]];
        if (!ar.samples || ar.enable > t || ar.disappear + 2.2 < t || ar.enable >= ar.disappear) continue;
        if (g_trackOff) continue;
        nc += chips(ar, t);
        double age = t - ar.disappear;
        if (ar.quadValid && age >= 0 && age < 0.8) ns += shards(ar, age);
    }
    if (fullActive()) drawHits(t);
    if (nc > g_peakChips) g_peakChips = nc;
    if (ns > g_peakShards) g_peakShards = ns;
    return uploadPen();
}
static bool fxCommand() {
    g_fxAdded = false;
    if (!g_passes || !X.mesh || g_meshOff || !alive(object(g_mesh))) return true;
    float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    int submesh = 0, pass = 14;
    void* a[] = {g_mesh.get(), identity, g_mat.get(), &submesh, &pass};
    if (!run(X.draw, g_cmd.get(), a)) {
        g_meshOff = true;
        run(X.clear, g_mesh.get());
        LOG("sketch: FX off: DrawMesh failed; noise continues");
        return false;
    }
    g_fxAdded = true;
    return true;
}

static bool addNote(Obj* ren, bool note) {
    if (!alive(ren)) return true;
    for (int i = 0; i < g_noteCount; i++) if (g_noteRefs[i].renderer.get() == ren) return true;
    if (g_noteCount == g_noteCap) {
        int cap = g_noteCap ? g_noteCap * 2 : 128;
        NoteRef* next = (NoteRef*)calloc(cap, sizeof(NoteRef));
        if (!next) return false;
        if (g_noteRefs) { memcpy(next, g_noteRefs, sizeof(NoteRef) * g_noteCount); free(g_noteRefs); }
        g_noteRefs = next;
        g_noteCap = cap;
    }
    g_noteRefs[g_noteCount].renderer.set(ren);
    g_noteRefs[g_noteCount++].note = note;
    return true;
}
static void objectPath(Obj* component, char* out, int cap) {
    char name[120], tmp[768];
    objName(gameObject(component), out, cap);
    Obj* tr = rt(component);
    for (int i = 0; i < 16 && alive(tr); i++) {
        tr = parentOf(tr);
        if (!alive(tr)) break;
        objName(gameObject(tr), name, sizeof name);
        snprintf(tmp, sizeof tmp, "%s/%s", name, out);
        snprintf(out, cap, "%s", tmp);
    }
}
static bool discoverNotes(Obj* camera) {
    for (int i = 0; i < g_noteCount; i++) g_noteRefs[i].renderer.clear();
    g_noteCount = 0;
    for (int i = 0; i < 5; i++) {
        if (!X.Notes[i]) continue;
        Root root;
        root.set(all(X.Notes[i]));
        Il2CppArray* a = (Il2CppArray*)root.get();
        if (!a) return false;
        for (uintptr_t j = 0; j < a->max_length; j++) {
            Obj* c = (Obj*)arrayData(a)[j];
            if (!alive(c)) continue;
            for (int off : X.noteOff[i])
                if (off >= 0 && !addNote(fld<Obj*>(c, off), i != 0)) return false;
        }
    }
    bool hasNote = false;
    Obj* ref = nullptr;
    for (int i = 0; i < g_noteCount; i++) {
        Obj* r = object(g_noteRefs[i].renderer);
        if (!alive(r)) continue;
        int layer = callm<int>(X.layer, gameObject(r));
        if (layer < 0 || layer > 31) return false;
        if (g_noteRefs[i].note) { hasNote = true; if (!ref) ref = r; }
    }
    if (!hasNote || !ref) return true;  // notes are populated after level start; keep retrying.
    int sortLayer = 0, order = 32767, objectLayer = 0;
    if (!value(X.sortLayer, ref, &sortLayer, sizeof sortLayer)) return false;
    objectLayer = callm<int>(X.layer, gameObject(ref));
    for (int i = 0; i < g_noteCount; i++) {
        Obj* r = object(g_noteRefs[i].renderer);
        if (!alive(r)) continue;
        int sl = 0, so = 0;
        if (!value(X.sortLayer, r, &sl, sizeof sl) || !value(X.sortOrder, r, &so, sizeof so)) return false;
        if (sl == sortLayer && so < order) order = so;
    }
    if (order <= -32768) {
        g_washOff = true;
        LOG("sketch: wash off: no sorting order below -32768");
    }
    g_noteLayer = sortLayer;
    g_noteOrder = order - 1;
    g_noteObjectLayer = objectLayer;
    g_notesReady = true;
    return true;
}
static Obj* fxGame() {
    return fullActive() && !g_gameOff && g_gameReady && alive(object(g_gameRT)) ? object(g_gameRT) : nullptr;
}
static bool extraBlit(Obj* src, Handle& dst, int pass) {
    void* a[] = {src, dst.get(), g_mat.get(), &pass};
    return alive(object(dst)) && run(P.blit, nullptr, a);
}

// Step 5. All references surviving a frame are GC handles (ChartNote is a managed record).
static struct {
    Il2CppClass* Level;
    const MethodInfo *color, *position, *right, *scale, *setTarget, *clearTarget, *canvasGet, *scene, *cameraMask;
    const MethodInfo *meshV, *meshC, *meshU, *meshI, *vertexCount, *viewport;
    const MethodInfo *canvasSortLayer, *canvasSortOrder;
    int pcJudge, lines, notes, manager, lists[4], info[5], noteType, noteTime, judged, held;
    int items, count, touch, lineNotes[2], visible[5], headDestroyed, missed;
    int background[6], holdClock, perfectHold;
    bool api, touchAPI, available, off, touchOff;
} S;
struct PenStorage {
    Handle mesh, vertices, colors, uv, indices;
    int vc, ic, vn, in;
};
static PenStorage g_gamePen;
static Handle g_penRT[3], g_touchRT[2], g_vignette, g_touchMat;
static Handle g_rti[12];
enum Reject { Dead, Disabled, Inactive, Alpha, Geometry, Clipped, HiddenNote, REJECT_COUNT };
static int g_lineRejected[REJECT_COUNT], g_noteRejected[REJECT_COUNT];
static int rendererReject(Obj* renderer) {
    if (!alive(renderer)) return Dead;
    if (!nativeRendererEnabled(renderer)) return Disabled;
    if (!activeInHierarchy(gameObject(renderer))) return Inactive;
    return -1;
}
struct LineFrame {
    Handle control, renderer, transform, sprite;
    Handle notes[2];
    int noteCount[2];
    Bounds bounds;
    XY c, u;
    double half;
    Color color;
    int reject;
    bool visible, valid;
};
struct ChartEntry {
    Handle note;
    float time;
    int type, line;
    bool multi, judged, hit;
    XY last;
    double seen;
    double tickAt;
};
struct ControlEntry {
    Handle control, renderer[3], transform[3], note;
    int id, line, kind;
};
struct Hit { double t; XY p; int seed; bool good; };
static LineFrame* g_lines = nullptr;
static ChartEntry* g_chart = nullptr;
static ControlEntry* g_controls = nullptr;
static int *g_noteHash = nullptr, *g_controlHash = nullptr;
static int g_lineN = 0, g_lineCap = 0, g_chartN = 0, g_chartCap = 0, g_noteHashCap = 0;
static int g_controlN = 0, g_controlCap = 0, g_controlHashCap = 0;
static Hit* g_hits = nullptr;
static int g_hitCount = 0, g_hitCap = 0;
static Handle g_chartList;
static bool g_chartReady = false, g_lineColors[3] = {};
static bool g_lineDiag = false, g_noteDiag = false;
static unsigned g_holdDiag = 0;
static bool g_hiddenNoteDiag = false;
static int g_linesDrawn = 0, g_notesFound = 0, g_notesDrawn = 0, g_notesUnlinked = 0;
static unsigned long g_gameFrames = 0;
static int g_peakLines = 0, g_peakNotes = 0, g_peakVertices = 0, g_peakIndices = 0;
static double g_drawLog = -1e30, g_worldScan = -1e30;
static Handle g_levelControl;
static unsigned g_backgroundLogged = 0;
static bool g_backgroundMissing = false;
static const char* const kBackgroundFields[] = {
    "backgroundTranslucentImage", "backgroundRawImage", "leftUITranslucentImage",
    "leftUIRawImage", "rightUITranslucentImage", "rightUIRawImage"
};
struct NativeFx { Handle go; int frames; };
static NativeFx* g_nativeFx = nullptr;
static int g_nativeFxN = 0, g_nativeFxCap = 0;
static XY* g_path = nullptr;
static int g_pathCap = 0;

// CPython's integer seed -> init_by_array, MT19937 and 53-bit random(). Negative seeds use abs(seed).
struct PythonRandom {
    uint32_t mt[624];
    int index;
    void init(uint64_t seed) {
        mt[0] = 19650218u;
        for (int i = 1; i < 624; i++) mt[i] = 1812433253u * (mt[i-1] ^ (mt[i-1] >> 30)) + i;
        uint32_t key[2] = {(uint32_t)seed, (uint32_t)(seed >> 32)};
        int nk = key[1] ? 2 : 1, i = 1, j = 0;
        for (int k = 624; k; k--) {
            mt[i] = (mt[i] ^ ((mt[i-1] ^ (mt[i-1] >> 30)) * 1664525u)) + key[j] + j;
            if (++i == 624) { mt[0] = mt[623]; i = 1; }
            if (++j == nk) j = 0;
        }
        for (int k = 623; k; k--) {
            mt[i] = (mt[i] ^ ((mt[i-1] ^ (mt[i-1] >> 30)) * 1566083941u)) - i;
            if (++i == 624) { mt[0] = mt[623]; i = 1; }
        }
        mt[0] = 0x80000000u;
        index = 624;
    }
    uint32_t next() {
        if (index == 624) {
            for (int i = 0; i < 624; i++) {
                uint32_t y = (mt[i] & 0x80000000u) | (mt[(i+1)%624] & 0x7fffffffu);
                mt[i] = mt[(i+397)%624] ^ (y >> 1) ^ ((y & 1) ? 0x9908b0dfu : 0);
            }
            index = 0;
        }
        uint32_t y = mt[index++];
        y ^= y >> 11; y ^= (y << 7) & 0x9d2c5680u; y ^= (y << 15) & 0xefc60000u; y ^= y >> 18;
        return y;
    }
    double random() { uint32_t a = next() >> 5, b = next() >> 6; return (a * 67108864.0 + b) / 9007199254740992.0; }
    double uniform(double a, double b) { return a + (b-a) * random(); }
};
static bool fullActive() { return S.available && !S.off; }
template<class T> static bool nativeGrow(T*& data, int& capacity, int n) {
    if (n <= capacity) return true;
    int cap = capacity ? capacity : 32;
    while (cap < n) { if (cap > 0x10000000) return false; cap *= 2; }
    T* next = (T*)calloc(cap, sizeof(T));
    if (!next) return false;
    if (data) { memcpy(next, data, sizeof(T) * capacity); free(data); }
    data = next; capacity = cap;
    return true;
}
static void exchangePen(PenStorage& p) {
    PenStorage old{g_mesh, g_vertices, g_colors, g_uv, g_indices, g_vertexCap, g_indexCap, g_vertexCount, g_indexCount};
    g_mesh = p.mesh; g_vertices = p.vertices; g_colors = p.colors; g_uv = p.uv; g_indices = p.indices;
    g_vertexCap = p.vc; g_indexCap = p.ic; g_vertexCount = p.vn; g_indexCount = p.in;
    p = old;
}
static bool ensurePen() {
    if (alive(object(g_mesh))) return true;
    g_commandKey = -1;
    g_mesh.set(il2cpp_object_new(X.Mesh));
    return g_mesh.get() && run(X.meshCtor, g_mesh.get()) && retain(g_mesh, object(g_mesh)) &&
        run(X.dynamic, g_mesh.get()) && (!X.indexFormat || setInt(X.indexFormat, object(g_mesh), 1));
}
static bool uploadPen() {
    if (g_meshBad || !alive(object(g_mesh))) return false;
    if (!run(X.clear, g_mesh.get())) return false;
    if (!g_vertexCount) return true;
    // Use range setters when available; older Unity builds accept reused peak arrays with degenerate slack.
    if (S.meshV && S.meshC && S.meshU && S.meshI) {
        int zero = 0; bool bounds = true;
        void* v[] = {g_vertices.get(),&zero,&g_vertexCount}, *c[] = {g_colors.get(),&zero,&g_vertexCount};
        void* u[] = {&zero,g_uv.get(),&zero,&g_vertexCount};
        void* i[] = {g_indices.get(),&zero,&g_indexCount,&zero,&bounds,&zero};
        return run(S.meshV,g_mesh.get(),v) && run(S.meshC,g_mesh.get(),c) &&
            run(S.meshU,g_mesh.get(),u) && run(S.meshI,g_mesh.get(),i);
    } else {
        memset((int*)arrayData((Il2CppArray*)g_indices.get()) + g_indexCount, 0, (g_indexCap-g_indexCount)*sizeof(int));
        void* v[] = {g_vertices.get()}, *c[] = {g_colors.get()}, *u[] = {g_uv.get()}, *i[] = {g_indices.get()};
        return run(X.vertices,g_mesh.get(),v) && run(X.colors,g_mesh.get(),c) &&
            run(X.uv,g_mesh.get(),u) && run(X.triangles,g_mesh.get(),i);
    }
}
static ByteColor rgba(int r, int g, int b, double a = 1) {
    return ByteColor{(uint8_t)r,(uint8_t)g,(uint8_t)b,(uint8_t)(int)(255 * clampD(a))};
}
static void penPoly(const XY* pts, int n, ByteColor c) {
    if (n < 3 || g_meshBad || !c.a) return;
    if (!growMeshArrays(g_vertexCount+n, g_indexCount+(n-2)*3)) { g_meshBad = true; return; }
    int base = g_vertexCount;
    for (int i = 0; i < n; i++) vertex(pts[i], c, Vec2{1000,0});
    // All filled PhiSketch primitives are convex (capsules, quads and four-point hit particles).
    for (int i = 1; i < n-1; i++) triangle(base,base+i,base+i+1);
}
static void penDisc(XY p, double radius, ByteColor c) {
    XY pts[16];
    for (int i = 0; i < 16; i++) {
        double a = i * 6.283185307179586 / 16;
        pts[i] = XY{p.x+radius*__builtin_cos(a),p.y+radius*__builtin_sin(a)};
    }
    penPoly(pts,16,c);
}
static void penLine(const XY* pts, int n, ByteColor c, double width, bool caps = true) {
    if (n < 2 || !c.a || g_meshBad) return;
    // Pen.line rounds its width in supersampled pixels, with Python's ties-to-even rule.
    double scale = g_h / 1080.0 * (fullActive() ? 2 : 1);
    int pixels = roundEven((float)(width * scale));
    double half = maxD(1,pixels) / (2 * scale);
    if (!growMeshArrays(g_vertexCount+2*n,g_indexCount+6*(n-1))) { g_meshBad = true; return; }
    int base = g_vertexCount;
    for (int i = 0; i < n; i++) {
        XY a = pts[i ? i-1 : 0], b = pts[i+1 < n ? i+1 : n-1];
        double dx = b.x-a.x,dy = b.y-a.y,len = lengthD(dx,dy);
        if (!len) len = 1;
        dx *= half/len; dy *= half/len;
        vertex(XY{pts[i].x-dy,pts[i].y+dx},c,Vec2{(float)(half*scale),-1});
        vertex(XY{pts[i].x+dy,pts[i].y-dx},c,Vec2{(float)(half*scale),1});
        if (i) { int j = base+2*i; triangle(j-2,j,j+1); triangle(j-2,j+1,j-1); }
    }
    // Round sharp turns only; smooth resampled strokes use a shared strip, keeping the CPU upload small.
    for (int i = 1; i < n-1; i++) {
        XY a{pts[i].x-pts[i-1].x,pts[i].y-pts[i-1].y},b{pts[i+1].x-pts[i].x,pts[i+1].y-pts[i].y};
        double len = lengthD(a.x,a.y)*lengthD(b.x,b.y);
        if (len && (a.x*b.x+a.y*b.y)/len < 0.8) penDisc(pts[i],half,c);
    }
    if (caps) { penDisc(pts[0],half,c); penDisc(pts[n-1],half,c); }
}
static int wobblePath(const XY* pts, int n, long seed, double amp, double step, bool closed) {
    if (n < 2) return 0;
    int count = 1, segments = closed ? n : n-1;
    for (int i = 0; i < segments; i++) {
        double len = lengthD(pts[(i+1)%n].x-pts[i].x,pts[(i+1)%n].y-pts[i].y);
        if (!__builtin_isfinite(len) || len > 100000) { g_meshBad = true; return 0; }
        count += (int)maxD(1,(int)(len/step));
    }
    // Two halves: resampled source, then the displaced result; the source must remain unchanged.
    if (!nativeGrow(g_path,g_pathCap,count*2)) { g_meshBad = true; return 0; }
    int k = 0; g_path[k++] = pts[0];
    for (int i = 0; i < segments; i++) {
        XY a = pts[i], b = pts[(i+1)%n];
        int m = (int)maxD(1,(int)(lengthD(b.x-a.x,b.y-a.y)/step));
        for (int j = 1; j <= m; j++) g_path[k++] = XY{a.x+(b.x-a.x)*j/m,a.y+(b.y-a.y)*j/m};
    }
    PythonRandom rng;
    rng.init(seed < 0 ? 0-(uint64_t)seed : (uint64_t)seed);
    double phase[4], freq[4];
    for (double& v : phase) v = rng.uniform(0,6.283);
    for (double& v : freq) v = rng.uniform(0.6,1.4);
    double distance = 0;
    for (int i = 0; i < count; i++) {
        XY a = g_path[i ? i-1 : 0], b = g_path[i+1 < count ? i+1 : count-1], p = g_path[i];
        double dx = b.x-a.x, dy = b.y-a.y, len = lengthD(dx,dy);
        if (!len) len = 1;
        if (i) distance += lengthD(p.x-g_path[i-1].x,p.y-g_path[i-1].y);
        double off = amp * (0.6*__builtin_sin(distance*0.021*freq[0]+phase[0]) +
            0.35*__builtin_sin(distance*0.057*freq[1]+phase[1]) + 0.2*__builtin_sin(distance*0.13*freq[2]+phase[2]));
        g_path[count+i] = XY{p.x-dy/len*off,p.y+dx/len*off};
    }
    return count;
}
static void wobbled(const XY* pts, int n, long seed, double amp, double step, bool closed, ByteColor c, double width) {
    int count = wobblePath(pts,n,seed,amp,step,closed);
    if (count) penLine(g_path+count,count,c,width);
}
static void sketchLine(XY a, XY b, ByteColor color, ByteColor dark, double width, long seed) {
    XY p[] = {a,b};
    wobbled(p,2,seed,1.5,12,false,color,width);
    double dx = b.x-a.x, dy = b.y-a.y, len = lengthD(dx,dy);
    if (!len) len = 1;
    double ox = -dy/len*width*0.32, oy = dx/len*width*0.32;
    p[0] = XY{a.x+ox,a.y+oy}; p[1] = XY{b.x+ox,b.y+oy};
    dark.a = (uint8_t)(color.a*0.7);
    wobbled(p,2,seed+7,1.8,14,false,dark,maxD(1.2,width*0.28));
}
struct Frame2 {
    XY o,u,n;
    XY p(double x, double v) const { return XY{o.x+u.x*x+n.x*v,o.y+u.y*x+n.y*v}; }
};
static int capsule(XY* pts, const Frame2& f, double w, double th, double v, double sx=1, double sy=1, double ox=0, double oy=0) {
    double r = th/2;
    for (int k = 0; k < 16; k++) {
        double a = k < 8 ? -1.5707963267948966+3.141592653589793*k/7 : 1.5707963267948966+3.141592653589793*(k-8)/7;
        double u = (k < 8 ? w/2-r : -w/2+r) + r*__builtin_cos(a);
        pts[k] = f.p(u*sx+ox,r*__builtin_sin(a)*sy+v+oy);
    }
    return 16;
}
static void drawNote(const Frame2& f, int kind, double v, int seed, double alpha, bool multi, double size=1) {
    alpha = (int)(255*clampD(alpha))/255.0;
    double w = 0.118 * 1920 * size, th = (kind == 2 ? 17 : 25)*size;
    ByteColor fill = kind == 2 ? rgba(244,200,70,alpha) : kind == 4 ? rgba(236,96,84,alpha) : rgba(88,172,232,alpha);
    ByteColor dark = kind == 2 ? rgba(184,134,20,alpha) : kind == 4 ? rgba(170,52,44,alpha) : rgba(40,112,176,alpha);
    ByteColor ink = rgba(54,48,44,alpha);
    XY pts[16];
    if (multi) { capsule(pts,f,w,th,v,1.06,1.9); penPoly(pts,16,rgba(250,214,90,alpha*0.85)); }
    capsule(pts,f,w,th,v,1,1,3,-2); penPoly(pts,16,fill);
    capsule(pts,f,w,th,v); wobbled(pts,16,seed,1.1,6,true,ink,3.4);
    XY line[] = {f.p(-w*0.3,v-th*0.18),f.p(w*0.18,v-th*0.18)};
    penLine(line,2,rgba(255,255,255,alpha*0.85),3.2);
    for (int side = -1; side <= 1; side += 2) {
        line[0] = f.p(side*(w/2+3),v-th*0.62); line[1] = f.p(side*(w/2+6),v+th*0.62);
        penLine(line,2,ink,3);
    }
    if (kind == 4) {
        XY chevron[] = {f.p(-w*0.12,v+th*0.55+6),f.p(0,v+th*0.55+22),f.p(w*0.12,v+th*0.55+6)};
        penLine(chevron,3,dark,4);
    }
}
static void drawHold(const Frame2& f, double head, double tail, bool showHead, bool held, int seed, double alpha, bool multi, double size=1) {
    alpha = (int)(255*clampD(alpha))/255.0;
    double w = 0.118*1920*size, bw = w*0.92, v0 = head, v1 = tail;
    double pad = bw/2+40;
    const double p[] = {-f.n.x,f.n.x,-f.n.y,f.n.y};
    const double q[] = {f.o.x+pad,g_vw+pad-f.o.x,f.o.y+pad,1080+pad-f.o.y};
    for (int i = 0; i < 4; i++) {
        if (__builtin_fabs(p[i]) < 1e-9) { if (q[i] < 0) v1 = v0; }
        else if (p[i] < 0) v0 = maxD(v0,q[i]/p[i]);
        else v1 = minD(v1,q[i]/p[i]);
    }
    ByteColor ink = rgba(54,48,44,alpha);
    if (v1 > v0) {
        XY body[] = {f.p(-bw/2,v0),f.p(bw/2,v0),f.p(bw/2,v1),f.p(-bw/2,v1)};
        if (multi) {
            XY glow[] = {f.p(-bw/2*1.08,v0),f.p(bw/2*1.08,v0),f.p(bw/2*1.08,v1),f.p(-bw/2*1.08,v1)};
            penPoly(glow,4,rgba(250,214,90,alpha*0.7));
        }
        XY fill[] = {f.p(-bw/2+3,v0-2),f.p(bw/2+3,v0-2),f.p(bw/2+3,v1-2),f.p(-bw/2+3,v1-2)};
        penPoly(fill,4,rgba(190,224,246,alpha));
        for (int side = -1; side <= 1; side += 2) {
            XY streak[] = {f.p(bw*side*0.27,v0+6),f.p(bw*side*0.27,v1-6)};
            wobbled(streak,2,seed+side*2,1,10,false,rgba(88,172,232,alpha*0.9),3);
        }
        wobbled(body,4,seed+3,1.1,7,true,ink,3.2);
    }
    if (showHead) drawNote(f,1,head,seed+11,alpha,false,size);
    if (held) { XY glow[] = {f.p(-w/2,head),f.p(w/2,head)}; penLine(glow,2,rgba(232,170,46,alpha*0.9),9); }
}
static void hitFx(const Hit& hit, double now) {
    double u = (now-hit.t)/0.5;
    if (u < 0 || u >= 1) return;
    double alpha = (int)(255*__builtin_pow(1-u,1.1))/255.0, out = 1-(1-u)*(1-u)*(1-u);
    ByteColor col = hit.good ? rgba(70,142,214,alpha) : rgba(232,170,46,alpha);
    ByteColor dark = hit.good ? rgba(46,100,160,alpha) : rgba(176,116,22,alpha);
    double size = 24+86*out, rot = hsh(hit.seed,1)*0.5+u*0.7;
    XY sq[4];
    for (int k = 0; k < 4; k++) {
        double a = rot+0.7853981633974483+k*1.5707963267948966;
        sq[k] = XY{hit.p.x+size*__builtin_cos(a),hit.p.y+size*__builtin_sin(a)};
    }
    wobbled(sq,4,hit.seed,1.6,8,true,col,6.5*(1-u)+2.5);
    ByteColor faint = dark; faint.a = (uint8_t)(col.a*0.6);
    wobbled(sq,4,hit.seed+1,2.2,10,true,faint,1.8);
    int n = hit.good ? 4 : 6;
    for (int i = 0; i < n; i++) {
        double a = 6.283185307179586*(i+hsh(hit.seed,i,2))/n;
        double d = (34+120*(0.6+0.4*hsh(hit.seed,i,3)))*out;
        XY p{hit.p.x+__builtin_cos(a)*d,hit.p.y+__builtin_sin(a)*d};
        double r = (13*(1-u)+3)*(0.7+0.5*hsh(hit.seed,i,4)), b = a+u*3;
        XY pts[5];
        for (int k = 0; k < 4; k++) pts[k] = XY{p.x+r*__builtin_cos(b+k*1.5707963267948966),p.y+r*__builtin_sin(b+k*1.5707963267948966)};
        pts[4] = pts[0]; penPoly(pts,4,col); penLine(pts,5,dark,1.6);
    }
    if (u < 0.32) for (int i = 0; i < 8; i++) {
        double a = 6.283185307179586*i/8+hsh(hit.seed,i,5)*0.4, r0 = 40+50*u, r1 = 70+90*u;
        XY pts[] = {{hit.p.x+__builtin_cos(a)*r0,hit.p.y+__builtin_sin(a)*r0},
                    {hit.p.x+__builtin_cos(a)*r1,hit.p.y+__builtin_sin(a)*r1}};
        penLine(pts,2,rgba(54,48,44,200.0/255*(1-u/0.32)),3);
    }
}
static void drawHits(double t) {
    int n = 0;
    for (int i = 0; i < g_hitCount; i++) if (t-g_hits[i].t < 0.5 && t >= g_hits[i].t) {
        g_hits[n++] = g_hits[i]; hitFx(g_hits[i],t);
    }
    g_hitCount = n;
}
static int listData(Obj* list, Obj*** out) {
    *out = nullptr;
    if (!list || S.items < 0 || S.count < 0) return 0;
    Il2CppArray* a = fld<Il2CppArray*>(list,S.items);
    int n = fld<int>(list,S.count);
    if (!a || n < 0 || (uintptr_t)n > a->max_length) return -1;
    *out = (Obj**)arrayData(a);
    return n;
}
static uint32_t pointerHash(void* p) {
    uint64_t x = (uintptr_t)p >> 3;
    x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33;
    return (uint32_t)x;
}
static int chartId(Obj* note) {
    if (!note || !g_noteHashCap) return -1;
    int mask = g_noteHashCap-1, slot = pointerHash(note)&mask;
    while (g_noteHash[slot]) {
        int id = g_noteHash[slot]-1;
        if (g_chart[id].note.get() == note) return id;
        slot = (slot+1)&mask;
    }
    return -1;
}
static bool buildChart(Obj* judge) {
    Obj* list = fld<Obj*>(judge,S.notes);
    Obj** notes;
    int count = listData(list,&notes);
    if (count < 0) return false;
    if (!count && !g_chartReady && !g_chartN) return true;
    if (g_chartReady && list == g_chartList.get() && count == g_chartN) return true;
    resetChartHistory();
    for (int i = 0; i < g_lineN; i++) for (Handle& h : g_lines[i].notes) h.clear();
    for (int i = 0; i < g_chartN; i++) g_chart[i].note.clear();
    g_chartN = 0; g_chartReady = false;
    if (!count) return true;
    if (!nativeGrow(g_chart,g_chartCap,count) || !nativeGrow(g_noteHash,g_noteHashCap,count*2)) return false;
    memset(g_noteHash,0,g_noteHashCap*sizeof(int));
    for (int i = 0; i < count; i++) {
        ChartEntry& e = g_chart[i];
        memset(&e,0,sizeof e);
        if (!notes[i]) return false;
        e.note.set(notes[i]); e.time = fld<float>(notes[i],S.noteTime); e.type = fld<int>(notes[i],S.noteType); e.line = -1;
        if (!__builtin_isfinite(e.time) || e.type < 1 || e.type > 4 || (i && e.time < g_chart[i-1].time)) return false;
        e.judged = fld<bool>(notes[i],S.judged);
        e.hit = e.judged; e.seen = e.tickAt = -1e30;
        if (i && e.time-g_chart[i-1].time <= 0.001f) e.multi = g_chart[i-1].multi = true;
        int slot = pointerHash(notes[i])&(g_noteHashCap-1);
        while (g_noteHash[slot]) slot = (slot+1)&(g_noteHashCap-1);
        g_noteHash[slot] = i+1;
        g_chartN++;
    }
    g_chartList.set(list); g_chartReady = true;
    LOG("sketch: chart cache %d notes (ids, types, simultaneous times within 1 ms)",g_chartN);
    return true;
}
static bool project(Obj* camera, Vec3 world, XY& p) {
    Vec3 px = callm<Vec3>(X.screen,camera,world);
    p = XY{px.x*1080.0/g_h,(g_h-px.y)*1080.0/g_h};
    return __builtin_isfinite(p.x) && __builtin_isfinite(p.y) && __builtin_isfinite(px.z);
}
static bool cacheLines(Obj* judge, Obj* camera) {
    Obj** lines;
    int count = listData(fld<Obj*>(judge,S.lines),&lines);
    if (count < 0 || !nativeGrow(g_lines,g_lineCap,count)) return false;
    for (int i = count; i < g_lineN; i++) {
        g_lines[i].control.clear(); g_lines[i].renderer.clear(); g_lines[i].transform.clear(); g_lines[i].sprite.clear();
        for (Handle& h : g_lines[i].notes) h.clear();
    }
    g_lineN = count;
    for (int i = 0; i < count; i++) {
        LineFrame& l = g_lines[i]; l.visible = l.valid = false; l.reject = Dead;
        Obj* c = lines[i];
        if (!alive(c)) continue;
        // The game's controller pools need not be parented directly to their judge line.
        for (int side = 0; g_chartReady && side < 2; side++) if (S.lineNotes[side] >= 0) {
            Obj* list = fld<Obj*>(c,S.lineNotes[side]);
            Obj** notes; int n = listData(list,&notes);
            if (n < 0) return false;
            if (l.notes[side].get() == list && l.noteCount[side] == n) continue;
            for (int j = 0; j < n; j++) { int id = chartId(notes[j]); if (id >= 0) g_chart[id].line = i; }
            l.notes[side].set(list); l.noteCount[side] = n;
        }
        Obj* ren = fld<Obj*>(c,X.noteOff[0][0]);
        if (l.control.get() != c || l.renderer.get() != ren) {
            l.control.set(c); l.renderer.set(ren); l.transform.set(alive(ren) ? rt(ren) : nullptr); l.sprite.clear();
        }
        Obj* tr = object(l.transform);
        if (!alive(ren) || !alive(tr)) continue;
        l.reject = rendererReject(ren);
        l.visible = l.reject < 0;
        if (l.visible) l.reject = Geometry;
        l.color = callm<Color>(S.color,ren);
        Vec3 center = callm<Vec3>(S.position,tr), right = callm<Vec3>(S.right,tr);
        XY end;
        if (!project(camera,center,l.c) || !project(camera,Vec3{center.x+right.x,center.y+right.y,center.z+right.z},end)) return false;
        double dx = end.x-l.c.x, dy = end.y-l.c.y, len = lengthD(dx,dy);
        if (len < 1e-8) continue;
        l.u = XY{dx/len,dy/len};
        l.valid = true;
        Obj* sprite = callm<Obj*>(X.sprite,ren);
        if (!alive(sprite)) continue;
        if (l.sprite.get() != sprite) { l.sprite.set(sprite); l.bounds = callm<Bounds>(X.bounds,sprite); }
        Vec3 scale = callm<Vec3>(S.scale,tr);
        double extent = l.bounds.extents.x*__builtin_fabsf(scale.x);
        if (!project(camera,Vec3{center.x+(float)extent*right.x,center.y+(float)extent*right.y,center.z+(float)extent*right.z},end)) return false;
        l.half = lengthD(end.x-l.c.x,end.y-l.c.y);
        if (l.visible) l.reject = l.color.a < 0.01f ? Alpha : -1;
        if (!g_lineDiag && l.visible) {
            LOG("sketch: first line %d/%d centre %.3f,%.3f direction %.6f,%.6f half %.3f units alpha %.3f",
                i,count,l.c.x,l.c.y,l.u.x,l.u.y,l.half,l.color.a);
            g_lineDiag = true;
        }
    }
    return true;
}
static bool clipLine(const LineFrame& l, XY& a, XY& b) {
    double t0 = -l.half, t1 = l.half;
    double p[] = {-l.u.x,l.u.x,-l.u.y,l.u.y}, q[] = {l.c.x+40,g_vw+40-l.c.x,l.c.y+40,1120-l.c.y};
    for (int i = 0; i < 4; i++) {
        if (__builtin_fabs(p[i]) < 1e-9) { if (q[i] < 0) return false; continue; }
        if (p[i] < 0) t0 = maxD(t0,q[i]/p[i]); else t1 = minD(t1,q[i]/p[i]);
    }
    if (t0 >= t1) return false;
    a = XY{l.c.x+l.u.x*t0,l.c.y+l.u.y*t0}; b = XY{l.c.x+l.u.x*t1,l.c.y+l.u.y*t1};
    return true;
}
static void drawLines(int boil) {
    for (int i = 0; i < g_lineN; i++) {
        LineFrame& l = g_lines[i]; XY a,b;
        if (l.reject >= 0) { ++g_lineRejected[l.reject]; continue; }
        if (!clipLine(l,a,b)) { ++g_lineRejected[Clipped]; continue; }
        Color c = l.color;
        int kind = c.r > c.b*1.15f && c.g > c.b*1.05f ? 0 : c.b > c.r*1.1f ? 1 : 2;
        if (!g_lineColors[kind]) {
            LOG("sketch: line colour %.4f %.4f %.4f %.4f -> %s",c.r,c.g,c.b,c.a,kind == 0 ? "AP" : kind == 1 ? "FC" : "PLAIN");
            g_lineColors[kind] = true;
        }
        ByteColor col = kind == 0 ? rgba(232,170,46,c.a) : kind == 1 ? rgba(86,152,214,c.a) : rgba(66,60,55,c.a);
        ByteColor dark = kind == 0 ? rgba(176,116,22) : kind == 1 ? rgba(46,100,160) : rgba(40,36,33);
        sketchLine(a,b,col,dark,7.5,(long)i*101+boil);
        ++g_linesDrawn;
    }
}
static bool rehashControls(int cap) {
    if (!nativeGrow(g_controlHash,g_controlHashCap,cap)) return false;
    memset(g_controlHash,0,g_controlHashCap*sizeof(int));
    for (int i = 0; i < g_controlN; i++) {
        int slot = pointerHash(g_controls[i].control.get())&(g_controlHashCap-1);
        while (g_controlHash[slot]) slot = (slot+1)&(g_controlHashCap-1);
        g_controlHash[slot] = i+1;
    }
    return true;
}
static ControlEntry* cacheControl(Obj* c, int kind) {
    if (!alive(c)) return nullptr;
    if (!g_controlHashCap || (g_controlN+1)*2 >= g_controlHashCap)
        if (!rehashControls(g_controlHashCap ? g_controlHashCap*2 : 256)) { g_meshBad = true; return nullptr; }
    int slot = pointerHash(c)&(g_controlHashCap-1), id = -1;
    while (g_controlHash[slot]) {
        int i = g_controlHash[slot]-1;
        if (g_controls[i].control.get() == c) { id = i; break; }
        slot = (slot+1)&(g_controlHashCap-1);
    }
    if (id < 0) {
        if (!nativeGrow(g_controls,g_controlCap,g_controlN+1)) { g_meshBad = true; return nullptr; }
        id = g_controlN++; g_controlHash[slot] = id+1;
        g_controls[id].control.set(c); g_controls[id].id = -1; g_controls[id].line = -1;
    }
    ControlEntry& e = g_controls[id];
    Obj* note = fld<Obj*>(c,S.info[kind]);
    bool changed = e.note.get() != note;
    if (changed || e.id < 0 || e.line < 0 || e.line >= g_lineN) {
        e.note.set(note); e.id = chartId(note); e.kind = kind;
        e.line = e.id >= 0 ? g_chart[e.id].line : -1;
        Obj* tr = rt(c);
        for (int depth = 0; changed && e.line < 0 && depth < 24 && alive(tr); depth++,tr = parentOf(tr)) {
            Obj* go = gameObject(tr);
            for (int j = 0; j < g_lineN; j++) {
                Obj* line = object(g_lines[j].control);
                if (alive(line) && gameObject(line) == go) { e.line = j; break; }
            }
            if (e.line >= 0) break;
        }
    }
    for (int j = 0; j < 3; j++) {
        Obj* r = X.noteOff[kind][j] >= 0 ? fld<Obj*>(c,X.noteOff[kind][j]) : nullptr;
        if (e.renderer[j].get() != r) {
            e.renderer[j].set(r); e.transform[j].set(alive(r) ? rt(r) : nullptr);
        }
    }
    return &e;
}
static bool recordHit(int id, XY p, double time, bool good) {
    if (id < 0 || id >= g_chartN || g_chart[id].hit) return true;
    if (!nativeGrow(g_hits,g_hitCap,g_hitCount+1)) return false;
    g_chart[id].hit = true;
    g_hits[g_hitCount++] = Hit{time,p,id,good};
    return true;
}
void sketchHit(Obj* control, float offset) {
    if (!g_cfg.sketchNoise || !fullActive() || !g_chartReady || !alive(control) || courseClean()) return;
    float critical, perfect, good, bad;
    critWindows(&critical,&perfect,&good,&bad);
    float magnitude = __builtin_fabsf(offset);
    if (!__builtin_isfinite(magnitude) || magnitude >= good) return;  // Bad / Miss have no hit drawing.
    int kind = isA(control,X.Notes[4]) ? 4 : isA(control,X.Notes[1]) ? 1 : 0;
    if (!kind || S.info[kind] < 0) return;
    Obj* note = fld<Obj*>(control,S.info[kind]);
    int id = chartId(note);
    if (id < 0 || g_chart[id].hit) return;
    Obj* renderer = fld<Obj*>(control,X.noteOff[kind][kind == 4 ? 1 : 0]);
    Obj* pc = object(g_pc), *cam = object(g_camera), *tr = alive(renderer) ? rt(renderer) : rt(control);
    if (!alive(pc) || !alive(cam) || !alive(tr)) return;
    double t = fld<float>(pc,P.pcNow);
    XY p;
    if (!project(cam,callm<Vec3>(S.position,tr),p) || !recordHit(id,p,t,magnitude > perfect))
        LOG("sketch: hit skipped: projection/allocation failed (note %d)",id);
}
// Sample immediately after each original NUM pass, including the Critical two-pass path.
// NoteMove resets timeOfJudge after it spawns and positions a successful sustain effect.
void sketchAfterNotes(Obj* manager) {
    if (!g_running || !fullActive() || !g_chartReady || !g_cfg.sketchNoise ||
        S.holdClock < 0 || S.perfectHold < 0 || !alive(manager)) return;
    Obj* pc = object(g_pc), *camera = object(g_camera);
    if (!alive(pc) || !alive(camera)) return;
    double now = fld<float>(pc,P.pcNow);
    Obj** holds = nullptr;
    int count = listData(fld<Obj*>(manager,S.lists[2]),&holds);
    for (int i=0; i<count; i++) {
        Obj* hold=holds[i];
        if (!alive(hold) || !fld<bool>(hold,S.visible[4]) || !fld<bool>(hold,S.headDestroyed) ||
            !fld<bool>(hold,S.held) || fld<bool>(hold,S.missed) || fld<float>(hold,S.holdClock)!=0) continue;
        int id=chartId(fld<Obj*>(hold,S.info[4]));
        if (id<0 || g_chart[id].tickAt==now) continue;
        XY point;
        if (!project(camera,callm<Vec3>(S.position,rt(hold)),point)) continue;
        if (!nativeGrow(g_hits,g_hitCap,g_hitCount+1)) return;
        bool good=!fld<bool>(hold,S.perfectHold);
        if (!(g_holdDiag&8)) {
            LOG("sketch: native Hold sustain id %d at %.3f (%.1f, %.1f), Good %d",id,now,point.x,point.y,good);
            g_holdDiag |= 8;
        }
        g_hits[g_hitCount++] = Hit{now,point,id*31+(int)(now*12),good};
        g_chart[id].tickAt=now;
    }
}
static int lowerNote(double time) {
    int a = 0,b = g_chartN;
    while (a < b) { int m = (a+b)/2; if (g_chart[m].time < time) a = m+1; else b = m; }
    return a;
}
static bool spriteFrame(Obj* renderer, Obj* camera, Frame2& f, double& width, double& height) {
    Obj* sprite = callm<Obj*>(X.sprite,renderer), *tr = rt(renderer);
    if (!alive(sprite) || !alive(tr)) return false;
    Bounds b = callm<Bounds>(X.bounds,skinOriginalSprite(sprite));
    bool fx = X.flipX && callm<bool>(X.flipX,renderer), fy = X.flipY && callm<bool>(X.flipY,renderer);
    Vec3 local[] = {{b.center.x,b.center.y-b.extents.y,b.center.z},
                    {b.center.x,b.center.y+b.extents.y,b.center.z},
                    {b.center.x-b.extents.x,b.center.y,b.center.z},
                    {b.center.x+b.extents.x,b.center.y,b.center.z}};
    XY p[4];
    for (int i = 0; i < 4; i++) {
        if (fx) local[i].x = -local[i].x;
        if (fy) local[i].y = -local[i].y;
        if (!project(camera,callm<Vec3>(X.point,tr,local[i]),p[i])) return false;
    }
    width = lengthD(p[3].x-p[2].x,p[3].y-p[2].y);
    height = lengthD(p[1].x-p[0].x,p[1].y-p[0].y);
    if (width < 1e-5 || height < 1e-5) return false;
    f = Frame2{p[0],{(p[3].x-p[2].x)/width,(p[3].y-p[2].y)/width},
                    {(p[1].x-p[0].x)/height,(p[1].y-p[0].y)/height}};
    return true;
}
static void drawSpriteNote(const Frame2& f,int type,int seed,float alpha,bool multi,double width,double height) {
    int first=g_vertexCount;
    drawNote(Frame2{{0,0},{1,0},{0,1}},type,0,seed,alpha,multi);
    if (g_meshBad || first==g_vertexCount) return;
    Vec3* points=(Vec3*)arrayData((Il2CppArray*)g_vertices.get());
    double left=points[first].x,right=left,top=points[first].y,bottom=top;
    for (int i=first+1;i<g_vertexCount;i++) {
        left=minD(left,points[i].x); right=maxD(right,points[i].x);
        top=maxD(top,points[i].y); bottom=minD(bottom,points[i].y);
    }
    if (left==right || top==bottom) return;
    for (int i=first;i<g_vertexCount;i++) {
        XY p=f.p(((points[i].x-left)/(right-left)-.5)*width,((top-points[i].y)/(top-bottom)-.5)*height);
        points[i]={(float)(2*p.x/g_vw-1),(float)(1-2*p.y/1080),0};
    }
}
static bool drawControls(Obj* manager, Obj* camera, double time, int boil) {
    // NUM list order is click, drag, hold, flick; the metadata table is line, click, drag, flick, hold.
    const int kinds[] = {1,2,4,3};
    for (int list = 0; list < 4; list++) {
        Obj** controls;
        int n = listData(fld<Obj*>(manager,S.lists[list]),&controls);
        if (n < 0) return false;
        g_notesFound += n;
        for (int i = 0; i < n; i++) {
            Obj* control = controls[i];
            if (!alive(control)) { ++g_noteRejected[Dead]; continue; }
            int kind = kinds[list];
            // NUM.Update leaves hidden controllers enabled and moves them in Z. NoteMove only runs
            // for isVisible=true; projecting a hidden/default transform resurrects a ghost note.
            if (!fld<bool>(control,S.visible[kind])) {
                ++g_noteRejected[HiddenNote];
                if (!g_hiddenNoteDiag) {
                    LOG("sketch: hidden controller skipped (kind %d isVisible false, now %.3f)",kind,time);
                    g_hiddenNoteDiag = true;
                }
                continue;
            }
            ControlEntry* e = cacheControl(controls[i],kinds[list]);
            if (g_meshBad) return false;
            if (!e) { ++g_noteRejected[Dead]; continue; }
            int type = e->kind == 4 ? 3 : e->kind == 3 ? 4 : e->kind;
            ChartEntry* record = e->id >= 0 ? &g_chart[e->id] : nullptr;
            bool multi = record && record->multi;
            bool linked = e->line >= 0 && e->line < g_lineN && g_lines[e->line].valid;
            if (!linked) ++g_notesUnlinked;
            int seed = (record ? e->id : (int)(pointerHash(controls[i])&0xffff))*31+boil;
            XY p = {}; bool drawn = false;
            if (type == 3) {
                for (Handle& h : e->renderer) if (alive(object(h)) && !remember(object(h),false,nullptr)) return false;
                bool headGone = fld<bool>(control,S.headDestroyed), missed = fld<bool>(control,S.missed);
                bool held = fld<bool>(control,S.held) && !missed;
                // Each native part has its own transform, enabled state and alpha. In particular the
                // hidden head is moved out of view after head time, while a missed body's alpha is .45.
                for (int part = 0; part < 3; part++) {
                    if (part == 1 && headGone) continue;
                    Obj* ren = object(e->renderer[part]); int rejected = rendererReject(ren);
                    if (rejected >= 0) { ++g_noteRejected[rejected]; continue; }
                    Color color = callm<Color>(S.color,ren);
                    if (color.a < 0.01f) { ++g_noteRejected[Alpha]; continue; }
                    Frame2 f; double width, height;
                    if (!spriteFrame(ren,camera,f,width,height)) { ++g_noteRejected[Geometry]; continue; }
                    XY center = f.p(0,height/2);
                    if (part == 0) {
                        p = f.o;
                        int before = g_indexCount;
                        drawHold(f,0,height,false,held,seed,color.a,multi,width/(.118*1920*.92*(multi?1.08:1)));
                        if (g_indexCount == before) { ++g_noteRejected[Clipped]; continue; }
                        unsigned bit = 1u << (missed ? 2 : headGone ? 1 : 0);
                        if (!(g_holdDiag & bit)) {
                            LOG("sketch: hold id %d headGone %d judged %d missed %d body %.3f,%.3f dir %.4f,%.4f width %.3f length %.3f alpha %.3f",
                                e->id,headGone,fld<bool>(control,S.held),missed,f.o.x,f.o.y,f.n.x,f.n.y,width,height,color.a);
                            g_holdDiag |= bit;
                        }
                    } else {
                        double pad = width/2+40;
                        if (center.x < -pad || center.x > g_vw+pad || center.y < -pad || center.y > 1080+pad) {
                            ++g_noteRejected[Clipped]; continue;
                        }
                        f.o = center;
                        if (part == 1) { drawSpriteNote(f,1,seed+11,color.a,false,width,height); p = center; }
                        else {
                            XY cap[] = {f.p(-width/2,0),f.p(width/2,0)};
                            penLine(cap,2,rgba(54,48,44,color.a),height,false);
                        }
                    }
                    drawn = true;
                }
            } else {
                Obj* ren = object(e->renderer[0]); int rejected = rendererReject(ren);
                if (rejected >= 0) { ++g_noteRejected[rejected]; continue; }
                if (!remember(ren,false,nullptr)) return false;
                Color color = callm<Color>(S.color,ren);
                if (color.a < 0.01f) { ++g_noteRejected[Alpha]; continue; }
                Frame2 f; double width,height;
                if (!spriteFrame(ren,camera,f,width,height)) { ++g_noteRejected[Geometry]; continue; }
                p = f.p(0,height/2); f.o = p;
                double pad = width/2+40;
                if (p.x < -pad || p.x > g_vw+pad || p.y < -pad || p.y > 1080+pad) { ++g_noteRejected[Clipped]; continue; }
                drawSpriteNote(f,type,seed,color.a,multi,width,height); drawn = true;
            }
            if (!drawn) continue;
            if (record) { record->last = p; record->seen = time; }
            ++g_notesDrawn;
            if (!g_noteDiag) {
                LOG("sketch: first note id %d type %d line %d position %.3f,%.3f units (chart %.3f now %.3f)",
                    e->id,type,e->line,p.x,p.y,record ? record->time : -1,time);
                g_noteDiag = true;
            }
        }
    }
    // Drag/flick controllers may already have left their lists in this update. Their chart records remain alive.
    float critical,perfect,good,bad; critWindows(&critical,&perfect,&good,&bad);
    for (int i = lowerNote(time-1); i < g_chartN && g_chart[i].time <= time+0.25; i++) {
        ChartEntry& e = g_chart[i];
        bool judged = fld<bool>(e.note.get(),S.judged);
        if (judged && !e.judged && (e.type == 2 || e.type == 4) && time <= e.time+perfect && time-e.seen < 0.25)
            if (!recordHit(i,e.last,time,false)) return false;
        e.judged = judged;
    }
    return !g_meshBad;
}
static void objectPath(Obj* component, char* out, int cap);
static bool pathHas(const char* path, const char* name, bool prefix = false) {
    for (const char* p = path; *p; p++) {
        if (p != path && p[-1] != '/') continue;
        int i = 0;
        while (name[i] && p[i] && name[i] == p[i]) i++;
        if (!name[i] && (prefix || !p[i] || p[i] == '/')) return true;
    }
    return false;
}
static bool effectPath(const char* path) {
    return pathHas(path,"perfect",true) || pathHas(path,"Perfect",true) ||
        pathHas(path,"good",true) || pathHas(path,"Good",true);
}
void sketchOnClone(Obj* src, Obj* clone) {
    if (!g_running || !g_cfg.sketchNoise || !fullActive() || courseClean() || !alive(clone)) return;
    if (!isA(src,P.GO) && !isA(src,P.Component)) return;
    char path[768];
    if (isA(src,P.GO)) objName(src,path,sizeof path); else objectPath(src,path,sizeof path);
    if (!effectPath(path)) return;
    Obj* go = isA(clone,P.GO) ? clone : isA(clone,P.Component) ? gameObject(clone) : nullptr;
    if (!alive(go)) return;
    if (!nativeGrow(g_nativeFx,g_nativeFxCap,g_nativeFxN+1)) { fail("native FX tracking"); return; }
    NativeFx& fx = g_nativeFx[g_nativeFxN++]; fx.go.set(go); fx.frames = 0;
}
static bool hideNativeFx() {
    for (int i = 0; i < g_nativeFxN; i++) {
        NativeFx& fx = g_nativeFx[i]; Obj* go = object(fx.go);
        if (!alive(go) || (fx.frames >= 8 && !activeInHierarchy(go))) {
            fx.go.clear(); fx = g_nativeFx[--g_nativeFxN]; g_nativeFx[g_nativeFxN].go.h = 0; --i;
            continue;
        }
        if (!activeInHierarchy(go)) { ++fx.frames; continue; }  // Inactive Critical templates remain untouched.
        if (fx.frames++ >= 8 && fx.frames%8) continue;
        Root root; root.set(componentsInChildren(go,P.Renderer));
        Il2CppArray* a = (Il2CppArray*)root.get();
        for (uintptr_t j = 0; a && j < a->max_length; j++) {
            Obj* ren = (Obj*)arrayData(a)[j];
            if (alive(ren) && !remember(ren,false,nullptr)) return false;
        }
    }
    return true;
}
static bool hideLevelBackground() {
    Obj* level = object(g_levelControl);
    if (!alive(level)) {
        level = findObjectOfType(S.Level);
        if (!alive(level)) return true;  // LevelControl can start after the first render callback.
        g_levelControl.set(level);
    }
    int found = 0;
    for (int i = 0; i < 6; i++) {
        Obj* graphic = S.background[i] >= 0 ? fld<Obj*>(level,S.background[i]) : nullptr;
        if (!alive(graphic) || !isA(graphic,P.Graphic)) continue;
        ++found;
        if (!(g_backgroundLogged & (1u<<i))) {
            char path[768]; objectPath(graphic,path,sizeof path);
            LOG("sketch: level background %s -> '%s' (%s, enabled %d, active %d); hidden, HUD preserved",
                kBackgroundFields[i],path,className(graphic),callm<bool>(P.graphicOn,graphic),
                activeInHierarchy(gameObject(graphic)));
            g_backgroundLogged |= 1u<<i;
        }
        if (!remember(graphic,true,nullptr)) return false;
    }
    if (!found && !g_backgroundMissing) {
        LOG("sketch: level background fields empty; scanning UI/RawBackground graphics instead");
        g_backgroundMissing = true;
    }
    return true;
}

// Repaint only the named gameplay graphics in level12. Their transforms, input targets,
// CanvasGroups and clipping remain owned by the game (including the blocked-score canvas).
enum HudKind { HudText, HudPause, HudProgress, HudDecoration };
struct HudPart {
    Handle original, renderer, root, group, ink[2], lastText;
    HudKind kind;
};
static HudPart* g_hudParts;
static int g_hudN, g_hudCap;
static Handle g_emptyHudMesh;
static const MethodInfo *g_hudRenderer, *g_hudMesh, *g_hudDirty, *g_hudAlpha, *g_hudFill;
static Il2CppClass *g_hudText, *g_hudImage;

static void resetSketchHud() {
    for (int i=0; i<g_hudN; i++) {
        HudPart& h=g_hudParts[i];
        if (alive(object(h.original))) run(g_hudDirty,object(h.original));
        if (alive(object(h.root))) { setActive(gameObject(object(h.root)),false); destroy(gameObject(object(h.root))); }
        h.original.clear(); h.renderer.clear(); h.root.clear(); h.group.clear();
        h.ink[0].clear(); h.ink[1].clear(); h.lastText.clear();
    }
    free(g_hudParts); g_hudParts=nullptr; g_hudN=g_hudCap=0;
    destroyHandle(g_emptyHudMesh);
    g_worldScan = -1e30;  // restored graphics and HUD parts are found again by the next hideWorld
}
static void addSketchHud(Obj* graphic, const char* path) {
    const char* leaf=nullptr;
    const char normal[]="UI/Canvas (1)/", blocked[]="UI/BlockedUI/";
    if (strlen(path)>=sizeof(normal)-1 && !memcmp(path,normal,sizeof(normal)-1)) leaf=path+sizeof(normal)-1;
    else if (strlen(path)>=sizeof(blocked)-1 && !memcmp(path,blocked,sizeof(blocked)-1)) leaf=path+sizeof(blocked)-1;
    if (!leaf || !g_hudRenderer || !g_hudMesh || !g_hudDirty || !g_hudAlpha) return;
    HudKind kind;
    if (!strcmp(leaf,"Pause")) kind=HudPause;
    else if (!strcmp(leaf,"Progress Bar") && isA(graphic,g_hudImage) && g_hudFill) kind=HudProgress;
    else if (!strcmp(leaf,"Pause/NoteRing")) kind=HudDecoration;
    else if (isA(graphic,g_hudText) && (!strcmp(leaf,"Score") || !strcmp(leaf,"Combo") ||
             !strcmp(leaf,"ComboText") || !strcmp(leaf,"SongsLevel") ||
             (strlen(leaf)>=24 && !memcmp(leaf,"SongNameCanvas/SongsName",24) && !pathHas(path,"PhiMeSketchHUD")))) kind=HudText;
    else return;
    for (int i=0;i<g_hudN;i++) if (object(g_hudParts[i].original)==graphic) return;
    if (!alive(object(g_emptyHudMesh))) {
        g_emptyHudMesh.set(il2cpp_object_new(X.Mesh));
        if (!g_emptyHudMesh.get() || !run(X.meshCtor,g_emptyHudMesh.get()) ||
            !retain(g_emptyHudMesh,object(g_emptyHudMesh))) { destroyHandle(g_emptyHudMesh); return; }
    }
    Obj* cr=callm<Obj*>(g_hudRenderer,graphic);
    if (!alive(cr) || !nativeGrow(g_hudParts,g_hudCap,g_hudN+1)) return;
    Obj* root=newUI("PhiMeSketchHUD",rt(graphic));
    if (!alive(root)) return;
    stretch(root); setActive(gameObject(root),false);
    Obj* group=addCanvasGroup(gameObject(root));
    if (!alive(group)) { destroy(gameObject(root)); return; }
    setBlocksRaycasts(group,false);
    HudPart& h=g_hudParts[g_hudN++];
    h.root.set(root); h.original.set(graphic); h.renderer.set(cr); h.group.set(group); h.kind=kind;
    const Color ink=rgb(0x36302C), paper=rgb(0xF2EDE3,.92f);
    if (kind==HudText) {
        int size=textFontSize(graphic);
        Obj* label=text(root,"",size,ink,textAlignment(graphic),true,{.5f,.5f},{.5f,.5f},{0,0},{500,100});
        if (alive(label)) {
            stretch(rt(label)); useSketchFont(label);
            shadow(label,paper,{1.5f,-1.5f}); h.ink[0].set(label);
        }
    } else if (kind!=HudDecoration) {
        int count=kind==HudPause ? 2 : 1;
        for (int j=0;j<count;j++) {
            Obj* mark=image(root,"Ink",SPR_SOLID,ink,{.5f,.5f},{0,0},{1,1});
            if (alive(mark)) { h.ink[j].set(mark); shadow(mark,paper,{1,-1}); }
        }
    }
    LOG("sketch: ink HUD %s kind %d",path,(int)kind);
}
static void sketchHudFrame() {
    for (int i=0;i<g_hudN;i++) {
        HudPart& h=g_hudParts[i]; Obj* src=object(h.original), *root=object(h.root);
        if (!alive(src) || !alive(root) || !alive(object(h.renderer))) continue;
        Obj* mark=object(h.ink[0]);
        if (h.kind!=HudDecoration && !alive(mark)) continue;
        bool shown=callm<bool>(P.graphicOn,src) && activeInHierarchy(gameObject(src));
        if (!shown) { setActive(gameObject(root),false); continue; }
        if (h.kind==HudText) {
            Il2CppString* label=textStr(src);
            if (label!=h.lastText.get()) {
                if (label) setTextStr(mark,label); else setText(mark,"");
                h.lastText.set(label);
            }
        } else if (h.kind!=HudDecoration) {
            Rect r; if (!rectOf(rt(src),&r)) continue;
            if (h.kind==HudPause) {
                for (int j=0;j<2;j++) if (alive(object(h.ink[j]))) {
                    Obj* t=rt(object(h.ink[j]));
                    place(t,{.5f,.5f},{.5f,.5f},{(j?.14f:-.14f)*r.w,0},{r.w*.12f,r.h*.55f});
                    setEuler(t,{0,0,j?-4.f:-2.f});
                }
            } else {
                float fraction=callm<float>(g_hudFill,src);
                place(rt(mark),{0,.5f},{0,.5f},{0,0},{r.w*fraction,r.h*.72f});
            }
        }
        setGroupAlpha(object(h.group),getColor(src).a*callm<float>(g_hudAlpha,object(h.renderer)));
        void* args[]={g_emptyHudMesh.get()};
        if (run(g_hudMesh,object(h.renderer),args)) setActive(gameObject(root),true);
    }
}

static bool hideWorld(Obj* camera) {
    if (!fullActive() || !g_gameReady) return true;
    if (!hideLevelBackground()) return false;
    for (int i = 0; i < g_lineN; i++) {
        Obj* r = object(g_lines[i].renderer);
        if (alive(r) && !remember(r,false,nullptr)) return false;
    }
    if (!hideNativeFx()) return false;
    if (g_scanTime < g_worldScan) { sketchHudFrame(); return true; }
    g_worldScan = g_scanTime+10;
    int mask = callm<int>(S.cameraMask,camera);
    Il2CppClass* types[] = {P.Renderer,P.Graphic};
    for (Il2CppClass* type : types) {
        Root root; root.set(all(type));
        Il2CppArray* a = (Il2CppArray*)root.get();
        if (!a) return false;
        for (uintptr_t i = 0; i < a->max_length; i++) {
            Obj* o = (Obj*)arrayData(a)[i];
            if (!alive(o)) continue;
            Obj* go = gameObject(o);
            if (callm<int>(S.scene,go) != g_scene) continue;
            if (type==P.Graphic) { char path[768]; objectPath(o,path,sizeof path); addSketchHud(o,path); }
            if (!activeInHierarchy(go)) continue;
            bool graphic = type == P.Graphic;
            if (!callm<bool>(graphic ? P.graphicOn : P.rendererOn,o)) continue;
            int layer = callm<int>(X.layer,go);
            if (layer < 0 || layer > 31 || !(mask & (1u<<layer))) continue;
            char path[768]; objectPath(o,path,sizeof path);
            // The original level12 puts artwork AND its dark tint under the HUD's world-space canvases.
            bool background = graphic && pathHas(path,"UI") && pathHas(path,"RawBackground");
            if ((pathHas(path,"UI") && !background) || pathHas(path,"PauseCanvas",true) || pathHas(path,"ContinuePrefab",true) ||
                pathHas(path,"PhiMe",true) || pathHas(path,"BlockRender(Clone)")) continue;
            // Keep every overlay canvas, and screen-space canvases owned by other cameras.
            Obj* cv = nullptr;
            for (Obj* tr = rt(o); alive(tr); tr = parentOf(tr)) {
                cv = getComponent(gameObject(tr),X.Canvas);
                if (alive(cv)) break;
            }
            if (alive(cv)) {
                int mode = callm<int>(X.renderMode,cv);
                if (mode == 0 || (mode == 1 && callm<Obj*>(S.canvasGet,cv) != camera)) continue;
            }
            bool note = false;
            for (int j = 0; j < g_lineN && !note; j++) {
                Obj* line = object(g_lines[j].control);
                if (!alive(line)) continue;
                Obj* lineTr = rt(line);
                for (Obj* tr = rt(o); alive(tr); tr = parentOf(tr)) if (tr == lineTr) { note = true; break; }
            }
            if (note && !effectPath(path)) continue;
            int sorting = graphic && alive(cv) ? callm<int>(S.canvasSortLayer,cv) : graphic ? 0 : callm<int>(X.sortLayer,o);
            int order = graphic && alive(cv) ? callm<int>(S.canvasSortOrder,cv) : graphic ? 0 : callm<int>(X.sortOrder,o);
            if (logEach(g_logCamera))
                LOG("sketch: main camera %s '%s' type %s layer %d sorting layer/order %d/%d -> hidden",
                    background ? "UI background" : "world",path,className(o),layer,sorting,order);
            if (!remember(o,graphic,nullptr)) return false;
        }
    }
    sketchHudFrame();
    return true;
}
static void resetChartHistory() {
    g_hitCount = 0;
    for (int i = 0; i < g_chartN; i++) {
        ChartEntry& e = g_chart[i];
        e.hit = e.judged = e.note.get() && fld<bool>(e.note.get(),S.judged);
        e.seen = e.tickAt = -1e30;
    }
    for (int i = 0; i < g_controlN; i++) {
        ControlEntry& e = g_controls[i]; e.control.clear(); e.note.clear();
        for (Handle& h : e.renderer) h.clear();
        for (Handle& h : e.transform) h.clear();
    }
    g_controlN = 0;
    if (g_controlHash) memset(g_controlHash,0,g_controlHashCap*sizeof(int));
}
static void fullResize() {
    for (Handle& h : g_penRT) releaseRT(h);
    for (Handle& h : g_touchRT) releaseRT(h);
    for (Handle& h : g_rti) h.clear();
    g_commandKey = -1;
}
static void fullFallback(const char* reason) {
    S.off = true;
    if (g_sketchKeys) { skinSoundsApply(!courseClean() && skinActive()); g_sketchKeys = false; }
    bool detached = detach(), restored = restore();
    if (!detached || !restored) { fail("restore native world for fallback"); return; }
    fullResize();
    releaseRT(g_gameRT); g_gameReady = false;
    setF(Gain,0); setT(Game,object(g_black));
    LOG("sketch: step 5 off: %s; step 4 noise/FX/wash continue",reason);
}
static void fullStop() {
    if (g_gameFrames) LOG("sketch: game summary frames %lu, peak lines %d notes %d vertices %d indices %d",
        g_gameFrames,g_peakLines,g_peakNotes,g_peakVertices,g_peakIndices);
    fullResize(); resetChartHistory();
    for (int i = 0; i < g_nativeFxN; i++) g_nativeFx[i].go.clear();
    free(g_nativeFx); g_nativeFx = nullptr; g_nativeFxN = g_nativeFxCap = 0;
    for (int i = 0; i < g_lineN; i++) {
        g_lines[i].control.clear(); g_lines[i].renderer.clear(); g_lines[i].transform.clear(); g_lines[i].sprite.clear();
        for (Handle& h : g_lines[i].notes) h.clear();
    }
    for (int i = 0; i < g_chartN; i++) g_chart[i].note.clear();
    g_chartList.clear(); g_lineN = g_chartN = 0; g_chartReady = false;
    exchangePen(g_gamePen);
    destroyHandle(g_mesh); g_vertices.clear(); g_colors.clear(); g_uv.clear(); g_indices.clear();
    g_vertexCap = g_indexCap = g_vertexCount = g_indexCount = 0;
    exchangePen(g_gamePen);
    destroyHandle(g_vignette); destroyHandle(g_touchMat);
    free(g_lines); g_lines = nullptr; g_lineCap = 0;
    free(g_chart); g_chart = nullptr; g_chartCap = 0;
    free(g_noteHash); g_noteHash = nullptr; g_noteHashCap = 0;
    free(g_controls); g_controls = nullptr; g_controlCap = 0;
    free(g_controlHash); g_controlHash = nullptr; g_controlHashCap = 0;
    free(g_hits); g_hits = nullptr; g_hitCap = 0;
    free(g_path); g_path = nullptr; g_pathCap = 0;
    g_drawLog = g_worldScan = -1e30;
    g_levelControl.clear(); g_backgroundLogged = 0; g_backgroundMissing = false;
    memset(g_lineColors,0,sizeof g_lineColors);
    g_lineDiag = g_noteDiag = false;
    g_holdDiag = 0; g_hiddenNoteDiag = g_collapsedDiag = false;
    g_gameFrames = 0; g_peakLines = g_peakNotes = g_peakVertices = g_peakIndices = 0;
    S.off = S.touchOff = false;
}

// paper.vignette's exact 64x36 L mask, cached as bytes to preserve Pillow's integer ellipse
// rasterisation and GaussianBlur rounding across platforms. Generated from the supplied paper.py:
// for k in range(18): ellipse((-18+k*1.9,-12+k*1.15,82-k*1.9,48-k*1.15), int(255*(k/17)**1.6))
// GaussianBlur(3), then bicubic enlargement and strength .07 in pass 17 at native resolution.
static const uint8_t kVignette[] = {
    28,30,33,36,39,43,48,52,56,60,66,71,77,82,88,93,99,104,109,115,120,124,129,134,138,142,145,148,150,152,152,153,153,152,152,150,148,145,142,138,135,131,126,122,117,112,108,102,96,91,86,80,75,70,65,60,56,52,48,44,40,36,34,33,
    31,32,35,38,42,46,51,55,60,65,71,76,82,88,94,99,105,110,116,122,127,131,135,140,144,148,151,154,156,158,158,159,159,158,158,156,154,151,149,144,141,137,132,128,123,118,114,108,103,97,91,85,80,75,69,64,60,55,51,47,42,39,36,35,
    34,35,38,42,46,50,56,61,66,71,77,83,90,96,102,108,114,120,125,131,136,140,145,149,153,157,160,163,165,167,167,168,168,167,167,165,163,160,157,154,150,146,142,137,132,127,123,116,111,105,99,93,88,81,76,70,66,60,56,51,46,43,40,38,
    38,40,43,47,51,56,62,68,74,80,86,93,99,106,113,119,126,131,137,143,148,152,157,161,165,169,172,174,176,178,179,179,179,179,178,177,175,172,169,165,161,158,153,149,144,139,134,127,122,115,109,103,97,90,84,78,73,67,62,56,52,48,45,43,
    43,45,49,53,58,63,70,76,83,90,97,104,111,118,125,131,138,144,150,156,161,166,170,174,178,182,184,187,189,191,191,192,192,191,191,189,187,184,182,178,175,171,166,162,157,151,146,140,134,127,121,114,107,100,94,87,81,74,69,63,58,54,50,48,
    49,51,55,59,65,71,78,86,93,100,108,116,123,131,138,145,152,158,164,170,175,180,184,188,192,195,198,201,203,204,205,205,205,205,204,203,201,198,195,192,188,184,180,176,170,165,159,153,146,139,133,126,119,111,104,97,90,83,77,70,65,60,57,54,
    55,57,61,67,72,80,87,95,103,111,120,128,135,143,151,158,165,172,177,184,189,194,198,202,206,208,211,213,215,216,217,218,218,217,216,215,213,211,208,206,202,198,194,189,184,178,172,166,159,152,145,138,130,122,115,107,100,92,85,78,72,67,63,60,
    61,64,68,74,81,89,97,106,114,123,131,139,147,155,163,171,178,184,190,197,202,207,211,215,218,220,223,225,226,228,228,229,229,228,228,226,225,223,220,218,215,211,207,202,197,191,185,178,171,164,157,149,141,133,125,118,110,101,94,86,80,74,70,66,
    67,70,75,82,89,97,106,115,124,133,142,151,159,167,175,182,190,196,203,209,213,218,222,226,229,231,233,234,236,237,237,238,238,237,237,236,234,233,231,229,226,222,218,213,209,203,196,190,183,175,168,160,152,144,135,127,119,110,102,94,88,81,77,73,
    74,77,83,89,97,106,115,125,134,143,152,161,170,178,186,193,201,207,213,219,224,228,232,235,237,239,240,242,243,244,244,244,244,244,244,243,242,240,239,237,235,232,228,224,219,213,207,201,194,186,178,170,162,154,145,136,128,119,111,102,95,89,84,80,
    80,84,89,97,105,114,124,134,143,152,162,171,179,188,196,203,211,217,223,228,232,236,239,242,244,245,246,247,248,249,249,249,249,249,249,248,247,246,245,244,242,239,236,232,228,223,217,211,203,196,188,180,171,163,154,145,136,127,118,110,102,95,91,87,
    86,90,96,103,112,122,132,141,151,161,170,179,188,196,205,212,220,225,231,236,239,242,245,247,249,249,250,251,251,252,252,252,252,252,252,251,251,250,249,249,247,245,242,239,236,231,225,220,212,205,197,188,180,171,162,152,143,134,125,117,109,102,97,93,
    92,96,102,110,119,128,138,148,158,168,178,187,196,204,213,220,227,232,237,241,244,247,249,250,252,252,253,253,253,254,254,254,254,254,254,253,253,253,252,252,250,249,247,244,241,237,232,227,220,213,204,196,187,178,168,159,150,140,132,123,115,108,103,99,
    97,101,108,115,125,134,144,154,164,174,184,193,203,211,220,227,233,238,242,246,248,250,252,253,253,254,254,254,254,255,255,255,255,255,255,254,254,254,254,253,253,252,250,248,246,242,238,233,227,220,211,203,194,184,174,165,155,146,137,128,120,113,108,104,
    101,106,112,120,129,139,149,159,169,179,189,199,208,217,225,232,238,242,246,249,251,252,253,254,254,255,255,255,255,255,255,255,255,255,255,255,255,255,255,254,254,253,252,251,249,246,242,238,232,225,217,208,199,189,179,170,160,150,142,133,125,117,112,109,
    105,109,116,123,133,142,153,163,173,183,193,203,212,221,229,236,241,245,249,251,253,254,254,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,254,254,253,251,249,245,241,236,229,221,212,203,193,183,173,164,154,145,136,128,121,116,112,
    107,112,119,126,136,145,155,166,176,186,196,206,215,224,232,238,243,247,250,252,254,254,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,254,254,252,250,247,243,238,232,224,215,206,196,186,176,166,156,147,138,130,123,118,115,
    109,113,120,127,137,146,156,167,177,187,197,207,216,225,233,239,244,248,251,253,254,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,254,253,251,248,244,239,233,225,216,207,197,187,177,167,157,148,139,131,124,119,116,
    110,114,120,128,137,146,156,167,177,187,197,207,216,225,233,239,244,248,251,253,254,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,254,253,251,248,244,239,233,225,216,207,197,187,177,167,157,148,139,131,125,120,117,
    109,113,119,127,136,145,155,166,176,186,196,206,215,224,232,238,243,247,250,252,254,254,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,254,254,252,250,247,243,238,232,224,215,206,196,186,176,166,156,147,138,131,124,119,116,
    107,111,117,125,134,143,153,164,173,183,193,203,212,221,229,236,241,245,249,251,253,254,254,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,254,254,253,251,249,245,241,236,229,221,212,203,193,183,174,164,154,145,136,129,122,117,114,
    104,108,114,122,131,140,150,160,170,179,189,199,208,217,225,232,238,242,246,249,251,252,253,254,254,255,255,255,255,255,255,255,255,255,255,255,255,255,255,254,254,253,252,251,249,246,242,238,232,225,217,208,199,189,179,170,160,151,142,134,126,119,114,111,
    100,105,111,118,127,136,145,155,165,174,184,194,203,211,220,227,233,238,242,246,248,250,252,253,253,254,254,254,254,255,255,255,255,255,255,254,254,254,254,253,253,252,250,248,246,242,238,233,227,220,211,203,194,184,175,166,156,147,138,130,122,116,111,108,
    96,100,106,113,122,131,140,150,159,168,178,187,196,204,213,220,227,232,237,241,244,247,249,250,252,252,253,253,253,254,254,254,254,254,254,253,253,253,252,252,250,249,247,244,241,237,232,227,220,213,204,196,187,178,169,160,151,142,134,125,118,111,106,103,
    90,95,100,107,116,125,134,143,153,162,171,180,189,197,205,212,220,225,231,236,239,242,245,247,249,249,250,251,251,252,252,252,252,252,252,251,251,250,249,249,247,245,242,239,236,231,225,220,212,205,197,189,180,171,162,154,145,136,128,119,112,106,101,98,
    85,89,94,101,109,118,127,136,145,154,163,171,180,188,196,203,211,217,223,228,232,236,239,242,244,245,246,247,248,249,249,249,249,249,249,248,247,246,245,244,242,239,236,232,228,223,217,211,204,196,188,180,172,163,155,147,138,129,121,113,106,100,95,92,
    79,82,88,94,102,110,119,128,137,145,154,162,171,178,186,194,201,207,213,219,224,228,232,235,237,239,240,242,243,244,244,244,244,244,244,243,242,240,239,237,235,232,228,224,219,213,207,201,194,187,179,171,163,155,146,139,130,122,114,107,100,93,89,86,
    73,76,81,87,95,102,111,119,128,136,145,152,161,168,176,183,190,197,203,209,213,218,222,226,229,231,233,234,236,237,237,238,238,237,237,236,234,233,231,229,226,222,218,214,209,203,197,190,183,176,169,161,154,146,138,131,122,114,107,99,93,87,82,79,
    67,69,74,80,87,94,102,110,119,126,135,142,150,158,165,172,179,185,191,197,202,207,211,215,218,220,223,225,226,228,228,229,229,228,228,226,225,223,220,218,215,211,207,202,197,191,185,179,172,165,158,151,144,136,129,122,114,106,99,92,86,80,76,73,
    60,63,67,73,79,86,93,101,109,117,124,132,139,146,154,160,167,173,179,185,189,195,199,202,206,209,211,214,215,216,217,218,218,217,216,215,214,211,209,206,202,199,195,190,185,179,173,167,161,154,147,141,134,126,119,112,105,98,91,84,78,73,69,67,
    55,57,61,66,72,78,85,92,99,106,114,121,128,135,142,148,154,160,166,172,176,182,185,189,193,196,198,201,203,204,205,205,205,205,204,203,201,198,196,193,189,186,182,177,172,166,161,155,149,143,136,130,123,116,110,103,96,89,83,77,71,66,63,60,
    49,51,55,59,65,70,77,83,90,97,104,110,117,124,130,136,142,148,154,159,163,169,172,176,180,183,185,188,190,191,192,192,192,192,191,190,188,185,183,180,176,173,169,164,160,154,149,144,138,132,126,120,113,107,100,94,88,81,76,70,65,60,57,55,
    44,46,49,53,58,63,70,75,82,88,94,100,107,113,120,125,131,136,142,147,151,156,160,164,167,170,173,175,177,178,179,179,179,179,178,177,175,173,170,167,164,160,157,152,148,143,138,133,127,122,116,110,104,98,92,86,80,74,69,63,59,54,51,50,
    40,41,45,49,53,58,63,68,74,80,86,92,98,104,110,115,121,126,131,137,141,145,149,153,156,159,162,164,166,167,168,168,168,168,167,166,164,162,159,156,153,149,146,142,137,133,128,123,118,113,107,101,96,90,84,79,73,67,63,58,53,50,47,45,
    36,38,41,45,49,53,59,63,69,74,80,85,91,97,102,107,113,119,124,129,133,137,140,144,147,150,153,155,157,158,159,159,159,159,158,157,155,153,150,147,144,141,138,134,130,125,120,116,111,106,100,95,89,84,78,73,68,63,58,54,50,46,43,42,
    34,36,39,43,46,50,55,60,65,70,75,81,86,92,97,102,108,113,118,123,127,131,134,138,141,144,147,149,151,152,153,153,153,153,152,151,149,147,144,141,138,135,132,128,124,120,115,111,105,101,95,90,85,79,74,70,65,59,55,51,47,44,41,40,
};
static bool makeVignette() {
    if (alive(object(g_vignette))) return true;
    const int w = 64,h = 36;
    Root bytes; bytes.set(il2cpp_array_new(P.Byte,w*h));
    if (!bytes.get()) return false;
    uint8_t* pixels = (uint8_t*)arrayData((Il2CppArray*)bytes.get());
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) pixels[(h-1-y)*w+x] = kVignette[y*w+x];
    g_vignette.set(il2cpp_object_new(P.Tex2D));
    int width = w,height = h,format = 63; bool no = false,linear = true;
    void* ctor[] = {&width,&height,&format,&no,&linear}, *raw[] = {bytes.get()}, *apply[] = {&no,&no};
    return g_vignette.get() && run(X.texCtor,g_vignette.get(),ctor) && retain(g_vignette,object(g_vignette)) &&
        setInt(P.filter,object(g_vignette),0) && setInt(P.wrap,object(g_vignette),1) &&
        run(X.loadRaw,g_vignette.get(),raw) && run(X.apply,g_vignette.get(),apply) && setT(Vignette,object(g_vignette));
}
static bool fullTargets() {
    // G and FX run in sequence, so they share the large 2x and horizontal intermediate targets.
    return makeVignette() && makeExtraRT(g_penRT[0],g_w*2,g_h*2,0,false) &&
        makeExtraRT(g_penRT[1],g_w,g_h*2,0,false) && makeExtraRT(g_gameRT,g_w,g_h,0,false) &&
        makeExtraRT(g_penRT[2],g_w,g_h,0,false);
}
static bool fullFrame(Obj* br, Obj* camera, double t) {
    if (!fullActive()) return true;
    if (!fullTargets()) {
        fullFallback("paper/2x targets failed");
        return false;
    }
    Obj* pc = object(g_pc), *judge = alive(pc) ? fld<Obj*>(pc,S.pcJudge) : nullptr;
    if (!g_gameOff && judge) {
        bool ok = buildChart(judge) && cacheLines(judge,camera);
        Obj* manager = fld<Obj*>(judge,S.manager);
        exchangePen(g_gamePen);
        if (ok) ok = ensurePen();
        g_meshBad = false; g_vertexCount = g_indexCount = 0;
        g_linesDrawn = g_notesFound = g_notesDrawn = g_notesUnlinked = 0;
        memset(g_lineRejected,0,sizeof g_lineRejected); memset(g_noteRejected,0,sizeof g_noteRejected);
        if (ok) {
            int boil = (int)__builtin_floor(t*12);
            drawLines(boil);
            if (manager && g_chartReady) ok = drawControls(manager,camera,t,boil);
            ok = ok && uploadPen();
        }
        ++g_gameFrames;
        g_peakLines = (int)maxD(g_peakLines,g_linesDrawn); g_peakNotes = (int)maxD(g_peakNotes,g_notesDrawn);
        g_peakVertices = (int)maxD(g_peakVertices,g_vertexCount); g_peakIndices = (int)maxD(g_peakIndices,g_indexCount);
        if (g_scanTime >= g_drawLog) {
            g_drawLog = g_scanTime+10;
            int uploaded = -1;
            if (S.vertexCount && alive(object(g_mesh))) value(S.vertexCount,g_mesh.get(),&uploaded,sizeof uploaded);
            LOG("sketch: game draw lines found/drawn %d/%d, notes found/drawn %d/%d unlinked %d, mesh vertices/indices %d/%d uploaded %d (2x RT)",
                g_lineN,g_linesDrawn,g_notesFound,g_notesDrawn,g_notesUnlinked,g_vertexCount,g_indexCount,uploaded);
            LOG("sketch: rejected lines dead/disabled/inactive/alpha/geometry/clipped %d/%d/%d/%d/%d/%d; notes %d/%d/%d/%d/%d/%d hidden %d",
                g_lineRejected[Dead],g_lineRejected[Disabled],g_lineRejected[Inactive],g_lineRejected[Alpha],g_lineRejected[Geometry],g_lineRejected[Clipped],
                g_noteRejected[Dead],g_noteRejected[Disabled],g_noteRejected[Inactive],g_noteRejected[Alpha],g_noteRejected[Geometry],g_noteRejected[Clipped],g_noteRejected[HiddenNote]);
        }
        exchangePen(g_gamePen);
        g_gameReady = ok;
        if (!ok) {
            g_gameOff = true;
            fullFallback("chart/projection/mesh failed; restored native world rendering");
            return false;
        }
    }
    if (S.touchAPI && !S.touchOff) {
        Obj* touch = fld<Obj*>(br,S.touch);
        if (alive(touch)) {
            bool ok = makeExtraRT(g_touchRT[0],g_workW,270,16,true) && makeExtraRT(g_touchRT[1],g_workW,270,16,true);
            if (ok && !alive(object(g_touchMat))) {
                g_touchMat.set(il2cpp_object_new(P.Mat)); void* ctor[] = {g_shader.get()};
                ok = g_touchMat.get() && run(P.matCtor,g_touchMat.get(),ctor) && retain(g_touchMat,object(g_touchMat));
                float sigma = 1.5f; void* args[] = {g_prop[Sigma].get(),&sigma};
                ok = ok && run(P.setFloat,g_touchMat.get(),args);
            }
            if (ok) ok = setT(TouchMask,target(MASK));
            if (!ok) { S.touchOff = true; LOG("sketch: touch glow off: material/blur RT failed; other parts continue"); }
        }
    }
    return true;
}

// Cached boxed value types avoid allocating RenderTargetIdentifiers while recording each frame.
// Slots: camera, mask, paper, wash, game2x, horizontal, game, fx2x, fx-horizontal, fx-native.
static bool rti(int slot, Obj* tex, bool camera = false) {
    if (!g_rti[slot].get()) g_rti[slot].set(il2cpp_object_new(P.RTI));
    if (!g_rti[slot].get()) return false;
    void* args[] = {camera ? (void*)&g_target : (void*)tex};
    return run(camera ? P.rtiBuiltin : P.rtiTex,il2cpp_object_unbox(object(g_rti[slot])),args);
}
static bool commandBlit(int src, int dst, int pass, Obj* material = nullptr, Obj* commands = nullptr) {
    void* args[] = {il2cpp_object_unbox(object(g_rti[src])),il2cpp_object_unbox(object(g_rti[dst])),
                    material ? material : object(g_mat),&pass};
    return run(P.cbBlit,commands ? commands : g_cmd.get(),args);
}
static bool commandPen(int dst, Obj* mesh, Obj* commands = nullptr) {
    if (!commands) commands = object(g_cmd);
    void* args[] = {il2cpp_object_unbox(object(g_rti[dst]))};
    bool no = false,yes = true; Color transparent{0,0,0,0}; float depth = 1;
    void* clear[] = {&no,&yes,&transparent,&depth};
    if (!run(S.setTarget,commands,args) || !run(S.clearTarget,commands,clear)) return false;
    if (S.viewport) {
        Rect rect{0,0,(float)(g_w*2),(float)(g_h*2)}; void* viewport[] = {&rect};
        if (!run(S.viewport,commands,viewport)) return false;
    }
    if (!alive(mesh)) return true;
    float identity[] = {1.f,0.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,0.f,1.f};
    int sub = 0,pass = 22;
    void* draw[] = {mesh,identity,g_mat.get(),&sub,&pass};
    return run(X.draw,commands,draw);
}
static bool fullCommand() {
    bool wash = !g_washOff && alive(object(g_washRT[2]));
    bool game = !g_gameOff && g_gameReady;
    bool fx = !g_meshOff && alive(object(g_mesh));
    Obj* br = object(g_br);
    Obj* touch = S.touchAPI && alive(br) ? fld<Obj*>(br,S.touch) : nullptr;
    bool glow = !S.touchOff && alive(touch) && alive(object(g_touchRT[0])) && alive(object(g_touchRT[1])) && alive(object(g_touchMat));
    int key = wash | (game<<1) | (fx<<2) | (glow<<3);
    if (key == g_commandKey) return true;  // Mesh contents and material properties update without rerecording.
    Obj* pre = object(g_preCmd);
    if (!pre || !run(P.cbClear,pre) || !run(P.cbClear,g_cmd.get()) || !rti(0,nullptr,true) ||
        !rti(1,target(MASK)) || !rti(2,object(g_paper)) || !rti(4,object(g_penRT[0])) ||
        !rti(5,object(g_penRT[1])) || !rti(6,object(g_gameRT)) || !rti(7,object(g_penRT[0])) ||
        !rti(8,object(g_penRT[1])) || !rti(9,object(g_penRT[2]))) return false;
    if (!commandBlit(2,0,17,nullptr,pre)) return false;
    if (wash && (!rti(3,object(g_washRT[2])) || !commandBlit(3,0,18,nullptr,pre))) return false;
    if (!commandPen(4,game ? object(g_gamePen.mesh) : nullptr,pre) || !commandBlit(4,5,19,nullptr,pre) ||
        !commandBlit(5,6,20,nullptr,pre)) return false;
    if (game && !commandBlit(6,0,18,nullptr,pre)) return false;
    if (!commandBlit(1,0,13)) return false;
    if (glow) {
        // Reuse slots after game compositing. The commands copy the RTI values when recorded.
        if (!rti(3,touch) || !rti(4,object(g_touchRT[0])) || !rti(5,object(g_touchRT[1])) ||
            !commandBlit(3,4,23) || !commandBlit(4,5,7,object(g_touchMat)) ||
            !commandBlit(5,4,8,object(g_touchMat)) || !commandBlit(4,0,21)) return false;
    }
    if (fx && (!commandPen(7,object(g_mesh)) || !commandBlit(7,8,19) || !commandBlit(8,9,20) || !commandBlit(9,0,18))) return false;
    LOG("sketch: camera buffers A=%d paper/wash %d/game %d; native transparent UI; B=%d noise/touch %d/FX %d; 2x + Lanczos a=3; colorSpace %d",
        g_preEvent,wash,game,g_event,glow,fx,g_colorSpace);
    g_commandKey = key;
    g_fxAdded = true;
    return true;
}
static void fullLoaded(int passes) {
    S.available = passes >= 24 && S.api;
    LOG("sketch: native UI layering %s (passes %d, requires 24; APIs %d)",S.available ? "available" : "off; step 4 fallback",passes,S.api);
}
static int field(Il2CppClass* cls, const char* name) {
    int off = fieldOffset(cls,name);
    if (off < 0) LOG("sketch: field missing %s.%s",cls ? il2cpp_class_get_name(cls) : "?",name);
    return off;
}
static Il2CppClass* fieldClass(Il2CppClass* cls, const char* name) {
    FieldInfo* f = cls ? il2cpp_class_get_field_from_name(cls,name) : nullptr;
    return f ? il2cpp_class_from_type(il2cpp_field_get_type(f)) : nullptr;
}
static void fullInstall() {
    Il2CppClass* tr = findClass("UnityEngine","Transform"), *jc = findClass("","JudgeControl");
    Il2CppClass* num = findClass("","NoteUpdateManager"), *note = findClass("","ChartNote");
    Il2CppClass* cr=findClass("UnityEngine","CanvasRenderer");
    g_hudText=findClass("UnityEngine.UI","Text"); g_hudImage=findClass("UnityEngine.UI","Image");
    g_hudRenderer=method(P.Graphic,"get_canvasRenderer",0); g_hudMesh=method(cr,"SetMesh",1);
    g_hudDirty=method(P.Graphic,"SetAllDirty",0); g_hudAlpha=method(cr,"GetAlpha",0);
    g_hudFill=method(g_hudImage,"get_fillAmount",0);
    S.Level = findClass("","LevelControl");
    for (int i = 0; i < 6; i++) S.background[i] = fieldOffset(S.Level,kBackgroundFields[i]);
    S.color = method(X.SR,"get_color",0); S.position = method(tr,"get_position",0);
    S.right = method(tr,"get_right",0); S.scale = method(tr,"get_lossyScale",0);
    S.canvasGet = method(X.Canvas,"get_worldCamera",0);
    S.scene = method(P.GO,"get_scene",0);
    S.cameraMask = method(X.Cam,"get_cullingMask",0);
    S.canvasSortLayer = method(X.Canvas,"get_sortingLayerID",0);
    S.canvasSortOrder = method(X.Canvas,"get_sortingOrder",0);
    S.vertexCount = method(X.Mesh,"get_vertexCount",0);
    const char* rtSig[] = {"RenderTargetIdentifier"};
    S.setTarget = signature(P.CB,"SetRenderTarget",1,rtSig);
    S.viewport = method(P.CB,"SetViewport",1);
    S.clearTarget = method(P.CB,"ClearRenderTarget",3);
    if (!S.clearTarget) S.clearTarget = method(P.CB,"ClearRenderTarget",4);
    const char* vs[] = {"Vector3[]","Int32","Int32"}, *cs[] = {"Color32[]","Int32","Int32"};
    const char* us[] = {"Int32","Vector2[]","Int32","Int32"};
    const char* ts[] = {"Int32[]","Int32","Int32","Int32","Boolean","Int32"};
    S.meshV = findMethodSig(X.Mesh,"SetVertices",3,vs); S.meshC = findMethodSig(X.Mesh,"SetColors",3,cs);
    S.meshU = findMethodSig(X.Mesh,"SetUVs",4,us); S.meshI = findMethodSig(X.Mesh,"SetTriangles",6,ts);
    const MethodInfo** ranges[] = {&S.meshV,&S.meshC,&S.meshU,&S.meshI};
    for (const MethodInfo** m : ranges) if (*m && !(*m)->methodPointer) *m = nullptr;
    S.pcJudge = field(P.PC,"judgeControl"); S.lines = field(jc,"judgeLineControls");
    S.notes = field(jc,"chartNoteSortByTime"); S.manager = field(jc,"noteUpdateManager");
    Il2CppClass* list = fieldClass(jc,"chartNoteSortByTime");
    S.items = field(list,"_items"); S.count = field(list,"_size");
    const char* lists[] = {"clickControls","dragControls","holdControls","flickControls"};
    for (int i = 0; i < 4; i++) S.lists[i] = field(num,lists[i]);
    for (int i = 1; i < 5; i++) {
        S.info[i] = field(X.Notes[i],"noteInfor"); S.visible[i] = field(X.Notes[i],"isVisible");
    }
    S.noteType = field(note,"type"); S.noteTime = field(note,"realTime"); S.judged = field(note,"isJudged");
    S.held = fieldOffset(X.Notes[4],"judged"); S.touch = field(P.BR,"touchBlockRT");
    S.holdClock = field(X.Notes[4],"timeOfJudge"); S.perfectHold = field(X.Notes[4],"isPerfect");
    S.headDestroyed = field(X.Notes[4],"_holdHeadIsDestroyed"); S.missed = field(X.Notes[4],"missed");
    LOG("sketch: note visibility offsets %d/%d/%d/%d; hold headGone/judged/missed %d/%d/%d",
        S.visible[1],S.visible[2],S.visible[3],S.visible[4],S.headDestroyed,S.held,S.missed);
    S.lineNotes[0] = field(X.Notes[0],"notesAbove"); S.lineNotes[1] = field(X.Notes[0],"notesBelow");
    S.api = X.mesh && S.color && S.position && S.right && S.scale && X.bounds && X.sprite && X.screen &&
        S.setTarget && S.clearTarget && S.pcJudge >= 0 && S.lines >= 0 && S.notes >= 0 && S.manager >= 0 &&
        S.items >= 0 && S.count >= 0 && S.noteType >= 0 && S.noteTime >= 0 && S.judged >= 0 &&
        X.texCtor && X.loadRaw && X.apply && P.rendererOn && P.rendererSet && X.point && X.noteOff[0][0] >= 0 &&
        S.held >= 0 && S.headDestroyed >= 0 && S.missed >= 0;
    for (int i = 0; i < 4; i++) if (S.lists[i] < 0) S.api = false;
    for (int i = 1; i < 5; i++) if (S.info[i] < 0 || S.visible[i] < 0 || X.noteOff[i][0] < 0) S.api = false;
    if (X.noteOff[4][1] < 0 || X.noteOff[4][2] < 0) S.api = false;
    S.touchAPI = S.touch >= 0;
    S.api = S.api && S.scene && S.cameraMask && X.layer && X.sortLayer && X.sortOrder &&
        X.renderMode && S.canvasGet && S.canvasSortLayer && S.canvasSortOrder;
    LOG("sketch: metadata game %d native UI touch %d, mesh range upload %d",S.api,S.touchAPI,
        S.meshV && S.meshC && S.meshU && S.meshI);
}
static void rasterQuad(const Quad& q, uint8_t* pixels) {
    double minY = q.p[0].y, maxY = minY, area = 0;
    for (int i = 0; i < 4; i++) {
        const XY& a = q.p[i];
        const XY& b = q.p[(i + 1) % 4];
        minY = minD(minY, a.y);
        maxY = maxD(maxY, a.y);
        area += a.x * b.y - b.x * a.y;
    }
    if (__builtin_fabs(area) < 1e-8 || maxY < 2 || minY > 1078) return;
    int first = (int)__builtin_ceil(clampD((minY - 2) / 4, 0, 269));
    int last = (int)__builtin_floor(clampD((maxY - 2) / 4, 0, 269));
    for (int y = first; y <= last; y++) {
        double py = (y + 0.5) * 4, left = 1e30, right = -1e30;
        for (int i = 0; i < 4; i++) {
            const XY& a = q.p[i];
            const XY& b = q.p[(i + 1) % 4];
            if (a.y == b.y || py < minD(a.y, b.y) || py > maxD(a.y, b.y)) continue;
            double x = a.x + (py - a.y) * (b.x - a.x) / (b.y - a.y);
            left = minD(left, x);
            right = maxD(right, x);
        }
        if (left > right || right < 2 || left > (g_workW - 0.5) * 4) continue;
        int x0 = (int)__builtin_ceil(clampD((left - 2) / 4, 0, g_workW - 1));
        int x1 = (int)__builtin_floor(clampD((right - 2) / 4, 0, g_workW - 1));
        // Our coordinates go down; Texture2D raw row zero is the bottom of the image.
        if (x0 <= x1) memset(pixels + (269 - y) * g_workW + x0, 255, x1 - x0 + 1);
    }
}
static bool uploadMask(Handle& texture, Handle& buffer, bool& uploaded, const uint8_t* pixels, bool& changed) {
    size_t n = (size_t)g_workW * 270;
    if (!alive(object(texture))) {
        texture.set(il2cpp_object_new(P.Tex2D));
        int height = 270, format = 63;  // TextureFormat.R8, linear, no mipmaps.
        bool mipmaps = false, linear = true;
        void* a[] = {&g_workW, &height, &format, &mipmaps, &linear};
        if (!texture.get() || !run(X.texCtor, texture.get(), a) ||
            !retain(texture, object(texture)) || !setInt(P.filter, object(texture), 0) ||
            !setInt(P.wrap, object(texture), 1)) return false;
        uploaded = false;
    }
    if (!buffer.get()) buffer.set(il2cpp_array_new(P.Byte, n));
    if (!buffer.get()) return false;
    void* bytes = arrayData((Il2CppArray*)buffer.get());
    changed = !uploaded || memcmp(bytes, pixels, n) != 0;
    if (!changed) return true;
    memcpy(bytes, pixels, n);
    bool no = false;
    void* raw[] = {buffer.get()}, *apply[] = {&no, &no};
    if (!run(X.loadRaw, texture.get(), raw) || !run(X.apply, texture.get(), apply)) return false;
    uploaded = true;
    return true;
}
static bool areaNoise() {
    if (!X.track || g_trackOff || !g_areaCount || g_areaNoiseOff ||
        !X.texCtor || !X.loadRaw || !X.apply) return false;
    size_t n = (size_t)g_workW * 270;
    if (!g_areaPixels) g_areaPixels = (uint8_t*)calloc(n * 2, 1);
    bool ok = g_areaPixels != nullptr, changed = false;
    if (ok) {
        memset(g_areaPixels, 0, n * 2);
        for (int i = 0; i < g_areaCount; i++) {
            const Area& ar = g_areas[i];
            if (ar.active && ar.quadValid) rasterQuad(ar.q, g_areaPixels + (ar.sub ? n : 0));
        }
        // Union each layer first: overlapping subtracts cancel normals only once.
        for (size_t i = 0; i < n; i++) g_areaPixels[i] ^= g_areaPixels[n + i];
        ok = uploadMask(g_areaTexture, g_areaBytes, g_areaUploaded, g_areaPixels, changed);
    }
    if (!ok) {
        g_areaNoiseOff = true;
        LOG("sketch: area noise off: R8 allocation/upload failed");
        return false;
    }
    if (changed) ++g_areaUploads;
    return true;
}
static bool washFrame(Obj* camera) {
    for (int i = 0; i < 3; i++)
        if (!makeExtraRT(g_washRT[i], g_workW, 270, i == 2 ? 0 : 16, i == 2)) return false;
    int count = 0;
    for (int i = 0; i < g_areaCount; i++) if (g_areas[i].wash && g_areas[i].quadValid) ++count;
    if (!count) {
        // Pass 16 maps a zero mask to transparent wash, including the colour RT's alpha channel.
        if (!g_washEmpty && !extraBlit(object(g_black), g_washRT[2], 16)) return false;
        g_washEmpty = true;
        if (alive(object(g_washRoot))) setActive(gameObject(object(g_washRoot)), false);
        return true;
    }
    size_t n = (size_t)g_workW * 270;
    if (!g_washPixels) g_washPixels = (uint8_t*)calloc(n, 1);
    if (!g_washPixels) return false;
    memset(g_washPixels, 0, n);
    for (int i = 0; i < g_areaCount; i++) if (g_areas[i].wash && g_areas[i].quadValid) rasterQuad(g_areas[i].q, g_washPixels);
    bool changed = false;
    if (!uploadMask(g_washTexture, g_washBytes, g_washUploaded, g_washPixels, changed)) return false;
    if (!g_washLogged) {
        LOG("sketch: wash upload: %d areas, R8 %dx270, bottom row first, LoadRawTextureData(Byte[]), Apply/%d",
            count, g_workW, (int)il2cpp_method_get_param_count(X.apply));
        g_washLogged = true;
    }
    if ((changed || g_washEmpty) &&
        (!setV(Work, Vec4{(float)g_workW, 270, 1.f / g_workW, 1.f / 270}) || !setF(Sigma, 3) ||
         !extraBlit(object(g_washTexture), g_washRT[1], 7) || !extraBlit(object(g_washRT[1]), g_washRT[0], 8) ||
         !extraBlit(object(g_washRT[0]), g_washRT[2], 16))) return false;
    g_washEmpty = false;
    if (fullActive()) return true;
    if (!alive(object(g_washRoot))) {
        g_washRoot.set(newUI("PhiMeSketchWash", nullptr));
        if (!alive(object(g_washRoot)) || !retain(g_washRoot, object(g_washRoot)) ||
            !setInt(P.hideFlags, gameObject(object(g_washRoot)), 32)) return false;
        Obj* canvas = addComponent(gameObject(object(g_washRoot)), X.Canvas);
        if (!alive(canvas) || !setInt(P.hideFlags, canvas, 32)) return false;
        g_washImage.set(rawImage(object(g_washRoot), "Wash", Vec2{0.5f,0.5f}, Vec2{0,0}, Vec2{0,0}));
        if (!alive(object(g_washImage)) || !retain(g_washImage, object(g_washImage))) return false;
        if (!setInt(P.hideFlags, gameObject(object(g_washImage)), 32) ||
            !setInt(P.hideFlags, rt(object(g_washImage)), 32)) return false;
        stretch(rt(object(g_washImage)));
        setRaycast(object(g_washImage), false);
        setColor(object(g_washImage), Color{1,1,1,1});
        LOG("sketch: wash tracked quad union, sigma 3, alpha .22, under chart layer %d order %d",
            g_noteLayer, g_noteOrder);
    }
    Obj* cv = getComponent(gameObject(object(g_washRoot)), X.Canvas);
    setActive(gameObject(object(g_washRoot)), true);
    float near = 0, far = 0;
    if (!alive(cv) || !value(X.near, camera, &near, sizeof near) || !value(X.far, camera, &far, sizeof far)) return false;
    float distance = (near + far) * 0.5f;
    void* ca[] = {camera}, *da[] = {&distance}, *ta[] = {g_washRT[2].get()};
    return setInt(X.canvasMode, cv, 1) && run(X.canvasCamera, cv, ca) && run(X.distance, cv, da) &&
        setInt(X.canvasLayer, cv, g_noteLayer) && setInt(X.canvasOrder, cv, g_noteOrder) &&
        setInt(X.setLayer, gameObject(object(g_washRoot)), g_noteObjectLayer) &&
        setInt(X.setLayer, gameObject(object(g_washImage)), g_noteObjectLayer) && run(X.rawTexture, g_washImage.get(), ta);
}
static void fxFrame(Obj* br, Obj* camera, double t) {
    if (!g_passes || !alive(camera)) return;
    if (g_lastTime > -1e20 && (g_lastTime - t > 0.005 || t - g_lastTime > 0.5)) {
        resetAreaHistory();
        resetChartHistory();
        g_nextNotes = -1e30;
        for (int i = 0; i < g_noteCount; i++) g_noteRefs[i].renderer.clear();
        g_noteCount = 0;
        g_notesReady = false;
        g_gameReady = false;
        LOG("sketch: seek %.3f -> %.3f; reset quad/FX history, kept %d chart areas", g_lastTime, t, g_areaCount);
    }
    g_lastTime = t;
    if (X.track && !g_trackOff && !trackBlocks(camera, t)) {
        g_trackOff = true;
        g_washOff = true;
        if (alive(object(g_mesh))) run(X.clear, g_mesh.get());
        LOG("sketch: block tracking/wash off: discovery/projection failed; noise/game pen/hit FX continue");
    }
    shardDiagnostics(t);
    if (fullActive()) fullFrame(br, camera, t);
    if (X.mesh && !g_meshOff && !meshFrame(t)) {
        g_meshOff = true;
        if (alive(object(g_mesh))) run(X.clear, g_mesh.get());
        LOG("sketch: FX mesh off: creation/upload failed; other parts continue");
    }
    if (!fullActive() && X.wash && !g_washOff && !g_notesReady && t >= g_nextNotes) {
        if (!discoverNotes(camera)) {
            g_gameOff = g_washOff = true;
            g_gameReady = false;
            destroyHandle(g_washRoot);
            g_washImage.clear();
            LOG("sketch: legacy wash off: note renderer metadata/discovery failed");
        }
        g_nextNotes = t + 0.1;
    }
    if (g_washOff && g_washRoot.get()) {
        destroyHandle(g_washRoot);
        g_washImage.clear();
    }
    if ((fullActive() ? X.track && X.texCtor && X.loadRaw && X.apply : X.wash) && !g_washOff && (fullActive() || g_notesReady) && !washFrame(camera)) {
        g_washOff = true;
        destroyHandle(g_washRoot);
        g_washImage.clear();
        LOG("sketch: wash off: mask upload/RT/canvas failed; other parts continue");
    }
}
static bool areaSchema() {
    FieldInfo* info = X.Block ? il2cpp_class_get_field_from_name(X.Block, "blockInfo") : nullptr;
    Il2CppClass* area = info ? il2cpp_class_from_type(il2cpp_field_get_type(info)) : nullptr;
    if (!area || (il2cpp_field_get_flags(info) & 0x10)) return false;
    X.infoValue = il2cpp_class_is_valuetype(area);
    int adjust = X.infoValue ? (int)sizeof(Il2CppObject) : 0;
    const char* names[] = {"appearTime", "enableTime", "disappearTime"};
    bool ok = true;
    for (int i = 0; i < 3; i++) {
        FieldInfo* f = il2cpp_class_get_field_from_name(area, names[i]);
        X.areaTime[i] = f ? (int)il2cpp_field_get_offset(f) - adjust : -1;
        X.timeType[i] = f ? il2cpp_type_get_type(il2cpp_field_get_type(f)) : -1;
        if (!f || (il2cpp_field_get_flags(f) & 0x10) || X.areaTime[i] < 0 ||
            (X.timeType[i] != IL2CPP_TYPE_R4 && X.timeType[i] != 0x0d)) ok = false;  // R8 = System.Double.
        LOG("sketch: %s.%s offset %d type %d", il2cpp_class_get_name(area), names[i], X.areaTime[i], X.timeType[i]);
    }
    FieldInfo* sub = il2cpp_class_get_field_from_name(area, "isSubtract");
    X.subtract = sub ? (int)il2cpp_field_get_offset(sub) - adjust : -1;
    ok = ok && sub && !(il2cpp_field_get_flags(sub) & 0x10) && X.subtract >= 0 &&
        il2cpp_type_get_type(il2cpp_field_get_type(sub)) == IL2CPP_TYPE_BOOLEAN;
    LOG("sketch: BlockArea %s (%s), isSubtract offset %d, chart times %s",
        il2cpp_class_get_name(area), X.infoValue ? "struct; header offset removed" : "class", X.subtract, ok ? "ready" : "unavailable");
    return ok;
}
static void fxInstall() {
    X.Block = findClass("ProjectEditor.PreviewScripts", "PreviewBlockControl");
    X.Mesh = findClass("UnityEngine", "Mesh");
    X.V3 = findClass("UnityEngine", "Vector3"); X.V2 = findClass("UnityEngine", "Vector2");
    X.C32 = findClass("UnityEngine", "Color32"); X.I32 = findClass("System", "Int32");
    X.Cam = findClass("UnityEngine", "Camera"); X.Canvas = findClass("UnityEngine", "Canvas");
    Il2CppClass* sprite = findClass("UnityEngine", "Sprite");
    X.SR = findClass("UnityEngine", "SpriteRenderer");
    Il2CppClass* tr = findClass("UnityEngine", "Transform");
    X.passes = method(P.Mat, "get_passCount", 0);
    X.layer = method(P.GO, "get_layer", 0); X.setLayer = method(P.GO, "set_layer", 1);
    X.sprite = method(X.SR, "get_sprite", 0); X.bounds = method(sprite, "get_bounds", 0);
    X.localBounds = method(P.Renderer, "get_localBounds", 0);
    X.flipX = method(X.SR, "get_flipX", 0); X.flipY = method(X.SR, "get_flipY", 0);
    const char* vector[] = {"Vector3"};
    X.point = signature(tr, "TransformPoint", 1, vector);
    X.screen = signature(X.Cam, "WorldToScreenPoint", 1, vector);
    X.meshCtor = method(X.Mesh, ".ctor", 0); X.dynamic = method(X.Mesh, "MarkDynamic", 0);
    X.clear = method(X.Mesh, "Clear", 0);
    const char* v3[] = {"Vector3[]"}, *v2[] = {"Vector2[]"}, *c32[] = {"Color32[]"}, *i32[] = {"Int32[]"};
    X.vertices = signature(X.Mesh, "set_vertices", 1, v3); X.colors = signature(X.Mesh, "set_colors32", 1, c32);
    X.uv = signature(X.Mesh, "set_uv", 1, v2); X.triangles = signature(X.Mesh, "set_triangles", 1, i32);
    X.indexFormat = method(X.Mesh, "set_indexFormat", 1);
    const char* draw[] = {"Mesh", "Matrix4x4", "Material", "Int32", "Int32"};
    X.draw = signature(P.CB, "DrawMesh", 5, draw);
    if (X.draw) LOG("sketch: DrawMesh(Mesh, Matrix4x4, Material, Int32, Int32), pass 14");
    X.index = fieldOffset(X.Block, "index"); X.renderer = fieldOffset(X.Block, "renderer");
    X.info = fieldOffset(X.Block, "blockInfo");
    bool chartTimes = areaSchema();
    X.blocks = fieldOffset(P.Preview, "previewBlocks");
    FieldInfo* blocks = P.Preview ? il2cpp_class_get_field_from_name(P.Preview, "previewBlocks") : nullptr;
    X.blocksArray = blocks && il2cpp_type_get_type(il2cpp_field_get_type(blocks)) == IL2CPP_TYPE_SZARRAY;
    if (blocks && !(il2cpp_field_get_flags(blocks) & 0x10) && !X.blocksArray) {
        Il2CppClass* list = il2cpp_class_from_type(il2cpp_field_get_type(blocks));
        X.blockItems = fieldOffset(list, "_items"); X.blockCount = fieldOffset(list, "_size");
        if (X.blockItems < 0 || X.blockCount < 0) X.blocks = -1;
    } else if (!blocks || (il2cpp_field_get_flags(blocks) & 0x10)) X.blocks = -1;
    LOG("sketch: previewBlocks offset %d (%s); inactive scan fallback %d", X.blocks,
        X.blocksArray ? "array" : "list", P.findAllInactive != nullptr);
    X.near = method(X.Cam, "get_nearClipPlane", 0);
    X.far = method(X.Cam, "get_farClipPlane", 0);
    X.sortLayer = method(P.Renderer, "get_sortingLayerID", 0); X.sortOrder = method(P.Renderer, "get_sortingOrder", 0);
    X.canvasMode = method(X.Canvas, "set_renderMode", 1); X.canvasCamera = method(X.Canvas, "set_worldCamera", 1);
    X.canvasLayer = method(X.Canvas, "set_sortingLayerID", 1); X.canvasOrder = method(X.Canvas, "set_sortingOrder", 1);
    X.distance = method(X.Canvas, "set_planeDistance", 1);
    X.rawTexture = method(findClass("UnityEngine.UI", "RawImage"), "set_texture", 1);
    X.renderMode = method(X.Canvas, "get_renderMode", 0);
    const char* tex[] = {"Int32", "Int32", "TextureFormat", "Boolean", "Boolean"};
    const char* bytes[] = {"Byte[]"};
    X.texCtor = signature(P.Tex2D, ".ctor", 5, tex);
    X.loadRaw = signature(P.Tex2D, "LoadRawTextureData", 1, bytes);
    X.apply = method(P.Tex2D, "Apply", 2, IL2CPP_TYPE_BOOLEAN);
    if (!X.apply) X.apply = method(P.Tex2D, "Apply", 0);
    LOG("sketch: wash texture APIs R8 linear ctor %d, LoadRawTextureData(Byte[]) %d, Apply/%d",
        X.texCtor != nullptr, X.loadRaw != nullptr, X.apply ? (int)il2cpp_method_get_param_count(X.apply) : -1);
    const char* types[] = {"JudgeLineControl", "ClickControl", "DragControl", "FlickControl", "HoldControl"};
    bool noteAPI = true;
    for (int i = 0; i < 5; i++) {
        X.Notes[i] = findClass("", types[i]);
        for (int& off : X.noteOff[i]) off = -1;
        const char* field = i == 0 ? "_judgeLineSpriteRenderer" : i == 4 ? "_holdSpriteRenderer" : "_spriteRenderer";
        X.noteOff[i][0] = fieldOffset(X.Notes[i], field);
        if (!X.Notes[i] || X.noteOff[i][0] < 0) noteAPI = false;
        if (i == 4) {
            X.noteOff[i][1] = fieldOffset(X.Notes[i], "_holdHeadSpriteRenderer");
            X.noteOff[i][2] = fieldOffset(X.Notes[i], "_holdEndSpriteRenderer1");
        }
    }
    X.track = X.Block && X.index >= 0 && X.renderer >= 0 && X.info >= 0 && chartTimes &&
        X.sprite && (X.bounds || X.localBounds) && X.point && X.screen && P.rendererOn && (X.blocks >= 0 || P.findAllInactive);
    if (X.track) {
        const char* names[] = {"Awake", "OnEnable", "Start"};
        void* hooks[] = {(void*)blockAwake, (void*)blockEnable, (void*)blockStart};
        void (**originals[])(Obj*, const MethodInfo*) = {&g_blockAwake, &g_blockEnable, &g_blockStart};
        for (int i = 0; i < 3; i++) {
            const MethodInfo* m = method(X.Block, names[i], 0);
            if (m && m->klass == X.Block) {
                *originals[i] = (void(*)(Obj*, const MethodInfo*))hookMethod(m, hooks[i]);
                if (*originals[i]) g_blockObserver = true;
            }
        }
        LOG("sketch: new block discovery %s; previewBlocks/inactive scan at level start/seeks (retry until ready)",
            g_blockObserver ? "Unity lifecycle (PreviewBlockControl.Start included when present)" : "no lifecycle method");
    }
    X.mesh = X.Mesh && X.V3 && X.V2 && X.C32 && X.I32 && X.meshCtor && X.dynamic && X.clear &&
        X.vertices && X.colors && X.uv && X.triangles && X.draw;
    bool noteReady = noteAPI && P.findAllInactive && X.layer && X.sortLayer && X.sortOrder;
    X.wash = X.track && noteReady && X.Canvas && X.canvasMode && X.canvasCamera && X.texCtor && X.loadRaw && X.apply &&
        X.canvasLayer && X.canvasOrder && X.distance && X.rawTexture && X.near && X.far && X.setLayer;
    fullInstall();
    LOG("sketch: optional APIs tracking %d mesh %d wash %d", X.track, X.mesh, X.wash);
}

static void gpuInfo() {
    int api = -1;
    bool compute = false;
    if (P.gpuType) value(P.gpuType, nullptr, &api, sizeof api);
    if (P.gpuCompute) value(P.gpuCompute, nullptr, &compute, sizeof compute);
    if (!P.colorSpace || !value(P.colorSpace,nullptr,&g_colorSpace,sizeof g_colorSpace))
        LOG("sketch: activeColorSpace unavailable; gamma colour fallback");
    LOG("sketch: gpu api %d compute %d", api, compute);
    LOG("sketch: QualitySettings.activeColorSpace %d (%s); exact sRGB curve on colour passes only",
        g_colorSpace,g_colorSpace == 1 ? "Linear" : "Gamma");
}
static void logBlockRTs(Obj* normal, Obj* subtract) {
    if (g_rtLogged) return;
    int nw = 0, nh = 0, sw = 0, sh = 0;
    if (!value(P.texW, normal, &nw, sizeof nw) || !value(P.texH, normal, &nh, sizeof nh)) return;
    if (alive(subtract)) {
        value(P.texW, subtract, &sw, sizeof sw);
        value(P.texH, subtract, &sh, sizeof sh);
    }
    LOG("sketch: BlockRender RT sizes normal %dx%d subtract %dx%d", nw, nh, sw, sh);
    g_rtLogged = true;
}
static void sketchFrame(void*) {
    static bool gpuDone = false;
    if (!gpuDone) { gpuDone = true; gpuInfo(); }
    if (g_levelReset) {
        if (!stop()) g_failed = true;
        g_scene = 0;
        g_levelReset = false;
    }
    if (!P.ready || g_failed || !g_cfg.sketchNoise || courseClean()) {
        bool stopped = true;
        if (g_running || g_attached || g_preAttached || g_hiddenCount || g_gameCmdHidden) stopped = stop();
        if (stopped && g_rt[PAR].get()) { resetActive(); releaseTargets(); }
        return;
    }
    sketch::PerfScope perf;
    float dt = unscaledDt();
    if (__builtin_isfinite(dt) && dt > 0) g_scanTime += dt;
    Obj* pc = object(g_pc);
    if (!alive(pc) || !activeInHierarchy(gameObject(pc))) { stop(); return; }
    int scene = activeSceneHandle();
    if (g_scene && g_scene != scene) { stop(); g_pc.clear(); return; }
    g_scene = scene;
    Obj* preview = object(g_preview);
    if (!alive(preview)) {
        preview = findObjectOfType(P.Preview);
        g_preview.set(preview);
    }
    Obj* br = object(g_br);
    if (br && (!alive(br) || !activeInHierarchy(gameObject(br)))) { stop(); return; }
    if (!br) {
        br = alive(preview) && P.brOff >= 0 ? fld<Obj*>(preview, P.brOff) : nullptr;
        if (!alive(br)) br = findObjectOfType(P.BR);
        if (!alive(br)) return;
        g_br.set(br);
        g_levels++;
        g_running = true;
        g_logHide = g_logCamera = g_logShard = 0;
        LOG("sketch: level start (%d)", g_levels);
        if (g_loaded) fxLoaded();
    }
    if (!load() || !assetsAlive()) { fail("bundle/assets/material"); return; }
    int w = 0, h = 0;
    if (!value(P.screenW, nullptr, &w, sizeof w) || !value(P.screenH, nullptr, &h, sizeof h)) {
        fail("screen size"); return;
    }
    if (w < 1 || h < 1) return;
    bool ok = resize(w, h);
    Obj* normal = fld<Obj*>(br, P.normal);
    Obj* subtract = fld<Obj*>(br, P.subtract);
    Obj* camera = fld<Obj*>(br, P.camera);
    bool has = false;
    if (ok && alive(preview)) ok = value(P.hasBlocks, preview, &has, sizeof has);
    if (ok && alive(normal)) logBlockRTs(normal, subtract);
    float t = fld<float>(pc, P.pcNow);
    if (!__builtin_isfinite(t)) { resetActive(); fail("invalid level clock"); return; }
    float drawing = __builtin_floorf((t > 0 ? t : 0) * 12.f);
    if (drawing > 2147483000.f) { resetActive(); fail("invalid level clock"); return; }
    int boil = (int)drawing;
    float tau = drawing / 12.f;
    // Track this frame's chart phases and quads before choosing the pass-0 coverage input.
    uint64_t stageStart=perfNow();
    if (ok) fxFrame(br, camera, t);
    uint64_t afterFx=perfNow();
    bool areas = ok && alive(camera) && areaNoise();
    if (g_noiseInput != (int)areas) {
        g_noiseInput = (int)areas;
        g_noiseBuilt = false;
        LOG("sketch: noise input %s (%d chart areas)", areas ? "areas" : "game RTs (fallback)", g_areaCount);
    }
    if (areas) ++g_areaFrames;
    else ++g_fallbackFrames;
    if (ok) {
        if (areas) {
            if (!g_noiseBuilt || g_noiseBoil != boil || g_noiseVersion != g_areaUploads) {
                ok = build(object(g_areaTexture), object(g_black), tau, boil);
                g_noiseBuilt = ok; g_noiseBoil = boil; g_noiseVersion = g_areaUploads;
            }
        }
        else if (has && alive(normal)) ok = build(normal, subtract, tau, boil);
        else ok = clearTarget(MASK) && clearTarget(ERODED);
    }
    // Blit changes the active target, including when a pass fails.
    uint64_t afterNoise=perfNow();
    if (afterNoise-stageStart>12000000) LOG("perf: sketch spike at %.3f chart/mesh %.2f ms, noise submission %.2f ms",t,(afterFx-stageStart)/1e6,(afterNoise-afterFx)/1e6);
    bool reset = resetActive();
    if (!ok || !reset) { fail("render passes"); return; }
    if (!resetActive() || !composite(tau, boil)) { fail("composite properties"); return; }
    if (!alive(camera) || !alive(preview) || (!areas && has && !alive(normal))) {
        // BlockRender initialises these lazily. Keep the game visible until all inputs are ready.
        bool detached = detach(), restored = restore(), commands = restoreGameCommands();
        if (!detached || !restored || !commands) fail("waiting for block inputs");
        return;
    }
    if (!hideGameCommands(br)) { fail("clear game command buffer"); return; }
    if (fullActive() && g_gameReady && !g_sketchKeys) { skinSoundsApply(skinActive(),true); g_sketchKeys = true; }
    if (!hideWorld(camera)) { fail("hide native world drawing"); return; }
    if (!g_hideFailed && (!g_hideAvailable || (g_scanTime >= g_nextScan && !scan(br)) || !keepHidden())) {
        g_hideFailed = true;
        fail("hide native renderers/FX");
        return;
    }
    if (g_scanTime >= g_nextScan) g_nextScan = g_scanTime + 10;
    // A mesh created after the buffer was attached needs its DrawMesh command recorded once.
    if (!g_fxAdded && g_passes && X.mesh && !g_meshOff && alive(object(g_mesh)) && g_attached)
        if (!detach()) { fail("refresh FX command"); return; }
    if (!attach(camera)) fail("command buffer");
}

bool sketchInstall() {
    // Metadata only here. Even SystemInfo getters must wait for the main-thread frame callback.
    P.BR = findClass("", "BlockRender");
    Il2CppClass* preview = findClass("Phigros2.Level.Scripts", "PreviewElementUpdateControl");
    P.Preview = preview;
    P.brOff = fieldOffset(preview, "<BlockRender>k__BackingField");
    if (preview && P.brOff >= 0) {
        FieldInfo* f = il2cpp_class_get_field_from_name(preview, "<BlockRender>k__BackingField");
        if (f) P.BR = il2cpp_class_from_type(il2cpp_field_get_type(f));
    }
    P.PC = findClass("", "ProgressControl");
    P.Mat = findClass("UnityEngine", "Material");
    P.Shader = findClass("UnityEngine", "Shader");
    P.RT = findClass("UnityEngine", "RenderTexture");
    P.Tex2D = findClass("UnityEngine", "Texture2D");
    P.Byte = findClass("System", "Byte");
    P.Bundle = findClass("UnityEngine", "AssetBundle");
    P.CB = findClass("UnityEngine.Rendering", "CommandBuffer");
    P.RTI = findClass("UnityEngine.Rendering", "RenderTargetIdentifier");
    P.Event = findClass("UnityEngine.Rendering", "CameraEvent");
    P.Builtin = findClass("UnityEngine.Rendering", "BuiltinRenderTextureType");
    P.Renderer = findClass("UnityEngine", "Renderer");
    P.Graphic = findClass("UnityEngine.UI", "Graphic");
    P.Component = findClass("UnityEngine", "Component");
    P.GO = findClass("UnityEngine", "GameObject");
    Il2CppClass* uobj = findClass("UnityEngine", "Object");
    Il2CppClass* tex = findClass("UnityEngine", "Texture");
    Il2CppClass* cam = findClass("UnityEngine", "Camera");
    Il2CppClass* gfx = findClass("UnityEngine", "Graphics");
    Il2CppClass* screen = findClass("UnityEngine", "Screen");
    Il2CppClass* si = findClass("UnityEngine", "SystemInfo");
    P.gpuType = method(si, "get_graphicsDeviceType", 0);
    P.gpuCompute = method(si, "get_supportsComputeShaders", 0);
    P.colorSpace = method(findClass("UnityEngine","QualitySettings"),"get_activeColorSpace",0);
    P.load = method(P.Bundle, "LoadFromMemory", 1);
    const char* assetSig[] = {"String", "Type"};
    P.loadAsset = signature(P.Bundle, "LoadAssetAsync", 2, assetSig);
    P.asset = method(findClass("UnityEngine", "AssetBundleRequest"), "get_asset", 0);
    const char* shaderSig[] = {"Shader"};
    P.matCtor = signature(P.Mat, ".ctor", 1, shaderSig);
    P.hideFlags = method(uobj, "set_hideFlags", 1);
    P.black = method(P.Tex2D, "get_blackTexture", 0);
    const char* floatSig[] = {"String", "Single"};
    const char* vectorSig[] = {"String", "Vector4"};
    const char* textureSig[] = {"String", "Texture"};
    const char* colorSig[] = {"String", "Color"};
    P.setFloat = signature(P.Mat, "SetFloat", 2, floatSig);
    P.setVector = signature(P.Mat, "SetVector", 2, vectorSig);
    P.setTexture = signature(P.Mat, "SetTexture", 2, textureSig);
    P.setColor = signature(P.Mat, "SetColor", 2, colorSig);
    const char* rtSig[] = {"Int32", "Int32", "Int32", "RenderTextureFormat", "RenderTextureReadWrite"};
    P.rtCtorLinear = signature(P.RT, ".ctor", 5, rtSig);
    P.rtCtor = signature(P.RT, ".ctor", 4, rtSig);
    P.create = method(P.RT, "Create", 0);
    P.release = method(P.RT, "Release", 0);
    P.active = method(P.RT, "set_active", 1);
    P.mips = method(P.RT, "set_useMipMap", 1);
    P.filter = method(tex, "set_filterMode", 1);
    P.wrap = method(tex, "set_wrapMode", 1);
    P.texW = method(tex, "get_width", 0);
    P.texH = method(tex, "get_height", 0);
    P.screenW = method(screen, "get_width", 0);
    P.screenH = method(screen, "get_height", 0);
    const char* blitSig[] = {"Texture", "RenderTexture", "Material", "Int32"};
    P.blit = signature(gfx, "Blit", 4, blitSig);
    P.copy = signature(gfx, "Blit", 2, blitSig);
    P.cbCtor = method(P.CB, ".ctor", 0);
    const char* cbSig[] = {"RenderTargetIdentifier", "RenderTargetIdentifier", "Material", "Int32"};
    P.cbBlit = signature(P.CB, "Blit", 4, cbSig);
    P.cbClear = method(P.CB, "Clear", 0);
    P.cbName = method(P.CB, "get_name", 0);
    P.cbSize = method(P.CB, "get_sizeInBytes", 0);
    P.refreshCommands = method(P.BR, "RefreshSceneColorCommands", 0);
    P.cmdOff = fieldOffset(P.BR, "cmd");
    LOG("sketch: BlockRender.cmd offset %d, RefreshSceneColorCommands %d; cmd getters name %d sizeInBytes %d",
        P.cmdOff, P.refreshCommands != nullptr, P.cbName != nullptr, P.cbSize != nullptr);
    const char* camSig[] = {"CameraEvent", "CommandBuffer"};
    P.addCB = signature(cam, "AddCommandBuffer", 2, camSig);
    P.removeCB = signature(cam, "RemoveCommandBuffer", 2, camSig);
    const char* rtiTexSig[] = {"Texture"};
    const char* rtiBuiltinSig[] = {"BuiltinRenderTextureType"};
    P.rtiTex = signature(P.RTI, ".ctor", 1, rtiTexSig);
    P.rtiBuiltin = signature(P.RTI, ".ctor", 1, rtiBuiltinSig);
    const char* findSig[] = {"Type", "Boolean"};
    P.findAllInactive = signature(uobj, "FindObjectsOfType", 2, findSig);
    P.materials = method(P.Renderer, "get_sharedMaterials", 0);
    P.material = method(P.Renderer, "get_sharedMaterial", 0);
    P.shader = method(P.Mat, "get_shader", 0);
    P.rendererOn = method(P.Renderer, "get_enabled", 0);
    P.rendererSet = method(P.Renderer, "set_enabled", 1);
    P.forceOff = method(P.Renderer,"get_forceRenderingOff",0);
    P.setForceOff = method(P.Renderer,"set_forceRenderingOff",1);
    LOG("sketch: native renderer hiding: %s; native sprite colours untouched",
        P.forceOff && P.setForceOff ? "forceRenderingOff (saved/restored)" : "enabled snapshot; restore before NUM.Update, hide after drawing");
    P.graphicMat = method(P.Graphic, "get_material", 0);
    P.graphicRenderMat = method(P.Graphic, "get_materialForRendering", 0);
    P.graphicOn = method(P.Graphic, "get_enabled", 0);
    P.graphicSet = method(P.Graphic, "set_enabled", 1);
    P.hasBlocks = method(preview, "get_HasBlocks", 0);
    P.normal = fieldOffset(P.BR, "normalBlockRT");
    P.subtract = fieldOffset(P.BR, "subtractBlockRT");
    P.camera = fieldOffset(P.BR, "mainCamera");
    P.fx = fieldOffset(P.BR, "fxRenderList");
    P.pcNow = fieldOffset(P.PC, "nowTime");
    FieldInfo* fxField = P.BR ? il2cpp_class_get_field_from_name(P.BR, "fxRenderList") : nullptr;
    Il2CppClass* list = fxField ? il2cpp_class_from_type(il2cpp_field_get_type(fxField)) : nullptr;
    P.fxCount = method(list, "get_Count", 0);
    P.fxItem = method(list, "get_Item", 1, IL2CPP_TYPE_I4);
    const MethodInfo* required[] = {
        P.load, P.loadAsset, P.asset, P.matCtor, P.hideFlags, P.black, P.setFloat, P.setVector, P.setTexture,
        P.setColor, P.rtCtorLinear ? P.rtCtorLinear : P.rtCtor, P.create, P.release, P.active, P.mips, P.filter,
        P.wrap, P.texW, P.texH, P.screenW, P.screenH, P.blit, P.copy, P.cbCtor, P.cbBlit, P.cbClear,
        P.addCB, P.removeCB, P.rtiTex, P.rtiBuiltin, P.hasBlocks, P.refreshCommands
    };
    P.ready = P.BR && P.PC && P.Preview && P.Mat && P.Shader && P.RT && P.Tex2D && P.Byte && P.Bundle && P.CB &&
        P.RTI && P.Event && P.Builtin && P.Renderer && P.Component && P.GO &&
        il2cpp_class_is_valuetype(P.RTI) && P.normal >= 0 && P.subtract >= 0 && P.camera >= 0 &&
        P.pcNow >= 0 && P.cmdOff >= 0;
    for (const MethodInfo* m : required) if (!m || !m->methodPointer) P.ready = false;
    g_hideAvailable = P.shader && P.rendererOn && P.rendererSet && P.Graphic &&
        P.graphicMat && P.graphicRenderMat && P.graphicOn && P.graphicSet;
    fxInstall();
    LOG("sketch: install %s (fx list %s, RT linear ctor %d)", P.ready ? "ready" : "FAILED; feature off",
        list ? il2cpp_class_get_name(list) : "missing", P.rtCtorLinear != nullptr);
    onEveryFrameCleanup(sketchFrame);
    return P.ready;
}
