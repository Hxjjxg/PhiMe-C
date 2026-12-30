// PhiMe loader: replaces Unity's libmain.so (the original is renamed libmain_orig.so).
//
// On load it pulls in the mod, then forwards JNI_OnLoad to the original libmain, which registers
// Unity's natives exactly as before. The mod is loaded from:
//   1. the newer of
//        /sdcard/Android/media/<pkg>/PhiMeMod/libPhiMeMod.so       (file managers such as MT can write here)
//        /sdcard/Android/data/<pkg>/files/PhiMeMod/libPhiMeMod.so  (push.ps1 / adb)
//      copied into the app's private dir first, because shared storage is mounted noexec
//   2. otherwise libPhiMeMod.so bundled in the APK
// so updating the mod is: drop in the new .so + restart the game. No reinstall.
#include <stddef.h>
#include <stdint.h>
#include "save_import_logic.h"
#include "../src/update_verify.h"

typedef long ssize_t;

extern "C" {
void* dlopen(const char* path, int mode);
void* dlsym(void* handle, const char* symbol);
char* dlerror(void);
int open(const char* path, int flags, ...);
ssize_t read(int fd, void* buf, size_t n);
ssize_t pread(int fd, void* buf, size_t n, long offset);
ssize_t write(int fd, const void* buf, size_t n);
int close(int fd);
int mkdir(const char* path, unsigned int mode);
int rename(const char* from, const char* to);
int unlink(const char* path);
int stat(const char* path, void* st);
int* __errno(void);
int memcmp(const void* a, const void* b, size_t n);
int snprintf(char* buf, size_t n, const char* fmt, ...);
int __android_log_print(int prio, const char* tag, const char* fmt, ...);
}

#define TAG "PhiMeMod"
#define LOGI(...) __android_log_print(4, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(6, TAG, __VA_ARGS__)
#define RTLD_NOW 2
#define O_RDONLY 0
#define O_WRONLY_CREAT_TRUNC (01 | 0100 | 01000)

static bool packageName(char* out, int cap) {
    int fd = open("/proc/self/cmdline", O_RDONLY);
    if (fd < 0) return false;
    ssize_t n = read(fd, out, static_cast<size_t>(cap - 1));
    close(fd);
    if (n <= 0) return false;
    out[n] = 0;
    for (int i = 0; out[i]; i++)  // "com.foo:process" -> "com.foo"
        if (out[i] == ':') out[i] = 0;
    return out[0] != 0;
}

static bool writeAllFd(int fd, const void* buf, size_t len) {
    const char* p = static_cast<const char*>(buf);
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, p + done, len - done);
        if (w <= 0) return false;
        done += static_cast<size_t>(w);
    }
    return true;
}

// Copy src to dst atomically. Returns false if src does not exist or any write/close/rename fails.
static bool copyFile(const char* src, const char* dst) {
    int in = open(src, O_RDONLY);
    if (in < 0) return false;
    char tmp[560];
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    int out = open(tmp, O_WRONLY_CREAT_TRUNC, 0700);
    if (out < 0) {
        close(in);
        LOGE("loader: cannot write %s", tmp);
        return false;
    }
    static char buf[64 * 1024];
    bool ok = true;
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n == 0) break;
        if (n < 0 || !writeAllFd(out, buf, static_cast<size_t>(n))) {
            ok = false;
            break;
        }
    }
    close(in);
    if (close(out) != 0) ok = false;
    if (ok) ok = (rename(tmp, dst) == 0);
    if (!ok) unlink(tmp);
    return ok;
}

static bool filesIdentical(const char* pathA, const char* pathB) {
    int fa = open(pathA, O_RDONLY);
    if (fa < 0) return false;
    int fb = open(pathB, O_RDONLY);
    if (fb < 0) {
        close(fa);
        return false;
    }
    static char bufA[16 * 1024];
    static char bufB[16 * 1024];
    bool same = true;
    for (;;) {
        ssize_t na = read(fa, bufA, sizeof(bufA));
        ssize_t nb = read(fb, bufB, sizeof(bufB));
        if (na < 0 || nb < 0 || na != nb) {
            same = false;
            break;
        }
        if (na == 0) break;
        if (memcmp(bufA, bufB, static_cast<size_t>(na)) != 0) {
            same = false;
            break;
        }
    }
    close(fa);
    close(fb);
    return same;
}

// arm64 Linux/Android struct stat layout (asm-generic/stat.h):
//   st_mode at +16 (uint32_t), st_size at +48 (int64_t),
//   st_mtim.tv_sec at +88 (int64_t), st_mtim.tv_nsec at +96 (int64_t).
static philoader::FileStamp readFileStamp(const char* path) {
    philoader::FileStamp s{};
    alignas(16) unsigned char st[256];
    if (stat(path, st) != 0) return s;
    uint32_t mode = *reinterpret_cast<const uint32_t*>(st + 16);
    if ((mode & 0170000u) != 0100000u) return s;  // regular files only
    s.exists = true;
    s.size = *reinterpret_cast<const int64_t*>(st + 48);
    s.mtimeSec = *reinterpret_cast<const int64_t*>(st + 88);
    s.mtimeNsec = *reinterpret_cast<const int64_t*>(st + 96);
    return s;
}

// Modification time in seconds, or -1 if the file doesn't exist. arm64 struct stat: st_mtim at offset 88.
static long mtimeOf(const char* path) {
    alignas(16) unsigned char st[256];
    if (stat(path, st) != 0) return -1;
    return *reinterpret_cast<const long*>(st + 88);
}

// Pick whichever of two path templates (formatted with pkg) exists and is newer.
static bool newestOf(const char* pkg, const char* a, const char* b, char* out, size_t cap) {
    char pa[512], pb[512];
    snprintf(pa, sizeof(pa), a, pkg);
    snprintf(pb, sizeof(pb), b, pkg);
    long ta = mtimeOf(pa), tb = mtimeOf(pb);
    if (ta < 0 && tb < 0) return false;
    snprintf(out, cap, "%s", ta >= tb ? pa : pb);
    return true;
}

static constexpr int kEnoent = 2;  // asm-generic/errno-base.h

static philoader::MarkerLoadStatus loadImportMarker(const char* path, philoader::ImportMarker& out) {
    out = philoader::ImportMarker{};
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return (*__errno() == kEnoent) ? philoader::MARKER_MISSING : philoader::MARKER_ERROR;
    }
    char buf[512];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(buf) - 1) return philoader::MARKER_ERROR;
    buf[n] = '\0';
    return philoader::parseImportMarker(buf, static_cast<size_t>(n), out) ? philoader::MARKER_OK
                                                                          : philoader::MARKER_ERROR;
}

static bool saveImportMarker(const char* path, const philoader::ImportMarker& m) {
    char buf[512];
    size_t len = philoader::formatImportMarker(m, buf, sizeof(buf));
    if (len == 0) return false;
    char tmp[560];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    int fd = open(tmp, O_WRONLY_CREAT_TRUNC, 0600);
    if (fd < 0) return false;
    bool ok = writeAllFd(fd, buf, len);
    if (close(fd) != 0) ok = false;
    if (ok) ok = (rename(tmp, path) == 0);
    if (!ok) unlink(tmp);
    return ok;
}

// Save import: a PlayerPrefs file taken from the official app (adb backup, see import-save.ps1) is pushed to
//   /sdcard/Android/media/<pkg>/PhiMeMod/import/<pkg>.v2.playerprefs.xml  or
//   /sdcard/Android/data/<pkg>/files/PhiMeMod/import/<pkg>.v2.playerprefs.xml
// We put it in place before Unity reads its preferences. Existing saves must be backed up first; a recoverable
// pending marker is persisted BEFORE modifying the official save so read-only / duplicate candidates or marker
// write failures can never repeatedly overwrite newer player progress.
static void importSave(const char* pkg) {
    char candPath[philoader::kImportSlots][512];
    snprintf(candPath[0], sizeof(candPath[0]),
             "/sdcard/Android/media/%s/PhiMeMod/import/%s.v2.playerprefs.xml", pkg, pkg);
    snprintf(candPath[1], sizeof(candPath[1]),
             "/sdcard/Android/data/%s/files/PhiMeMod/import/%s.v2.playerprefs.xml", pkg, pkg);

    philoader::FileStamp cand[philoader::kImportSlots];
    cand[0] = readFileStamp(candPath[0]);
    cand[1] = readFileStamp(candPath[1]);
    if (!cand[0].exists && !cand[1].exists) return;

    char markerPath[512];
    snprintf(markerPath, sizeof(markerPath), "/data/data/%s/files/PhiMeMod/import.state", pkg);
    philoader::ImportMarker rawMarker{};
    philoader::MarkerLoadStatus mstat = loadImportMarker(markerPath, rawMarker);
    if (mstat == philoader::MARKER_ERROR) {
        LOGE("import: marker %s exists or failed to read (errno=%d); aborting import to protect official save",
             markerPath, *__errno());
        return;
    }
    bool hadMarker = (mstat == philoader::MARKER_OK);

    char dir[512], dst[512], bak[512];
    snprintf(dir, sizeof(dir), "/data/data/%s/shared_prefs", pkg);
    snprintf(dst, sizeof(dst), "%s/%s.v2.playerprefs.xml", dir, pkg);
    snprintf(bak, sizeof(bak), "/data/data/%s/files/PhiMeMod/playerprefs.before-import.xml", pkg);

    philoader::FileStamp dstStamp = readFileStamp(dst);
    philoader::ImportMarker prevMarker{};
    bool finalizePending = false;
    if (hadMarker && rawMarker.pending) {
        bool dstEqualsPending = false;
        if (dstStamp.exists) {
            for (int i = 0; i < philoader::kImportSlots; ++i) {
                if (cand[i].exists && cand[i].matches(rawMarker.handled[i]) && dstStamp.size == cand[i].size &&
                    filesIdentical(dst, candPath[i])) {
                    dstEqualsPending = true;
                    break;
                }
            }
        }
        philoader::resolvePendingImport(rawMarker, dstStamp, dstEqualsPending, prevMarker, finalizePending);
        if (finalizePending) {
            LOGI("import: previous pending import already modified %s; finalizing marker and retiring candidates", dst);
            if (!saveImportMarker(markerPath, prevMarker)) {
                LOGE("import: could not finalize marker %s (pending marker still protects save)", markerPath);
            }
            for (int i = 0; i < philoader::kImportSlots; ++i) {
                if (!cand[i].exists || !cand[i].matches(prevMarker.handled[i])) continue;
                char done[560];
                snprintf(done, sizeof(done), "%s.imported", candPath[i]);
                if (rename(candPath[i], done) == 0) {
                    LOGI("import: retired candidate %s -> %s", candPath[i], done);
                }
            }
        } else {
            LOGI("import: resuming interrupted pending import (destination unchanged)");
        }
    } else {
        prevMarker = rawMarker;
    }

    philoader::CandidateSelection sel = philoader::selectSaveCandidate(cand, prevMarker);
    for (int i = 0; i < philoader::kImportSlots; ++i) {
        if (sel.skippedByMarker[i]) {
            LOGI("import: skipping %s (matches completed import marker: size=%lld mtime=%lld.%09lld)",
                 candPath[i],
                 static_cast<long long>(cand[i].size),
                 static_cast<long long>(cand[i].mtimeSec),
                 static_cast<long long>(cand[i].mtimeNsec));
        }
    }
    if (sel.chosenIndex < 0) return;

    bool dstEqualsChosen = false;
    if (dstStamp.exists && dstStamp.size == cand[sel.chosenIndex].size) {
        dstEqualsChosen = filesIdentical(dst, candPath[sel.chosenIndex]);
    }

    philoader::ImportPlan plan = philoader::planSaveImport(cand, prevMarker, dstStamp.exists, dstEqualsChosen);
    const char* chosen = candPath[plan.chosenIndex];
    LOGI("import: selected %s (media=%d data=%d hadMarker=%d action=%u)",
         chosen, cand[0].exists ? 1 : 0, cand[1].exists ? 1 : 0,
         hadMarker ? 1 : 0, static_cast<unsigned>(plan.action));

    if (plan.action == philoader::IMPORT_NONE) return;

    bool wroteDst = false;
    if (plan.action == philoader::IMPORT_BACKUP_AND_COPY || plan.action == philoader::IMPORT_COPY_NO_BACKUP) {
        mkdir(dir, 0771);
        if (plan.action == philoader::IMPORT_BACKUP_AND_COPY) {
            if (!copyFile(dst, bak)) {
                LOGE("import: failed to back up existing save %s to %s; aborting import", dst, bak);
                return;
            }
            LOGI("import: previous save backed up to %s", bak);
        } else {
            LOGI("import: no existing destination save; importing directly to %s", dst);
        }

        // Persist pending state BEFORE modifying dst; if marker cannot be stored, abort without touching dst.
        philoader::ImportMarker pendingMarker = plan.nextMarker;
        pendingMarker.pending = true;
        pendingMarker.preDst = dstStamp;
        if (!saveImportMarker(markerPath, pendingMarker)) {
            LOGE("import: failed to persist pending marker %s; aborting before modifying %s", markerPath, dst);
            return;
        }

        if (!copyFile(chosen, dst)) {
            LOGE("import: failed to write %s from %s; rolling back pending marker", dst, chosen);
            if (hadMarker && !rawMarker.pending) {
                if (!saveImportMarker(markerPath, prevMarker)) {
                    LOGE("import: failed to restore previous marker %s", markerPath);
                }
            } else {
                unlink(markerPath);
            }
            return;
        }
        wroteDst = true;
    } else if (plan.action == philoader::IMPORT_SKIP_IDENTICAL_DST) {
        LOGI("import: %s is already identical to %s; preserving existing backup", chosen, dst);
    }

    bool markerSaved = saveImportMarker(markerPath, plan.nextMarker);
    if (!markerSaved) {
        LOGE("import: failed to finalize completion marker %s (pending=%d)", markerPath, wroteDst ? 1 : 0);
    }

    bool allRenamed = true;
    for (int i = 0; i < philoader::kImportSlots; ++i) {
        if (!plan.retire[i]) continue;
        char done[560];
        snprintf(done, sizeof(done), "%s.imported", candPath[i]);
        if (rename(candPath[i], done) == 0) {
            LOGI("import: retired candidate %s -> %s", candPath[i], done);
        } else {
            allRenamed = false;
            LOGE("import: could not rename %s (protected by marker=%d)", candPath[i],
                 (markerSaved || wroteDst) ? 1 : 0);
        }
    }

    if (plan.action == philoader::IMPORT_SKIP_IDENTICAL_DST) {
        LOGI("import: save already identical; retired candidates (allRenamed=%d marker=%d)",
             allRenamed ? 1 : 0, markerSaved ? 1 : 0);
    } else {
        LOGI("import: official save imported from %s (allRenamed=%d marker=%d)",
             chosen, allRenamed ? 1 : 0, markerSaved ? 1 : 0);
    }
}

static bool fdReadAt(void* ctx, uint64_t offset, uint8_t* dst, size_t len) {
    int fd = *static_cast<int*>(ctx);
    size_t done = 0;
    while (done < len) {
        ssize_t r = pread(fd, dst + done, len - done, static_cast<long>(offset + done));
        if (r <= 0) return false;
        done += static_cast<size_t>(r);
    }
    return true;
}

static bool verifySoFile(const char* path, pmverify::VerifyResult* out) {
    philoader::FileStamp st = readFileStamp(path);
    if (!st.exists || st.size < 64) {
        if (out) *out = pmverify::VerifyResult{pmverify::VERIFY_NOT_ELF, false, 0};
        return false;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (out) *out = pmverify::VerifyResult{pmverify::VERIFY_IO_ERR, false, 0};
        return false;
    }
    pmverify::VerifyResult r = pmverify::verifySharedObject(static_cast<uint64_t>(st.size), fdReadAt, &fd);
    close(fd);
    if (out) *out = r;
    return r.status == pmverify::VERIFY_OK;
}

static bool tryStageAndLoad(const char* src, const char* stage, const char* priv, const char* privPrev) {
    if (!copyFile(src, stage)) {
        LOGE("loader: failed to copy %s to %s", src, stage);
        return false;
    }
    pmverify::VerifyResult vr{};
    if (!verifySoFile(stage, &vr)) {
        LOGE("loader: rejecting incomplete/corrupt mod %s (verify status=%u trailer=%d)",
             src, static_cast<unsigned>(vr.status), vr.hasTrailer ? 1 : 0);
        unlink(stage);
        return false;
    }
    if (dlopen(stage, RTLD_NOW)) {
        philoader::FileStamp prevSt = readFileStamp(priv);
        if (prevSt.exists) rename(priv, privPrev);
        if (rename(stage, priv) != 0) unlink(stage);
        LOGI("loader: loaded pushed mod %s (trailer=%d)", src, vr.hasTrailer ? 1 : 0);
        return true;
    }
    LOGE("loader: pushed mod %s failed to load: %s", src, dlerror());
    unlink(stage);
    return false;
}

static bool tryExistingPriv(const char* path, const char* label) {
    philoader::FileStamp st = readFileStamp(path);
    if (!st.exists) return false;
    pmverify::VerifyResult vr{};
    if (!verifySoFile(path, &vr)) {
        LOGE("loader: fallback %s (%s) failed verification (status=%u)", label, path, static_cast<unsigned>(vr.status));
        return false;
    }
    if (dlopen(path, RTLD_NOW)) {
        LOGI("loader: loaded fallback %s (%s)", label, path);
        return true;
    }
    LOGE("loader: fallback %s (%s) failed dlopen: %s", label, path, dlerror());
    return false;
}

static void loadMod() {
    char pkg[256];
    if (packageName(pkg, sizeof(pkg))) {
        char dir[512], priv[512], privNext[512], privPrev[512];
        snprintf(dir, sizeof(dir), "/data/data/%s/files", pkg);
        mkdir(dir, 0700);
        snprintf(dir, sizeof(dir), "/data/data/%s/files/PhiMeMod", pkg);
        mkdir(dir, 0700);
        snprintf(priv, sizeof(priv), "%s/libPhiMeMod.so", dir);
        snprintf(privNext, sizeof(privNext), "%s/libPhiMeMod_next.so", dir);
        snprintf(privPrev, sizeof(privPrev), "%s/libPhiMeMod_prev.so", dir);
        importSave(pkg);  // needs files/PhiMeMod for the backup copy and marker, created just above

        // Update locations; the most recently modified file wins:
        //  Android/media/<pkg>/... : writable by file managers (e.g. MT) on every Android version
        //  Android/data/<pkg>/...  : where adb push.ps1 puts it
        char ext[512];
        if (newestOf(pkg, "/sdcard/Android/media/%s/PhiMeMod/libPhiMeMod.so",
                     "/sdcard/Android/data/%s/files/PhiMeMod/libPhiMeMod.so", ext, sizeof(ext))) {
            if (tryStageAndLoad(ext, privNext, priv, privPrev)) return;
            // External .so was incomplete or refused: fall back to previous external backup or last working private copy
            char extPrev[560];
            snprintf(extPrev, sizeof(extPrev), "%s.prev", ext);
            if (readFileStamp(extPrev).exists && tryStageAndLoad(extPrev, privNext, priv, privPrev)) return;
            if (tryExistingPriv(priv, "previous private mod")) return;
            if (tryExistingPriv(privPrev, "older private mod")) return;
        }
    }
    if (dlopen("libPhiMeMod.so", RTLD_NOW))
        LOGI("loader: loaded bundled mod");
    else
        LOGE("loader: no mod loaded: %s", dlerror());
}

// the mod asks for the JavaVM here (its system file picker needs JNI)
static void* g_vm = nullptr;
extern "C" __attribute__((visibility("default"))) void* PhiMe_JavaVM() { return g_vm; }

extern "C" __attribute__((visibility("default"))) int JNI_OnLoad(void* vm, void* reserved) {
    g_vm = vm;
    loadMod();
    void* orig = dlopen("libmain_orig.so", RTLD_NOW);
    if (!orig) {
        LOGE("loader: libmain_orig.so missing: %s", dlerror());
        return -1;
    }
    typedef int (*OnLoad)(void*, void*);
    OnLoad f = (OnLoad)dlsym(orig, "JNI_OnLoad");
    return f ? f(vm, reserved) : 0x00010006;  // JNI_VERSION_1_6
}
