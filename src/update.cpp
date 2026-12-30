// 一键更新 (Android): the player picks a new libPhiMeMod .so (any name, e.g. libPhiMeMod-v1.5.8-share.so); it is
// checked (a 64-bit ARM ELF shared library that is PhiMe: it exports PhiMe_Claim) and copied to
// <mod folder>/libPhiMeMod.so, the name the loader looks for (android/loader.cpp), via a .tmp + rename. The new
// build loads on the next start; 立即重启 closes the game for that (settings saved first).
// iOS has no such update: the dylib inside the signed app is the only code iOS lets the app load.
#include "mod.h"

using namespace il2cpp;
using namespace unity;

// read by the updater from a picked file (1.5.9 and newer carry it)
extern "C" __attribute__((used, visibility("default"))) const char PhiMe_VersionTag[] = "PhiMeModVersion:" PM_VERSION;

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
    int fd = open(path, 0, 0);
    long size = fd >= 0 ? lseek(fd, 0, 2) : -1;
    char* buf = size >= 1024 * 1024 && size <= 64L * 1024 * 1024 ? (char*)malloc((size_t)size) : nullptr;
    bool ok = false;
    if (buf) {
        lseek(fd, 0, 0);
        long got = 0;
        while (got < size) {
            ssize_t r = read(fd, buf + got, (size_t)(size - got));
            if (r <= 0) break;
            got += r;
        }
        ok = got == size;
    }
    if (fd >= 0) close(fd);
    // ELF, 64-bit, little endian, shared object, AArch64 (e_machine 183)
    const uint8_t* e = (const uint8_t*)buf;
    bool elf = ok && e[0] == 0x7F && e[1] == 'E' && e[2] == 'L' && e[3] == 'F' && e[4] == 2 && e[5] == 1 &&
               e[16] == 3 && e[17] == 0 && e[18] == 183 && e[19] == 0;
    bool phime = elf && findBytes(buf, (size_t)size, "PhiMe_Claim");
    char ver[48] = "";
    if (phime) {
        // the tag is the match followed by a digit (the search string itself is in the file too)
        const char* v = nullptr;
        for (const char* p = buf; (p = findBytes(p, (size_t)(buf + size - p), "PhiMeModVersion:")); p += 16)
            if (p + 16 < buf + size && p[16] >= '0' && p[16] <= '9') {
                v = p;
                break;
            }
        if (v) {
            v += 16;
            int i = 0;
            while (i < 40 && v + i < buf + size && v[i] >= 0x20 && v[i] < 0x7F) ver[i] = v[i], i++;
            ver[i] = 0;
        }
    }
    LOG("update: picked '%s' (%ld bytes): elf=%d phime=%d version '%s'", name ? name : "?", size, elf, phime, ver);
    if (!phime) {
        free(buf);
        saveMessage(title, !ok ? T("这个文件读不出来，或者大小不对（应该是 3～4 MB 的 .so）。",
                                   "That file could not be read, or its size is wrong (a 3 - 4 MB .so is expected).")
                         : !elf ? T("这不是安卓的 .so 文件。请选 libPhiMeMod-v版本号-xxx.so。",
                                    "That is not an Android .so. Pick libPhiMeMod-v<version>-xxx.so.")
                                : T("这个 .so 不是 PhiMe。请选 libPhiMeMod-v版本号-xxx.so。",
                                    "That .so is not PhiMe. Pick libPhiMeMod-v<version>-xxx.so."));
        return;
    }
    char dst[600], tmp[620];
    snprintf(dst, sizeof dst, "%s/libPhiMeMod.so", modFolderPath());
    snprintf(tmp, sizeof tmp, "%s.tmp", dst);
    int out = open(tmp, PM_O_REPLACE, 0644);
    bool wrote = out >= 0 && write(out, buf, (size_t)size) == (ssize_t)size;
    if (out >= 0) close(out);
    free(buf);
    if (!wrote || rename(tmp, dst) != 0) {
        unlink(tmp);
        LOG("update: could not write %s", dst);
        char b[800];
        snprintf(b, sizeof b, T("没能写入 mod 文件夹：\n%s\n可以手动把文件改名为 libPhiMeMod.so 放进去。",
                                "Could not write to the mod folder:\n%s\nYou can rename the file to libPhiMeMod.so and put it there."),
                 saveFolderHint());
        saveMessage(title, b);
        return;
    }
    LOG("update: %s written (%s -> %s)", dst, PM_VERSION, ver[0] ? ver : "unknown");
    static char body[400];
    snprintf(body, sizeof body,
             T("已经放好了：v%s → v%s\n彻底关闭游戏后再打开就会用上新版本。", "Done: v%s -> v%s\nIt loads the next time the game starts."),
             PM_VERSION, ver[0] ? ver : T("(未知版本)", "(unknown)"));
    SaveDialog d{};
    d.title = title;
    d.body = body;
    d.cancel = T("稍后", "Later");
    d.ok = T("立即重启", "Restart now");
    d.onOk = restartNow;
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
