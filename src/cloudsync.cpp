// Cloud save version comparison overlay, cross-version overwrite bypass, and custom upload version.
// Pure data-only IL2CPP hooks (MethodInfo + vtable + delegate method_ptr), no code-page patching:
// works on non-jailbroken iOS, jailbroken iOS, and Android.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

typedef void (*VoidFn)(Obj*, const MethodInfo*);
typedef Obj* (*ObjFn)(Obj*, const MethodInfo*);

static struct {
    Il2CppClass *CloudSaveManager, *CloudSaveSummary, *TapGameSave, *SelectSavePopup;
    Il2CppClass *SyncRunner, *SilenceRunner;
    const MethodInfo *fromLocalSave, *deserialize, *serialize;
    const MethodInfo *getSummary, *setSummary;
    const MethodInfo *objInstantiate, *setName, *getRT, *getParent, *setParent2, *setParent1;
    const MethodInfo *getGO, *setActive, *setEnabled, *getAncPos, *setAncPos, *getFontSize, *setFontSize;
    const MethodInfo *setRichText, *setText;

    int offSumSv, offSumGv;
    int offPopupSubtitle;
    int offDelMethodPtr;

    // AsyncUniTask<CloudSaveManager.<SyncSave>d__14, bool>
    int offSyncSM;
    int offSyncState, offSyncGameSave, offSyncGameFile, offSyncLocalSum, offSyncCloudSum, offSyncPopup, offSyncU1;

    // AsyncUniTask<CloudSaveManager.<SilenceSyncSave>d__15, SilenceSyncResult>
    int offSilSM;
    int offSilState, offSilGameSave, offSilGameFile;
} C;

static VoidFn orig_popupAwake = nullptr;
static VoidFn orig_syncRun = nullptr;
static ObjFn orig_syncGetMoveNext = nullptr;
static VoidFn orig_silRun = nullptr;
static ObjFn orig_silGetMoveNext = nullptr;

static Handle g_overlay;
static int g_localGv = -1, g_localSv = -1;
static int g_cloudGv = -1, g_cloudSv = -1;

// ======================= helpers =======================
typedef Il2CppClass* (*ClassFromSystemTypeFn)(Il2CppObject*);
static Il2CppClass* classFromTypeObj(Il2CppObject* typeObj) {
    if (!typeObj) return nullptr;
    static ClassFromSystemTypeFn fn = (ClassFromSystemTypeFn)optionalApi("il2cpp_class_from_system_type");
    if (fn) return fn(typeObj);
    Il2CppClass* rt = il2cpp_object_get_class(typeObj);
    int off = rt ? fieldOffset(rt, "_impl") : -1;
    if (off >= 0) {
        const Il2CppType* t = fld<const Il2CppType*>(typeObj, off);
        if (t) return il2cpp_class_from_type(t);
    }
    return nullptr;
}

static Il2CppClass* makeGenericClass2(Il2CppClass* openClass, Il2CppClass* arg0, Il2CppClass* arg1) {
    if (!openClass || !arg0 || !arg1) {
        LOG("cloudsync: makeGeneric missing open=%p arg0=%p arg1=%p", (void*)openClass, (void*)arg0, (void*)arg1);
        return nullptr;
    }
    Il2CppClass* sysType = findClass("System", "Type");
    Il2CppObject* openObj = il2cpp_type_get_object(il2cpp_class_get_type(openClass));
    const MethodInfo* makeGen = openObj ? findMethod(il2cpp_object_get_class(openObj), "MakeGenericType", 1) : nullptr;
    if (!sysType || !makeGen) {
        LOG("cloudsync: MakeGenericType not found");
        return nullptr;
    }
    Il2CppObject* t0 = il2cpp_type_get_object(il2cpp_class_get_type(arg0));
    Il2CppObject* t1 = il2cpp_type_get_object(il2cpp_class_get_type(arg1));
    Il2CppArray* arr = il2cpp_array_new(sysType, 2);
    if (!openObj || !t0 || !t1 || !arr) return nullptr;
    arrayData(arr)[0] = t0;
    arrayData(arr)[1] = t1;
    void* args[1] = {arr};
    bool ok = false;
    Obj* closedObj = invokeObj(makeGen, openObj, args, &ok);
    Il2CppClass* res = ok ? classFromTypeObj(closedObj) : nullptr;
    if (!res) LOG("cloudsync: makeGeneric failed ok=%d closedObj=%p", ok, (void*)closedObj);
    return res;
}

static bool hasSubstr(const char* hay, const char* needle) {
    if (!hay || !needle || !*needle) return false;
    size_t hlen = strlen(hay), nlen = strlen(needle);
    if (nlen > hlen) return false;
    for (size_t i = 0; i <= hlen - nlen; i++) {
        if (memcmp(hay + i, needle, nlen) == 0) return true;
    }
    return false;
}

static Il2CppClass* findNestedContains(Il2CppClass* outer, const char* a, const char* b) {
    if (!outer) return nullptr;
    void* it = nullptr;
    while (Il2CppClass* k = il2cpp_class_get_nested_types(outer, &it)) {
        const char* nm = il2cpp_class_get_name(k);
        if (nm && hasSubstr(nm, a) && hasSubstr(nm, b)) return k;
    }
    return nullptr;
}

static int fieldOffsetContains(Il2CppClass* k, const char* needle) {
    for (Il2CppClass* c = k; c; c = il2cpp_class_get_parent(c)) {
        void* it = nullptr;
        while (FieldInfo* f = il2cpp_class_get_fields(c, &it)) {
            if (il2cpp_field_get_flags(f) & 0x10) continue;  // FIELD_ATTRIBUTE_STATIC
            const char* nm = il2cpp_field_get_name(f);
            if (nm && hasSubstr(nm, needle)) return (int)il2cpp_field_get_offset(f);
        }
    }
    return -1;
}

// For a ValueType struct embedded inline inside a reference object, il2cpp_field_get_offset returns
// offsets that include the boxed Il2CppObject header (sizeof(Il2CppObject) == 16 on arm64).
static int structFieldRelOffset(Il2CppClass* structClass, const char* needle) {
    int off = fieldOffsetContains(structClass, needle);
    if (off < 0) return -1;
    int hdr = (int)sizeof(Il2CppObject);
    return off >= hdr ? (off - hdr) : off;
}

static bool readSummary(Obj* sum, int* gv, int* sv) {
    if (!sum || C.offSumGv < 0 || C.offSumSv < 0) return false;
    *sv = (int)fld<uint8_t>(sum, C.offSumSv);
    *gv = fld<int>(sum, C.offSumGv);
    return true;
}

static void writeSummary(Obj* sum, int gv, int sv) {
    if (!sum || C.offSumGv < 0 || C.offSumSv < 0) return;
    if (sv >= 0 && sv <= 255) fld<uint8_t>(sum, C.offSumSv) = (uint8_t)sv;
    if (gv >= 0) fld<int>(sum, C.offSumGv) = gv;
}

static void fmtNum(char* out, int cap, int v) {
    if (v < 0) snprintf(out, cap, "?");
    else snprintf(out, cap, "%d", v);
}

static void refreshOverlay() {
    Obj* txt = (Obj*)g_overlay.get();
    if (!alive(txt) || !C.setText) return;
    char lg[16], ls[16], cg[16], cs[16];
    fmtNum(lg, sizeof lg, g_localGv);
    fmtNum(ls, sizeof ls, g_localSv);
    fmtNum(cg, sizeof cg, g_cloudGv);
    fmtNum(cs, sizeof cs, g_cloudSv);
    char buf[320];
    if (g_cfg.cloudCustomVer) {
        char us[16];
        if (g_cfg.cloudUploadSv > 0) snprintf(us, sizeof us, "%d", g_cfg.cloudUploadSv);
        else snprintf(us, sizeof us, "%s", ls);
        snprintf(buf, sizeof buf,
                 "<color=#9dffb1>local gv=%s sv=%s</color>  |  <color=#B3ECFE>cloud gv=%s sv=%s</color>  |  "
                 "<color=#ffd27d>upload gv=%d sv=%s</color>",
                 lg, ls, cg, cs, g_cfg.cloudUploadGv, us);
    } else {
        snprintf(buf, sizeof buf,
                 "<color=#9dffb1>local gv=%s sv=%s</color>  |  <color=#B3ECFE>cloud gv=%s sv=%s</color>",
                 lg, ls, cg, cs);
    }
    Il2CppString* s = il2cpp_string_new(buf);
    if (!s) return;
    void* args[1] = {s};
    bool ok = false;
    invokeObj(C.setText, txt, args, &ok);
}

// Peek TapGameSave* from UniTask.Awaiter<TapGameSave> embedded at `u1Ptr` inside <SyncSave>d__14.
// UniTask<TapGameSave> layout: [0x0] IUniTaskSource<TapGameSave>* source, [0x8] TapGameSave* result, [0x10] short token
static Obj* peekTapGameSaveFromU1(char* u1Ptr) {
    if (!u1Ptr || !C.TapGameSave) return nullptr;
    Obj* source = *(Obj**)(u1Ptr + 0);
    Obj* direct = *(Obj**)(u1Ptr + sizeof(void*));
    if (!source && direct && il2cpp_object_get_class(direct) == C.TapGameSave) return direct;
    if (!source) return nullptr;
    Il2CppClass* sc = il2cpp_object_get_class(source);
    if (!sc) return nullptr;
    // UniTask sources (AsyncUniTask / AutoResetUniTaskCompletionSource) store result inside `core.result`
    int offCore = fieldOffset(sc, "core");
    if (offCore >= 0) {
        FieldInfo* coreField = il2cpp_class_get_field_from_name(sc, "core");
        Il2CppClass* coreCls = coreField ? il2cpp_class_from_type(il2cpp_field_get_type(coreField)) : nullptr;
        int offRes = coreCls ? structFieldRelOffset(coreCls, "result") : -1;
        if (offRes >= 0) {
            Obj* res = *(Obj**)((char*)source + offCore + offRes);
            if (res && il2cpp_object_get_class(res) == C.TapGameSave) return res;
        }
    }
    // Task-backed UniTask wrapper stores Task<TapGameSave> in `task` -> `m_result`
    int offTask = fieldOffset(sc, "task");
    if (offTask >= 0) {
        Obj* taskObj = fld<Obj*>(source, offTask);
        if (taskObj) {
            Il2CppClass* tc = il2cpp_object_get_class(taskObj);
            int offRes = tc ? fieldOffset(tc, "m_result") : -1;
            if (offRes >= 0) {
                Obj* res = fld<Obj*>(taskObj, offRes);
                if (res && il2cpp_object_get_class(res) == C.TapGameSave) return res;
            }
        }
    }
    return nullptr;
}

// ======================= SelectSavePopup.Awake hook =======================
static void hk_popupAwake(Obj* self, const MethodInfo* m) {
    orig_popupAwake(self, m);
    if (!g_cfg.cloudVersionBypass && !g_cfg.cloudCustomVer) return;
    if (C.offPopupSubtitle < 0 || !C.objInstantiate) return;
    Obj* subtitle = fld<Obj*>(self, C.offPopupSubtitle);
    if (!alive(subtitle)) return;

    void* instArgs[1] = {subtitle};
    bool ok = false;
    Obj* ov = invokeObj(C.objInstantiate, nullptr, instArgs, &ok);
    if (!ok || !alive(ov)) return;

    if (C.setName) {
        Il2CppString* nm = il2cpp_string_new("CloudSyncVersionOverlayText");
        void* a[1] = {nm};
        invokeObj(C.setName, ov, a, &ok);
    }
    Obj* refRT = C.getRT ? invokeObj(C.getRT, subtitle, nullptr, &ok) : nullptr;
    Obj* ovRT = C.getRT ? invokeObj(C.getRT, ov, nullptr, &ok) : nullptr;
    if (alive(refRT) && alive(ovRT)) {
        Obj* parent = C.getParent ? invokeObj(C.getParent, refRT, nullptr, &ok) : nullptr;
        if (alive(parent)) {
            if (C.setParent2) {
                bool wps = false;
                void* a[2] = {parent, &wps};
                invokeObj(C.setParent2, ovRT, a, &ok);
            } else if (C.setParent1) {
                void* a[1] = {parent};
                invokeObj(C.setParent1, ovRT, a, &ok);
            }
        }
        if (C.getAncPos && C.setAncPos) {
            Vec2 pos = callm<Vec2>(C.getAncPos, refRT);
            pos.y -= 80.0f;
            void* a[1] = {&pos};
            invokeObj(C.setAncPos, ovRT, a, &ok);
        }
    }
    if (C.getGO && C.setActive) {
        Obj* go = invokeObj(C.getGO, ov, nullptr, &ok);
        if (alive(go)) {
            bool on = true;
            void* a[1] = {&on};
            invokeObj(C.setActive, go, a, &ok);
        }
    }
    if (C.setEnabled) {
        bool on = true;
        void* a[1] = {&on};
        invokeObj(C.setEnabled, ov, a, &ok);
    }
    if (C.setRichText) {
        bool on = true;
        void* a[1] = {&on};
        invokeObj(C.setRichText, ov, a, &ok);
    }
    if (C.getFontSize && C.setFontSize) {
        int base = callm<int>(C.getFontSize, subtitle);
        int sz = base < 25 ? 25 : base;
        void* a[1] = {&sz};
        invokeObj(C.setFontSize, ov, a, &ok);
    }
    g_overlay.set(ov);
    refreshOverlay();
    LOG("cloudsync: version overlay attached to SelectSavePopup");
}

// ======================= SyncSave runner hook =======================
static void hk_syncRun(Obj* runner, const MethodInfo* m) {
    if (!runner || C.offSyncSM < 0) {
        orig_syncRun(runner, m);
        return;
    }
    char* sm = (char*)runner + C.offSyncSM;
    int state = C.offSyncState >= 0 ? *(int*)(sm + C.offSyncState) : -99;
    Obj* gameSave = C.offSyncGameSave >= 0 ? *(Obj**)(sm + C.offSyncGameSave) : nullptr;
    Obj* gameFile = C.offSyncGameFile >= 0 ? *(Obj**)(sm + C.offSyncGameFile) : nullptr;
    Obj* localSum = C.offSyncLocalSum >= 0 ? *(Obj**)(sm + C.offSyncLocalSum) : nullptr;
    Obj* cloudSum = C.offSyncCloudSum >= 0 ? *(Obj**)(sm + C.offSyncCloudSum) : nullptr;
    Obj* popup = C.offSyncPopup >= 0 ? *(Obj**)(sm + C.offSyncPopup) : nullptr;

    Obj* peekedSave = (!gameSave && C.offSyncU1 >= 0) ? peekTapGameSaveFromU1(sm + C.offSyncU1) : nullptr;
    Obj* activeSave = gameSave ? gameSave : peekedSave;

    if (g_cfg.cloudVersionBypass || g_cfg.cloudCustomVer) {
        LOG("cloudsync: SyncSave.Run state=%d save=%p(peek=%p) file=%p local=%p cloud=%p popup=%p",
            state, (void*)gameSave, (void*)peekedSave, (void*)gameFile, (void*)localSum, (void*)cloudSum, (void*)popup);
    }

    // ---- 1. Capture real versions & apply cross-version compare bypass ----
    bool patchedSummaryStr = false;
    Handle origSummaryStr;
    Obj* patchedSaveObj = nullptr;
    int realCloudGv = -1, realCloudSv = -1;

    bool raisedLocal = false;
    int savedLocalGv = -1, savedLocalSv = -1;
    Obj* raisedLocalObj = nullptr;

    if ((g_cfg.cloudVersionBypass || g_cfg.cloudCustomVer) && activeSave && !gameFile && !popup) {
        bool ok = false;
        Obj* sumStrObj = C.getSummary ? invokeObj(C.getSummary, activeSave, nullptr, &ok) : nullptr;
        Obj* decodedCloud = nullptr;
        if (ok && sumStrObj && C.deserialize) {
            void* a[1] = {sumStrObj};
            decodedCloud = invokeObj(C.deserialize, nullptr, a, &ok);
        }
        Obj* curLocal = localSum;
        if (!curLocal && C.fromLocalSave) {
            curLocal = invokeObj(C.fromLocalSave, nullptr, nullptr, &ok);
        }
        int lg = -1, ls = -1, cg = -1, cs = -1;
        if (curLocal) readSummary(curLocal, &lg, &ls);
        if (decodedCloud) readSummary(decodedCloud, &cg, &cs);
        else if (cloudSum) readSummary(cloudSum, &cg, &cs);

        if (lg >= 0) { g_localGv = lg; g_localSv = ls; }
        if (cg >= 0) { g_cloudGv = cg; g_cloudSv = cs; }

        if (g_cfg.cloudVersionBypass && lg >= 0 && cg >= 0 && (cs > ls || cg > lg)) {
            realCloudGv = cg;
            realCloudSv = cs;
            if (decodedCloud && sumStrObj && C.serialize && C.setSummary) {
                origSummaryStr.set(sumStrObj);
                patchedSaveObj = activeSave;
                int clampedSv = cs > ls ? ls : cs;
                int clampedGv = cg > lg ? lg : cg;
                writeSummary(decodedCloud, clampedGv, clampedSv);
                Obj* newStr = invokeObj(C.serialize, decodedCloud, nullptr, &ok);
                if (ok && newStr) {
                    void* a[1] = {newStr};
                    invokeObj(C.setSummary, activeSave, a, &ok);
                    patchedSummaryStr = ok;
                    LOG("cloudsync: bypass patched cloud summary local(gv=%d,sv=%d) cloud(gv=%d,sv=%d) -> clamped(gv=%d,sv=%d)",
                        lg, ls, cg, cs, clampedGv, clampedSv);
                }
            } else if (localSum) {
                raisedLocal = true;
                raisedLocalObj = localSum;
                savedLocalGv = lg;
                savedLocalSv = ls;
                writeSummary(localSum, cg > lg ? cg : lg, cs > ls ? cs : ls);
                LOG("cloudsync: bypass raised local summary local(gv=%d,sv=%d) cloud(gv=%d,sv=%d)", lg, ls, cg, cs);
            }
        }
    }

    // ---- 2. Apply custom upload version when entering upload stage ----
    bool appliedCustom = false;
    int preCustomGv = -1, preCustomSv = -1;
    Obj* customLocalObj = nullptr;
    if (g_cfg.cloudCustomVer && gameFile && localSum) {
        if (readSummary(localSum, &preCustomGv, &preCustomSv)) {
            int newGv = g_cfg.cloudUploadGv > 0 ? g_cfg.cloudUploadGv : preCustomGv;
            int newSv = (g_cfg.cloudUploadSv > 0 && g_cfg.cloudUploadSv <= 255) ? g_cfg.cloudUploadSv : preCustomSv;
            writeSummary(localSum, newGv, newSv);
            appliedCustom = true;
            customLocalObj = localSum;
            LOG("cloudsync: custom upload version applied gv=%d->%d sv=%d->%d", preCustomGv, newGv, preCustomSv, newSv);
        }
    }

    orig_syncRun(runner, m);

    // ---- 3. Restore temporary patches & keep real cloudSummary for LoadCloudSave ----
    if (patchedSummaryStr && patchedSaveObj && origSummaryStr.get() && C.setSummary) {
        bool ok = false;
        void* a[1] = {origSummaryStr.get()};
        invokeObj(C.setSummary, patchedSaveObj, a, &ok);
        // Also restore stateMachine.<cloudSummary>5__10 so LoadCloudSave gets the real SaveVersion
        Obj* postCloud = C.offSyncCloudSum >= 0 ? *(Obj**)(sm + C.offSyncCloudSum) : nullptr;
        if (postCloud && realCloudGv >= 0) {
            writeSummary(postCloud, realCloudGv, realCloudSv);
            LOG("cloudsync: restored real cloudSummary gv=%d sv=%d", realCloudGv, realCloudSv);
        }
    }
    origSummaryStr.clear();

    if (raisedLocal && raisedLocalObj) {
        writeSummary(raisedLocalObj, savedLocalGv, savedLocalSv);
    }
    if (appliedCustom && customLocalObj) {
        writeSummary(customLocalObj, preCustomGv, preCustomSv);
    }

    // Refresh versions if stateMachine populated them during orig_syncRun
    Obj* postLocal = C.offSyncLocalSum >= 0 ? *(Obj**)(sm + C.offSyncLocalSum) : nullptr;
    Obj* postCloud = C.offSyncCloudSum >= 0 ? *(Obj**)(sm + C.offSyncCloudSum) : nullptr;
    if (postLocal && g_localGv < 0) readSummary(postLocal, &g_localGv, &g_localSv);
    if (postCloud && g_cloudGv < 0) readSummary(postCloud, &g_cloudGv, &g_cloudSv);
    refreshOverlay();
}

static Obj* hk_syncGetMoveNext(Obj* runner, const MethodInfo* m) {
    Obj* del = orig_syncGetMoveNext(runner, m);
    if (del && C.offDelMethodPtr >= 0 && orig_syncRun) {
        void** mp = (void**)((char*)del + C.offDelMethodPtr);
        if (*mp != (void*)hk_syncRun) {
            *mp = (void*)hk_syncRun;
            PM_ONCE("cloudsync: redirected SyncSave runner Action delegate");
        }
    }
    return del;
}

// ======================= SilenceSyncSave runner hook (auto-sync custom version) =======================
static void hk_silRun(Obj* runner, const MethodInfo* m) {
    orig_silRun(runner, m);
    if (!g_cfg.cloudCustomVer || !runner || C.offSilSM < 0) return;
    char* sm = (char*)runner + C.offSilSM;
    Obj* gameSave = C.offSilGameSave >= 0 ? *(Obj**)(sm + C.offSilGameSave) : nullptr;
    Obj* gameFile = C.offSilGameFile >= 0 ? *(Obj**)(sm + C.offSilGameFile) : nullptr;
    if (!gameSave || !gameFile || !C.getSummary || !C.setSummary || !C.deserialize || !C.serialize) return;
    bool ok = false;
    Obj* sumStr = invokeObj(C.getSummary, gameSave, nullptr, &ok);
    if (!ok || !sumStr) return;
    void* da[1] = {sumStr};
    Obj* sum = invokeObj(C.deserialize, nullptr, da, &ok);
    if (!ok || !sum) return;
    int gv = -1, sv = -1;
    if (!readSummary(sum, &gv, &sv)) return;
    int newGv = g_cfg.cloudUploadGv > 0 ? g_cfg.cloudUploadGv : gv;
    int newSv = (g_cfg.cloudUploadSv > 0 && g_cfg.cloudUploadSv <= 255) ? g_cfg.cloudUploadSv : sv;
    if (newGv == gv && newSv == sv) return;
    writeSummary(sum, newGv, newSv);
    Obj* newStr = invokeObj(C.serialize, sum, nullptr, &ok);
    if (ok && newStr) {
        void* sa[1] = {newStr};
        invokeObj(C.setSummary, gameSave, sa, &ok);
        LOG("cloudsync: SilenceSyncSave patched summary gv=%d->%d sv=%d->%d", gv, newGv, sv, newSv);
    }
}

static Obj* hk_silGetMoveNext(Obj* runner, const MethodInfo* m) {
    Obj* del = orig_silGetMoveNext(runner, m);
    if (del && C.offDelMethodPtr >= 0 && orig_silRun) {
        void** mp = (void**)((char*)del + C.offDelMethodPtr);
        if (*mp != (void*)hk_silRun) {
            *mp = (void*)hk_silRun;
            PM_ONCE("cloudsync: redirected SilenceSyncSave runner Action delegate");
        }
    }
    return del;
}

// ======================= install =======================
bool cloudsyncInstall() {
    C.CloudSaveManager = findClass("", "CloudSaveManager");
    C.CloudSaveSummary = findClass("", "CloudSaveSummary");
    C.TapGameSave = findClass("TapTap.Bootstrap", "TapGameSave");
    if (!C.TapGameSave) C.TapGameSave = findClass("", "TapGameSave");
    C.SelectSavePopup = findClass("", "SelectSavePopup");

    if (C.CloudSaveSummary) {
        C.offSumSv = fieldOffset(C.CloudSaveSummary, "<SaveVersion>k__BackingField");
        C.offSumGv = fieldOffset(C.CloudSaveSummary, "<GameVersion>k__BackingField");
        C.fromLocalSave = findMethod(C.CloudSaveSummary, "FromLocalSave", 0);
        C.deserialize = findMethod(C.CloudSaveSummary, "Deserialize", 1);
        C.serialize = findMethod(C.CloudSaveSummary, "Serialize", 0);
    }
    if (C.TapGameSave) {
        C.getSummary = findMethod(C.TapGameSave, "get_Summary", 0);
        C.setSummary = findMethod(C.TapGameSave, "set_Summary", 1);
    }
    Il2CppClass* Del = findClass("System", "Delegate");
    C.offDelMethodPtr = Del ? fieldOffset(Del, "method_ptr") : -1;

    // UI helpers for SelectSavePopup overlay
    Il2CppClass* UObj = findClass("UnityEngine", "Object");
    Il2CppClass* Comp = findClass("UnityEngine", "Component");
    Il2CppClass* GO = findClass("UnityEngine", "GameObject");
    Il2CppClass* Beh = findClass("UnityEngine", "Behaviour");
    Il2CppClass* Graphic = findClass("UnityEngine.UI", "Graphic");
    Il2CppClass* TextCls = findClass("UnityEngine.UI", "Text");
    Il2CppClass* Transform = findClass("UnityEngine", "Transform");
    Il2CppClass* RT = findClass("UnityEngine", "RectTransform");

    C.objInstantiate = UObj ? findMethod(UObj, "Instantiate", 1) : nullptr;
    C.setName = UObj ? findMethod(UObj, "set_name", 1) : nullptr;
    C.getRT = Graphic ? findMethod(Graphic, "get_rectTransform", 0) : nullptr;
    C.getParent = Transform ? findMethod(Transform, "get_parent", 0) : nullptr;
    C.setParent2 = Transform ? findMethod(Transform, "SetParent", 2) : nullptr;
    C.setParent1 = Transform ? findMethod(Transform, "set_parent", 1) : nullptr;
    C.getGO = Comp ? findMethod(Comp, "get_gameObject", 0) : nullptr;
    C.setActive = GO ? findMethod(GO, "SetActive", 1) : nullptr;
    C.setEnabled = Beh ? findMethod(Beh, "set_enabled", 1) : nullptr;
    C.getAncPos = RT ? findMethod(RT, "get_anchoredPosition", 0) : nullptr;
    C.setAncPos = RT ? findMethod(RT, "set_anchoredPosition", 1) : nullptr;
    C.getFontSize = TextCls ? findMethod(TextCls, "get_fontSize", 0) : nullptr;
    C.setFontSize = TextCls ? findMethod(TextCls, "set_fontSize", 1) : nullptr;
    C.setRichText = TextCls ? findMethod(TextCls, "set_supportRichText", 1) : nullptr;
    C.setText = TextCls ? findMethod(TextCls, "set_text", 1) : nullptr;

    bool popupOk = false;
    if (C.SelectSavePopup) {
        C.offPopupSubtitle = fieldOffset(C.SelectSavePopup, "subtitle");
        const MethodInfo* awake = findMethod(C.SelectSavePopup, "Awake", 0);
        if (awake) {
            hookMethod(awake, (void*)hk_popupAwake, &orig_popupAwake);
            popupOk = orig_popupAwake != nullptr;
        }
    }

    // Hook AsyncUniTask<CloudSaveManager.<SyncSave>d__14, bool>
    bool syncOk = false;
    Il2CppClass* openAsync2 = findClass("Cysharp.Threading.Tasks.CompilerServices", "AsyncUniTask`2");
    Il2CppClass* syncSM = findNestedContains(C.CloudSaveManager, "<SyncSave>", "d__");
    Il2CppClass* boolCls = findClass("System", "Boolean");
    C.SyncRunner = makeGenericClass2(openAsync2, syncSM, boolCls);
    if (C.SyncRunner && syncSM) {
        C.offSyncSM = fieldOffset(C.SyncRunner, "stateMachine");
        C.offSyncState = structFieldRelOffset(syncSM, "1__state");
        C.offSyncGameSave = structFieldRelOffset(syncSM, "gameSave");
        C.offSyncGameFile = structFieldRelOffset(syncSM, "gameFile");
        C.offSyncLocalSum = structFieldRelOffset(syncSM, "localSummary");
        C.offSyncCloudSum = structFieldRelOffset(syncSM, "cloudSummary");
        C.offSyncPopup = structFieldRelOffset(syncSM, "selectSavePopup");
        C.offSyncU1 = structFieldRelOffset(syncSM, "u__1");

        const MethodInfo* runM = findMethod(C.SyncRunner, "Run", 0);
        const MethodInfo* getMN = findMethod(C.SyncRunner, "get_MoveNext", 0);
        if (runM) hookMethod(runM, (void*)hk_syncRun, &orig_syncRun);
        if (getMN) hookVirtual(C.SyncRunner, getMN, (void*)hk_syncGetMoveNext, &orig_syncGetMoveNext);
        syncOk = orig_syncRun != nullptr;
    }

    // Hook AsyncUniTask<CloudSaveManager.<SilenceSyncSave>d__15, SilenceSyncResult>
    bool silOk = false;
    Il2CppClass* silSM = findNestedContains(C.CloudSaveManager, "SilenceSyncSave", "d__");
    Il2CppClass* silRet = findClass("", "SilenceSyncResult");
    C.SilenceRunner = makeGenericClass2(openAsync2, silSM, silRet);
    if (C.SilenceRunner && silSM) {
        C.offSilSM = fieldOffset(C.SilenceRunner, "stateMachine");
        C.offSilState = structFieldRelOffset(silSM, "1__state");
        C.offSilGameSave = structFieldRelOffset(silSM, "gameSave");
        C.offSilGameFile = structFieldRelOffset(silSM, "gameFile");

        const MethodInfo* runM = findMethod(C.SilenceRunner, "Run", 0);
        const MethodInfo* getMN = findMethod(C.SilenceRunner, "get_MoveNext", 0);
        if (runM) hookMethod(runM, (void*)hk_silRun, &orig_silRun);
        if (getMN) hookVirtual(C.SilenceRunner, getMN, (void*)hk_silGetMoveNext, &orig_silGetMoveNext);
        silOk = orig_silRun != nullptr;
    }

    LOG("cloudsync: popup=%d sync=%d(sm=%d,u1=%d,loc=%d,cld=%d) silence=%d sumOff=(sv=%d,gv=%d) tapSave=%d",
        popupOk, syncOk, C.offSyncSM, C.offSyncU1, C.offSyncLocalSum, C.offSyncCloudSum,
        silOk, C.offSumSv, C.offSumGv, C.TapGameSave != nullptr);
    return popupOk && syncOk;
}
