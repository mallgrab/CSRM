#include "MultiplayerInternal.h"
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace lan {

constexpr size_t getViewSlot = 0xCE11B8;
constexpr size_t showHudDeath = 0x58FAB0;
RoundScore displayedScore;
static unsigned displayedReplay = UINT_MAX;

const char* hudControls()
{
    return "<aside id='lan-score' style='position:absolute;top:3%;right:3%;z-index:100;color:white;"
           "background:rgba(20,20,20,.75);padding:.5em 1em;font:2.5vh Arial;display:none'></aside>"
           "<aside id='lan-replay' style='position:absolute;top:3%;left:3%;z-index:100;color:white;"
           "background:rgba(20,20,20,.75);padding:.5em 1em;font:2.5vh Arial;display:none'></aside>"
           "<script>(function(){function bind(event,id){engine.on(event,function(text){"
           "var label=document.getElementById(id);label.textContent=text;label.style.display=text?'block':'none';"
           "});}bind('CSRMScore','lan-score');bind('CSRMReplay','lan-replay');}());</script>";
}

void showReplayHud(NLHudPage* hud)
{
    const ReplayHudStatus status = replayHudStatus();
    const bool ready = guestReplayReady();
    const unsigned display = (unsigned)status * 2 + ready;
    if (display == displayedReplay || !hud->inputEnabled || !readyForBindings(&hud->base.page))
        return;

    using View = NLView* (*)(NLUISystem*, uint32_t);
    NLView* view = at<View>(getViewSlot)(hud->base.page.system, hud->base.page.viewIndex);
    NLUIBinder* binder = view->methods->binder(view);
    if (!binder)
        return;

    const char* text = ready ? "Guest replay ready | F9 to play" : "";
    switch (status) {
    case replayHudRecording: text = "Replay: recording"; break;
    case replayHudWaiting: text = "Replay: waiting for host reset"; break;
    case replayHudPlaying: text = "Replay: playing"; break;
    case replayHudPlayingGuest: text = "Replay: playing guest recording"; break;
    default: break;
    }

    binder->methods->beginEvent(binder, "CSRMReplay", 1);
    binder->methods->stringValue(binder, text);
    binder->methods->endEvent(binder);
    displayedReplay = display;
}

void bindHudDeathPin()
{
    NLFlowNodeType* type = at<FlowType>(0xCE0350)(at<uint32_t>(0x118C728));
    int index = at<PinByName>(0xCDF7A8)(type, "m_in_funcOnDeath");
    if (index >= 0) {
        NLHudDeathPin* pin = (NLHudDeathPin*)at<PinAt>(0xCDE478)(type, index);
        if (pin->showDeath == (void (*)(NLComponent*))(image + 0x412A00))
            pin->showDeath = &onHudDeath;
    }
}

bool postLanGameEvent(NLEntity* owner, const char* event)
{
    // Both server avatars emit these campaign events, but their effects render on the host.
    if (_ReturnAddress() == image + 0x34CAF4 && owner && owner->globalID == (serverOwner | playerLayer::guestJesse)) {
        const char* name = strrchr(event, '\\') + 1; // The native helper prepends "global_events\\".
        if (!strcmp(name, "health_low") || !strcmp(name, "health_critical") ||
            !strcmp(name, "exit_health_low") || !strcmp(name, "exit_health_critical") ||
            !strcmp(event, "global_events\\player\\OnDeath"))
            return false;
    }

    return ((decltype(&postLanGameEvent))(coreImage + postGameEventEntry))(owner, event);
}

static bool reticleAllowsTarget(const NLHudWeaponModel& model)
{
    // HUDWeaponModel_classifyTarget first checks the active weapon's block flag.
    return model.activeWeapon && !((const Byte*)model.activeWeapon)[0x580];
}

static int untargetedReticleColor(const NLHudWeaponModel& model)
{
    static const NLTargetSelector noTarget{};
    using Classify = int (*)(int, const NLComponent*, const NLTargetSelector*, const NLComponent*, NLCharacterManager*);
    return ((Classify)(image + 0x5A9120))(model.reticle.type, model.activeWeapon, &noTarget,
                                       model.weaponComponents[1], nullptr);
}

void collectGuestHud(GuestHudState& hud, NLEntity* avatar, const NLGameHealth* health, NLGameInventory* inventory)
{
    NLAbilityResourceState* resource = (NLAbilityResourceState*)componentWithTable(avatar, image + 0xD034B0);

    if (resource) {
        hud.resource.current = resource->normalized * resource->maximum;
        hud.resource.maximum = (int)resource->maximum;
        hud.resource.deficit = resource->deficit;
    }

    hud.health.maxHealth = health->maxHealth;
    hud.health.health = health->normalizedHealth * health->maxHealth;
    hud.health.maxRegen = health->maxRegenFraction * health->maxHealth;
    hud.health.minimumRegen = fmaxf(0, health->model->minimumRegenFraction * health->maxHealth);

    if (hud.health.health != health->maxHealth) {
        if (health->model->criticalHealth)
            hud.health.state = 2;
        else
            hud.health.state = 1;
    }

    NLAbilityReceiver* receiver = (NLAbilityReceiver*)componentWithTable(avatar, image + 0xD814E8);
    hud.health.healing = receiver && receiver->beingHealed;

    NLCharacterManager player{};

    player.primaryHandle = avatar->instanceHandle;
    player.inventory = inventory;
    player.weaponInput = (NLWeaponInputState*)componentWithTable(avatar, image + 0xD91658);

    using BindWeapon = bool (*)(NLHudWeaponModel*, NLCharacterManager*, NLCharacterManager*);
    BindWeapon bindWeapon = (BindWeapon)(image + 0x5A9940);
    NLHudWeaponModel model{};

    if (bindWeapon(&model, &player, &player)) {
        using UpdateWeapon = bool (*)(NLHudWeaponModel*, NLCharacterManager*);
        UpdateWeapon updateWeapon = (UpdateWeapon)(image + 0x5A94F0);

        // Target classification uses the server's full character roster.
        updateWeapon(&model, at<NLCharacterManager*>(serverCharacters));

        hud.weapon = model.weaponData;
        hud.reticle = model.reticle;
        hud.reticleAllowsTarget = reticleAllowsTarget(model);
        hud.untargetedColor = (uint8_t)untargetedReticleColor(model);

        // The roster classifies the campaign Jesse as friendly. For the
        // guest in Deathmatch she is the opposing player.
        if (activeMode == playerLayer::deathmatch && hud.reticle.targetType == 2 &&
            model.targetSelector->hasTarget && model.targetSelector->targetID == (serverOwner | playerLayer::jesse))
            hud.reticle.targetType = 1;

        hud.aiming = player.weaponInput->aiming;
    }
}

void showRoundScore(NLHudPage* hud, const RoundScore& score)
{
    if (!score.mode || memcmp(&score, &displayedScore, sizeof(score)) == 0 ||
        !hud->inputEnabled || !readyForBindings(&hud->base.page))
        return;

    using View = NLView* (*)(NLUISystem*, uint32_t);
    NLView* view = at<View>(getViewSlot)(hud->base.page.system, hud->base.page.viewIndex);
    NLUIBinder* binder = view->methods->binder(view);

    if (!binder)
        return;

    char text[144];

    if (score.mode == playerLayer::deathmatch) {
        if (score.finished) {
            const char* winner = "Guest";

            if (score.kills[0] >= score.killLimit)
                winner = "Host";

            sprintf_s(text, "%s wins %u - %u | Next round loading", winner, score.kills[0], score.kills[1]);
        } else {
            sprintf_s(text, "Deathmatch | Host %u : Guest %u | First to %u", score.kills[0], score.kills[1], score.killLimit);
        }
    } else if (score.finished == 2) {
        strcpy_s(text, "Survival | Encounter cleared | Next round loading");
    } else {
        sprintf_s(text, "Survival | %u of 2 players alive", score.alive);

        if (score.finished)
            strcat_s(text, " | Next round loading");
    }

    binder->methods->beginEvent(binder, "CSRMScore", 1);
    binder->methods->stringValue(binder, text);
    binder->methods->endEvent(binder);

    displayedScore = score;
    logMessage(text);
}

void updateHealthEffect(NLHudPage* hud, HealthEffect effect)
{
    if (effect == noHealthSample)
        return;

    // #global::gfx_low_health is shared by the campaign scripts. Drive the
    // renderer instance, never the server's graph state or health callbacks.
    NLEntity* owner = entityForID(clientOwner | 0x1AB0DC95B3A8809C);
    NLComponent* state = owner ? componentWithTable(owner, coreImage + 0x5A6A08) : nullptr;
    NLGfxGraphInstance* graph = state ? (NLGfxGraphInstance*)state->instance : nullptr;
    if (graph && graph->graphEnabled) {
        bool low = effect == lowHealth || effect == criticalHealth;
        if (low != *graph->graphEnabled) {
            if (low)
                callCoreMethod(0xE32E0, graph);
            else
                callCoreMethod(0xE3340, graph);
        }
        if (low)
            callCoreMethod(0xE2D00, graph, 0x53B4F9AAu, effect == criticalHealth ? 1.0f : 0.5f, 0.0f); // Intensity
    }

    bool dying = effect == dead;
    if (!hud->modelsBound || hud->deathVisible == dying)
        return;

    callStateMethod(showHudDeath, hud, dying);
    if (dying || hud->base.fadeMode == 2) {
        hud->base.fadeSeconds = 0.5f;
        hud->base.fadeDelay = dying ? 5.5f : 0.0f;
        hud->base.finishFade = !dying;
        hud->base.fadeMode = dying ? 2 : 1;
        hud->base.appearanceTimeout = dying ? 60.0f : 0.0f;
    }
}

static int reticleTargetType(const GameplayFrame& frame, uint64_t id, int untargeted)
{
    int slot = avatarSlot(id | serverOwner);
    if (slot >= 0)
        return frame.healthEffect[slot] == dead ? 0 : (activeMode == playerLayer::deathmatch ? 1 : 2);
    for (unsigned i = 0; i < frame.enemyCount; i++) {
        const EnemyPose& enemy = frame.enemies[i];
        if (enemy.id == id)
            return enemy.hidden || enemy.meshHidden || enemy.targetType > 2 ? 0 : enemy.targetType;
    }
    return untargeted;
}

void updateLanHud(NLHudPage* hud)
{
    callStateMethod(hudUpdate, hud);

    if (!hud->modelsBound || !hud->inputEnabled || !readyForBindings(&hud->base.page))
        return;

    AcquireSRWLockShared(&frameLock);
    GuestHudState state = clientGameplay.guestHud;
    bool received = receivedGameplay;
    NLHudWeaponModel* model = hud->weaponModel;
    const int nativeTarget = hosting ? model->reticle.targetType : state.reticle.targetType;
    int targetType = nativeTarget;
    uint64_t target;
    if (received && GetTickCount64() - receivedAt < 500 && localReticleHit(target)) {
        // At close range the campaign weapon can block the guest's color
        // even while the firing ray and actual shots hit the host.
        bool peer = !hosting && target == playerLayer::jesse && state.health.health > 0 && state.reticle.type;
        if (peer || (hosting ? reticleAllowsTarget(*model) : state.reticleAllowsTarget))
            targetType = reticleTargetType(clientGameplay, target, hosting ? untargetedReticleColor(*model) : state.untargetedColor);
    }
    ReleaseSRWLockShared(&frameLock);

    using View = NLView* (*)(NLUISystem*, uint32_t);
    NLView* view = at<View>(getViewSlot)(hud->base.page.system, hud->base.page.viewIndex);
    if (hosting) {
        if (targetType != nativeTarget) {
            model->reticle.targetType = targetType;
            callStateMethod(0x592D90, hud->reticleModel, view, model);
        }
        return;
    }
    if (!received || !state.health.maxHealth)
        return;

    // Health and targeting components are server-only. Publish their values to
    // the same bound Coherent models that UIHud::update uses in single-player.
    using Binding = void* (*)(NLView*, const void*);
    NLHUDAbilityResource& resource = hud->abilityModel->data;

    if (memcmp(&resource, &state.resource, sizeof(resource)) != 0) {
        resource = state.resource;
        view->methods->updateModel(view, &resource, ((Binding)(image + 0x592B50))(view, &resource));
    }

    if (memcmp(&hud->health, &state.health, sizeof(state.health)) != 0) {
        hud->health = state.health;
        view->methods->updateModel(view, &hud->health, ((Binding)(image + 0x592180))(view, &hud->health));
    }

    if (memcmp(&model->weaponData, &state.weapon, sizeof(state.weapon)) != 0) {
        model->weaponData = state.weapon;
        view->methods->updateModel(view, &model->weaponData, ((Binding)(image + 0x5A9E10))(view, &model->weaponData));
    }

    model->reticle = state.reticle;
    model->reticle.targetType = targetType;
    callStateMethod(0x592D90, hud->reticleModel, view, model);

    if (model->aiming != state.aiming) {
        if (NLUIBinder* binder = view->methods->binder(view)) {
            binder->methods->beginEvent(binder, "onPlayerAimChanged", 1);
            binder->methods->boolValue(binder, state.aiming);
            binder->methods->endEvent(binder);
            model->aiming = state.aiming;
        }
    }
}

void resetHud()
{
    displayedScore = {};
    displayedReplay = UINT_MAX;
    clearReticleHit();
}
}
