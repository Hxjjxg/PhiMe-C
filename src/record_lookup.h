// Pure helpers for record-source selection (finding 17) and hide-bar preview target matching (finding 33).
// Freestanding in mod builds; host-testable when PM_HOST_TEST is defined.
#pragma once
#ifdef PM_HOST_TEST
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#else
#include "platform.h"
#endif

enum RecordSource {
    REC_SRC_NONE = 0,
    REC_SRC_APRILFOOL,
    REC_SRC_COURSE,
    REC_SRC_CUSTOM,
    REC_SRC_GAME,
};

struct LevelBest {
    bool valid = false;
    int source = REC_SRC_NONE;
    int score = 0;
    float acc = 0;
};

struct RecordSnapshot {
    bool valid = false;
    bool course = false;
    char id[160] = {};
    char lv[16] = {};
    LevelBest best;
};

struct RecordLookupOps {
    bool (*aprilfool)(const char* id, const char* lv, int* score, float* acc, void* user) = nullptr;
    void (*course)(const char* id, const char* lv, int* score, float* acc, void* user) = nullptr;
    bool (*custom)(const char* id, const char* lv, int* score, float* acc, void* user) = nullptr;
    bool (*game)(const char* id, const char* lv, int* score, float* acc, void* user) = nullptr;
    void* user = nullptr;
};

inline const char* recordSourceName(int src) {
    switch (src) {
    case REC_SRC_APRILFOOL: return "aprilfool";
    case REC_SRC_COURSE: return "course";
    case REC_SRC_CUSTOM: return "custom";
    case REC_SRC_GAME: return "game";
    default: return "none";
    }
}

// Unified best-record lookup by song ownership and play mode:
//   1. April Fools / Removed pack (never uses course records even if g_cfg.course is on)
//   2. Course mode (official and custom charts in course mode both use course records)
//   3. Custom charts (private branch via weak hook)
//   4. Game's own GetSongRecord
inline LevelBest resolveLevelBest(const char* id, const char* lv, bool courseMode, const RecordLookupOps& ops) {
    LevelBest out;
    if (!id || !id[0] || !lv || !lv[0]) return out;
    int s = 0;
    float a = 0;
    if (ops.aprilfool && ops.aprilfool(id, lv, &s, &a, ops.user)) {
        out.valid = true;
        out.source = REC_SRC_APRILFOOL;
        out.score = s;
        out.acc = a;
        return out;
    }
    if (courseMode && ops.course) {
        ops.course(id, lv, &s, &a, ops.user);
        out.valid = true;
        out.source = REC_SRC_COURSE;
        out.score = s;
        out.acc = a;
        return out;
    }
    if (ops.custom && ops.custom(id, lv, &s, &a, ops.user)) {
        out.valid = true;
        out.source = REC_SRC_CUSTOM;
        out.score = s;
        out.acc = a;
        return out;
    }
    if (ops.game && ops.game(id, lv, &s, &a, ops.user)) {
        out.valid = true;
        out.source = REC_SRC_GAME;
        out.score = s;
        out.acc = a;
        return out;
    }
    return out;
}

inline void recordSnapshotSet(RecordSnapshot* snap, const char* id, const char* lv, bool courseMode,
                              const LevelBest& best) {
    if (!snap) return;
    snap->valid = false;
    snap->course = courseMode;
    snap->id[0] = 0;
    snap->lv[0] = 0;
    snap->best = LevelBest{};
    if (!best.valid || !id || !id[0] || !lv || !lv[0]) return;
    snprintf(snap->id, sizeof snap->id, "%s", id);
    snprintf(snap->lv, sizeof snap->lv, "%s", lv);
    snap->best = best;
    snap->valid = true;
}

inline bool recordSnapshotMatches(const RecordSnapshot& snap, const char* id, const char* lv, bool courseMode) {
    if (!snap.valid || !id || !lv) return false;
    return snap.course == courseMode && strcmp(snap.id, id) == 0 && strcmp(snap.lv, lv) == 0;
}

// Hide-bar preview target chart check: only Rrhar'il AT should consume an armed preview.
inline bool maskPreviewIsTargetChart(const char* songsId, const char* songsLevel) {
    if (!songsId || !songsLevel) return false;
    return strlen(songsId) >= 8 && memcmp(songsId, "Rrharil.", 8) == 0 && strcmp(songsLevel, "AT") == 0;
}
