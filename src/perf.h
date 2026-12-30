// What PhiMe costs per frame, by part, logged every 10 s while a song runs ("perf:" lines), next to the game's own
// note update for scale. For low-end devices that drop frames: their log says which part to look at.
#pragma once
#include "platform.h"

enum {
    PF_GAME_NOTES,  // the game's own NoteUpdateManager.Update (pass 1): the baseline, not PhiMe's
    PF_PASS2,       // 大小 P's second note update (only the held-back plain-Perfect taps)
    PF_CRIT,        // 大小 P's own bookkeeping around them
    PF_SKIN_SCAN,   // skin: giving notes the skin's sprites
    PF_SKIN_FX,     // skin: the hit effects' frames
    PF_MASK,        // 上隐条
    PF_HUD,         // accuracy line / judgement counts / hiding the score
    PF_CLONE,       // our part of every Instantiate (hit effects, popups)
    PF_CALLBACKS,   // every per-frame callback together (includes skin and mask)
    PF_COUNT
};

enum { PF_CB_MAX = 64 };

uint64_t perfNow();                     // ns, monotonic
bool perfActive();                      // true only while level perf logging is active
void perfAdd(int slot, uint64_t ns);    // main thread
void perfCbRegister(int slot, const void* addr, const char* file, const char* expr);  // main thread
void perfCbAdd(int slot, uint64_t ns);  // main thread
void perfFrame();                       // once per frame (unity.cpp frameDispatch)
long long perfHeapUsed();                 // managed heap in use (bytes; 0 if unknown)
void perfAlloc(int slot, long long usedBefore);  // heap growth since usedBefore, booked to slot

struct PerfScope {
    int slot;
    uint64_t t0;
    explicit PerfScope(int s) : slot(s), t0(perfNow()) {}
    ~PerfScope() { perfAdd(slot, perfNow() - t0); }
};
struct PerfAllocScope {  // (only where the heap growth of a part is worth knowing: game notes, callbacks)
    int slot;
    long long u0;
    explicit PerfAllocScope(int s) : slot(s), u0(perfHeapUsed()) {}
    ~PerfAllocScope() { perfAlloc(slot, u0); }
};
