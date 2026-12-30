# Shared by build_ios.ps1 / build_android.ps1: pm_assets.h, with the Latin UI font chosen by -Serif.
#   Local:  a font of your own, named in assets/fonts/serif.local.txt (not in the repo): three lines, the Regular
#           file, the Bold file, the font's display name. For your own builds; mind its license before sharing.
#           Without that file (or its fonts): Source Serif 4.
#   Source: SourceSerif4-Regular.ttf / -Bold.ttf (SIL OFL 1.1): the builds that are shared.
function pmSerifFiles([string]$fontsDir, [string]$serif) {
  $source = @("SourceSerif4-Regular.ttf", "SourceSerif4-Bold.ttf", "Source Serif 4")
  if ($serif -ne "Local") { return $source }
  $cfg = "$fontsDir/serif.local.txt"
  if (-not (Test-Path $cfg)) { return $source }
  $l = @(Get-Content -Encoding UTF8 $cfg | ForEach-Object { $_.Trim() } | Where-Object { $_ })
  if ($l.Count -lt 3 -or -not (Test-Path "$fontsDir/$($l[0])") -or -not (Test-Path "$fontsDir/$($l[1])")) {
    Write-Host "serif.local.txt incomplete or its fonts missing: building with Source Serif 4"
    return $source
  }
  return @($l[0], $l[1], $l[2])
}
# the font bundle of the game's texts (游戏字体改为衬线体) for this serif choice: build_gamefont.ps1 makes them
function pmGameFontDefine([string]$root, [string]$fontsDir, [string]$serif, [string]$plat) {
  $f = pmSerifFiles $fontsDir $serif
  $v = if ($f[0] -eq "SourceSerif4-Regular.ttf") { "source" } else { "local" }
  $b = (Join-Path $root "assets\gamefont\gamefont_${v}_$plat.bundle").Replace('\', '/')
  if (-not (Test-Path -LiteralPath $b)) { throw "game font bundle missing: $b (run build_gamefont.ps1)" }
  return "#define PM_GAMEFONT_BUNDLE `"$b`"`n"
}
# 愚人节曲包 (src/aprilfool.cpp): assets\aprilfool\aprilfool.zip from tools\aprilfool\make_pack.py, not in git;
# without it the AprilFool chapter is left out. Released builds carry it too (the user's choice, 2026-11-21).
function pmAprilFoolDefine([string]$root) {
  $z = (Join-Path $root "assets\aprilfool\aprilfool.zip").Replace('\', '/')
  if (-not (Test-Path -LiteralPath $z)) { Write-Host "aprilfool.zip missing: the AprilFool chapter is left out"; return "" }
  Write-Host ("aprilfool pack: embedded ({0:N1} MB)" -f ((Get-Item -LiteralPath $z).Length / 1MB))
  $d = "#define PM_APRILFOOL `"$z`"`n"
  # 删除曲目曲包 (the same module): assets\removed\removed.zip from tools\aprilfool\make_removed.py, not in git
  $r = (Join-Path $root "assets\removed\removed.zip").Replace('\', '/')
  if (Test-Path -LiteralPath $r) {
    Write-Host ("removed pack: embedded ({0:N1} MB)" -f ((Get-Item -LiteralPath $r).Length / 1MB))
    $d += "#define PM_REMOVED `"$r`"`n"
  } else { Write-Host "removed.zip missing: the Removed chapter is left out" }
  return $d
}
# 更新日志 (src/changelog.cpp): only release builds ($env:PM_RELEASE = 1, set by release_pack.ps1) show it
function pmReleaseDefine() {
  if ($env:PM_RELEASE -ne "1") { return "" }
  Write-Host "release build: changelog on"
  return "#define PM_RELEASE 1`n"
}
# 冰冰冰模式 (src/egg.cpp): assets\egg\egg.bin from tools\egg\make_egg.py, not in git; without it the egg is left out
function pmEggDefine([string]$root) {
  # releases ($env:PM_EGG_PUBLIC = 1, set by release_pack.ps1): egg_public.bin (Twemoji's ice cube, CC BY); everyday
  # builds: egg.bin (Apple's ice cube, may not be released). Both: assets/egg/result_bgm.ogg = Shikana鹿奈's music
  # (BV12Jnb6yEzp), used with the author's permission since 2026-11-26 (media\funnykeys\result_bgm\permission-*.png)
  $public = $env:PM_EGG_PUBLIC -eq "1"
  $b = (Join-Path $root ("assets\egg\" + $(if ($public) { "egg_public.bin" } else { "egg.bin" }))).Replace('\', '/')
  if (-not (Test-Path -LiteralPath $b)) {
    if ($public) { throw "assets\egg\egg_public.bin missing (release build): make it with tools\egg\make_egg.py and twemoji_ice.png" }
    Write-Host "egg.bin missing: the easter egg is left out"; return ""
  }
  $d = "#define PM_EGG_DATA `"$b`"`n"
  $m = (Join-Path $root "assets\egg\result_bgm.ogg").Replace('\', '/')
  if ($public) { Write-Host "egg: release data (Twemoji ice)" }
  if (Test-Path -LiteralPath $m) { Write-Host "egg result music: embedded"; $d += "#define PM_EGG_BGM `"$m`"`n" }
  elseif ($public) { throw "assets\egg\result_bgm.ogg missing (release build)" }
  return $d
}
function pmAssetsHeader([string]$fontsDir, [string]$serif) {
  $f = pmSerifFiles $fontsDir $serif
  Write-Host "serif font: $($f[2])"
  return "#pragma once`n#define PM_FONTS_DIR `"$fontsDir`"`n#define PM_SERIF_R `"$($f[0])`"`n#define PM_SERIF_B `"$($f[1])`"`n#define PM_SERIF_NAME `"$($f[2])`"`n"
}
