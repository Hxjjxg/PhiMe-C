// Pure, freestanding record validation, comparison, and save-sandbox precondition helpers.
// Shared by src/details.cpp, src/course.cpp, src/aprilfool.cpp, src/result.cpp, and host tests.
#pragma once
#if !defined(PM_RTLD_NOW)
#include <stddef.h>
#include <stdint.h>
#endif

namespace pmdata {

static constexpr int kMaxScore = 1000000;
static constexpr double kMaxAcc = 100.0;

inline bool isFiniteDouble(double v) {
    return v == v && (v - v) == 0.0;
}

inline bool validScoreAndAcc(int score, double acc) {
    return score >= 0 && score <= kMaxScore && isFiniteDouble(acc) && acc >= 0.0 && acc <= kMaxAcc;
}

inline bool validDetailCounts(int score, double acc, int perfect, int good, int bad, int miss,
                              int early, int late, int maxCombo, int critical, int plays, long long timeSec) {
    if (!validScoreAndAcc(score, acc)) return false;
    if (perfect < 0 || good < 0 || bad < 0 || miss < 0) return false;
    if (early < 0 || late < 0 || maxCombo < 0 || plays < 0 || timeSec < 0) return false;
    if (critical < -1 || critical > perfect) return false;
    return true;
}

// Quantize accuracy (0..100%) to integer ten-thousandths of a percent (matching %.4f on disk).
inline long long accKey4(double acc) {
    if (!isFiniteDouble(acc) || acc <= 0.0) return 0;
    return static_cast<long long>(acc * 10000.0 + 0.5);
}

// Unified accuracy-then-score comparison for April Fools / Removed records (matching %.4f storage precision).
// Explicitly compares quantized equality before breaking ties by score, avoiding float ULP issues such as
// `95.0f - 1e-6f == 95.0f`.
inline bool afRecordBetter(double accA, int scoreA, double accB, int scoreB) {
    long long ka = accKey4(accA);
    long long kb = accKey4(accB);
    if (ka != kb) return ka > kb;
    return scoreA > scoreB;
}

// Save-sandbox installation completeness check (Finding 22).
struct SandboxHooks {
    bool setString = false;
    bool setInt = false;
    bool deleteKey = false;
    bool deleteAll = false;
    bool locStart = false;
    bool ascStart = false;

    bool ready() const {
        return setString && setInt && deleteKey && deleteAll && locStart && ascStart;
    }
};

// Formats a comma-separated list of missing hooks into `out` (NUL-terminated). Returns count of missing hooks.
inline int formatMissingSandboxHooks(const SandboxHooks& h, char* out, size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    struct Item {
        bool ok;
        const char* name;
    };
    const Item items[] = {
        {h.setString, "PlayerPrefs.TrySetSetString"},
        {h.setInt, "PlayerPrefs.TrySetInt"},
        {h.deleteKey, "PlayerPrefs.DeleteKey"},
        {h.deleteAll, "PlayerPrefs.DeleteAll"},
        {h.locStart, "LevelOverControl.Start"},
        {h.ascStart, "AutoSyncControl.Start"},
    };
    size_t pos = 0;
    int missing = 0;
    auto append = [&](const char* s) {
        while (*s && pos + 1 < cap) out[pos++] = *s++;
        out[pos] = '\0';
    };
    for (const Item& it : items) {
        if (it.ok) continue;
        if (missing > 0) append(", ");
        append(it.name);
        missing++;
    }
    return missing;
}

// Import commit outcome helper (R6): only counts that were actually persisted are reported,
// and overall success requires every non-empty section's persistence to succeed.
struct ImportCommitOutcome {
    bool ok = false;
    int persistedRecords = 0;
    int persistedCourse = 0;
    bool retryRecords = false;
    bool retryCourse = false;
};

inline ImportCommitOutcome evaluateImportCommit(int mergedRecords, bool detSaved,
                                                int mergedCourse, bool courseFlushed) {
    ImportCommitOutcome out{};
    bool recOk = (mergedRecords <= 0) || detSaved;
    bool courseOk = (mergedCourse <= 0) || courseFlushed;
    out.persistedRecords = recOk ? mergedRecords : 0;
    out.persistedCourse = courseOk ? mergedCourse : 0;
    out.retryRecords = (mergedRecords > 0) && !detSaved;
    out.retryCourse = (mergedCourse > 0) && !courseFlushed;
    out.ok = recOk && courseOk;
    return out;
}

}  // namespace pmdata
