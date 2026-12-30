// ELF64 exports of an already loaded Android library. No dlopen across namespaces.
#pragma once
#include "platform.h"

#if defined(__ANDROID__)
namespace androidElf {
struct Phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
};
struct PhdrInfo {
    uintptr_t addr;
    const char* name;
    const Phdr* phdr;
    uint16_t phnum;
};
struct Dyn { intptr_t tag; uintptr_t value; };
struct Sym {
    uint32_t name;
    uint8_t info, other;
    uint16_t section;
    uintptr_t value, size;
};
extern "C" int dl_iterate_phdr(int (*callback)(PhdrInfo*, size_t, void*), void* data);

struct Exports {
    uintptr_t base = 0;
    const Sym* symbols = nullptr;
    const char* strings = nullptr;
    const uint32_t* sysv = nullptr;
    const uint32_t* gnu = nullptr;

    void* symbol(uint32_t index, const char* name) const {
        const Sym& s = symbols[index];
        unsigned int binding = s.info >> 4;
        // Only externally visible definitions; IFUNC resolvers are not function addresses.
        if (!s.section || (binding != 1 && binding != 2) || (s.other & 3) > 0 ||
            (s.info & 15) == 10 || strcmp(strings + s.name, name) != 0) return nullptr;
        return (void*)((s.section == 0xfff1 ? 0 : base) + s.value);
    }

    void* find(const char* name) const {
        if (!symbols || !strings) return nullptr;
        if (gnu && gnu[0]) {
            uint32_t hash = 5381;
            for (const unsigned char* p = (const unsigned char*)name; *p; p++) hash = hash * 33 + *p;
            const uint32_t* buckets = gnu + 4 + gnu[2] * 2;  // ELF64 bloom words
            const uint32_t* chains = buckets + gnu[0];
            uint32_t i = buckets[hash % gnu[0]];
            if (i >= gnu[1]) {
                for (;;) {
                    uint32_t h = chains[i - gnu[1]];
                    if ((h | 1) == (hash | 1)) if (void* p = symbol(i, name)) return p;
                    if (h & 1) break;
                    i++;
                }
            }
        }
        if (sysv && sysv[0]) {
            uint32_t hash = 0;
            for (const unsigned char* p = (const unsigned char*)name; *p; p++) {
                hash = (hash << 4) + *p;
                uint32_t high = hash & 0xf0000000;
                if (high) hash ^= high >> 24;
                hash &= ~high;
            }
            const uint32_t* buckets = sysv + 2;
            const uint32_t* chains = buckets + sysv[0];
            for (uint32_t i = buckets[hash % sysv[0]]; i && i < sysv[1]; i = chains[i])
                if (void* p = symbol(i, name)) return p;
        }
        return nullptr;
    }
};

struct Search { const char* name; Exports exports; };
inline int visit(PhdrInfo* info, size_t, void* data) {
    Search* search = (Search*)data;
    const char* leaf = info->name;
    if (!leaf) return 0;
    for (const char* p = leaf; *p; p++) if (*p == '/') leaf = p + 1;
    if (strcmp(leaf, search->name) != 0) return 0;
    Exports e;
    e.base = info->addr;
    for (uint16_t i = 0; i < info->phnum; i++) {
        const Phdr& ph = info->phdr[i];
        if (ph.type != 2) continue;  // PT_DYNAMIC; Android keeps d_ptr relative to load bias.
        const Dyn* dyn = (const Dyn*)(e.base + ph.vaddr);
        for (size_t j = 0; j < ph.memsz / sizeof(Dyn) && dyn[j].tag; j++) {
            uintptr_t p = e.base + dyn[j].value;
            switch (dyn[j].tag) {
                case 4: e.sysv = (const uint32_t*)p; break;
                case 5: e.strings = (const char*)p; break;
                case 6: e.symbols = (const Sym*)p; break;
                case 0x6ffffef5: e.gnu = (const uint32_t*)p; break;
            }
        }
    }
    if (!e.symbols || !e.strings || (!e.sysv && !e.gnu)) return 0;
    search->exports = e;
    return 1;
}
inline Exports loaded(const char* name) {
    Search search = {name, {}};
    dl_iterate_phdr(visit, &search);
    return search.exports;
}
}  // namespace androidElf
#endif
