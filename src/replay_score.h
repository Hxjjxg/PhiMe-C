// Pure replay event-time and score reconstruction logic (finding 24).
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

enum ReplayGrade {
    RG_CRIT = 0,
    RG_PERFECT = 1,
    RG_GOOD = 2,
    RG_BAD = 3,
    RG_MISS = 4,
};

struct ReplayPlayView {
    int n = 0;
    const float* time = nullptr;
    const float* off = nullptr;
    const float* brk = nullptr;
    const float* jtime = nullptr;
    const float* holdLen = nullptr;
    const uint8_t* grade = nullptr;
    const uint8_t* hit = nullptr;
    const uint8_t* type = nullptr;
    float win[4] = {0.04f, 0.08f, 0.16f, 0.22f};  // crit, perfect, good, bad
};

struct ReplayScoreState {
    int combo = 0;
    int maxCombo = 0;
    int crit = 0;
    int perfect = 0;  // total perfects (crit + plain perfect)
    int good = 0;
    int bad = 0;
    int miss = 0;
    int early = 0;
    int late = 0;
    bool isAllPerfect = true;
    bool isFullCombo = true;
};

inline bool replayHoldAccepted(uint8_t hit, uint8_t grade, float brk) {
    return hit != 0 && (grade != RG_MISS || brk >= 0.f);
}

inline float replayHoldHeadTime(const ReplayPlayView& r, int i) {
    return r.time[i] - r.off[i];
}

// Effective chart time at which note i's final judgement takes effect on ScoreControl.
inline float replayEventTime(const ReplayPlayView& r, int i) {
    if (r.jtime && r.jtime[i] > -1e8f) return r.jtime[i];
    uint8_t ty = r.type ? r.type[i] : 0;
    float t = r.time[i];
    if (ty == 3) {  // hold
        if (r.brk[i] >= 0.f) return r.brk[i];
        if (replayHoldAccepted(r.hit[i], r.grade[i], r.brk[i])) {
            float hl = r.holdLen ? r.holdLen[i] : 0.f;
            float end = hl > 0.2f ? t + hl - 0.2f : t + hl;
            float head = t - r.off[i];
            return end > head ? end : head;
        }
        return t + r.win[2];  // hold head missed after good window
    }
    if (ty == 1) {  // tap
        if (r.hit[i]) return t - r.off[i];
        return t + r.win[3];  // tap missed after bad window
    }
    if (ty == 2 || ty == 4) {  // drag / flick
        if (r.hit[i]) return t;
        return t + r.win[2];
    }
    return t;
}

inline bool replayNotePendingAt(const ReplayPlayView& r, int i, float seekT) {
    return replayEventTime(r, i) >= seekT;
}

// True when note i is a hold whose head was accepted before seekT and whose final break/completion is still at/after seekT.
inline bool replayHoldOngoingAt(const ReplayPlayView& r, int i, float seekT) {
    if (!r.type || r.type[i] != 3) return false;
    if (!replayHoldAccepted(r.hit[i], r.grade[i], r.brk[i])) return false;
    return replayHoldHeadTime(r, i) < seekT && replayEventTime(r, i) >= seekT;
}

// In-place heapsort of (evTime[k], idx[k]) pairs in ascending (evTime, idx) order.
inline void replaySortEvents(int* idx, float* ev, int count) {
    auto less = [&](int a, int b) {
        return ev[a] < ev[b] || (ev[a] == ev[b] && idx[a] < idx[b]);
    };
    auto swapAt = [&](int a, int b) {
        int ti = idx[a];
        idx[a] = idx[b];
        idx[b] = ti;
        float te = ev[a];
        ev[a] = ev[b];
        ev[b] = te;
    };
    auto siftDown = [&](int root, int end) {
        while (true) {
            int child = root * 2 + 1;
            if (child >= end) break;
            int big = root;
            if (less(big, child)) big = child;
            if (child + 1 < end && less(big, child + 1)) big = child + 1;
            if (big == root) break;
            swapAt(root, big);
            root = big;
        }
    };
    for (int start = count / 2 - 1; start >= 0; start--) siftDown(start, count);
    for (int end = count - 1; end > 0; end--) {
        swapAt(0, end);
        siftDown(0, end);
    }
}

// Reconstruct exact ScoreControl counts, combo, maxCombo and AP/FC flags right before seekT,
// ordering all already-scored notes by their actual judgement-effective time.
inline bool replayComputeScoreAt(const ReplayPlayView& r, float seekT, ReplayScoreState* out) {
    if (!out) return false;
    *out = ReplayScoreState{};
    if (r.n <= 0 || !r.time || !r.off || !r.brk || !r.grade || !r.hit) return true;

    int* idx = (int*)malloc(sizeof(int) * (size_t)r.n);
    float* ev = (float*)malloc(sizeof(float) * (size_t)r.n);
    if (!idx || !ev) {
        free(idx);
        free(ev);
        return false;
    }
    int count = 0;
    for (int i = 0; i < r.n; i++) {
        float et = replayEventTime(r, i);
        if (et < seekT) {
            idx[count] = i;
            ev[count] = et;
            count++;
        }
    }
    if (count > 1) replaySortEvents(idx, ev, count);

    int combo = 0, maxc = 0, cnt[5] = {0, 0, 0, 0, 0}, early = 0, late = 0;
    for (int k = 0; k < count; k++) {
        int i = idx[k];
        int g = r.grade[i];
        if (g < 0 || g > RG_MISS) g = RG_MISS;
        cnt[g]++;
        if (g <= RG_GOOD) {
            if (++combo > maxc) maxc = combo;
        } else {
            combo = 0;
        }
        if (g == RG_GOOD) (r.off[i] > 0.f ? early : late)++;
    }
    free(idx);
    free(ev);

    out->combo = combo;
    out->maxCombo = maxc;
    out->crit = cnt[RG_CRIT];
    out->perfect = cnt[RG_CRIT] + cnt[RG_PERFECT];
    out->good = cnt[RG_GOOD];
    out->bad = cnt[RG_BAD];
    out->miss = cnt[RG_MISS];
    out->early = early;
    out->late = late;
    out->isAllPerfect = (cnt[RG_GOOD] + cnt[RG_BAD] + cnt[RG_MISS] == 0);
    out->isFullCombo = (cnt[RG_BAD] + cnt[RG_MISS] == 0);
    return true;
}
