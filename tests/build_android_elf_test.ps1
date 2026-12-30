param(
    [string]$NdkDir = "$env:LOCALAPPDATA\Android\Sdk\ndk\25.2.9519653",
    [string]$Serial = ""
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot
$out = Join-Path $root "out\android-elf-test"
New-Item -ItemType Directory -Force $out | Out-Null
$clang = Join-Path $NdkDir "toolchains\llvm\prebuilt\windows-x86_64\bin\aarch64-linux-android24-clang++.cmd"
if (-not (Test-Path $clang)) { throw "NDK compiler not found: $clang" }
$fixture = Join-Path $out "fixture.cpp"
@'
extern "C" int getpid();
extern "C" {
int phime_test_value() { return 42; }
int phime_test_data = 123;
int phime_test_import() { return getpid(); }
}
'@ | Set-Content -Encoding ascii $fixture
foreach ($kind in @("sysv", "gnu", "both")) {
    & $clang -shared -fPIC "-Wl,--hash-style=$kind" $fixture -o "$out\libphime-test-$kind.so"
    if ($LASTEXITCODE -ne 0) { throw "fixture build failed: $kind" }
}
& $clang -std=c++17 -fno-exceptions -fno-rtti -static-libstdc++ `
    "$PSScriptRoot\android_elf_test.cpp" -ldl -o "$out\android_elf_test"
if ($LASTEXITCODE -ne 0) { throw "test build failed" }
$adbArgs = @()
if ($Serial) { $adbArgs = @("-s", $Serial) }
$remote = "/data/local/tmp/phime-elf-test"
& adb @adbArgs shell mkdir -p $remote
if ($LASTEXITCODE -ne 0) { throw "remote mkdir failed" }
foreach ($file in @("android_elf_test", "libphime-test-sysv.so", "libphime-test-gnu.so", "libphime-test-both.so")) {
    & adb @adbArgs push "$out\$file" "$remote/$file"
    if ($LASTEXITCODE -ne 0) { throw "push failed: $file" }
}
& adb @adbArgs shell chmod 755 "$remote/android_elf_test"
if ($LASTEXITCODE -ne 0) { throw "chmod failed" }
& adb @adbArgs shell "$remote/android_elf_test" $remote
if ($LASTEXITCODE -ne 0) { throw "ELF regression test failed" }
