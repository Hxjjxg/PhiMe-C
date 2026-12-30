// Host-testable core synchronization and runtime layout helpers (findings 11, 12, 13, 31).
#pragma once

#ifdef CORE_HOST_TEST
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#else
#include "platform.h"
#endif

static inline void pmCpuRelax() {
#if defined(__aarch64__)
    __asm__ volatile("yield" ::: "memory");
#elif defined(__x86_64__) || defined(_M_X64)
    __asm__ volatile("pause" ::: "memory");
#endif
}

struct PmSpinLock {
    int v = 0;
    // Test-and-test-and-set with compare-exchange. A plain exchange loop never acquired the lock under the Android
    // emulator's arm64 translation (init thread spun forever on an unlocked registry, 2026-11-25); CAS works there.
    void lock() {
        for (;;) {
            int expected = 0;
            if (__atomic_compare_exchange_n(&v, &expected, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
            while (__atomic_load_n(&v, __ATOMIC_RELAXED)) pmCpuRelax();
        }
    }
    void unlock() { __atomic_store_n(&v, 0, __ATOMIC_RELEASE); }
};

// ---------------- Finding 13: Il2CppClass bounded vtable access ----------------
// Verified against Unity 2022.3.62f2 il2cpp-class-internals.h and Phigros 4.0.1.2 libil2cpp.so (arm64):
//   +0x78  Il2CppClass* klass (points to self)
//   +0x12A uint16_t vtable_count
//   +0x138 VirtualInvokeData vtable[vtable_count] (16 bytes each: { methodPtr, method })
static constexpr size_t PM_CLASS_SELF_OFF = 0x78;
static constexpr size_t PM_CLASS_VTABLE_COUNT_OFF = 0x12A;
static constexpr size_t PM_CLASS_VTABLE_OFF = 0x138;

struct PmVTableEntry {
    void* methodPtr;
    const void* method;
};
static_assert(sizeof(PmVTableEntry) == 16, "VirtualInvokeData must be 16 bytes on 64-bit targets");

static inline bool pmVtableLayoutOk(const void* klass) {
    if (!klass) return false;
    const char* base = (const char*)klass;
    void* self = nullptr;
    memcpy(&self, base + PM_CLASS_SELF_OFF, sizeof(self));
    return self == klass;
}

static inline uint16_t pmVtableCount(const void* klass) {
    const char* base = (const char*)klass;
    uint16_t n = 0;
    memcpy(&n, base + PM_CLASS_VTABLE_COUNT_OFF, sizeof(n));
    return n;
}

static inline int pmVtableCountMatches(const void* klass, const void* method, void* orig) {
    if (!method || !orig || !pmVtableLayoutOk(klass)) return -1;
    uint16_t n = pmVtableCount(klass);
    const PmVTableEntry* vt = (const PmVTableEntry*)((const char*)klass + PM_CLASS_VTABLE_OFF);
    int matches = 0;
    for (uint16_t i = 0; i < n; i++) {
        void* ptr = __atomic_load_n(&vt[i].methodPtr, __ATOMIC_ACQUIRE);
        if (vt[i].method == method && ptr == orig) matches++;
    }
    return matches;
}

static inline int pmVtablePatch(void* klass, const void* method, void* orig, void* repl) {
    if (!method || !orig || !repl || !pmVtableLayoutOk(klass)) return -1;
    uint16_t n = pmVtableCount(klass);
    PmVTableEntry* vt = (PmVTableEntry*)((char*)klass + PM_CLASS_VTABLE_OFF);
    int patched = 0;
    for (uint16_t i = 0; i < n; i++) {
        void* ptr = __atomic_load_n(&vt[i].methodPtr, __ATOMIC_ACQUIRE);
        if (vt[i].method == method && ptr == orig) {
            __atomic_store_n(&vt[i].methodPtr, repl, __ATOMIC_RELEASE);
            patched++;
        }
    }
    return patched;
}

// ---------------- Finding 12: Hook publish ordering ----------------
// Store the original function into the caller's slot with release BEFORE publishing the replacement pointer.
typedef void (*PmStoreOrigFn)(void* slot, void* orig);

static inline void* pmPublishMethodHook(void** methodPtrField, void** virtualMethodPtrField, void* klass,
                                        bool isVirtual, const void* method, void* repl, PmStoreOrigFn storeOrig,
                                        void* origSlot, int* vtablePatchedOut) {
    if (vtablePatchedOut) *vtablePatchedOut = 0;
    if (!methodPtrField || !virtualMethodPtrField || !repl) return nullptr;
    void* orig = __atomic_load_n(methodPtrField, __ATOMIC_ACQUIRE);
    if (!orig || orig == repl) return nullptr;
    if (storeOrig && origSlot) storeOrig(origSlot, orig);
    __atomic_store_n(methodPtrField, repl, __ATOMIC_RELEASE);
    __atomic_store_n(virtualMethodPtrField, repl, __ATOMIC_RELEASE);
    if (isVirtual && klass) {
        int p = pmVtablePatch(klass, method, orig, repl);
        if (vtablePatchedOut) *vtablePatchedOut = p;
    }
    return orig;
}

static inline void* pmPublishIcallHook(void** icallSlot, void* native, void* repl, PmStoreOrigFn storeOrig,
                                       void* origSlot, void** unexpectedCurOut) {
    if (unexpectedCurOut) *unexpectedCurOut = nullptr;
    if (!icallSlot || !native || !repl || native == repl) return nullptr;
    void* cur = __atomic_load_n(icallSlot, __ATOMIC_ACQUIRE);
    if (cur && cur != native) {
        if (unexpectedCurOut) *unexpectedCurOut = cur;
        return nullptr;
    }
    if (storeOrig && origSlot) storeOrig(origSlot, native);
    __atomic_store_n(icallSlot, repl, __ATOMIC_RELEASE);
    return native;
}

static inline void* pmPublishVirtualHook(void* klass, const void* method, void* orig, void* repl,
                                         PmStoreOrigFn storeOrig, void* origSlot, int* patchedOut) {
    if (patchedOut) *patchedOut = 0;
    if (!klass || !method || !orig || !repl || orig == repl) return nullptr;
    int matches = pmVtableCountMatches(klass, method, orig);
    if (matches <= 0) {
        if (patchedOut) *patchedOut = matches;
        return nullptr;
    }
    if (storeOrig && origSlot) storeOrig(origSlot, orig);
    int p = pmVtablePatch(klass, method, orig, repl);
    if (patchedOut) *patchedOut = p;
    return p > 0 ? orig : nullptr;
}

// ---------------- Finding 31: Frame-callback registry ----------------
// Writers serialize on regLock, populate the slot and metadata first, then publish count with release.
// The main-thread dispatcher acquire-loads count first and never sees a partially written or null slot.
template <int MaxSlots>
struct PmFrameRegistry {
    typedef void (*Cb)(void*);
    typedef bool (*CleanFn)();
    typedef void (*OnSlotFn)(int slot, Cb cb, void* ctx);

    Cb cbs[MaxSlots] = {};
    int count = 0;
    Cb alwaysCb = nullptr;
    CleanFn cleanCheck = nullptr;
    Cb cleanupCb = nullptr;
    int cleanupIdx = -1;
    PmSpinLock regLock;

    struct Snapshot {
        int count;
        CleanFn cleanCheck;
        Cb alwaysCb;
        Cb cleanupCb;
        int cleanupIdx;
    };

    int registerCb(Cb cb, bool isCleanup, bool isAlways, CleanFn check, OnSlotFn onSlot, void* ctx, bool* droppedOut) {
        if (droppedOut) *droppedOut = false;
        if (!cb) return -1;
        regLock.lock();
        int n = __atomic_load_n(&count, __ATOMIC_RELAXED);
        int slot = -1;
        for (int i = 0; i < n; i++) {
            if (cbs[i] == cb) {
                slot = i;
                break;
            }
        }
        bool added = false;
        if (slot < 0) {
            if (n < MaxSlots) {
                slot = n;
                cbs[slot] = cb;
                added = true;
            } else {
                regLock.unlock();
                if (droppedOut) *droppedOut = true;
                return -1;
            }
        }
        if (onSlot) onSlot(slot, cb, ctx);
        if (isCleanup) {
            __atomic_store_n(&cleanupIdx, slot, __ATOMIC_RELEASE);
            __atomic_store_n(&cleanupCb, cb, __ATOMIC_RELEASE);
        }
        if (isAlways) {
            __atomic_store_n(&alwaysCb, cb, __ATOMIC_RELEASE);
            __atomic_store_n(&cleanCheck, check, __ATOMIC_RELEASE);
        }
        if (added) __atomic_store_n(&count, n + 1, __ATOMIC_RELEASE);
        regLock.unlock();
        return slot;
    }

    Snapshot snapshot() const {
        Snapshot s;
        s.count = __atomic_load_n(&count, __ATOMIC_ACQUIRE);
        s.cleanCheck = __atomic_load_n(&cleanCheck, __ATOMIC_ACQUIRE);
        s.alwaysCb = __atomic_load_n(&alwaysCb, __ATOMIC_ACQUIRE);
        s.cleanupCb = __atomic_load_n(&cleanupCb, __ATOMIC_ACQUIRE);
        s.cleanupIdx = __atomic_load_n(&cleanupIdx, __ATOMIC_ACQUIRE);
        return s;
    }
};

// ---------------- Finding 11: iOS HTTP request slot pool ----------------
// Each in-flight request owns an isolated slot with a unique generation id and heap-owned response buffer.
// A late callback after timeout can never touch a dead stack buffer or the next request's slot.
struct PmHttpResp {
    int code;
    char* body;
    int len;
    char err[200];
};

static inline void pmHttpRespFree(PmHttpResp& r) {
    free(r.body);
    r.body = nullptr;
    r.len = 0;
}

template <int NumSlots>
struct PmHttpPool {
    enum { IDLE = 0, IN_FLIGHT = 1, COMPLETED = 2, ABANDONED = 3 };
    struct Slot {
        int state;
        uint64_t gen;
        PmHttpResp resp;
    };

    Slot slots[NumSlots] = {};
    uint64_t nextGen = 1;
    PmSpinLock lock;

    int acquire(uint64_t* genOut) {
        lock.lock();
        int idx = -1;
        uint64_t gen = 0;
        for (int i = 0; i < NumSlots; i++) {
            if (slots[i].state == IDLE) {
                idx = i;
                gen = nextGen++;
                slots[i].gen = gen;
                slots[i].resp = {};
                __atomic_store_n(&slots[i].state, IN_FLIGHT, __ATOMIC_RELEASE);
                break;
            }
        }
        lock.unlock();
        if (genOut) *genOut = gen;
        return idx;
    }

    void cancelUnused(int idx, uint64_t gen) {
        if (idx < 0 || idx >= NumSlots) return;
        lock.lock();
        if (slots[idx].state == IN_FLIGHT && slots[idx].gen == gen) {
            slots[idx].gen = 0;
            slots[idx].resp = {};
            __atomic_store_n(&slots[idx].state, IDLE, __ATOMIC_RELEASE);
        }
        lock.unlock();
    }

    bool isInFlight(int idx) const {
        if (idx < 0 || idx >= NumSlots) return false;
        return __atomic_load_n(&slots[idx].state, __ATOMIC_ACQUIRE) == IN_FLIGHT;
    }

    // Called from the async completion handler with a response constructed into `incoming`.
    // Returns true if delivered to the waiting caller, false if dropped because the request was abandoned.
    bool completeFromCallback(int idx, PmHttpResp& incoming, uint64_t* droppedGenOut) {
        if (droppedGenOut) *droppedGenOut = 0;
        if (idx < 0 || idx >= NumSlots) {
            pmHttpRespFree(incoming);
            return false;
        }
        char* toFree = nullptr;
        bool delivered = false;
        uint64_t droppedGen = 0;
        lock.lock();
        int st = slots[idx].state;
        if (st == IN_FLIGHT) {
            slots[idx].resp = incoming;
            incoming.body = nullptr;
            incoming.len = 0;
            __atomic_store_n(&slots[idx].state, COMPLETED, __ATOMIC_RELEASE);
            delivered = true;
        } else if (st == ABANDONED) {
            droppedGen = slots[idx].gen;
            toFree = incoming.body;
            incoming.body = nullptr;
            incoming.len = 0;
            slots[idx].resp = {};
            slots[idx].gen = 0;
            __atomic_store_n(&slots[idx].state, IDLE, __ATOMIC_RELEASE);
        } else {
            toFree = incoming.body;
            incoming.body = nullptr;
            incoming.len = 0;
        }
        lock.unlock();
        if (toFree) free(toFree);
        if (droppedGenOut) *droppedGenOut = droppedGen;
        return delivered;
    }

    // Called by the waiting thread once the wait finishes or times out.
    // Returns true iff a non-timed-out response was transferred into *outResp.
    bool finishWait(int idx, uint64_t gen, bool timedOut, PmHttpResp* outResp, bool* abandonedOut) {
        if (abandonedOut) *abandonedOut = false;
        if (idx < 0 || idx >= NumSlots) return false;
        char* toFree = nullptr;
        bool ok = false;
        bool abandoned = false;
        lock.lock();
        if (slots[idx].gen == gen) {
            if (slots[idx].state == COMPLETED) {
                if (!timedOut && outResp) {
                    *outResp = slots[idx].resp;
                    ok = true;
                } else {
                    toFree = slots[idx].resp.body;
                }
                slots[idx].resp = {};
                slots[idx].gen = 0;
                __atomic_store_n(&slots[idx].state, IDLE, __ATOMIC_RELEASE);
            } else if (slots[idx].state == IN_FLIGHT) {
                __atomic_store_n(&slots[idx].state, ABANDONED, __ATOMIC_RELEASE);
                abandoned = true;
            }
        }
        lock.unlock();
        if (toFree) free(toFree);
        if (abandonedOut) *abandonedOut = abandoned;
        return ok;
    }
};
