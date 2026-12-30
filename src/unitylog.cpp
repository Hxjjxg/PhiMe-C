// Unity's own log (Debug.Log*, and exceptions nobody caught, e.g. inside the game's async cloud sync) copied into
// PhiMeMod.log, so a hang or failure in the game's code shows up in what users send.
// Application.logMessageReceivedThreaded: called on whatever thread logged, so nothing here touches Unity.
#include "mod.h"

using namespace il2cpp;

static volatile int g_plain = 0, g_errors = 0;

// LogCallback(string condition, string stackTrace, LogType type); LogType: 0 Error, 1 Assert, 2 Warning, 3 Log, 4 Exception
static void onUnityLog(Il2CppObject*, Il2CppString* condition, Il2CppString* stack, int type, const MethodInfo*) {
    bool bad = type == 0 || type == 1 || type == 4;
    if (bad ? g_errors++ >= 200 : g_plain++ >= 150) return;  // a game that logs every frame must not flood the file
    char c[400] = "", s[520] = "";
    if (condition) utf8(condition, c, sizeof c);
    if (bad && stack) utf8(stack, s, sizeof s);
    for (char* p = s; *p; p++)
        if (*p == '\n') *p = '|';  // the stack on one line
    static const char* const kinds[] = {"error", "assert", "warning", "log", "EXCEPTION"};
    const char* k = type >= 0 && type <= 4 ? kinds[type] : "?";
    if (s[0]) LOG("unity %s: %s  @ %s", k, c, s);
    else LOG("unity %s: %s", k, c);
}

// The game build strips Application.logMessageReceived*, so the default log handler's own icalls are hooked
// instead: DebugLogHandler.Internal_Log (Debug.Log*) and Internal_LogException (Debug.LogException, which UniTask
// uses for exceptions nobody awaited)
typedef void (*LogFn)(int, int, Il2CppString*, Il2CppObject*);
typedef void (*LogExFn)(Il2CppObject*, Il2CppObject*);
static LogFn o_log;
static LogExFn o_logEx;
static const MethodInfo* g_exToString;
static void h_log(int level, int options, Il2CppString* msg, Il2CppObject* obj) {
    onUnityLog(nullptr, msg, nullptr, level, nullptr);
    o_log(level, options, msg, obj);
}

static const char* findText(const char* s, const char* what) {
    size_t n = strlen(what);
    for (size_t left = strlen(s); left >= n; s++, left--)
        if (!memcmp(s, what, n)) return s;
    return nullptr;
}
// the whole exception with its stack: pm_log lines hold ~750 bytes, so in pieces (a UTF-8 character stays whole)
static void logLong(char* b) {
    size_t n = strlen(b), at = 0;
    for (int part = 0; at < n && part < 8; part++) {
        size_t take = n - at;
        if (take > 640) {
            take = 640;
            while (take > 1 && ((unsigned char)b[at + take] & 0xC0) == 0x80) take--;
        }
        char keep = b[at + take];
        b[at + take] = 0;
        if (part) LOG("unity EXCEPTION (more): %s", b + at);
        else LOG("unity EXCEPTION: %s", b + at);
        b[at + take] = keep;
        at += take;
    }
}

// A failed static constructor is remembered for the life of the process. FACT (user's iPad log, 1.5.49, 2 launches of
// 8): List<UnityEngine.Canvas>..cctor failed once with "no ahead of time (AOT) code", then every UGUI Graphic that
// looked for its canvas (ListPool<Canvas>) threw again and the game stayed on the title screen. Why it failed only
// sometimes is not known yet. FACT (4.0.1.2 asm Runtime::ClassInit 0x1babcd8): Il2CppClass +0xd8 exception gchandle,
// +0xdc cctor_started, +0xe0 cctor_finished, +0xe8 cctor_thread; failed = handle set, started 1, finished 0, thread 0.
// List<T>'s static constructor only does s_emptyArray = new T[0], so we do that and mark it finished.
static void repairListCctor(const char* msg) {
    static volatile int busy = 0;
    static uint32_t done[4];
    static int nDone = 0;
    const char* a = findText(msg, "System.Collections.Generic.List`1[[");
    const char* z = a ? findText(a, "]]::.cctor'") : nullptr;
    if (!z || !findText(msg, "no ahead of time") || busy) return;
    char q[320], e[280];
    int ql = (int)(z - a) + 2, el = (int)(z - (a + 35));
    if (ql >= (int)sizeof q || el <= 0 || el >= (int)sizeof e) return;
    memcpy(q, a, ql);
    q[ql] = 0;
    memcpy(e, a + 35, el);
    e[el] = 0;
    uint32_t h = 2166136261u;
    for (const char* p = q; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    for (int i = 0; i < nDone; i++)
        if (done[i] == h) return;
    if (nDone >= 4) return;
    done[nDone++] = h;
    busy = 1;
    typedef Il2CppClass* (*FromTypeFn)(Il2CppObject*);
    FromTypeFn fromType = (FromTypeFn)optionalApi("il2cpp_class_from_system_type");
    Il2CppClass* T = findClass("System", "Type");
    const MethodInfo* getType = T ? findMethod(T, "GetType", 1, IL2CPP_TYPE_STRING) : nullptr;
    Il2CppClass *k = nullptr, *elem = nullptr;
    if (fromType && getType) {
        bool ok1 = false, ok2 = false;
        void* a1[] = {str(q)};
        Il2CppObject* t1 = invokeObj(getType, nullptr, a1, &ok1);
        void* a2[] = {str(e)};
        Il2CppObject* t2 = invokeObj(getType, nullptr, a2, &ok2);
        k = ok1 && t1 ? fromType(t1) : nullptr;
        elem = ok2 && t2 ? fromType(t2) : nullptr;
    }
    FieldInfo* f = k ? il2cpp_class_get_field_from_name(k, "s_emptyArray") : nullptr;
    if (!k || !elem || !f) {
        LOG("cctor repair: %s not found (class %d, element %d, field %d)", q, k != nullptr, elem != nullptr, f != nullptr);
        busy = 0;
        return;
    }
    char* c = (char*)k;
    volatile uint32_t* failure = (uint32_t*)(c + 0xd8), *started = (uint32_t*)(c + 0xdc), *finished = (uint32_t*)(c + 0xe0);
    volatile uint64_t* thread = (uint64_t*)(c + 0xe8);
    if (!*failure || *started != 1 || *finished != 0 || *thread != 0) {  // not the layout / state we know: hands off
        LOG("cctor repair: %s left alone (state %u %u %u %d)", q, *failure, *started, *finished, *thread != 0);
        busy = 0;
        return;
    }
    Il2CppArray* empty = newArray(elem, 0);
    void* back = nullptr;
    if (empty) {
        il2cpp_field_static_set_value(f, empty);
        il2cpp_field_static_get_value(f, &back);
    }
    if (!empty || back != empty) {
        LOG("cctor repair: %s: s_emptyArray not set", q);
        busy = 0;
        return;
    }
    __atomic_store_n(finished, 1u, __ATOMIC_RELEASE);  // from here ClassInit returns at once
    *failure = 0;
    const MethodInfo* ctor = findMethod(k, ".ctor", 0);
    Il2CppObject* test = il2cpp_object_new(k);
    bool works = ctor && test && invokeSafe(ctor, test);
    LOG("cctor repair: %s repaired, new list %s", q, works ? "works" : "STILL FAILS");
    busy = 0;
}

static void h_logEx(Il2CppObject* ex, Il2CppObject* obj) {
    bool ok = false;
    Il2CppString* s = ex && g_exToString ? (Il2CppString*)invokeObj(g_exToString, ex, nullptr, &ok) : nullptr;
    if (ok && s) {
        char b[4096] = "";
        utf8(s, b, sizeof b);
        for (char* p = b; *p; p++)
            if (*p == '\n') *p = '|';
        // one exception repeated every frame takes one entry, not the whole quota (272 lines of it in a user's log)
        static uint32_t lastHash = 0;
        static int repeats = 0;
        uint32_t h = 2166136261u;
        for (const char* p = b; *p && p < b + 400; p++) h = (h ^ (unsigned char)*p) * 16777619u;
        if (h == lastHash) {
            repeats++;
            if (repeats == 9 || repeats == 99 || repeats == 999 || (repeats + 1) % 10000 == 0)
                LOG("unity EXCEPTION: the same one again, %d times so far", repeats + 1);
        } else {
            lastHash = h;
            repeats = 0;
            if (g_errors++ < 200) logLong(b);
        }
        repairListCctor(b);
    } else if (ex) {
        if (g_errors++ < 200) LOG("unity EXCEPTION: %s", il2cpp_class_get_name(il2cpp_object_get_class(ex)));
    }
    o_logEx(ex, obj);
}

bool unityLogInstall() {
    Il2CppClass* App = findClass("UnityEngine", "Application");
    Il2CppClass* CB = App ? findNested(App, "LogCallback") : nullptr;
    const MethodInfo* add = App ? findMethod(App, "add_logMessageReceivedThreaded", 1) : nullptr;
    if (!add && App) add = findMethod(App, "add_logMessageReceived", 1);
    Il2CppObject* del = CB && add ? makeDelegate3(CB, (void*)onUnityLog) : nullptr;
    bool ok = false;
    if (del) {
        void* args[] = {del};
        ok = invokeSafe(add, nullptr, args);
    }
    if (!ok) {
        Il2CppClass* H = findClass("UnityEngine", "DebugLogHandler");
        Il2CppClass* Ex = findClass("System", "Exception");
        g_exToString = Ex ? findMethod(Ex, "ToString", 0) : nullptr;
        if (H) {
            hookIcall(findMethod(H, "Internal_Log", 4),
                      "UnityEngine.DebugLogHandler::Internal_Log(UnityEngine.LogType,UnityEngine.LogOption,"
                      "System.String,UnityEngine.Object)", (void*)h_log, &o_log);
            hookIcall(findMethod(H, "Internal_LogException", 2),
                      "UnityEngine.DebugLogHandler::Internal_LogException(System.Exception,"
                      "UnityEngine.Object)", (void*)h_logEx, &o_logEx);
        }
        ok = o_log || o_logEx;
        LOG("unitylog: log handler icalls: Internal_Log %s, Internal_LogException %s", o_log ? "on" : "off",
            o_logEx ? "on" : "off");
    }
    LOG("unitylog: Unity's log %s", ok ? "copied into this log" : "not available");
    return ok;
}
