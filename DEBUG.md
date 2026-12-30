# Dynamic injection initialization investigation

## Observations
- Android 13 arm64, Phigros 4.0.1.2, device PJ696HEY9DNRLFFQ.
- ZygiskFrida and Frida Module.load both load the library and run its constructor.
- Original build times out with `IL2CPP not found, mod disabled`.
- Frida can find libil2cpp exports and Assembly-CSharp.dll in the same process.

## Hypotheses
1. ROOT: dlopen RTLD_NOLOAD cannot see Unity's library from the injected library namespace. Supports: injected library is outside APK. Conflicts: not measured yet. Test: log dlerror from libHandle.
2. A required IL2CPP export is missing. Supports: resolveApi requires every export. Conflicts: basic exports exist. Test: log each unresolved symbol.
3. ready() cannot see the expected assembly or runtime is not ready. Supports: timeout conflates readiness with API resolution. Conflicts: Frida sees Assembly-CSharp.dll. Test: log entry to ready after API resolution.

## Experiments
- Add <=5 diagnostic lines to identify the failing stage, then restore diagnostic changes before implementing the fix.

- Diagnostic build: PID 13510 reports dlopen failure every 10 seconds after startup. Prior Frida experiment sees the module and exports; failure is at library handle acquisition, before API resolution.

## Root Cause
The externally injected library cannot acquire Unity's libil2cpp handle by soname in its linker namespace.

## Fix
Keep ordinary dlopen/dlsym first; on Android resolve the already-loaded module's ELF exports using dl_iterate_phdr as a namespace-independent fallback. Cache resolved APIs and distinguish resolution timeout from runtime readiness.

## Verification
- Device regression harness passed for SysV, GNU and combined hash tables; export addresses agree with dlsym, function calls and data reads succeed, undefined imports / missing symbols / missing modules return null.
- Rebuilt Android arm64 v1.0.1 with LLVM 22.1.8. Device PID 14152 reports `IL2CPP API resolved (loaded ELF)` and every init module flag equals 1.
- Device logs report `per-frame callback registered`, the v1.0.1 title line, and `savedata: first-run welcome shown`.
- This verifies initialization and UI setup; song gameplay and individual skin packs were not exercised.
- Original library was backed up before replacing the ZygiskFrida target. Configuration was unchanged. No APK was modified.
- SHA256 of final libPhiMeMod.so: 2AA4726FB708410B30D959CE853D28FC975C12854B5E49C4EAACD7CC42CA21A6.

## Upstream merge 2026-11-06
- Completed existing merge of cd74a1a (upstream v1.3.1), confirmed by fetching upstream.
- Resolved build_android.ps1 by retaining both realloc and dl_iterate_phdr; version set to 1.3.2 / 10302.
- Preserved Android loaded-ELF resolver and initialization timeout diagnostics alongside upstream changes.
- Android arm64 mod and loader built successfully; binary contains PhiMeMod v1.3.2.
- libPhiMeMod.so SHA256: AF53AD7B00EA262FD8580C5BB29C39EE1372115B32D5D973AE6BDE45DA8E6E27.
- Audio host test compiled: 32 self-contained cases passed; suite reports one failure because external Ogg fixtures (tests/data/PhiPack.zip) are absent. Full fixture-dependent audio/skin suites were not run.
- No Android device connected; runtime injection was not retested.
- No unresolved index entries; local changes pass diff whitespace check against upstream excluding unchanged third-party imports.
