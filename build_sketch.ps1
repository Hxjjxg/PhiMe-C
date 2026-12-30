# Stage the shared Unity project read-only, then use the shader source versioned with the mod.
# Run from any checkout (mod\ or a worktree under work\). Does not write projects\sketchshaders\.
param([string]$ProjectPath = (Join-Path $PSScriptRoot 'out\sketch-project'))
$ErrorActionPreference = 'Stop'
# the PhiMe root: the first folder up from this checkout that has projects\sketchshaders
$top = $PSScriptRoot
while ($top -and -not (Test-Path (Join-Path $top 'projects\sketchshaders'))) { $top = Split-Path $top -Parent }
if (-not $top) { throw 'projects\sketchshaders not found above this checkout' }
$source = Join-Path $top 'projects\sketchshaders'
$project = [IO.Path]::GetFullPath($ProjectPath)
$outRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot 'out')) + [IO.Path]::DirectorySeparatorChar
if (-not $project.StartsWith($outRoot, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The staged Unity project must be inside this checkout out directory.'
}
New-Item -ItemType Directory -Force $project | Out-Null
foreach ($name in 'Assets','Packages','ProjectSettings') {
    $dest = Join-Path $project $name
    New-Item -ItemType Directory -Force $dest | Out-Null
    Copy-Item -Path (Join-Path $source "$name\*") -Destination $dest -Recurse -Force
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\sketch\SketchNoise.shader') -Destination (Join-Path $project 'Assets\Sketch\Shaders\SketchNoise.shader') -Force
$log = Join-Path $PSScriptRoot 'out\sketch-bundles.log'
$p = Start-Process 'E:\Unity\Editors\2022.3.62f2\Editor\Unity.exe' -WindowStyle Hidden -PassThru -Wait -ArgumentList @(
    '-batchmode','-quit','-projectPath',('"' + $project + '"'),'-executeMethod','SketchTools.BuildBundles','-logFile',('"' + $log + '"'))
if ($p.ExitCode -ne 0 -or (Select-String -LiteralPath $log -Pattern 'Shader error|error CS\d+' -Quiet)) {
    throw "Shader bundle build failed; see $log"
}
$bundles = Join-Path (Split-Path $project -Parent) 'mod\assets\sketch'
foreach ($name in 'ios','android') {
    $file = "phisketch_$name.bundle"
    Copy-Item -LiteralPath (Join-Path $bundles $file) -Destination (Join-Path $PSScriptRoot "assets\sketch\$file") -Force
    Write-Host "built $file ($((Get-Item (Join-Path $PSScriptRoot "assets\sketch\$file")).Length) bytes)"
}
