// 一键更新 (Android): the player picks a new libPhiMeMod .so (any name, e.g. libPhiMeMod-v1.5.8-share.so); it is
// checked (a complete 64-bit ARM ELF shared library that is PhiMe: it exports PhiMe_Claim, passes ELF64 bounds and
// SHA-256 integrity trailer checks) and copied to <mod folder>/libPhiMeMod.so, the name the loader looks for
// (android/loader.cpp), via a .tmp + rename while keeping the previous working .so as .prev. The new build loads on
// the next start; 立即重启 closes the game for that (settings saved first).
// iOS has no such update: the dylib inside the signed app is the only code iOS lets the app load.
#include "mod.h"
#include "update_verify.h"

using namespace il2cpp;
using namespace unity;

// read by the updater from a picked file (1.5.9 and newer carry it)
extern "C" __attribute__((used, visibility("default"))) const char PhiMe_VersionTag[] = "PhiMeModVersion:" PM_VERSION;
#if !defined(__APPLE__)
// tells update_verify.h that this Android build MUST carry the 56-byte SHA-256 trailer (R3)
extern "C" __attribute__((used, visibility("default"))) const char PhiMe_TrailerTag[] = "PhiMeModTrailer:v1";
#endif

bool updateAvailable() {
#if defined(__APPLE__)
    return false;
#else
    return pickerAvailable();
#endif
}

#if !defined(__APPLE__)
static const char* findBytes(const char* h, size_t n, const char* needle) {
    size_t k = strlen(needle);
    for (size_t i = 0; i + k <= n; i++)
        if (h[i] == needle[0] && !memcmp(h + i, needle, k)) return h + i;
    return nullptr;
}

static bool fdReadAt(void* ctx, uint64_t offset, uint8_t* dst, size_t len) {
    int fd = *(int*)ctx;
    size_t done = 0;
    while (done < len) {
        ssize_t r = pread(fd, dst + done, len - done, (long)(offset + done));
        if (r <= 0) return false;
        done += (size_t)r;
    }
    return true;
}

static void restartNow() {
    LOG("update: closing the game for the new build");
    prefSave();
    _exit(0);
}

static void onPicked(int status, const char* path, const char* name) {
    const char* title = T("更新 mod", "Update the mod");
    if (status == 0) return;
    if (status < 0) {
        saveMessage(title, name && name[0] ? name : T("没能读取这个文件。", "Could not read that file."));
        return;
    }
    // Read, checked and copied in 1 MB pieces: since the April Fools pack a build is ~125 MB (the old 64 MB limit
    // refused every new .so, and a whole copy in memory is a lot for an old tablet)
    const int kChunk = 1 << 20, kTail = 64;
    const long kMin = 1024 * 1024, kMax = 512L * 1024 * 1024;
    char dst[600], tmp[620], prev[620];
    snprintf(dst, sizeof dst, "%s/libPhiMeMod.so", modFolderPath());
    snprintf(tmp, sizeof tmp, "%s.tmp", dst);
    snprintf(prev, sizeof prev, "%s.prev", dst);
    int fd = open(path, 0, 0);
    char* buf = fd >= 0 ? (char*)malloc((size_t)kChunk + kTail) : nullptr;
    int out = -1, tail = 0;
    long size = 0;
    bool ok = buf != nullptr, elf = false, phime = false, wrote = true;
    char ver[48] = "";
    // Stream SHA-256 over everything except the last kTrailerSize bytes, held in a sliding tail window.
    pmverify::Sha256 sha;
    sha.init();
    uint8_t shaTail[pmverify::kTrailerSize];
    size_t shaTailLen = 0;
    auto feedSha = [&](const uint8_t* data, size_t n) {
        if (n == 0) return;
        if (shaTailLen + n <= pmverify::kTrailerSize) {
            memcpy(shaTail + shaTailLen, data, n);
            shaTailLen += n;
            return;
        }
        size_t total = shaTailLen + n;
        size_t flush = total - pmverify::kTrailerSize;
        if (flush <= shaTailLen) {
            sha.update(shaTail, flush);
            size_t remTail = shaTailLen - flush;
            if (remTail) __builtin_memmove(shaTail, shaTail + flush, remTail);
            memcpy(shaTail + remTail, data, n);
            shaTailLen = remTail + n;
        } else {
            if (shaTailLen) sha.update(shaTail, shaTailLen);
            size_t fromData = flush - shaTailLen;
            sha.update(data, fromData);
            size_t keep = n - fromData;
            memcpy(shaTail, data + fromData, keep);
            shaTailLen = keep;
        }
    };
    // the version tag: the match followed by a digit (the search string itself is in the file too)
    auto findVersion = [&](const char* b, int n, bool last) {
        const char* end = b + n;
        for (const char* p = b; !ver[0] && (p = findBytes(p, (size_t)(end - p), "PhiMeModVersion:")); p += 16) {
            if (p + 16 >= end || p[16] < '0' || p[16] > '9') continue;
            if (!last && p + 16 + 41 > end) break;  // cut by the piece's end: the next piece has it whole
            int i = 0;
            while (i < 40 && p + 16 + i < end && p[16 + i] >= 0x20 && p[16 + i] < 0x7F) ver[i] = p[16 + i], i++;
            ver[i] = 0;
        }
    };
    while (ok) {
        ssize_t r = read(fd, buf + tail, (size_t)kChunk);
        if (r < 0) ok = false;
        if (r <= 0) break;
        if (!size) {
            // ELF, 64-bit, little endian, shared object, AArch64 (e_machine 183)
            const uint8_t* e = (const uint8_t*)buf;
            elf = r >= 64 && e[0] == 0x7F && e[1] == 'E' && e[2] == 'L' && e[3] == 'F' && e[4] == 2 && e[5] == 1 &&
                  e[16] == 3 && e[17] == 0 && e[18] == 183 && e[19] == 0;
            if (!elf) break;
            out = open(tmp, PM_O_REPLACE, 0644);
            wrote = out >= 0;
        }
        size += r;
        if (size > kMax) {
            ok = false;
            break;
        }
        for (ssize_t done = 0; wrote && done < r;) {
            ssize_t w = write(out, buf + tail + done, (size_t)(r - done));
            if (w <= 0) wrote = false;
            else done += w;
        }
        if (!wrote) break;
        feedSha((const uint8_t*)(buf + tail), (size_t)r);
        int n = tail + (int)r;
        if (!phime && findBytes(buf, (size_t)n, "PhiMe_Claim")) phime = true;
        findVersion(buf, n, false);
        tail = n < kTail ? n : kTail;
        __builtin_memmove(buf, buf + n - tail, (size_t)tail);
    }
    if (ok && wrote && tail) findVersion(buf, tail, true);
    if (fd >= 0) close(fd);
    if (out >= 0 && close(out) != 0) wrote = false;
    free(buf);
    unlink(path);  // (the picker's copy in the game's cache: 125 MB)
    if (size < kMin) ok = false;
    bool verified = false;
    pmverify::VerifyResult vr{};
    if (ok && wrote && elf && phime) {
        int vfd = open(tmp, 0, 0);
        if (vfd >= 0) {
            uint8_t digest[32];
            const uint8_t* pre = nullptr;
            pmverify::TrailerInfo tr{};
            if (shaTailLen == pmverify::kTrailerSize && pmverify::parseTrailer(shaTail, tr) &&
                tr.payloadLen + pmverify::kTrailerSize == (uint64_t)size) {
                sha.finish(digest);
                pre = digest;
            }
            vr = pmverify::verifySharedObject((uint64_t)size, fdReadAt, &vfd, pre);
            close(vfd);
            verified = (vr.status == pmverify::VERIFY_OK);
        }
    }
    phime = phime && ok;
    LOG("update: picked '%s' (%ld bytes): elf=%d phime=%d verified=%d(st=%u,tr=%d) version '%s'",
        name ? name : "?", size, elf, phime, verified, (unsigned)vr.status, vr.hasTrailer ? 1 : 0, ver);
    if ((!phime || !verified) && wrote) {
        unlink(tmp);
        saveMessage(title, (!ok || !verified) && elf
                               ? T("这个文件没有下载完整或已损坏，无法用于更新。请重新下载后再试。",
                                   "That file is incomplete or corrupted and cannot be used. Download it again and retry.")
                         : !elf ? T("这不是安卓的 .so 文件。请选 libPhiMeMod-v版本号-xxx.so。",
                                    "That is not an Android .so. Pick libPhiMeMod-v<version>-xxx.so.")
                                : T("这个 .so 不是 PhiMe。请选 libPhiMeMod-v版本号-xxx.so。",
                                    "That .so is not PhiMe. Pick libPhiMeMod-v<version>-xxx.so."));
        return;
    }
    bool backedUp = false;
    if (wrote) {
        int cur = open(dst, 0, 0);
        if (cur >= 0) {
            close(cur);
            backedUp = (rename(dst, prev) == 0);
            if (!backedUp) {
                unlink(tmp);
                LOG("update: aborting commit: could not back up previous %s to %s (errno=%d)", dst, prev, pm_errno());
                saveMessage(title, T("无法备份旧版 mod，已中止更新，原版本未改动。",
                                     "Could not back up the previous mod; update aborted and your existing build was kept."));
                return;
            }
        } else if (pm_errno() != PM_ENOENT) {
            unlink(tmp);
            LOG("update: aborting commit: could not inspect %s (errno=%d)", dst, pm_errno());
            saveMessage(title, T("无法检查现有 mod 文件，已中止更新，原版本未改动。",
                                 "Could not check the existing mod file; update aborted and your existing build was kept."));
            return;
        }
    }
    if (!wrote || rename(tmp, dst) != 0) {
        unlink(tmp);
        if (backedUp && rename(prev, dst) != 0) LOG("update: could not restore previous %s from %s", dst, prev);
        LOG("update: could not write %s", dst);
        char b[800];
        snprintf(b, sizeof b, T("没能写入 mod 文件夹（空间够吗？）：\n%s\n可以手动把文件改名为 libPhiMeMod.so 放进去。",
                                "Could not write to the mod folder (enough free space?):\n%s\nYou can rename the file to libPhiMeMod.so and put it there."),
                 saveFolderHint());
        saveMessage(title, b);
        return;
    }
    LOG("update: %s written (%s -> %s, prevBackup=%d, trailer=%d)", dst, PM_VERSION, ver[0] ? ver : "unknown",
        backedUp ? 1 : 0, vr.hasTrailer ? 1 : 0);
    // the old build keeps running until the process ends: playing on would look like the new version but not be it
    // (user, 1.5.76: a forced restart). One button, the card cannot be dismissed.
    static char body[400];
    snprintf(body, sizeof body,
             T("已经放好了：v%s → v%s\n需要重启才会用上新版本。点下面的按钮会关闭游戏，请再手动打开。",
               "Done: v%s -> v%s\nThe new version needs a restart. The button closes the game: open it again."),
             PM_VERSION, ver[0] ? ver : T("(未知版本)", "(unknown)"));
    SaveDialog d{};
    d.title = title;
    d.body = body;
    d.ok = T("关闭游戏", "Close the game");
    d.onOk = restartNow;
    d.modal = true;
    saveDialog(d);
}
#endif

void updatePick() {
#if defined(__APPLE__)
    saveMessage(T("更新 mod", "Update the mod"), T("iOS 不能热更新，请重新签名新版本的 ipa。", "iOS cannot update in place: sign the new ipa again."));
#else
    char copy[600] = "";
    if (!saveTempFile(copy, sizeof copy, "PhiMeUpdate", "update.so")) copy[0] = 0;
    if (pickerAvailable() && copy[0] && pickerOpen(PICK_ANY, copy, onPicked)) return;
    char b[700];
    snprintf(b, sizeof b, T("系统文件选择器打不开。可以把新的 .so 改名为 libPhiMeMod.so 放进：\n%s\n然后重启游戏。",
                            "The file picker could not open. Rename the new .so to libPhiMeMod.so, put it in:\n%s\nand restart the game."),
             saveFolderHint());
    saveMessage(T("更新 mod", "Update the mod"), b);
#endif
}
