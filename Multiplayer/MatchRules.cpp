#include "MultiplayerInternal.h"

namespace lan {

constexpr size_t deathTypeIndex = 0x118FD20, playerDied = 0x4CA930, setNormalizedHealth = 0x7BA80;

PlayerRespawn respawns[playerLimit];
ModeRound roundState;

static NLDamageReceiver* damageReceiver(NLEntity* avatar)
{
    NLComponent* state = componentWithTable(avatar, image + 0xD52238);

    if (state)
        return (NLDamageReceiver*)state->instance;

    return nullptr;
}

void startModeRound(NLServerSession* session, NLEntity* host, NLEntity* guest)
{
    playerLayer::Mode mode = activeMode.load();

    if (mode == playerLayer::cooperative || roundState.rules)
        return;

    const Byte* rulesTable;

    if (mode == playerLayer::deathmatch)
        rulesTable = coreImage + 0x5A4158;
    else
        rulesTable = coreImage + 0x5A5C68;

    NLLeaderboardState* board = (NLLeaderboardState*)componentWithTable(guest, coreImage + 0x5A47F8);
    NLModeState* rules = (NLModeState*)componentWithTable(guest, rulesTable);

    if (!board || !board->component.instance || !rules || !rules->component.instance)
        return;

    NLServerPlayer* players = (NLServerPlayer*)session->players.data;

    for (int i = 0; i < playerLimit; i++) {
        int slot = players[i].slot;
        NLServerController* controller = players[i].controller;
        NLEntity* avatar = host;

        if (slot != 0)
            avatar = guest;

        callCoreMethod(0x900F0, board->component.instance, slot);
        callCoreMethod(0x90270, board->component.instance, slot, &players[i].name);
        callCoreMethod(0x90140, board->component.instance, slot, avatar);

        NLServerController** joined = (NLServerController**)rules->players.data;
        uint32_t j = 0;

        while (j < rules->players.count && joined[j] != controller)
            j++;

        if (j == rules->players.count)
            callCoreMethod(0x80D60, rules, controller);
    }

    const char* startMessage;

    if (mode == playerLayer::deathmatch) {
        ((NLDeathmatchRules*)rules->component.instance)->scores = board->entries;
        startMessage = "Deathmatch started with two players.";
    } else {
        // The shipping sector supplies placed players instead of the cut
        // spawn-archetype flow. Both controllers already have live avatars.
        NLSurvivalRules* survival = (NLSurvivalRules*)rules->component.instance;

        survival->joined = survival->alive = playerLimit;
        survival->started = true;
        startMessage = "Survival started with two players.";
    }

    roundState.board = board;
    roundState.rules = rules;
    roundState.encounterDelay = 3.0f;

    logMessage(startMessage);
}

static void placeSurvivalPlayers(NLServerSession* session, const NLTransform& floor)
{
    for (int slot = 0; slot < playerLimit; slot++) {
        NLServerController* controller = serverController(session, slot);

        if (!controller)
            continue;

        NLEntity* avatar = entityForID(controller->avatarID);

        if (!avatar)
            continue;

        NLTransformComponent* root = entityTransform(avatar);

        if (!root)
            continue;

        NLTransform pose = floor;

        if (slot == 0)
            pose.position[0] += 1.2f;
        else
            pose.position[0] += 2.5f;

        teleport(root, &pose, &pose);
    }
}

static void updateSurvivalEncounter(NLServerSession* session, float deltaTime)
{
    ModeRound& round = roundState;

    if (loadedPlayers.load() != (1u << playerLimit) - 1)
        return;
    if (round.encounterDelay > 0) {
        round.encounterDelay -= deltaTime;
        return;
    }

    round.encounterDelay = .5f;

    const Destination* const map = findDestination(worldName, session->episode.string.text);

    if (!map)
        return;

    NLEntity* entity = entityForID(serverOwner | map->sector.encounter);

    if (!entity)
        return;

    NLPreplacedEncounter* encounter = (NLPreplacedEncounter*)componentWithTable(entity, image + 0xD73828);

    if (!encounter || !encounter->component.instance || !encounter->content->characterRefs.count)
        return;

    const NLEncounterCharacterRef* refs = (const NLEncounterCharacterRef*)encounter->content->characterRefs.data;

    if (!round.encounterRequested) {
        NLEncounterSpawner* spawner = (NLEncounterSpawner*)componentWithTable(entity, image + 0xD460D8);

        if (!spawner || !spawner->component.instance)
            return;

        // The Pit's public jump is on its floor; its first turret is on a ledge.
        // In the other arenas the jump is outside the actual fighting area.
        if (map->sector.useEncounterFloor) {
            NLEntity* marker = entityForID(serverOwner | refs[0].id);

            if (!marker)
                return;

            NLTransformComponent* floor = entityTransform(marker);

            if (!floor)
                return;

            placeSurvivalPlayers(session, floor->world);
        }

        restartPlacedEncounter(entity, encounter, spawner);
        round.encounterRequested = true;
        round.encounterDelay = 1.0f;
    } else if (!round.encounteredEnemies && !encounter->characters.count) {
        // A campaign gate can keep a placed wave hidden. Clear its script
        // hide reason only; streaming still decides which actors exist.
        revealEncounterCharacters(encounter->content->characterRefs);
    }

    if (!round.encounteredEnemies) {
        if (!encounter->active)
            callStateMethod(0x4D2760, encounter, false, true);
        else if (!encounter->characters.count)
            callStateMethod(0x4D3010, encounter);
    }

    if (encounter->active && encounter->characters.count) {
        round.encounteredEnemies = true;
    } else if (round.encounteredEnemies && !encounter->active && !encounter->characters.count && encounter->completeWhenEmpty) {
        round.finished = round.cleared = true;
        round.restartRemaining = 5.0f;
    }
}

void updateModeRound(NLServerSession* session, RoundScore& score, float deltaTime)
{
    if (!roundState.rules || !session)
        return;

    NLLeaderboardState* board = roundState.board;
    NLModeState* rules = roundState.rules;
    void* instance = rules->component.instance;
    bool deathmatch = rules->component.vtable == coreImage + 0x5A4158;
    NLDeathmatchRules* dm = (NLDeathmatchRules*)instance;
    NLSurvivalRules* survival = (NLSurvivalRules*)instance;

    for (int slot = 0; slot < playerLimit; slot++) {
        PlayerRespawn& player = respawns[slot];

        if (!player.died)
            continue;

        player.died = false;

        NLServerController* controller = serverController(session, slot);

        if (roundState.finished || !controller || !controller->avatarID)
            continue;

        NLEntity* victim = entityForID(controller->avatarID);

        if (!victim)
            continue;

        NLDamageReceiver* receiver = damageReceiver(victim);
        NLEntity* killer = nullptr;

        if (receiver && receiver->lastReport.victim == victim->globalID && receiver->lastReport.dead &&
            receiver->lastReport.applied > 0 && avatarSlot(receiver->lastReport.source) == 1 - slot)
            killer = entityForID(receiver->lastReport.source);

        callCoreMethod(0x8FFF0, board->component.instance, victim, killer, controller);

        if (deathmatch && board->entries[1 - slot].kills < rules->content->killsToWin) {
            // These are placed avatars. The original non-winning branch
            // queues a despawn and requires a connected spawn-archetype pin.
            at<ClearAvatar>(0xCDBA50)(session, victim);
            player.remaining = rules->content->respawnDelay;
            player.pending = true;
            continue;
        }

        if (deathmatch) {
            callCoreMethod(0x81AA0, instance, victim, killer, controller);
        } else {
            callCoreMethod(0x8A800, instance, victim, killer, controller);

            if (survival->alive) {
                // Encounter AI consults the server character manager's primary
                // player even after its controller has lost the dead avatar.
                if (slot == 0) {
                    NLEntity* survivor = entityForID(serverOwner | playerLayer::guestJesse);

                    callStateMethod(registerCharacter, at<NLCharacterManager*>(serverCharacters), survivor, 1);
                }

                continue;
            }

            callCoreMethod(0x8A770, survival);
        }

        roundState.finished = true;

        if (deathmatch)
            roundState.restartRemaining = dm->restartDelay;
        else
            roundState.restartRemaining = survival->restartDelay;

        for (PlayerRespawn& respawn : respawns)
            respawn.pending = false;
    }

    if (!deathmatch && !roundState.finished)
        updateSurvivalEncounter(session, deltaTime);

    if (deathmatch) {
        score.mode = playerLayer::deathmatch;
        score.killLimit = (uint8_t)rules->content->killsToWin;
        score.alive = 0;
    } else {
        score.mode = playerLayer::survival;
        score.killLimit = 0;
        score.alive = (uint8_t)survival->alive;
    }

    if (roundState.cleared)
        score.finished = 2;
    else
        score.finished = roundState.finished;

    for (int slot = 0; slot < playerLimit; slot++) {
        score.kills[slot] = board->entries[slot].kills;
        score.deaths[slot] = board->entries[slot].deaths;
    }

    if (roundState.finished && roundState.restartRemaining > 0) {
        roundState.restartRemaining -= deltaTime;

        if (roundState.restartRemaining <= 0)
            serverTravel = findDestination(worldName, session->episode.string.text);
    }
}

static void onPlayerDied(NLDeathManagerState* manager, NLEntity* avatar)
{
    int slot = avatarSlot(avatar->globalID);

    if (slot < 0 || !respawns[slot].placed) {
        callStateMethod(playerDied, manager, avatar);
        return;
    }

    NLServerController* controller = serverController(manager->session, slot);

    if (controller && controller->avatarID == avatar->globalID) {
        if (roundState.rules) {
            respawns[slot].died = true;
            return;
        }

        respawns[slot].remaining = manager->respawnDelay;
        respawns[slot].pending = true;

        at<ClearAvatar>(0xCDBA50)(manager->session, avatar);
    }
}

void bindPlayerDeathPin()
{
    NLFlowNodeType* type = at<FlowType>(0xCE0350)(at<uint32_t>(deathTypeIndex));
    int index = at<PinByName>(0xCDF7A8)(type, "m_in_funcPlayerDied");

    if (index >= 0) {
        NLDeathPin* pin = at<PinAt>(0xCDE478)(type, index);

        if (pin->onDeath == (void (*)(NLDeathManagerState*, NLEntity*))(image + playerDied))
            pin->onDeath = &onPlayerDied;
    }
}

void updatePlayerRespawn(PlayerRespawn& respawn, NLEntity* avatar, NLGameHealth* health,
                         NLGameServerController* controller, NLTransformComponent* transform,
                         NLCharacterControllerState* state, float deltaTime)
{
    if (respawn.pending && controller && transform) {
        respawn.remaining -= deltaTime;

        if (respawn.remaining <= 0) {
            respawn.pending = false;
            teleport(transform, &respawn.spawn, &respawn.spawn);
            if (state && state->component.instance) {
                NLPhysicsController* body = ((NLCharacterController*)state->component.instance)->physics;
                if (body && body->capsule)
                    resetCapsule(state, body, respawn.spawn);
            }

            // A placed Jesse keeps the fall component's latched death
            // output. Release it after moving her back inside the world.
            NLComponent* fall = componentWithTable(avatar, image + 0xD42C18);
            if (fall && fall->instance) {
                // The next grounded tick computes landing damage from
                // the cached downward speed, independently of the capsule.
                *(float*)((Byte*)fall->instance + 128) = 0;
                bool* outside = (bool*)((Byte*)fall->instance + 440);
                if (*outside) {
                    *outside = false;
                    void* flow = **(void***)(coreImage + 0x58EC50);
                    if (flow)
                        callStateMethod(0x5E370, flow, outside);
                }
            }

            callStateMethod(setNormalizedHealth, health, 1.0f);
            restoreRespawnWeapon(avatar);
            // Reusing the placed Jesse also reuses her last damage report.
            // An environmental death in the new life has no lethal hit.
            if (NLDamageReceiver* receiver = damageReceiver(avatar))
                receiver->lastReport.dead = false;

            bindAvatar(&controller->base, &avatar->instanceHandle);
        }
    }
}

}
