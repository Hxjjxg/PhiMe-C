# Font bundles for 游戏字体改为衬线体 (src/gamelang.cpp): the game's own Text components switch to the UI serif, with
# PhiMeCJK-Regular as the fallback for CJK. Unity can only draw a font it imported itself on the device (a Font made
# from a file at runtime draws nothing there), so the fonts go in as an AssetBundle, made by
# tools\gamefont\make_gamefont.py from our sketch bundle + the game's own font layout (no Unity editor needed).
#   powershell -ExecutionPolicy Bypass -File build_gamefont.ps1
# Writes assets\gamefont\gamefont_source_{ios,android}.bundle (Source Serif 4, shareable) and, when
# assets\fonts\serif.local.txt names a font of your own, gamefont_local_{ios,android}.bundle. Not in git.
# Needs the sketch bundles (assets\sketch) and the game APK (..\game). Run again when a font changes.
$ErrorActionPreference = 'Stop'
$top = $PSScriptRoot
while ($top -and -not (Test-Path (Join-Path $top 'game'))) { $top = Split-Path $top -Parent }
if (-not $top) { throw 'game\ not found above this checkout' }
# the current game APK = the one .apk directly in game\ (older ones live in game\legacy\)
$apks = @(Get-ChildItem -LiteralPath (Join-Path $top 'game') -File -Filter '*.apk')
if ($apks.Count -ne 1) { throw "game\ must hold exactly one .apk (found $($apks.Count))" }
$gameApk = $apks[0].FullName
. (Join-Path $PSScriptRoot 'serif_font.ps1')
$fonts = Join-Path $PSScriptRoot 'assets\fonts'
$outDir = Join-Path $PSScriptRoot 'assets\gamefont'
New-Item -ItemType Directory -Force $outDir | Out-Null
$variants = [ordered]@{ source = (pmSerifFiles $fonts 'Source')[0] }
$local = pmSerifFiles $fonts 'Local'
if ($local[0] -ne $variants.source) { $variants.local = $local[0] }
foreach ($v in $variants.Keys) {
    foreach ($plat in 'ios', 'android') {
        $out = Join-Path $outDir "gamefont_${v}_$plat.bundle"
        & python -I (Join-Path $PSScriptRoot 'tools\gamefont\make_gamefont.py') (Join-Path $PSScriptRoot "assets\sketch\phisketch_$plat.bundle") `
            $gameApk (Join-Path $fonts $variants[$v]) (Join-Path $fonts 'PhiMeCJK-Regular.otf') $out
        if ($LASTEXITCODE -ne 0) { throw "font bundle failed: $out" }
    }
}
