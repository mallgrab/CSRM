#include "MultiplayerInternal.h"

namespace lan {

constexpr size_t updateTarget = 0x543880;

void updateInputTarget(NLEntity* avatar, const NLCharacterInputFrame* frame)
{
    NLTargetSelector* selector = (NLTargetSelector*)componentWithTable(avatar, image + 0xD82698);

    if (!selector)
        return;

    // Northlight's input quaternion is wxyz; its SIMD transform is xyzw.
    // Only the camera presentation pass does this in the campaign, and it
    // only visits the server character manager's primary player.
    const float* q = frame->cameraRotation;

    if (!validRotation(q) || !validPosition(frame->cameraPosition))
        return;

    selector->camera = {{q[1], q[2], q[3], q[0]},
                        {frame->cameraPosition[0], frame->cameraPosition[1], frame->cameraPosition[2], 0}};

    callStateMethod(updateTarget, selector);
}

void readServerInput(NLGameServerController* controller, void* buffer)
{
    readReplayServerInput(controller, buffer);
    if (controller->publishedInput && controller->base.avatarID) {
        NLEntity* avatar = (NLEntity*)findObject(globalIDMap(), &controller->base.avatarID);
        if (avatar)
            updateInputTarget(avatar, controller->publishedInput);
    }
}

static void fireRoundWeapon(NLComponent* action, uint32_t shooterHandle, const float* target, float spread, float charge)
{
    if (activeMode != playerLayer::cooperative && (action->globalID >> 62) == 3) {
        NLEntity* shooter = serverEntity(shooterHandle);

        if (shooter && avatarSlot(shooter->globalID) >= 0) {
            NLTargetSelector* selector = (NLTargetSelector*)componentWithTable(shooter, image + 0xD82698);

            if (selector)
                target = selector->aimPosition;
        }
    }

    callStateMethod(0x399480, action, shooterHandle, target, spread, charge);
}

void bindPlayerPins(playerLayer::Mode mode)
{
    bindPlayerDeathPin();

    if (mode != playerLayer::cooperative) {
        NLFlowNodeType* type = at<FlowType>(0xCE0350)(at<uint32_t>(0x1188F68));
        int index = at<PinByName>(0xCDF7A8)(type, "m_in_funcTriggerAction");

        if (index >= 0) {
            NLWeaponRayPin* pin = (NLWeaponRayPin*)(at<PinAt>(0xCDE478)(type, index));

            if (pin->fire == (void (*)(NLComponent*, uint32_t, const float*, float, float))(image + 0x399480))
                pin->fire = &fireRoundWeapon;
        }
    }
}

}
