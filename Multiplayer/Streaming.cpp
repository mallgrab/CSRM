#include "MultiplayerInternal.h"
#include "PropMotion.h"
#include <intrin.h>
#include <stdio.h>
#include <string.h>

namespace lan {

LoadingParameters makeLoadingParameters;
DestroyString destroyString;

constexpr size_t animStateVtable = 0x5956F0; // coregame
constexpr size_t preUpdateAction = 0x11902AC, multiplayerWorldUpdateVtable = 0xD6CB60;

size_t gameplaySize(const GameplayFrame& frame)
{
    return offsetof(GameplayFrame, enemies) + frame.enemyCount * sizeof(EnemyPose) +
           frame.shieldRockCount * sizeof(frame.shieldRocks[0]);
}

NLLoadingParameters* makeLevelParameters(NLLoadingParameters* result, int mode, const NLString* world,
                                         const NLString* episode, const NLString* jumpPoint, bool loadJumpPointLayer, int saveSlot)
{
    if (mode == 5 && saveSlot == -1 && lobby::findTravelDestination(episode->text, jumpPoint->text))
        loadJumpPointLayer = true;

    if (mode == 3 && !jumpPoint->length) {
        const Destination* map = findDestination(world->text, episode->text);
        if (map) {
            using MakeLevelName = NLLevelName* (*)(NLLevelName*, const char*);
            MakeLevelName makeName = (MakeLevelName)(image + lobby::makeLevelName);
            NLLevelName entry, sector;
            makeName(&sector, map->sector.episode);
            makeName(&entry, jumpPointForMode(*map));
            makeLoadingParameters(result, mode, world, &sector.string, &entry.string, true, saveSlot);
            destroyString(&entry.string);
            destroyString(&sector.string);
            return result;
        }
    }

    return makeLoadingParameters(result, mode, world, episode, jumpPoint, loadJumpPointLayer, saveSlot);
}

void buildGameplayDelta(NLWorldFacade* facade, unsigned from, unsigned to, NLStream* packet, int role,
                        const NLManagerMask* enabled, const NLManagerMask* initial)
{
    NLManagerMask layers = networkedLayers(facade, *enabled);
    buildDelta(facade, from, to, packet, role, &layers, initial);

    AcquireSRWLockShared(&frameLock);
    GameplayFrame frame = serverGameplay;
    ReleaseSRWLockShared(&frameLock);

    frame.frame = to;
    const size_t used = packet->cursor - packet->data;
    const size_t capacity = packet->capacity;
    if (used > capacity || sizeof(FrameFooter) > capacity - used)
        return;

    const size_t room = capacity - used - sizeof(FrameFooter);
    const auto* server = CONTAINING_RECORD(facade, NLMultiplayerServer, stateFacade);
    uint32_t size = frame.version && gameplaySize(frame) <= room ? (uint32_t)gameplaySize(frame) : 0;
    // Keep prop traffic below the native reliable-frame cutoff. Gameplay
    // still accompanies large native frames, as it does on the reliable path.
    const size_t ordinaryLimit = min(capacity, (size_t)12040);
    const size_t withGameplay = used + sizeof(FrameFooter) + size;
    const size_t propRoom = ordinaryLimit > withGameplay ? ordinaryLimit - withGameplay : 0;
    uint32_t orderSize = enabled == &server->peers[1].enabled ?
        writePropOrder(packet->cursor, propRoom, to, server->peers[1]) : 0;
    uint32_t motionSize = 0;
    for (unsigned peer = 0; peer < playerLimit; peer++)
        if (enabled == &server->peers[peer].enabled)
            motionSize = writePropMotion(peer, packet->cursor + orderSize, propRoom - orderSize);
    if (!size && !orderSize && !motionSize)
        return;

    FrameFooter footer{size, orderSize, motionSize, frameMagic};
    Byte* gameplay = packet->cursor + orderSize + motionSize;
    if (size) {
        const size_t rocks = frame.shieldRockCount * sizeof(frame.shieldRocks[0]);
        memcpy(gameplay, &frame, size - rocks);
        memcpy(gameplay + size - rocks, frame.shieldRocks, rocks);
    }
    memcpy(gameplay + size, &footer, sizeof(footer));
    packet->cursor = gameplay + size + sizeof(footer);
}

bool applyGameplayDelta(NLWorldFacade* facade, unsigned from, unsigned to, unsigned inputFrame, NLStream* packet, int role)
{
    if (!applyDelta(facade, from, to, inputFrame, packet, role))
        return false;

    size_t length = packet->written;

    if (!length)
        length = packet->capacity;

    constexpr size_t prefix = offsetof(GameplayFrame, enemies);
    if (length > packet->capacity || length < sizeof(FrameFooter))
        return true;

    FrameFooter footer;

    memcpy(&footer, packet->data + length - sizeof(footer), sizeof(footer));

    size_t body = length - sizeof(footer);
    if (footer.magic != frameMagic || footer.size > sizeof(GameplayFrame) || footer.size > body ||
        footer.propMotionSize > body - footer.size || footer.propOrderSize > body - footer.size - footer.propMotionSize)
        return true;

    const Byte* data = packet->data + length - sizeof(footer) - footer.size;
    const Byte* motion = data - footer.propMotionSize;
    if (footer.propOrderSize)
        readPropOrder(motion - footer.propOrderSize, footer.propOrderSize);
    if (footer.propMotionSize)
        readPropMotion(motion, footer.propMotionSize);
    if (footer.size < prefix)
        return true;

    GameplayFrame frame{};
    memcpy(&frame, data, prefix);

    if (frame.frame != to || frame.version != gameplayVersion ||
        frame.healthEffect[0] > dead || frame.healthEffect[1] > dead ||
        frame.enemyCount > enemyLimit || frame.arenaEnemyCount > frame.enemyCount ||
        frame.shieldRockCount > shieldRockLimit || footer.size != gameplaySize(frame))
        return true;

    const size_t enemies = frame.enemyCount * sizeof(frame.enemies[0]);
    memcpy(frame.enemies, data + prefix, enemies);
    memcpy(frame.shieldRocks, data + prefix + enemies, frame.shieldRockCount * sizeof(frame.shieldRocks[0]));

    AcquireSRWLockExclusive(&frameLock);

    if (!receivedGameplay || (int32_t)(to - clientGameplay.frame) > 0) {
        clientGameplay = frame;
        receivedAt = GetTickCount64();
        receivedGameplay = true;
    }

    ReleaseSRWLockExclusive(&frameLock);

    return true;
}

int identifyLoadingPlayer(const void* context)
{
    int slot = rpcCallerIndex(context);
    // Both clients send notifyClientLevelLoadingComplete, including on a
    // round restart. Retail only advances server program flow for slot zero.
    if (_ReturnAddress() == coreImage + 0x19E4DB && (unsigned)slot < playerLimit) {
        unsigned prior = loadedPlayers.fetch_or(1u << slot);
        if (!(prior & (1u << slot))) {
            char text[80];
            sprintf_s(text, "LAN slot %d finished loading the level.", slot);
            logMessage(text);
        }
    }
    return slot;
}

NLFileArchive* openPlayerLayer(NLFileArchive* archive, NLBaseFile* file, int endianness)
{
    NLFileMethods* methods = file->methods;
    size_t size = methods->size(file);

    if (size == playerLayer::retailSize) {
        playerLayer::Bytes original(size);

        methods->seek(file, 0, 1);
        methods->read(file, original.data(), size);

        playerLayer::Bytes layer = playerLayer::addGuest(original, activeMode);

        if (!layer.empty()) {
            // BufferedMemoryFile takes a copy. Give the read-only archive
            // ownership of it so unloading this layer releases both together.
            NLBufferedMemoryFile* buffer = (NLBufferedMemoryFile*)allocateGameMemory(sizeof(NLBufferedMemoryFile), 16);

            if (buffer) {
                makeMemoryFile(buffer, (const char*)layer.data(), layer.size());
                openArchive(archive, &buffer->base, endianness);
                archive->borrowsFile = false;

                logMessage("Loaded the shared layer with a second player entity.");

                return archive;
            }
        }
    }

    return openArchive(archive, file, endianness);
}

void placeAtJumpPoint(NLTransformComponent* component, const NLTransform* previous, const NLTransform* next)
{
    if (_ReturnAddress() == image + jumpPointTeleportReturn) {
        NLEntity* const owner = component->component.owner;
        NLTransform from = *previous, to = *next;

        if ((owner->globalID & ~serverOwner) == playerLayer::guestJesse) {
            from.position[0] -= 0.85f;
            to.position[0] -= 0.85f;
            from.position[2] -= 1.0f;
            to.position[2] -= 1.0f;
        }

        int slot = avatarSlot(owner->globalID);

        if (slot >= 0) {
            respawns[slot].spawn = to;
            respawns[slot].placed = true;
        }

        teleport(component, &from, &to);
        return;
    }

    teleport(component, previous, next);
}

void loadSector(LoadEpisode load, void* session, const Destination* map)
{
    NLString64 names[2]{};
    const char* text[] = {map->sector.episode, jumpPointForMode(*map)};

    for (int i = 0; i < 2; i++) {
        strcpy_s(names[i].storage, text[i]);
        names[i].string = {names[i].storage, names[i].storage, 64, 64, (uint32_t)strlen(text[i])};
    }

    load(session, names[0], names[1], false);
}

void createGuestWorldBaseline(NLWorldFacade* facade, int role)
{
    createWorldBaseline(facade, role);

    if (role != 1 || !loadingLanWorld)
        return;

    // Streaming units announce themselves when bound. The world manager
    // (episode layers) is created after the lobby handshake and never sends
    // that notification. Announce it only after its local baseline exists.
    NLMultiplayerClient* client = CONTAINING_RECORD(facade, NLMultiplayerClient, stateFacade);

    if (client->vtable == image + multiplayerClientVtable)
        sendManagerReady(client->networkClient, 1);
}

void enterServerLoading(NLServerLoadingState* state)
{
    beginServerPropOrder();
    roundState = {};
    clearServerReplay();
    loadedPlayers = 0;
    memset(respawns, 0, sizeof(respawns));

    AcquireSRWLockExclusive(&frameLock);
    serverGameplay = {};
    ReleaseSRWLockExclusive(&frameLock);

    callStateMethod(serverLoadingEnter, state);
}

void clearEpisodeName(NLString* name)
{
    // The by-ID loader clears this name after resolving the destination.
    // Unlike Reload Episode, Start Loading Episode assumes the caller has
    // already released the old layers, including the placed player batch.
    if (_ReturnAddress() == image + 0x5EF6A8) {
        NLWorldLoader* loader = CONTAINING_RECORD(name, NLWorldLoader, episode);
        NLEpisodeManager* episodes = loader->loadedWorld->episodes;

        if (episodes->currentEpisode) {
            callStateMethod(0x2EC6C0, episodes, loader->loadJumpPointLayer);

            NLVector& listeners = loader->episodeUnloaded.callbacks;

            for (uint32_t i = 0; i < listeners.count; i++) {
                const NLCallback callback = ((NLCallback*)listeners.data)[i];

                callback.invoke(callback.receiver);
            }

            // The transport survives level travel. Discard the departed
            // episode's dynamic property bindings before the new ones bind.
            constexpr unsigned dynamicState = 254;
            NLWorld* world = loader->loadedWorld;
            NLMultiplayerServer* server = (NLMultiplayerServer*)world->transport;
            NLWorldFacade* facade;

            if (world->role == 1) {
                NLMultiplayerClient* client = (NLMultiplayerClient*)world->transport;
                facade = &client->stateFacade;
            } else {
                facade = &server->stateFacade;
            }

            using Clear = void (*)(NLStreamingManager*, int);
            Clear clear = (Clear)(netImage + 0x2CB80);

            clear(facade->managers[dynamicState], world->role);

            if (world->role == 2) {
                for (NLPeerFrames& peer : server->peers)
                    peer.needsInitialFrame.bits[dynamicState / 64] |= peer.enabled.bits[dynamicState / 64] & (1ULL << (dynamicState % 64));
            }
        }
    }

    clearString(name);
}

void updateSectorUnload(NLWorldLoader* loader, const NLLoadingParameters& parameters)
{
    // Episode travel keeps the world alive. Its loader waits for the old
    // episode's object batches, but only ticks those batches in the next phase.
    if (parameters.mode == 5 && loader->progress == 3)
        callStateMethod(0x375F40, loader->loadedWorld->objectBatches);
}

void updateServerLoading(NLServerLoadingState* state, float deltaTime)
{
    updateSectorUnload(state->loader, state->parameters);
    if (state->serverFinished)
        finishServerPropLoad();
    callStateMethod(serverLoadingTick, state, deltaTime);
}

void enterLoading(NLLoadingState* state)
{
    clearLevelReplay();
    resetHud();
    lastModels = {};
    resetEquipment(true);
    memset(spawnedEnemies, 0, sizeof(spawnedEnemies));
    memset(displayRoots, 0, sizeof(displayRoots));
    followedAvatar = 0;
    predictions::detach();

    AcquireSRWLockExclusive(&frameLock);
    receivedGameplay = false;
    clientGameplay = {};
    ReleaseSRWLockExclusive(&frameLock);

    callStateMethod(loadingEnter, state);

    const NLLoadingParameters& parameters = state->parameters;
    const char* world = worldName;

    if (parameters.mode == 3)
        world = parameters.world.string.text;

    loadingLanWorld = (parameters.mode == 3 || parameters.mode == 5) && findDestination(world, parameters.episode.string.text);

    if (loadingLanWorld) {
        beginClientPropOrder();
        if (!hosting)
            at<Byte>(serverStreamingReady) = 0;

        char status[192];
        sprintf_s(status, "ClientStateLoadingLevel: %.40s / %.40s / %.40s | local slot: %d",
                  world, parameters.episode.string.text, parameters.jumpPoint.string.text, lobby::localSlot());
        logMessage(status);
    }
}

void updateLoading(NLLoadingState* state, float deltaTime)
{
    lobby::updateWindowTitle(state->state.client);
    updateSectorUnload(state->loader, state->parameters);
    signalGuestEpisodeReady(state);
    callStateMethod(loadingTick, state, deltaTime);
}

void loadPlayerLayerFrame(NLStreamingManager* manager, uint32_t from, float fraction, uint32_t to,
                          const NLLoadFilter* filter, int role)
{
    uint32_t ids[_countof(displayRoots) + predictions::maxReconciled];
    NLVector excluded{ids, 0, _countof(ids)};

    if (role == 1 && filter->mode == 0 && manager->initialFrame != UINT32_MAX) {
        excluded.count = predictions::excludeDelayed(manager->index, ids);
        for (uint32_t id : displayRoots) {
            if (id && (id >> 24) == manager->index)
                ids[excluded.count++] = id;
        }
    }

    if (!excluded.count) {
        loadStreamingFrame(manager, from, fraction, to, filter, role);
        return;
    }

    // The local capsule and its inputs must not be loaded on the remote
    // interpolation clock. Enemy rendering also owns its displayed roots.
    NLLoadFilter remaining{1, &excluded, filter->propagate};

    loadStreamingFrame(manager, from, fraction, to, &remaining, role);
    manager->loadedClientFrame = from;
}

bool isSpawnedActor(const NLEntity* actor)
{
    return (actor->flags & 0x46) == 0x44;
}

void collectEnemy(GameplayFrame& frame, NLEntity* actor, bool arena, bool dynamic)
{
    if (!actor || frame.enemyCount == enemyLimit || avatarSlot(actor->globalID) >= 0)
        return;

    uint64_t id = actor->globalID & ~serverOwner;
    for (unsigned i = 0; i < frame.enemyCount; i++)
        if (frame.enemies[i].id == id)
            return;

    if ((!arena && (actor->hideReasons || !instantiated(actor))) || (dynamic && !actor->archetypeID))
        return;
    NLTransformComponent* root = entityTransform(actor);
    NLCharacterMeshState* mesh = (NLCharacterMeshState*)componentWithTable(actor, coreImage + 0x5C3288);
    if (!root || !mesh || (!arena && !componentWithTable(actor, image + 0xD53110)))
        return;

    EnemyPose& sample = frame.enemies[frame.enemyCount++];
    sample.id = id;
    sample.archetype = actor->archetypeID;
    sample.dynamic = dynamic;
    sample.hidden = (actor->hideReasons & 4) != 0;
    sample.meshHidden = (mesh->invisibleReasons & 2) != 0;
    using CharacterInfo = const Byte* (*)(NLCharacterManager*, NLEntity*);
    const Byte* info = ((CharacterInfo)(image + 0x110040))(at<NLCharacterManager*>(serverCharacters), actor);
    sample.targetType = info[3] ? 0 : (info[2] ? 1 : 2);
    sample.mesh = mesh->resourceID;
    sample.material = mesh->material;
    memcpy(sample.position, root->world.position, sizeof(sample.position));
    memcpy(sample.rotation, root->world.rotation, sizeof(sample.rotation));
}

void collectEnemies(GameplayFrame& frame, NLServerSession* session)
{
    if (roundState.encounterRequested && session) {
        const Destination* map = findDestination(worldName, session->episode.string.text);
        NLEntity* owner = map ? entityForID(serverOwner | map->sector.encounter) : nullptr;
        NLPreplacedEncounter* arena = owner ? (NLPreplacedEncounter*)componentWithTable(owner, image + 0xD73828) : nullptr;
        if (arena) {
            const NLEncounterCharacterRef* refs = (const NLEncounterCharacterRef*)arena->content->characterRefs.data;
            for (unsigned i = 0; i < arena->content->characterRefs.count; i++)
                collectEnemy(frame, entityForID(serverOwner | refs[i].id), true, false);
            frame.arenaEnemyCount = frame.enemyCount;
        }
    }
    const NLVector& roster = at<NLCharacterManager*>(serverCharacters)->roster;
    NLEntity** actors = (NLEntity**)roster.data;
    // Dynamic characters depend on this frame to exist on a client. Give them
    // precedence over other placed characters that already stream by layer.
    for (bool dynamic : {true, false}) {
        if (!dynamic && frame.score.mode == playerLayer::survival)
            break;
        for (unsigned i = 0; i < roster.count && frame.enemyCount < enemyLimit; i++)
            if (actors[i] && isSpawnedActor(actors[i]) == dynamic)
                collectEnemy(frame, actors[i], false, dynamic);
    }
}

bool loadedEnemyArchetype(uint64_t id)
{
    if ((id & (serverOwner | 0x3fff)) != 0x4D)
        return false;
    NLArchetype* definition = (NLArchetype*)findObject(globalIDMap(), &id);
    if (!definition)
        return false;
    bool mesh = false, character = false, health = false;
    void*** parts = (void***)definition->components.data;
    for (unsigned i = 0; i < definition->components.count; i++) {
        mesh |= *parts[i] == image + 0xDB3268;
        character |= *parts[i] == image + 0xDB97C8;
        health |= *parts[i] == image + 0xDC1A88;
    }
    return mesh && character && health;
}

bool isMeshResource(uint64_t id)
{
    using Lookup = const void* (*)(void*, uint64_t);
    struct Resources { void* reserved; void* database; };
    Resources* manager = *at<Resources**>(0xCDE7A8);
    const void* asset = at<Lookup>(0xCDFE40)(manager->database, id);
    return asset && streamedResourceType(asset) == *(void**)(coreImage + 0x58D2F0);
}

void applyEnemies(const GameplayFrame& frame)
{
    EnemyModels models{};
    memset(displayRoots, 0, sizeof(displayRoots));
    removeMissingReplicas(spawnedEnemies, frame.enemies, frame.enemyCount);
    for (unsigned i = 0; i < frame.enemyCount; i++) {
        const EnemyPose& sample = frame.enemies[i];
        if (!propOrActorID(sample.id) || sample.hidden > 1 || sample.meshHidden > 1 || sample.dynamic > 1 ||
            !validPosition(sample.position) || !validRotation(sample.rotation))
            continue;
        uint64_t id = sample.id | clientOwner;
        NLEntity* actor = entityForID(id);
        if (!actor && sample.dynamic && !sample.hidden && loadedEnemyArchetype(sample.archetype))
            actor = spawnReplica(spawnedEnemies, id, sample.archetype);
        if (!actor || actor->archetypeID != sample.archetype || (sample.dynamic && !isSpawnedActor(actor))) {
            models.missing++;
            continue;
        }
        // The level's placed Hiss have meshes on the client; GameHealth and
        // CharacterInfo are server components and cannot identify those copies.
        NLCharacterMeshState* mesh = (NLCharacterMeshState*)componentWithTable(actor, coreImage + 0x5C3288);
        if (!mesh || (i >= frame.arenaEnemyCount && !componentWithTable(actor, coreImage + animStateVtable) &&
                      !loadedEnemyArchetype(actor->archetypeID))) {
            models.waiting++;
            continue;
        }
        if (sample.dynamic || i < frame.arenaEnemyCount) {
            NLTransformComponent* root = entityTransform(actor);
            if (root && !root->parentHandle) {
                NLTransform pose = root->world;
                memcpy(pose.position, sample.position, sizeof(sample.position));
                memcpy(pose.rotation, sample.rotation, sizeof(sample.rotation));
                displayRoots[i] = root->component.networkID;
                // The normal scenery delta can contain another actor's old
                // pose after a round reload. Both mesh pins must agree.
                setPreviousWorldTransform(root, &pose);
                setWorldTransform(root, &pose);
            }
            // networkSpawn leaves the new client character hidden (0x1000).
            // Its usual initial state is on the excluded spawned-object manager.
            if (sample.dynamic && !sample.hidden && (actor->hideReasons & 0x1000))
                callCoreMethod(0x126CE0, actor, false, 0x1000u, false);
        }
        if (!!(actor->hideReasons & 4) != !!sample.hidden)
            callCoreMethod(0x126CE0, actor, sample.hidden != 0, 4u, false);
        if (actor->hideReasons) {
            models.hidden++;
            continue;
        }

        NLCharacterMeshInstance* instance = (NLCharacterMeshInstance*)mesh->component.instance;
        if (!!(mesh->invisibleReasons & 2) != !!sample.meshHidden)
            callCoreMethod(0x14EC50, mesh, sample.meshHidden != 0, 2u);
        if (instance && mesh->clientMesh && instantiated(actor)) {
            if (!instance->resource && sample.mesh && isMeshResource(sample.mesh)) {
                mesh->resourceID = sample.mesh;
                mesh->material = sample.material;
                callCoreMethod(0x14F370, instance);
            } else if (instance->resource && sample.mesh && mesh->resourceID != sample.mesh && isMeshResource(sample.mesh)) {
                callCoreMethod(0x14EF90, mesh, sample.mesh, sample.material);
            }
            if (!instance->renderObject && instance->resource && readyResource(instance->resource))
                callCoreMethod(0x14F420, instance);
            if (instance->renderObject && (sample.dynamic || i < frame.arenaEnemyCount))
                callCoreMethod(0x14FA90, instance);
        }
        if (instance && instance->renderObject && !mesh->invisibleReasons)
            models.rendered++;
        else
            models.waiting++;
    }
    if (frame.score.mode == playerLayer::survival && memcmp(&models, &lastModels, sizeof(models)) != 0) {
        char text[144];
        sprintf_s(text, "Survival enemy models: %u rendered, %u hidden, %u waiting for meshes, %u entities missing.",
                  models.rendered, models.hidden, models.waiting, models.missing);
        logMessage(text);
        lastModels = models;
    }
}

void initializeGuestOutfit(NLOutfitState* outfit)
{
    // The host's outfit initializer seeds the list from the packaged asset.
    // Without its default entry the guest never requests Jesse's mesh or
    // skeleton. Let the original initializer and streamer apply that outfit.
    NLOutfitContent* content = outfit->content;

    if (loadingLanWorld && (outfit->component.globalID >> 62) == 2 &&
        !outfit->outfits.count && content && content->outfits.count) {
        const NLOutfitDefinition* const first = (const NLOutfitDefinition*)content->outfits.data;
        using Append = NLOutfitEntry* (*)(NLVector* list, const int* id, const int* status);

        ((Append)(image + appendOutfit))(&outfit->outfits, &first->entry.id, &first->entry.status);
    }

    callStateMethod(outfitInit, outfit);
}

void handlePauseAction(NLPauseState* pause, const uint32_t* action)
{
    if (!pausedTravel && *action == *at<const uint32_t*>(0xCDBAA8)) {
        using CurrentLoad = const NLEpisodeAction* (*)(NLStateMachine*);
        const NLEpisodeAction* load = ((CurrentLoad)(image + 0x1A4730))(pause->state.machine);

        if (load && load->saveSlot == -1)
            pausedTravel = lobby::findTravelDestination(load->episode.string.text, load->jumpPoint.string.text);

        if (pausedTravel) {
            callStateMethod(0x4E1F10, pause);
            return;
        }
    }

    NLWorldUpdateLogic* logic = pause->state.client->worldUpdateLogic;

    if (*action == at<uint32_t>(preUpdateAction) && logic && (void*)logic->methods == image + multiplayerWorldUpdateVtable) {
        // The game sends its scaled elapsed time before collecting player
        // input. Use the same queued parameters the in-game state consumes.
        const NLParameterQueue& queue = pause->state.machine->actions;

        if (queue.count && queue.capacity) {
            size_t index = ((size_t)queue.first + queue.count - 1) % queue.capacity;
            const NLPreUpdateParameters* parameters = (const NLPreUpdateParameters*)queue.entries[index];

            if (parameters)
                logic->methods->prepare(logic, parameters->elapsed);
        }
    }

    ((PauseAction)(image + connectionLostAction))(pause, action);
}

void updateMultiplayerPause(NLPauseState* pause, float deltaTime)
{
    lobby::updateWindowTitle(pause->state.client);
    memset(displayRoots, 0, sizeof(displayRoots));

    NLWorldUpdateLogic* logic = pause->state.client->worldUpdateLogic;

    // Both clients still receive frames while one is in the local menu.
    // Leaving the last in-game step count frozen can starve UI rendering.
    if (logic && (void*)logic->methods == image + multiplayerWorldUpdateVtable) {
        NLMultiplayerClient* transport = logic->transport;

        if (transport && transport->receivedCount >= transport->minimumFrames)
            logic->methods->update(logic, deltaTime);
    }

    callStateMethod(pauseTick, pause, deltaTime);
}
}
