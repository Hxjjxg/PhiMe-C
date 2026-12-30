# Packages one PhiMe version twice, into <PhiMe root>\releases\PhiMe-v<version>\ (the original game packages come
# from <PhiMe root>\game\):
#   share-SourceSerif4\   Source Serif 4 (SIL OFL): the one to hand out
#   private-<font>\       your own font from assets/fonts/serif.local.txt (see serif_font.ps1): keep it to yourself
#                         unless its license allows sharing (skipped when there is no such font)
# each with Phigros-PhiMe-v<ver>-<tag>.ipa / .apk and PhiMeMod-v<ver>-<tag>.dylib / libPhiMeMod-v<ver>-<tag>.so.
# The private set is built last, so mod\out ends up with your font (the everyday builds).
#   powershell -ExecutionPolicy Bypass -File mod\release_pack.ps1 [-Ipa x.ipa] [-Apk x.apk] [-OutDir dir]
param(
  [string]$Ipa = "",
  [string]$Apk = "",
  [string]$OutDir = ""
)
$ErrorActionPreference = "Stop"
$modRoot = $PSScriptRoot
# 冰冰冰模式: everyday builds carry Apple's 🧊 (egg.bin); a release takes assets\egg\egg_public.bin (Twemoji's ice
# cube, CC BY 4.0, credited in 关于). Both carry Shikana鹿奈's result music (permission given 2026-11-26, credited in
# 关于) (serif_font.ps1 pmEggDefine reads this)
$env:PM_EGG_PUBLIC = "1"
# 更新日志 (src/changelog.cpp): release builds show what changed since the player's last version (main 1.5 only)
$env:PM_RELEASE = "1"
# the PhiMe root: the first folder up from this checkout (mod\ or a worktree under work\) that has game\
$top = Split-Path $modRoot
while ($top -and -not (Test-Path (Join-Path $top "game"))) { $top = Split-Path $top -Parent }
if (-not $top) { throw "the PhiMe root (with game\) was not found above $modRoot" }
# the current game = the one .ipa / .apk directly in game\ (older ones live in game\legacy\); names change per version
function gamePackage([string]$ext) {
  $f = @(Get-ChildItem -LiteralPath (Join-Path $top "game") -File -Filter "*.$ext")
  if ($f.Count -ne 1) { throw "game\ must hold exactly one .$ext (found $($f.Count)); older ones go in game\legacy\" }
  return $f[0].FullName
}
if (-not $Ipa) { $Ipa = gamePackage "ipa" }
if (-not $Apk) { $Apk = gamePackage "apk" }
Write-Host "game packages: $Ipa, $Apk"
$modH = [IO.File]::ReadAllText((Join-Path $modRoot "src\mod.h"))
if ($modH -notmatch '#define PM_VERSION "([^"]+)"') { throw "PM_VERSION not found in mod.h" }
$ver = $matches[1]
if (-not $OutDir) { $OutDir = Join-Path $top "releases\PhiMe-v$ver" }

. (Join-Path $modRoot "serif_font.ps1")
$fontsDir = (Join-Path $modRoot "assets\fonts").Replace('\', '/')
$local = pmSerifFiles $fontsDir "Local"
$kinds = @(@{ Serif = "Source"; Tag = "share"; Dir = "share-SourceSerif4" })
if ($local[0] -ne "SourceSerif4-Regular.ttf") {
  $name = ($local[2] -replace '[^A-Za-z0-9]', '')
  $kinds += @{ Serif = "Local"; Tag = "private-$name"; Dir = "private-$name" }
}
foreach ($k in $kinds) {
  $dir = Join-Path $OutDir $k.Dir
  New-Item -ItemType Directory -Force $dir | Out-Null
  Write-Host "=== $($k.Dir) ==="
  $ipaOut = Join-Path $dir "Phigros-PhiMe-v$ver-$($k.Tag).ipa"
  & powershell -ExecutionPolicy Bypass -File (Join-Path $modRoot "ios\package_ipa.ps1") -Ipa $Ipa -Out $ipaOut -Serif $k.Serif
  if ($LASTEXITCODE -ne 0) { throw "ipa ($($k.Serif)) failed" }
  Copy-Item (Join-Path $modRoot "out\PhiMeMod.dylib") (Join-Path $dir "PhiMeMod-v$ver-$($k.Tag).dylib") -Force
  $apkOut = Join-Path $dir "Phigros-PhiMe-v$ver-$($k.Tag).apk"
  & powershell -ExecutionPolicy Bypass -File (Join-Path $modRoot "android\repack.ps1") -Apk $Apk -Out $apkOut -Serif $k.Serif
  if ($LASTEXITCODE -ne 0) { throw "apk ($($k.Serif)) failed" }
  Copy-Item (Join-Path $modRoot "out\android\libPhiMeMod.so") (Join-Path $dir "libPhiMeMod-v$ver-$($k.Tag).so") -Force
}
# the install guide of the last packaged version, in every folder
$guide = Get-ChildItem $top -Directory -Filter "PhiMe-v*" | Where-Object { $_.FullName -ne $OutDir } |
  Sort-Object LastWriteTime | ForEach-Object { Get-ChildItem $_.FullName -Filter *.txt } | Select-Object -Last 1
if ($guide) { foreach ($k in $kinds) { Copy-Item $guide.FullName (Join-Path $OutDir $k.Dir) -Force } }
Write-Host "packaged v$ver into $OutDir"
Get-ChildItem $OutDir -Recurse -File | ForEach-Object { "{0,14:N0}  {1}" -f $_.Length, $_.FullName.Substring($OutDir.Length + 1) }
