// Pure, freestanding save-import decision and marker logic shared by android/loader.cpp
// and host unit tests. Zero libc/STL dependencies beyond <stddef.h> and <stdint.h>.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace philoader {

static constexpr int kImportSlots = 2;  // 0 = media, 1 = data

struct FileStamp {
    bool exists = false;
    int64_t size = 0;
    int64_t mtimeSec = 0;
    int64_t mtimeNsec = 0;

    bool matches(const FileStamp& o) const {
        return exists && o.exists &&
               size == o.size &&
               mtimeSec == o.mtimeSec &&
               mtimeNsec == o.mtimeNsec;
    }

    bool sameAs(const FileStamp& o) const {
        if (!exists && !o.exists) return true;
        return matches(o);
    }

    // Returns true iff `this` is newer than or equal to `o` (both must exist).
    bool newerOrEqual(const FileStamp& o) const {
        if (mtimeSec != o.mtimeSec) return mtimeSec > o.mtimeSec;
        return mtimeNsec >= o.mtimeNsec;
    }
};

struct ImportMarker {
    FileStamp handled[kImportSlots];
    bool pending = false;
    FileStamp preDst = {};
};

enum MarkerLoadStatus : uint8_t {
    MARKER_OK = 0,
    MARKER_MISSING = 1,
    MARKER_ERROR = 2,
};

enum ImportAction : uint8_t {
    IMPORT_NONE = 0,                // no eligible candidates (absent or all matched marker)
    IMPORT_SKIP_IDENTICAL_DST = 1,  // chosen candidate equals dst: keep existing backup, retire all candidates + marker
    IMPORT_BACKUP_AND_COPY = 2,     // dst exists & differs: backup dst->bak first (abort on fail), copy src->dst, retire + marker
    IMPORT_COPY_NO_BACKUP = 3,      // dst absent: copy src->dst, retire + marker
};

struct CandidateSelection {
    int chosenIndex = -1;  // 0 (media), 1 (data), or -1 if none eligible
    bool eligible[kImportSlots] = {false, false};
    bool skippedByMarker[kImportSlots] = {false, false};
};

struct ImportPlan {
    ImportAction action = IMPORT_NONE;
    int chosenIndex = -1;
    bool eligible[kImportSlots] = {false, false};
    bool skippedByMarker[kImportSlots] = {false, false};
    bool retire[kImportSlots] = {false, false};  // every existing candidate to rename to .imported
    ImportMarker nextMarker = {};
};

inline CandidateSelection selectSaveCandidate(const FileStamp cand[kImportSlots],
                                              const ImportMarker& prevMarker) {
    CandidateSelection sel{};
    for (int i = 0; i < kImportSlots; ++i) {
        if (!cand[i].exists) continue;
        if (cand[i].matches(prevMarker.handled[i])) {
            sel.skippedByMarker[i] = true;
            continue;
        }
        sel.eligible[i] = true;
    }
    if (sel.eligible[0] && sel.eligible[1]) {
        sel.chosenIndex = cand[0].newerOrEqual(cand[1]) ? 0 : 1;
    } else if (sel.eligible[0]) {
        sel.chosenIndex = 0;
    } else if (sel.eligible[1]) {
        sel.chosenIndex = 1;
    } else {
        sel.chosenIndex = -1;
    }
    return sel;
}

inline ImportPlan planSaveImport(const FileStamp cand[kImportSlots],
                                 const ImportMarker& prevMarker,
                                 bool dstExists,
                                 bool dstEqualsChosen) {
    ImportPlan plan{};
    CandidateSelection sel = selectSaveCandidate(cand, prevMarker);
    plan.chosenIndex = sel.chosenIndex;
    for (int i = 0; i < kImportSlots; ++i) {
        plan.eligible[i] = sel.eligible[i];
        plan.skippedByMarker[i] = sel.skippedByMarker[i];
    }

    if (sel.chosenIndex < 0) {
        plan.action = IMPORT_NONE;
        plan.nextMarker = prevMarker;
        return plan;
    }

    if (!dstExists) {
        plan.action = IMPORT_COPY_NO_BACKUP;
    } else if (dstEqualsChosen) {
        plan.action = IMPORT_SKIP_IDENTICAL_DST;
    } else {
        plan.action = IMPORT_BACKUP_AND_COPY;
    }

    // Retire EVERY existing candidate (both media and data) and record every existing
    // candidate's stamp in the persistent marker so un-renameable or superseded older
    // candidates can never overwrite newer player progress on a subsequent launch.
    for (int i = 0; i < kImportSlots; ++i) {
        if (cand[i].exists) {
            plan.retire[i] = true;
            plan.nextMarker.handled[i] = cand[i];
        } else {
            plan.retire[i] = false;
            plan.nextMarker.handled[i] = FileStamp{};
        }
    }
    return plan;
}

// Resolve a marker left in `pending=true` from a previous interrupted import (R1).
// If `curDst` already changed from `prevMarker.preDst` (or matches a pending candidate), the copy already
// took effect — treat those candidates as completed so player progress is never overwritten.
// Otherwise the crash happened before `dst` was modified, so resume importing those candidates.
inline void resolvePendingImport(const ImportMarker& prevMarker,
                                 const FileStamp& curDst,
                                 bool dstEqualsPendingCandidate,
                                 ImportMarker& outEffectiveMarker,
                                 bool& outFinalizeCompletedPending) {
    outFinalizeCompletedPending = false;
    if (!prevMarker.pending) {
        outEffectiveMarker = prevMarker;
        return;
    }
    bool dstAlreadyChanged = dstEqualsPendingCandidate || !curDst.sameAs(prevMarker.preDst);
    if (dstAlreadyChanged) {
        outEffectiveMarker = prevMarker;
        outEffectiveMarker.pending = false;
        outEffectiveMarker.preDst = FileStamp{};
        outFinalizeCompletedPending = true;
    } else {
        outEffectiveMarker = ImportMarker{};
    }
}

// Minimal freestanding decimal formatter/parser for ImportMarker ("v1\n<slot> <exists> <size> <sec> <nsec>\n" + optional "P ...").
namespace detail {

inline bool appendStr(char* dst, size_t cap, size_t& pos, const char* s) {
    while (*s) {
        if (pos + 1 >= cap) return false;
        dst[pos++] = *s++;
    }
    dst[pos] = '\0';
    return true;
}

inline bool appendI64(char* dst, size_t cap, size_t& pos, int64_t v) {
    char tmp[32];
    int n = 0;
    uint64_t u = 0;
    if (v < 0) {
        if (pos + 1 >= cap) return false;
        dst[pos++] = '-';
        u = static_cast<uint64_t>(-(v + 1)) + 1ull;
    } else {
        u = static_cast<uint64_t>(v);
    }
    do {
        tmp[n++] = static_cast<char>('0' + (u % 10ull));
        u /= 10ull;
    } while (u != 0);
    while (n > 0) {
        if (pos + 1 >= cap) return false;
        dst[pos++] = tmp[--n];
    }
    dst[pos] = '\0';
    return true;
}

inline void skipSpaces(const char*& p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\t')) ++p;
}

inline bool parseI64(const char*& p, const char* end, int64_t& out) {
    skipSpaces(p, end);
    if (p >= end) return false;
    bool neg = false;
    if (*p == '-') {
        neg = true;
        ++p;
    } else if (*p == '+') {
        ++p;
    }
    if (p >= end || *p < '0' || *p > '9') return false;
    uint64_t acc = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        uint64_t d = static_cast<uint64_t>(*p - '0');
        if (acc > (0x7FFFFFFFFFFFFFFFull - d) / 10ull) return false;
        acc = acc * 10ull + d;
        ++p;
    }
    out = neg ? -static_cast<int64_t>(acc) : static_cast<int64_t>(acc);
    return true;
}

}  // namespace detail

inline size_t formatImportMarker(const ImportMarker& m, char* out, size_t cap) {
    if (!out || cap == 0) return 0;
    size_t pos = 0;
    out[0] = '\0';
    if (!detail::appendStr(out, cap, pos, "v1\n")) return 0;
    for (int i = 0; i < kImportSlots; ++i) {
        const FileStamp& s = m.handled[i];
        if (!detail::appendI64(out, cap, pos, i) ||
            !detail::appendStr(out, cap, pos, " ") ||
            !detail::appendI64(out, cap, pos, s.exists ? 1 : 0) ||
            !detail::appendStr(out, cap, pos, " ") ||
            !detail::appendI64(out, cap, pos, s.size) ||
            !detail::appendStr(out, cap, pos, " ") ||
            !detail::appendI64(out, cap, pos, s.mtimeSec) ||
            !detail::appendStr(out, cap, pos, " ") ||
            !detail::appendI64(out, cap, pos, s.mtimeNsec) ||
            !detail::appendStr(out, cap, pos, "\n")) {
            return 0;
        }
    }
    if (m.pending) {
        const FileStamp& s = m.preDst;
        if (!detail::appendStr(out, cap, pos, "P ") ||
            !detail::appendI64(out, cap, pos, s.exists ? 1 : 0) ||
            !detail::appendStr(out, cap, pos, " ") ||
            !detail::appendI64(out, cap, pos, s.size) ||
            !detail::appendStr(out, cap, pos, " ") ||
            !detail::appendI64(out, cap, pos, s.mtimeSec) ||
            !detail::appendStr(out, cap, pos, " ") ||
            !detail::appendI64(out, cap, pos, s.mtimeNsec) ||
            !detail::appendStr(out, cap, pos, "\n")) {
            return 0;
        }
    }
    return pos;
}

inline bool parseImportMarker(const char* data, size_t len, ImportMarker& out) {
    out = ImportMarker{};
    if (!data || len < 2) return false;
    const char* p = data;
    const char* end = data + len;

    // Header line must start with "v1".
    const char* nl = p;
    while (nl < end && *nl != '\n') ++nl;
    const char* hdrEnd = (nl > p && nl[-1] == '\r') ? (nl - 1) : nl;
    if (hdrEnd - p != 2 || p[0] != 'v' || p[1] != '1') return false;
    p = (nl < end) ? (nl + 1) : end;

    bool anySlot = false;
    while (p < end) {
        const char* lineEnd = p;
        while (lineEnd < end && *lineEnd != '\n') ++lineEnd;
        const char* cur = p;
        const char* curEnd = (lineEnd > p && lineEnd[-1] == '\r') ? (lineEnd - 1) : lineEnd;
        p = (lineEnd < end) ? (lineEnd + 1) : end;

        detail::skipSpaces(cur, curEnd);
        if (cur >= curEnd) continue;

        if (*cur == 'P' && (cur + 1 == curEnd || cur[1] == ' ' || cur[1] == '\t')) {
            ++cur;
            int64_t ex = 0, sz = 0, sec = 0, nsec = 0;
            if (!detail::parseI64(cur, curEnd, ex) ||
                !detail::parseI64(cur, curEnd, sz) ||
                !detail::parseI64(cur, curEnd, sec) ||
                !detail::parseI64(cur, curEnd, nsec)) {
                return false;
            }
            detail::skipSpaces(cur, curEnd);
            if (cur != curEnd) return false;
            out.pending = true;
            out.preDst.exists = (ex != 0);
            out.preDst.size = sz;
            out.preDst.mtimeSec = sec;
            out.preDst.mtimeNsec = nsec;
            continue;
        }

        int64_t slot = -1, ex = 0, sz = 0, sec = 0, nsec = 0;
        if (!detail::parseI64(cur, curEnd, slot) ||
            !detail::parseI64(cur, curEnd, ex) ||
            !detail::parseI64(cur, curEnd, sz) ||
            !detail::parseI64(cur, curEnd, sec) ||
            !detail::parseI64(cur, curEnd, nsec)) {
            return false;
        }
        detail::skipSpaces(cur, curEnd);
        if (cur != curEnd) return false;
        if (slot < 0 || slot >= kImportSlots) return false;
        out.handled[slot].exists = (ex != 0);
        out.handled[slot].size = sz;
        out.handled[slot].mtimeSec = sec;
        out.handled[slot].mtimeNsec = nsec;
        anySlot = true;
    }
    return anySlot;
}

}  // namespace philoader
