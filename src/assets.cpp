// Font files carried inside the mod (mod/assets/fonts), embedded with .incbin. The build scripts write
// pm_assets.h (PM_FONTS_DIR = that folder's absolute path) into their output folder.
//   the English UI: Source Serif 4 (Adobe, SIL OFL 1.1; -Serif Source, the shared builds), or a font of your own
//     named in assets/fonts/serif.local.txt (-Serif Local, see serif_font.ps1)
//   PhiMeCJK Regular / Bold   the CJK characters: Noto Sans SC 思源黑体 (SIL OFL 1.1), cut down by
//     assets/fonts/make_cjk_subset.py (Regular: GB2312 + JIS X 0208 + kana + the mod's characters; Bold: the
//     mod's own characters only, anything else is drawn as Regular + bold). The script can make LXGW WenKai too.
//   the hand-drawn HUD (sketch.cpp): LXGW Marker Gothic 霞鹜漫黑 (SIL OFL 1.1), assets/sketch/font, tracked in git
#include "mod.h"
#include "pm_assets.h"

#if defined(__APPLE__)
#define PM_ASM_SECT ".section __TEXT,__const\n"
#define PM_ASM_SYM(n) "_" n
#define PM_ASM_HIDE(n) ".private_extern _" n "\n"
#else
#define PM_ASM_SECT ".section .rodata.phime_fonts,\"a\"\n"
#define PM_ASM_SYM(n) n
#define PM_ASM_HIDE(n) ".hidden " n "\n"
#endif
#define PM_EMBED(name, file)                                                                                   \
    __asm__(PM_ASM_SECT ".p2align 4\n" ".globl " PM_ASM_SYM(#name) "\n" PM_ASM_HIDE(#name) PM_ASM_SYM(#name) ":\n" \
            ".incbin \"" PM_FONTS_DIR "/" file "\"\n" ".globl " PM_ASM_SYM(#name "_end") "\n"              \
            PM_ASM_HIDE(#name "_end") PM_ASM_SYM(#name "_end") ":\n" ".byte 0\n" ".text\n");

// the Latin font: chosen by the build scripts' -Serif (PM_SERIF_R / _B in pm_assets.h; older headers: Source Serif 4)
#ifndef PM_SERIF_R
#define PM_SERIF_R "SourceSerif4-Regular.ttf"
#define PM_SERIF_B "SourceSerif4-Bold.ttf"
#define PM_SERIF_NAME "Source Serif 4"
#endif
PM_EMBED(pm_font_serif_r, PM_SERIF_R)
PM_EMBED(pm_font_serif_b, PM_SERIF_B)
PM_EMBED(pm_font_cjk_r, "PhiMeCJK-Regular.otf")
PM_EMBED(pm_font_cjk_b, "PhiMeCJK-Bold.otf")

PM_EMBED(pm_font_marker, "../sketch/font/LXGWMarkerGothic-Regular.ttf")
extern "C" {
extern const unsigned char pm_font_marker[], pm_font_marker_end[];
extern const unsigned char pm_font_serif_r[], pm_font_serif_r_end[], pm_font_serif_b[], pm_font_serif_b_end[],
    pm_font_cjk_r[], pm_font_cjk_r_end[], pm_font_cjk_b[], pm_font_cjk_b_end[];
}

namespace unity {
bool embeddedFont(int which, const unsigned char** data, int* size, const char** name) {
    static const unsigned char* const b[] = {pm_font_serif_r, pm_font_serif_b, pm_font_cjk_r, pm_font_cjk_b};
    static const unsigned char* const e[] = {pm_font_serif_r_end, pm_font_serif_b_end, pm_font_cjk_r_end,
                                             pm_font_cjk_b_end};
    static const char* const n[] = {PM_SERIF_R, PM_SERIF_B,
                                    "PhiMeCJK-Regular.otf", "PhiMeCJK-Bold.otf"};
    if (which == 4) { *data=pm_font_marker; *size=(int)(pm_font_marker_end-pm_font_marker); *name="LXGWMarkerGothic-Regular.ttf"; return true; }
    if (which < 0 || which > 3) return false;
    *data = b[which];
    *size = (int)(e[which] - b[which]);
    *name = n[which];
    return *size > 1000;
}
const char* serifFontName() { return PM_SERIF_NAME; }
}  // namespace unity

// Each platform carries its own Unity shader bundle, independently of the font selection.
__asm__(PM_ASM_SECT ".p2align 4\n" ".globl " PM_ASM_SYM("pm_sketch_bundle") "\n"
        PM_ASM_HIDE("pm_sketch_bundle") PM_ASM_SYM("pm_sketch_bundle") ":\n"
        ".incbin \"" PM_SKETCH_BUNDLE "\"\n"
        ".globl " PM_ASM_SYM("pm_sketch_bundle_end") "\n" PM_ASM_HIDE("pm_sketch_bundle_end")
        PM_ASM_SYM("pm_sketch_bundle_end") ":\n" ".byte 0\n" ".text\n");
extern "C" {
extern const uint8_t pm_sketch_bundle[], pm_sketch_bundle_end[];
}
const uint8_t* sketchBundle(size_t* n) {
    *n = (size_t)(pm_sketch_bundle_end - pm_sketch_bundle);
    return pm_sketch_bundle;
}

// The game texts' serif (游戏字体改为衬线体, gamelang.cpp): build_gamefont.ps1 makes it per platform and serif choice.
#ifdef PM_GAMEFONT_BUNDLE
__asm__(PM_ASM_SECT ".p2align 4\n" ".globl " PM_ASM_SYM("pm_gamefont_bundle") "\n"
        PM_ASM_HIDE("pm_gamefont_bundle") PM_ASM_SYM("pm_gamefont_bundle") ":\n"
        ".incbin \"" PM_GAMEFONT_BUNDLE "\"\n"
        ".globl " PM_ASM_SYM("pm_gamefont_bundle_end") "\n" PM_ASM_HIDE("pm_gamefont_bundle_end")
        PM_ASM_SYM("pm_gamefont_bundle_end") ":\n" ".byte 0\n" ".text\n");
extern "C" {
extern const uint8_t pm_gamefont_bundle[], pm_gamefont_bundle_end[];
}
const uint8_t* gameFontBundle(size_t* n) {
    *n = (size_t)(pm_gamefont_bundle_end - pm_gamefont_bundle);
    return pm_gamefont_bundle;
}
#else
const uint8_t* gameFontBundle(size_t* n) {
    *n = 0;
    return nullptr;
}
#endif

// 冰冰冰模式 (egg.cpp): Petrichor's main line + the 冰 sounds, tools/egg/make_egg.py (not in git; absent = no egg)
#ifdef PM_EGG_DATA
__asm__(PM_ASM_SECT ".p2align 4\n" ".globl " PM_ASM_SYM("pm_egg_data") "\n"
        PM_ASM_HIDE("pm_egg_data") PM_ASM_SYM("pm_egg_data") ":\n"
        ".incbin \"" PM_EGG_DATA "\"\n"
        ".globl " PM_ASM_SYM("pm_egg_data_end") "\n" PM_ASM_HIDE("pm_egg_data_end")
        PM_ASM_SYM("pm_egg_data_end") ":\n" ".byte 0\n" ".text\n");
extern "C" {
extern const uint8_t pm_egg_data[], pm_egg_data_end[];
}
const uint8_t* eggData(size_t* n) {
    *n = (size_t)(pm_egg_data_end - pm_egg_data);
    return pm_egg_data;
}
#else
const uint8_t* eggData(size_t* n) {
    *n = 0;
    return nullptr;
}
#endif
// 愚人节曲包 (aprilfool.cpp): the April Fools charts, music and covers, one zip (tools/aprilfool/make_pack.py ->
// assets/aprilfool/aprilfool.zip, not in git; absent = no AprilFool chapter)
#ifdef PM_APRILFOOL
__asm__(PM_ASM_SECT ".p2align 4\n" ".globl " PM_ASM_SYM("pm_aprilfool") "\n"
        PM_ASM_HIDE("pm_aprilfool") PM_ASM_SYM("pm_aprilfool") ":\n"
        ".incbin \"" PM_APRILFOOL "\"\n"
        ".globl " PM_ASM_SYM("pm_aprilfool_end") "\n" PM_ASM_HIDE("pm_aprilfool_end")
        PM_ASM_SYM("pm_aprilfool_end") ":\n" ".byte 0\n" ".text\n");
extern "C" {
extern const uint8_t pm_aprilfool[], pm_aprilfool_end[];
}
const uint8_t* aprilfoolPack(size_t* n) {
    *n = (size_t)(pm_aprilfool_end - pm_aprilfool);
    return pm_aprilfool;
}
#else
const uint8_t* aprilfoolPack(size_t* n) {
    *n = 0;
    return nullptr;
}
#endif
// 删除曲目曲包 (aprilfool.cpp, its second chapter): tools/aprilfool/make_removed.py -> assets/removed/removed.zip
// (not in git; absent = no Removed chapter)
#ifdef PM_REMOVED
__asm__(PM_ASM_SECT ".p2align 4\n" ".globl " PM_ASM_SYM("pm_removed") "\n"
        PM_ASM_HIDE("pm_removed") PM_ASM_SYM("pm_removed") ":\n"
        ".incbin \"" PM_REMOVED "\"\n"
        ".globl " PM_ASM_SYM("pm_removed_end") "\n" PM_ASM_HIDE("pm_removed_end")
        PM_ASM_SYM("pm_removed_end") ":\n" ".byte 0\n" ".text\n");
extern "C" {
extern const uint8_t pm_removed[], pm_removed_end[];
}
const uint8_t* removedPack(size_t* n) {
    *n = (size_t)(pm_removed_end - pm_removed);
    return pm_removed;
}
#else
const uint8_t* removedPack(size_t* n) {
    *n = 0;
    return nullptr;
}
#endif
// its result screen music (assets/egg/result_bgm.ogg, not in git; Shikana鹿奈's, used with permission since 2026-11-26)
#ifdef PM_EGG_BGM
__asm__(PM_ASM_SECT ".p2align 4\n" ".globl " PM_ASM_SYM("pm_egg_bgm") "\n"
        PM_ASM_HIDE("pm_egg_bgm") PM_ASM_SYM("pm_egg_bgm") ":\n"
        ".incbin \"" PM_EGG_BGM "\"\n"
        ".globl " PM_ASM_SYM("pm_egg_bgm_end") "\n" PM_ASM_HIDE("pm_egg_bgm_end")
        PM_ASM_SYM("pm_egg_bgm_end") ":\n" ".byte 0\n" ".text\n");
extern "C" {
extern const uint8_t pm_egg_bgm[], pm_egg_bgm_end[];
}
const uint8_t* eggBgm(size_t* n) {
    *n = (size_t)(pm_egg_bgm_end - pm_egg_bgm);
    return pm_egg_bgm;
}
#else
const uint8_t* eggBgm(size_t* n) {
    *n = 0;
    return nullptr;
}
#endif
