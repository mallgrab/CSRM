#pragma once

#include <stddef.h>
#include <stdint.h>

struct NLInGameState;
struct NLPage;
struct NLPlayerCameraRig;
struct NLTransform;
struct NLComponent;
struct NLEntity;

namespace lan {
constexpr size_t interpolateBoneSlot = 0xCDD578;
constexpr size_t animationPredictionSlot = 0x595928; // coregame
using InterpolateBone = void (*)(const void*, NLTransform*, unsigned, float);
using CorrectedRender = void (*)(NLInGameState*, const uint32_t*, void (*)(NLInGameState*, const uint32_t*),
                                 NLPlayerCameraRig*, float);
bool suppressFallCameraOffset(float& remaining, bool falling, bool useNativeOffset, float deltaTime);
void renderWithCameraOverride(bool suppress, CorrectedRender render, NLInGameState* state, const uint32_t* action,
                              void (*update)(NLInGameState*, const uint32_t*), NLPlayerCameraRig* camera, float deltaTime);
void installPredictionWorkarounds(bool (*ownsComponent)(void*));
void installCameraStateReplication(InterpolateBone interpolate);
bool validateAnimationPrediction();
void setLanAnimationPrediction(NLComponent* state, bool enabled);
void resumeLanAnimationPrediction(NLEntity* avatar);
void loadLanPage(NLPage* page);
}
