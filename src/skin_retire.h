// Pure, freestanding resource retirement & library guard helpers for skin.cpp and skinsound.cpp (R4, C2, C3).
#pragma once
#if defined(PM_HOST_TEST) || defined(CORE_HOST_TEST)
#include <stddef.h>
#include <stdint.h>
#else
#include "platform.h"
#endif

namespace pmskin {

// R4: Never mutate skins/index.txt or allocate new pack IDs unless the existing index was loaded completely.
inline bool libCanMutate(bool indexLoaded) { return indexLoaded; }

// C2: Pure eligibility check for freeing a retired hit sound (NativeAudioPointer / AudioClip).
// Never unload a pointer or clip still referenced by any SEPlayer table entry.
// Free only when no level/preview is running after leaving the scene (or two scene generations later).
inline bool soundCanRelease(uint32_t curGen, int curScene, bool levelRunning,
                            uint32_t retiredGen, int retiredScene, bool retiredInLevel,
                            bool referencedInTable) {
    if (referencedInTable) return false;
    uint32_t genDelta = curGen - retiredGen;
    if (!levelRunning && curScene != retiredScene) return true;
    if (!levelRunning && !retiredInLevel && genDelta >= 1u) return true;
    if (genDelta >= 2u) return true;
    return false;
}

// C3: Immediate destruction of a skin pack's textures/sprites is only safe when no renderer, Image,
// prefab/template or shared panel preview in the current scene can hold them. Otherwise defer to scene change.
inline bool packMustDeferDestroy(bool usedInCurrentScene, bool levelAlive, bool settingAlive,
                                 bool sharedPreviewActive, bool allHoldersProvenRestored) {
    if (usedInCurrentScene || levelAlive || settingAlive || sharedPreviewActive) return true;
    return !allHoldersProvenRestored;
}

inline bool retiredAssetCanFlush(int curScene, int retiredScene) {
    return curScene != retiredScene;
}

}  // namespace pmskin
