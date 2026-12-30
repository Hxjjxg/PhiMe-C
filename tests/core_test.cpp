#define CORE_HOST_TEST 1
#include "../src/core_sync.h"
#include <stdio.h>
#include <thread>
#include <atomic>
#include <vector>

namespace {

int g_failures = 0;
int g_cases = 0;

void check(bool ok, const char* name) {
    g_cases++;
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) g_failures++;
}

// Helper to build an exact-sized fake Il2CppClass buffer (for ASan OOB detection).
struct FakeClassBuf {
    char* mem = nullptr;
    size_t sz = 0;
    FakeClassBuf(uint16_t vtableCount, bool validSelf = true) {
        sz = PM_CLASS_VTABLE_OFF + (size_t)vtableCount * sizeof(PmVTableEntry);
        mem = (char*)calloc(1, sz);
        if (validSelf) {
            void* self = mem;
            memcpy(mem + PM_CLASS_SELF_OFF, &self, sizeof(self));
        }
        memcpy(mem + PM_CLASS_VTABLE_COUNT_OFF, &vtableCount, sizeof(vtableCount));
    }
    ~FakeClassBuf() { free(mem); }
    PmVTableEntry* vtable() { return (PmVTableEntry*)(mem + PM_CLASS_VTABLE_OFF); }
};

// ---------------- Finding 13 tests ----------------
void testVtableBounds() {
    int dummyMethod = 1;
    int origTarget = 2;
    int replTarget = 3;

    // 1. Exact-sized allocation: under ASan, reading past vtable[count-1] crashes immediately.
    {
        FakeClassBuf cls(3);
        cls.vtable()[0] = {&origTarget, &dummyMethod};
        cls.vtable()[1] = {&replTarget, &dummyMethod};  // different ptr
        cls.vtable()[2] = {&origTarget, &dummyMethod};  // interface slot
        void* savedOrig = nullptr;
        int patched = 0;
        auto store = [](void* s, void* o) { __atomic_store_n((void**)s, o, __ATOMIC_RELEASE); };
        void* r = pmPublishVirtualHook(cls.mem, &dummyMethod, &origTarget, &replTarget, store, &savedOrig, &patched);
        check(r == &origTarget && savedOrig == &origTarget && patched == 2, "13: exact-sized vtable patches both matching slots");
        check(cls.vtable()[0].methodPtr == &replTarget && cls.vtable()[2].methodPtr == &replTarget,
              "13: exact-sized vtable entries updated");
    }

    // 2. Adjacent class immediately following in memory MUST NOT be touched!
    {
        const size_t cls1Sz = PM_CLASS_VTABLE_OFF + 2 * sizeof(PmVTableEntry);
        const size_t cls2Sz = PM_CLASS_VTABLE_OFF + 2 * sizeof(PmVTableEntry);
        char* buf = (char*)calloc(1, cls1Sz + cls2Sz);
        char* c1 = buf;
        char* c2 = buf + cls1Sz;
        void* s1 = c1;
        void* s2 = c2;
        uint16_t cnt1 = 2, cnt2 = 2;
        memcpy(c1 + PM_CLASS_SELF_OFF, &s1, sizeof(s1));
        memcpy(c1 + PM_CLASS_VTABLE_COUNT_OFF, &cnt1, sizeof(cnt1));
        memcpy(c2 + PM_CLASS_SELF_OFF, &s2, sizeof(s2));
        memcpy(c2 + PM_CLASS_VTABLE_COUNT_OFF, &cnt2, sizeof(cnt2));

        PmVTableEntry* vt1 = (PmVTableEntry*)(c1 + PM_CLASS_VTABLE_OFF);
        PmVTableEntry* vt2 = (PmVTableEntry*)(c2 + PM_CLASS_VTABLE_OFF);
        vt1[0] = {&origTarget, &dummyMethod};
        vt2[0] = {&origTarget, &dummyMethod};  // adjacent class has same method!

        void* savedOrig = nullptr;
        int patched = 0;
        auto store = [](void* s, void* o) { __atomic_store_n((void**)s, o, __ATOMIC_RELEASE); };
        void* r = pmPublishVirtualHook(c1, &dummyMethod, &origTarget, &replTarget, store, &savedOrig, &patched);
        check(r == &origTarget && patched == 1, "13: bounded scan patches only target class");
        check(vt1[0].methodPtr == &replTarget && vt2[0].methodPtr == &origTarget,
              "13: adjacent class vtable entry untouched");
        free(buf);
    }

    // 3. Zero vtable_count must not read past header even if matching pair sits right after.
    {
        const size_t total = PM_CLASS_VTABLE_OFF + sizeof(PmVTableEntry);
        char* buf = (char*)calloc(1, total);
        void* s = buf;
        uint16_t cnt = 0;
        memcpy(buf + PM_CLASS_SELF_OFF, &s, sizeof(s));
        memcpy(buf + PM_CLASS_VTABLE_COUNT_OFF, &cnt, sizeof(cnt));
        PmVTableEntry* past = (PmVTableEntry*)(buf + PM_CLASS_VTABLE_OFF);
        past[0] = {&origTarget, &dummyMethod};
        void* savedOrig = nullptr;
        int patched = 99;
        auto store = [](void* sl, void* o) { __atomic_store_n((void**)sl, o, __ATOMIC_RELEASE); };
        void* r = pmPublishVirtualHook(buf, &dummyMethod, &origTarget, &replTarget, store, &savedOrig, &patched);
        check(r == nullptr && savedOrig == nullptr && patched == 0 && past[0].methodPtr == &origTarget,
              "13: vtable_count=0 refuses out-of-bounds entry and leaves origSlot null");
        free(buf);
    }

    // 4. Layout mismatch (bad self pointer at +0x78) refuses cleanly.
    {
        FakeClassBuf bad(2, false);
        bad.vtable()[0] = {&origTarget, &dummyMethod};
        void* savedOrig = nullptr;
        int patched = 0;
        auto store = [](void* sl, void* o) { __atomic_store_n((void**)sl, o, __ATOMIC_RELEASE); };
        void* r = pmPublishVirtualHook(bad.mem, &dummyMethod, &origTarget, &replTarget, store, &savedOrig, &patched);
        check(r == nullptr && savedOrig == nullptr && patched == -1 && bad.vtable()[0].methodPtr == &origTarget,
              "13: layout mismatch refused without modifying vtable or origSlot");
    }
}

// ---------------- Finding 12 tests ----------------
struct OrderProbe {
    void* origSlot;
    void** publishedField;
    void* expectedBeforePublish;
    bool fieldWasStillOrig;
};
void probeStoreOrig(void* ctx, void* orig) {
    OrderProbe* p = (OrderProbe*)ctx;
    p->fieldWasStillOrig = (__atomic_load_n(p->publishedField, __ATOMIC_ACQUIRE) == p->expectedBeforePublish);
    __atomic_store_n(&p->origSlot, orig, __ATOMIC_RELEASE);
}

void testHookPublishOrder() {
    int origFn = 10, replFn = 20, replFn2 = 30, otherFn = 40;

    // 1. Method hook stores orig BEFORE publishing methodPointer
    {
        FakeClassBuf cls(1);
        void* mp = &origFn;
        void* vmp = &origFn;
        int methodObj = 1;
        cls.vtable()[0] = {&origFn, &methodObj};
        OrderProbe p = {nullptr, &mp, &origFn, false};
        int vtPatched = 0;
        void* r = pmPublishMethodHook(&mp, &vmp, cls.mem, true, &methodObj, &replFn, probeStoreOrig, &p, &vtPatched);
        check(r == &origFn && p.origSlot == &origFn && p.fieldWasStillOrig,
              "12: method hook stores orig before publishing methodPointer");
        check(mp == &replFn && vmp == &replFn && cls.vtable()[0].methodPtr == &replFn && vtPatched == 1,
              "12: method hook publishes methodPointer, virtualMethodPointer, and vtable");

        // Chaining second hook
        OrderProbe p2 = {nullptr, &mp, &replFn, false};
        void* r2 = pmPublishMethodHook(&mp, &vmp, cls.mem, true, &methodObj, &replFn2, probeStoreOrig, &p2, &vtPatched);
        check(r2 == &replFn && p2.origSlot == &replFn && p2.fieldWasStillOrig && mp == &replFn2,
              "12: chained method hook stores first hook before publishing second");

        // Self-hook rejected
        void* dupSlot = nullptr;
        auto store = [](void* s, void* o) { __atomic_store_n((void**)s, o, __ATOMIC_RELEASE); };
        void* r3 = pmPublishMethodHook(&mp, &vmp, cls.mem, true, &methodObj, &replFn2, store, &dupSlot, &vtPatched);
        check(r3 == nullptr && dupSlot == nullptr, "12: duplicate self-hook rejected");
    }

    // 2. Icall hook stores orig BEFORE publishing slot, rejects unexpected occupant
    {
        void* icSlot = nullptr;
        OrderProbe p = {nullptr, &icSlot, nullptr, false};
        void* unexpected = nullptr;
        void* r = pmPublishIcallHook(&icSlot, &origFn, &replFn, probeStoreOrig, &p, &unexpected);
        check(r == &origFn && p.origSlot == &origFn && p.fieldWasStillOrig && icSlot == &replFn && unexpected == nullptr,
              "12: icall hook stores orig before publishing slot");

        void* busySlot = &otherFn;
        void* saved = nullptr;
        auto store = [](void* s, void* o) { __atomic_store_n((void**)s, o, __ATOMIC_RELEASE); };
        void* r2 = pmPublishIcallHook(&busySlot, &origFn, &replFn, store, &saved, &unexpected);
        check(r2 == nullptr && saved == nullptr && busySlot == &otherFn && unexpected == &otherFn,
              "12: icall hook skips slot occupied by another hook");
    }

    // 3. Multi-threaded publish race stress test
    {
        std::atomic<int> bad{0};
        for (int iter = 0; iter < 5000; iter++) {
            void* mp = &origFn;
            void* vmp = &origFn;
            void* origSlot = nullptr;
            int depField = 0;
            std::atomic<bool> go{false};
            std::atomic<bool> done{false};

            std::thread reader([&] {
                while (!go.load(std::memory_order_acquire)) pmCpuRelax();
                while (!done.load(std::memory_order_acquire)) {
                    void* cur = __atomic_load_n(&mp, __ATOMIC_ACQUIRE);
                    if (cur == &replFn) {
                        void* o = __atomic_load_n(&origSlot, __ATOMIC_ACQUIRE);
                        if (o != &origFn || depField != 42) bad.fetch_add(1, std::memory_order_relaxed);
                        break;
                    }
                }
            });
            go.store(true, std::memory_order_release);
            depField = 42;
            auto store = [](void* s, void* o) { __atomic_store_n((void**)s, o, __ATOMIC_RELEASE); };
            pmPublishMethodHook(&mp, &vmp, nullptr, false, nullptr, &replFn, store, &origSlot, nullptr);
            done.store(true, std::memory_order_release);
            reader.join();
        }
        check(bad.load() == 0, "12: concurrent reader never sees replacement before orig and dependent fields");
    }
}

// ---------------- Finding 31 tests ----------------
template <int Id>
void dummyFrameCb(void*) {}
bool dummyCleanCheck() { return false; }

void testFrameRegistry() {
    using Reg = PmFrameRegistry<8>;
    Reg::Cb funcs[10] = {dummyFrameCb<0>, dummyFrameCb<1>, dummyFrameCb<2>, dummyFrameCb<3>, dummyFrameCb<4>,
                         dummyFrameCb<5>, dummyFrameCb<6>, dummyFrameCb<7>, dummyFrameCb<8>, dummyFrameCb<9>};

    // 1. Unit tests
    {
        Reg r;
        bool dropped = false;
        check(r.registerCb(nullptr, false, false, nullptr, nullptr, nullptr, &dropped) == -1 && !dropped,
              "31: null callback ignored");
        int s0 = r.registerCb(funcs[0], true, false, nullptr, nullptr, nullptr, &dropped);
        int s0dup = r.registerCb(funcs[0], false, false, nullptr, nullptr, nullptr, &dropped);
        int s1 = r.registerCb(funcs[1], false, true, dummyCleanCheck, nullptr, nullptr, &dropped);
        auto snap = r.snapshot();
        check(s0 == 0 && s0dup == 0 && s1 == 1 && snap.count == 2, "31: deduplication and count");
        check(snap.cleanupCb == funcs[0] && snap.cleanupIdx == 0, "31: cleanup callback and index published");
        check(snap.alwaysCb == funcs[1] && snap.cleanCheck == dummyCleanCheck, "31: always callback and check published");

        for (int i = 2; i < 8; i++) r.registerCb(funcs[i], false, false, nullptr, nullptr, nullptr, &dropped);
        int ov = r.registerCb(funcs[8], false, false, nullptr, nullptr, nullptr, &dropped);
        check(ov == -1 && dropped && r.snapshot().count == 8, "31: overflow rejected with dropped=true");
    }

    // 2. Multi-threaded writer/reader stress test
    {
        using BigReg = PmFrameRegistry<64>;
        BigReg::Cb cbs[32] = {
            dummyFrameCb<0>,  dummyFrameCb<1>,  dummyFrameCb<2>,  dummyFrameCb<3>,  dummyFrameCb<4>,  dummyFrameCb<5>,
            dummyFrameCb<6>,  dummyFrameCb<7>,  dummyFrameCb<8>,  dummyFrameCb<9>,  dummyFrameCb<10>, dummyFrameCb<11>,
            dummyFrameCb<12>, dummyFrameCb<13>, dummyFrameCb<14>, dummyFrameCb<15>, dummyFrameCb<16>, dummyFrameCb<17>,
            dummyFrameCb<18>, dummyFrameCb<19>, dummyFrameCb<20>, dummyFrameCb<21>, dummyFrameCb<22>, dummyFrameCb<23>,
            dummyFrameCb<24>, dummyFrameCb<25>, dummyFrameCb<26>, dummyFrameCb<27>, dummyFrameCb<28>, dummyFrameCb<29>,
            dummyFrameCb<30>, dummyFrameCb<31>};

        std::atomic<int> violations{0};
        for (int round = 0; round < 300; round++) {
            BigReg reg;
            int metaReady[64] = {};
            std::atomic<bool> stop{false};

            auto onSlot = [](int slot, BigReg::Cb, void* ctx) {
                int* mr = (int*)ctx;
                __atomic_store_n(&mr[slot], 1, __ATOMIC_RELEASE);
            };

            std::thread reader([&] {
                while (!stop.load(std::memory_order_acquire)) {
                    auto s = reg.snapshot();
                    if (s.cleanCheck && !s.alwaysCb) violations.fetch_add(1, std::memory_order_relaxed);
                    if (s.cleanupCb && (s.cleanupIdx < 0 || reg.cbs[s.cleanupIdx] != s.cleanupCb))
                        violations.fetch_add(1, std::memory_order_relaxed);
                    for (int i = 0; i < s.count; i++) {
                        if (!reg.cbs[i] || !__atomic_load_n(&metaReady[i], __ATOMIC_ACQUIRE))
                            violations.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            });

            std::thread w1([&] {
                for (int i = 0; i < 16; i++)
                    reg.registerCb(cbs[i], i == 0, i == 3, i == 3 ? dummyCleanCheck : nullptr, onSlot, metaReady,
                                   nullptr);
            });
            std::thread w2([&] {
                for (int i = 16; i < 32; i++)
                    reg.registerCb(cbs[i], false, false, nullptr, onSlot, metaReady, nullptr);
                // also duplicate registrations from concurrent thread
                for (int i = 0; i < 8; i++)
                    reg.registerCb(cbs[i], false, false, nullptr, onSlot, metaReady, nullptr);
            });
            w1.join();
            w2.join();
            stop.store(true, std::memory_order_release);
            reader.join();
            if (reg.snapshot().count != 32) violations.fetch_add(1, std::memory_order_relaxed);
        }
        check(violations.load() == 0, "31: concurrent frame callback registration never exposes null or partial slots");
    }
}

// ---------------- Finding 11 tests ----------------
PmHttpResp makeResp(int code, const char* text) {
    PmHttpResp r = {};
    r.code = code;
    size_t n = strlen(text);
    r.body = (char*)malloc(n + 1);
    memcpy(r.body, text, n + 1);
    r.len = (int)n;
    return r;
}

void testHttpPool() {
    // 1. Normal completion
    {
        PmHttpPool<4> pool;
        uint64_t g1 = 0;
        int s1 = pool.acquire(&g1);
        check(s1 == 0 && g1 == 1 && pool.isInFlight(s1), "11: acquire slot 0 gen 1");
        PmHttpResp in = makeResp(200, "ok-1");
        uint64_t dropped = 0;
        check(pool.completeFromCallback(s1, in, &dropped) && dropped == 0 && in.body == nullptr,
              "11: callback delivers to in-flight slot");
        PmHttpResp out = {};
        bool abandoned = false;
        check(pool.finishWait(s1, g1, false, &out, &abandoned) && !abandoned && out.code == 200 &&
                  out.body && strcmp(out.body, "ok-1") == 0,
              "11: finishWait transfers heap response");
        pmHttpRespFree(out);
    }

    // 2. Timeout + abandon + next request + late callback isolation
    {
        PmHttpPool<4> pool;
        uint64_t g1 = 0, g2 = 0;
        int s1 = pool.acquire(&g1);
        PmHttpResp out1 = {};
        bool ab1 = false;
        check(!pool.finishWait(s1, g1, true, &out1, &ab1) && ab1, "11: timed-out request abandons slot");

        // Next request MUST NOT get s1 while s1 is abandoned
        int s2 = pool.acquire(&g2);
        check(s2 >= 0 && s2 != s1 && g2 == g1 + 1, "11: next request gets isolated slot and new generation");

        // Late callback for req #1 fires while req #2 is in-flight!
        PmHttpResp late = makeResp(200, "stale-req-1");
        uint64_t dropped = 0;
        check(!pool.completeFromCallback(s1, late, &dropped) && dropped == g1 && late.body == nullptr,
              "11: late callback dropped, body freed, generation reported");
        check(pool.isInFlight(s2), "11: late callback for req #1 does not wake or touch req #2");

        // Now req #2 completes normally
        PmHttpResp ok2 = makeResp(200, "fresh-req-2");
        check(pool.completeFromCallback(s2, ok2, &dropped) && dropped == 0, "11: req #2 callback delivered");
        PmHttpResp out2 = {};
        bool ab2 = false;
        check(pool.finishWait(s2, g2, false, &out2, &ab2) && !ab2 && out2.body &&
                  strcmp(out2.body, "fresh-req-2") == 0,
              "11: req #2 receives its own response cleanly");
        pmHttpRespFree(out2);
    }

    // 3. Completed during cancel grace wait (timedOut=true) frees body and recycles slot
    {
        PmHttpPool<2> pool;
        uint64_t g = 0;
        int s = pool.acquire(&g);
        PmHttpResp in = makeResp(200, "cancelled-grace");
        uint64_t dropped = 0;
        pool.completeFromCallback(s, in, &dropped);
        PmHttpResp out = {};
        bool ab = false;
        check(!pool.finishWait(s, g, true, &out, &ab) && !ab && out.body == nullptr,
              "11: response arriving during cancel grace is freed and slot recycled");
        uint64_t g2 = 0;
        check(pool.acquire(&g2) == s, "11: recycled slot immediately reusable");
        pool.cancelUnused(s, g2);
        check(pool.slots[s].state == PmHttpPool<2>::IDLE, "11: cancelUnused returns slot to IDLE");
    }

    // 4. Exhaustion when all slots are abandoned, recovery once late callbacks drain
    {
        PmHttpPool<2> pool;
        uint64_t g0 = 0, g1 = 0, g2 = 0;
        int s0 = pool.acquire(&g0);
        int s1 = pool.acquire(&g1);
        bool ab = false;
        pool.finishWait(s0, g0, true, nullptr, &ab);
        pool.finishWait(s1, g1, true, nullptr, &ab);
        check(pool.acquire(&g2) == -1 && g2 == 0, "11: pool refuses new request when all slots abandoned");
        PmHttpResp late0 = makeResp(500, "late0");
        uint64_t dropped = 0;
        pool.completeFromCallback(s0, late0, &dropped);
        check(dropped == g0 && pool.acquire(&g2) == s0, "11: drained abandoned slot becomes reusable");
        pool.cancelUnused(s0, g2);
        PmHttpResp late1 = makeResp(500, "late1");
        pool.completeFromCallback(s1, late1, &dropped);
    }

    // 5. Multi-threaded timeout + late callback stress test (ASan verifies zero UAF/leak)
    {
        PmHttpPool<8> pool;
        std::atomic<int> bad{0};
        std::vector<std::thread> workers;
        for (int iter = 0; iter < 400; iter++) {
            uint64_t gen = 0;
            int slot = pool.acquire(&gen);
            if (slot < 0) {
                std::this_thread::yield();
                iter--;
                continue;
            }
            bool slow = (iter % 3 == 0);
            workers.emplace_back([&pool, slot, gen, slow] {
                if (slow) {
                    for (volatile int k = 0; k < 4000; k++) {}
                }
                char txt[64];
                snprintf(txt, sizeof txt, "gen-%llu", (unsigned long long)gen);
                PmHttpResp r = makeResp(200, txt);
                uint64_t d = 0;
                pool.completeFromCallback(slot, r, &d);
            });
            bool timedOut = false;
            int spins = 0;
            while (pool.isInFlight(slot)) {
                if (slow && ++spins > 50) {
                    timedOut = true;
                    break;
                }
                pmCpuRelax();
            }
            PmHttpResp out = {};
            bool ab = false;
            if (pool.finishWait(slot, gen, timedOut, &out, &ab)) {
                char expect[64];
                snprintf(expect, sizeof expect, "gen-%llu", (unsigned long long)gen);
                if (!out.body || strcmp(out.body, expect) != 0) bad.fetch_add(1, std::memory_order_relaxed);
                pmHttpRespFree(out);
            }
        }
        for (auto& t : workers) t.join();
        int idleCount = 0;
        for (int i = 0; i < 8; i++)
            if (pool.slots[i].state == PmHttpPool<8>::IDLE) idleCount++;
        check(bad.load() == 0 && idleCount == 8, "11: multi-threaded late-callback stress test has zero cross-talk and leaks");
    }
}

}  // namespace

int main() {
    testVtableBounds();
    testHookPublishOrder();
    testFrameRegistry();
    testHttpPool();
    printf("\n%d cases, %d failures\n", g_cases, g_failures);
    return g_failures;
}
