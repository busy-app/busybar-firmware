#pragma once

#include <gui/scene_manager.h>

typedef enum {
    SceneIdMain,

    SceneIdMatter,
    SceneIdMatterPairing,

    SceneIdMatterCommissionStart,
    SceneIdMatterCommissionDone,
    SceneIdMatterCommissionFail,

    SceneIdHomeAssistant,
    SceneIdHomeAssistantGuide,
    SceneIdHomeAssistantTokens,
    SceneIdHomeAssistantRevoke,

    SceneIdWrecked,

    SceneIdsCount,
} SceneId;

extern const Scene* const smart_home_scenes[SceneIdsCount];
