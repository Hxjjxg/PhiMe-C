// Pure immutable (fn, user) -> native binding cache for makeDelegate / makeDelegate3 (finding 19).
// Freestanding in mod builds; host-testable when PM_HOST_TEST is defined.
#pragma once
#ifdef PM_HOST_TEST
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#else
#include "platform.h"
#endif

struct DelegateCacheEntry {
    const void* fn;
    const void* user;
    void* binding;
};

struct DelegateCache {
    DelegateCacheEntry* table = nullptr;
    size_t cap = 0;
    size_t count = 0;
    size_t reuses = 0;

    static uintptr_t hashPair(const void* fn, const void* user) {
        uintptr_t a = (uintptr_t)fn;
        uintptr_t b = (uintptr_t)user;
        uintptr_t h = a * (uintptr_t)11400714819323198485ULL ^ (b * (uintptr_t)14029467366897019727ULL);
        h ^= h >> 30;
        h *= (uintptr_t)0xbf58476d1ce4e5b9ULL;
        h ^= h >> 27;
        h *= (uintptr_t)0x94d049bb133111ebULL;
        h ^= h >> 31;
        return h;
    }

    void* find(const void* fn, const void* user) {
        if (!table || !cap || !fn) return nullptr;
        size_t mask = cap - 1;
        for (size_t i = (size_t)hashPair(fn, user) & mask;; i = (i + 1) & mask) {
            DelegateCacheEntry& e = table[i];
            if (!e.binding) return nullptr;
            if (e.fn == fn && e.user == user) {
                reuses++;
                return e.binding;
            }
        }
    }

    bool reserveForInsert(void* (*allocFn)(size_t, size_t) = calloc) {
        if (cap && (count + 1) * 10 < cap * 7) return true;
        size_t nextCap = cap ? cap * 2 : 64;
        if (nextCap < cap) return false;
        DelegateCacheEntry* next = (DelegateCacheEntry*)allocFn(nextCap, sizeof(DelegateCacheEntry));
        if (!next) return false;
        size_t mask = nextCap - 1;
        for (size_t i = 0; i < cap; i++) {
            if (!table[i].binding) continue;
            size_t j = (size_t)hashPair(table[i].fn, table[i].user) & mask;
            while (next[j].binding) j = (j + 1) & mask;
            next[j] = table[i];
        }
        free(table);
        table = next;
        cap = nextCap;
        return true;
    }

    bool insert(const void* fn, const void* user, void* binding, void* (*allocFn)(size_t, size_t) = calloc) {
        if (!fn || !binding) return false;
        if (!reserveForInsert(allocFn)) return false;
        size_t mask = cap - 1;
        for (size_t i = (size_t)hashPair(fn, user) & mask;; i = (i + 1) & mask) {
            DelegateCacheEntry& e = table[i];
            if (!e.binding) {
                e.fn = fn;
                e.user = user;
                e.binding = binding;
                count++;
                return true;
            }
            if (e.fn == fn && e.user == user) {
                e.binding = binding;
                return true;
            }
        }
    }

    void clear(void (*freeBinding)(void*) = nullptr) {
        if (table) {
            if (freeBinding) {
                for (size_t i = 0; i < cap; i++)
                    if (table[i].binding) freeBinding(table[i].binding);
            }
            free(table);
        }
        table = nullptr;
        cap = 0;
        count = 0;
        reuses = 0;
    }
};
