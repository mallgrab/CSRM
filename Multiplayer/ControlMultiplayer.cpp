// Native LAN lobby and level loading for Control DX11 0.0.269.9979.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include "PlayerLayer.h"

namespace {
using Byte = unsigned char;
using Update = void (*)(void* state);
using LeaveLobby = void* (*)(void* state);
using Join = void (*)(void* menu, const void* address);
using MakeAddress = void* (*)(void* result, const char* ip, unsigned short port);
using AIFrame = void (*)(void* manager, float deltaTime);
using WorldBaseline = void (*)(void* facade, int role);
using MakeLevelName = void* (*)(void* result, const char* text);
using LoadingParameters = void* (*)(void* result, int mode, const Byte* world, const Byte* episode,
                                    const Byte* jumpPoint, bool loadJumpPointLayer, int saveSlot);
using SelectLevel = void (*)(void* lobby, const void* world, const void* episode);
using SelectMode = void (*)(void* lobby, Byte mode);
using EnableManager = void (*)(void* mask, Byte manager);
using ServerAction = void (*)(void* server, const void* action, void* parameters);
using ClientAction = void (*)(void* client, const void* action);
using GameCondition = bool (*)(const void* condition);
using Mutex = void* (*)(void* result, const void* inplaceName, bool owned);
using NamedMutex = void* (*)(void* result, const char* name, bool owned);
using OpenArchive = void* (*)(void* archive, void* file, int endianness);
struct alignas(16) Transform { float rotation[4]; float position[4]; };
using Teleport = void (*)(void* component, const Transform* previous, const Transform* next);

// RVAs in the supported executable. These are native menu handlers; the game
// constructs, submits and destroys its own GameSessionParameters.
constexpr size_t hostFromMenu = 0x4DECB0;
constexpr size_t joinFromMenu = 0x4DED40;
constexpr size_t menuTick = 0x4DE2F0, menuTickSlot = 0xD75C38;
constexpr size_t lobbyTick = 0x55230, lobbyTickSlot = 0xD75868;
constexpr size_t lobbyLeave = 0x4DCD70, lobbyLeaveSlot = 0xD75880;
constexpr size_t selectLobbyLevel = 0x4DCFF0, selectLobbyMode = 0x4DD030, startLobbyLevel = 0x4DCFA0;
constexpr size_t makeLevelName = 0x651A0; // r::InplaceString<128>(const char*)
constexpr size_t loadingEnter = 0x4DB5D0, loadingEnterSlot = 0xD755C0;
constexpr size_t loadingTick = 0x4DB520, loadingTickSlot = 0xD755B0;
constexpr size_t inGameEnter = 0x4D9020, inGameEnterSlot = 0xD75068;
constexpr size_t soundUpdate = 0x3A5760, soundUpdateSlot = 0xD58E68, updateSoundParameters = 0x3A6410;
constexpr size_t clientCharacters = 0x1111108, serverCharacters = 0x1111110;
constexpr size_t loadPageSlot = 0xCE1168, campaignHudVtable = 0xD88FF0;
constexpr size_t aiEndFrameSlot = 0xCDAC08, aiWaitSlot = 0xCDAC10;
constexpr size_t worldBaselineSlot = 0xCDCAC0, managerReadySlot = 0xCDCAF0;
constexpr size_t multiplayerClientVtable = 0xD672A8, clientFacadeOffset = 136, networkClientOffset = 10944;
constexpr size_t clientActionSlot = 0xCDB250, focusLost = 0x11902D0;
constexpr size_t developerMode = 0x30DA30, developerModeSlot = 0xD4AF60;
// Returns from the local server auto-pause checks in coregame's GameWindow.
constexpr size_t windowFocusCheck = 0xA9C28, windowMinimizeCheck = 0xA9C84;
constexpr size_t outfitInit = 0x191E30, outfitInitSlot = 0xD1EC98, appendOutfit = 0x196620;
constexpr size_t activeCamera = 0x1166F18, playerCamera = 0x1166F28;
constexpr size_t playerCameraState = 0x1166F10, connectPlayerCamera = 0x4B8170;
constexpr size_t loadingParametersSlot = 0xCDBAC8, serverStreamingReady = 0x11A1E3D;
constexpr size_t enableManagerSlot = 0xCDCBD8, serverActionSlot = 0xCDB078;
constexpr size_t jumpStarted = 0x11902F8, jumpFinished = 0x11902FC;
constexpr size_t instanceMutexSlot = 0xCDF588;
constexpr size_t openArchiveSlot = 0xCDF288, selectAvatarsSlot = 0xCDBBD8;
constexpr size_t teleportSlot = 0xCDC400, jumpPointTeleportReturn = 0x4247F0;
constexpr size_t startupOptionsPtr = 0x1166E20;
constexpr size_t defaultServerPort = 0x1189540;
constexpr size_t profileFormat = 0xD766C0, lobbyPagePath = 0xD8C470;
constexpr unsigned short port = 10000;
constexpr char worldName[] = "gameworld", episodeName[] = "hub";
constexpr char entryPoint[] = "Entry_Lobby"; // packaged in the hub episode itself
constexpr Byte gameMode = 1; // GameModeSingletonComponentState::getGameMode() in retail

Byte* image;
Byte* coreImage;
char address[INET_ADDRSTRLEN];
bool hosting;
bool sessionRequested;
bool startLevel;
bool selectionRequested;
std::atomic_bool loadingLanWorld{false};
MakeAddress makeAddress;
AIFrame updateEndOfFrame;
Update waitForAIJobs;
WorldBaseline createWorldBaseline;
void (*sendManagerReady)(void* client, Byte manager);
void (*destroyAddress)(void*);
void (*destroyString)(void*);
LoadingParameters makeLoadingParameters;
bool (*avatarSelectionFinished)(const void* session);
void* (*playerController)(const void* session);
void* (*avatarObject)(const void* controller);
void (*setAvatarPrediction)(void* avatar, bool enabled);
EnableManager enableManager;
Update loadPage;
ServerAction sendServerAction;
bool (*serverRunning)(const void*);
Mutex originalMutex;
NamedMutex namedMutex;
const void* (*gameSession)(const void* client);
int (*clientIndex)(const void* session);
void* (*gameWindow)();
HWND (*windowHandle)(const void* window);
ClientAction sendClientAction;
OpenArchive openArchive;
Teleport teleport;
void* (*allocateGameMemory)(size_t size, size_t alignment);
void* (*makeMemoryFile)(void* file, const char* bytes, size_t size);
void* (*globalIDMap)();
Byte* (*findObject)(const void* map, const uint64_t* id);
void* (*serverController)(void* session, int slot);
int (*serverPlayerCount)(const void* session);
void (*bindAvatar)(void* controller, const uint32_t* object);
Update selectAvatars;

HWND lobbyWindow;
wchar_t originalTitle[256];
int lastCount = -1;
int lastSlot = -1;

template<typename T>
T& at(size_t rva)
{
    return *reinterpret_cast<T*>(image + rva);
}

template<typename T>
T exported(HMODULE module, const char* name)
{
    return reinterpret_cast<T>(GetProcAddress(module, name));
}

void logMessage(const char* message)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    char line[256];
    sprintf_s(line, "%02u:%02u:%02u [pid %lu] %s\r\n",
              now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId(), message);
    OutputDebugStringA(line);
    HANDLE file = CreateFileW(hosting ? L"ControlMultiplayer-host.log" : L"ControlMultiplayer-join.log",
                              FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written;
        WriteFile(file, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
        CloseHandle(file);
    }
}

class WritableRegion {
public:
    WritableRegion(size_t rva, size_t length) : data(image + rva), size(length)
    {
        writable = VirtualProtect(data, size, PAGE_READWRITE, &previous) != FALSE;
    }
    ~WritableRegion()
    {
        DWORD unused;
        if (writable)
            VirtualProtect(data, size, previous, &unused);
    }
    bool writable;
private:
    Byte* data;
    size_t size;
    DWORD previous{};
};

void* createProfileMutex(void* result, const void*, bool owned)
{
    // The EXE uses this import once to lock its profile at startup. Keep that
    // exclusion per LAN profile so the host and guest can run on the same PC.
    auto options = at<Byte*>(startupOptionsPtr);
    if (options) {
        options[0x120] = 1; // GameWindow's force-windowed constructor argument
        options[0x1F6] = 1; // allow resizing the window via its frame
        options[0x13B] = 1; // skipToMenu
        options[0x407] = 1; // alwaysInFocus: continue ticking in the background
    }
    return namedMutex(result, hosting ? "Control-CSRM-LH" : "Control-CSRM-LJ", owned);
}

void enableLevelManager(void* mask, Byte manager)
{
    // The retail campaign has spawned archetypes without a usable client
    // property table. This import is used only for the host's per-client
    // subscription mask. Leave those entities local to the server.
    constexpr Byte spawnedObjects = 2;
    if (manager != spawnedObjects)
        enableManager(mask, manager);
}

void* openPlayerLayer(void* archive, void* file, int endianness)
{
    auto methods = *static_cast<void***>(file);
    auto size = reinterpret_cast<size_t (*)(void*)>(methods[3])(file);
    if (size == playerLayer::retailSize) {
        playerLayer::Bytes original(size);
        reinterpret_cast<void (*)(void*, int64_t, int)>(methods[7])(file, 0, 1);
        reinterpret_cast<void (*)(void*, void*, size_t)>(methods[5])(file, original.data(), size);
        auto layer = playerLayer::addGuest(original);
        if (!layer.empty()) {
            // BufferedMemoryFile takes a copy. Give the read-only archive
            // ownership of it so unloading this layer releases both together.
            void* buffer = allocateGameMemory(336, 16);
            if (buffer) {
                makeMemoryFile(buffer, reinterpret_cast<const char*>(layer.data()), layer.size());
                openArchive(archive, buffer, endianness);
                static_cast<Byte*>(archive)[328] = 0;
                logMessage("Loaded the shared layer with a second player entity.");
                return archive;
            }
        }
    }
    return openArchive(archive, file, endianness);
}

void selectPlayerAvatars(void* session)
{
    // The normal tag scan returns eligible entities in hash iteration order.
    // Give the original campaign entity to slot 0 on every level launch.
    constexpr uint64_t serverOwner = 3ULL << 62;
    uint64_t hostID = playerLayer::jesse | serverOwner;
    uint64_t guestID = playerLayer::guestJesse | serverOwner;
    auto map = globalIDMap();
    Byte* host = findObject(map, &hostID);
    Byte* guest = findObject(map, &guestID);
    void* first = serverController(session, 0);
    void* second = serverController(session, 1);
    if (host && guest && first && second && serverPlayerCount(session) == 2) {
        bindAvatar(first, reinterpret_cast<const uint32_t*>(host + 40));
        bindAvatar(second, reinterpret_cast<const uint32_t*>(guest + 40));
        logMessage("Bound separate server avatars to LAN slots 0 and 1.");
    } else {
        selectAvatars(session);
    }
}

void placeAtJumpPoint(void* component, const Transform* previous, const Transform* next)
{
    if (_ReturnAddress() == image + jumpPointTeleportReturn) {
        const Byte* owner = *reinterpret_cast<const Byte* const*>(static_cast<Byte*>(component) + 40);
        auto id = *reinterpret_cast<const uint64_t*>(owner + 24) & ~(3ULL << 62);
        if (id == playerLayer::guestJesse) {
            // The campaign passes the same jump point to every eligible tag.
            // Keep the native orientation, height and character physics reset.
            Transform from = *previous, to = *next;
            from.position[0] -= 0.85f;
            to.position[0] -= 0.85f;
            from.position[2] -= 1.0f;
            to.position[2] -= 1.0f;
            teleport(component, &from, &to);
            return;
        }
    }
    teleport(component, previous, next);
}

void finishServerAIFrame(void* manager, float deltaTime)
{
    // The single-player server waits for this job before its next simulation
    // step. The multiplayer step omits the wait, so every pre-physics update
    // overwrites a live job handle until the 1024-entry pool is exhausted.
    updateEndOfFrame(manager, deltaTime);
    waitForAIJobs(manager);
}

void createGuestWorldBaseline(void* facade, int role)
{
    createWorldBaseline(facade, role);
    if (role != 1 || !loadingLanWorld)
        return;
    // Streaming units announce themselves when bound. The world manager
    // (episode layers) is created after the lobby handshake and never sends
    // that notification. Announce it only after its local baseline exists.
    auto client = static_cast<Byte*>(facade) - clientFacadeOffset;
    if (*reinterpret_cast<void**>(client) == image + multiplayerClientVtable)
        sendManagerReady(*reinterpret_cast<void**>(client + networkClientOffset), 1);
}

bool allowBackgroundWindow(const void* condition)
{
    const void* caller = _ReturnAddress();
    if (caller == coreImage + windowFocusCheck || caller == coreImage + windowMinimizeCheck)
        return true;
    return reinterpret_cast<GameCondition>(image + developerMode)(condition);
}

void dispatchClientAction(void* client, const void* action)
{
    // Both the window and the platform send ActionPLMConstrained on focus
    // loss. In-game it sends a session-wide pause RPC, even from a guest.
    if (action != image + focusLost)
        sendClientAction(client, action);
}

void initializeGuestOutfit(void* state)
{
    // The host's outfit initializer seeds the list from the packaged asset.
    // Without its default entry the guest never requests Jesse's mesh or
    // skeleton. Let the original initializer and streamer apply that outfit.
    auto outfit = static_cast<Byte*>(state);
    auto content = *reinterpret_cast<const Byte* const*>(outfit + 56);
    if (loadingLanWorld && (*reinterpret_cast<const unsigned long long*>(outfit + 24) >> 62) == 2 &&
        *reinterpret_cast<const int*>(outfit + 88) == 0 && content && *reinterpret_cast<const int*>(content + 24) > 0) {
        auto first = *reinterpret_cast<const int* const*>(content + 16);
        using Append = void* (*)(void* list, const int* id, const int* status);
        reinterpret_cast<Append>(image + appendOutfit)(outfit + 80, first, first + 1);
    }
    reinterpret_cast<Update>(image + outfitInit)(state);
}

void dispatchServerAction(void* server, const void* action, void* parameters)
{
    // Campaign jump points post to both state machines, even on a guest.
    // Its client handles the jump; there is no running local server for it.
    if ((action == image + jumpStarted || action == image + jumpFinished) &&
        (!server || !serverRunning(server)))
        return;
    sendServerAction(server, action, parameters);
}

void updateGuestSound(void* sound)
{
    if (at<void*>(serverCharacters)) {
        reinterpret_cast<Update>(image + soundUpdate)(sound);
    } else {
        // The second half of GameSoundManager::update reads the local server's
        // enemy list for combat music and dialogue. Listener, ambience and
        // playback still update on the client.
        reinterpret_cast<Update>(image + updateSoundParameters)(sound);
    }
}

void loadGuestPage(void* page)
{
    // The campaign HUD binds its loadout directly to the server's inventory.
    // A remote process still needs its lobby, loading and pause pages.
    if (*static_cast<void**>(page) != image + campaignHudVtable || at<void*>(serverCharacters))
        loadPage(page);
}

void updateMenu(void* menu)
{
    reinterpret_cast<Update>(image + menuTick)(menu);
    static bool consumed = false;
    if (consumed)
        return;
    consumed = true;
    if (static_cast<Byte*>(menu)[0x2D8]) {
        logMessage("The menu already has a session request; LAN launch cancelled.");
        return;
    }
    if (hosting && at<int>(defaultServerPort) != port) {
        logMessage("The game's default server port has changed; expected UDP 10000.");
        return;
    }
    char message[128];
    sprintf_s(message, "%s %s:%hu", hosting ? "Requesting LAN host at" : "Requesting direct-IP join to", address, port);
    logMessage(message);
    sessionRequested = true;
    if (hosting) {
        reinterpret_cast<Update>(image + hostFromMenu)(menu);
    } else {
        alignas(8) Byte serverAddress[0xA8];
        makeAddress(serverAddress, address, port);
        reinterpret_cast<Join>(image + joinFromMenu)(menu, serverAddress);
        destroyAddress(serverAddress);
    }
}

const char* stringText(const Byte* nativeString)
{
    return *reinterpret_cast<const char* const*>(nativeString + 8);
}

void* makeLevelParameters(void* result, int mode, const Byte* world, const Byte* episode,
                          const Byte* jumpPoint, bool loadJumpPointLayer, int saveSlot)
{
    if (mode == 3 && !*stringText(jumpPoint) && strcmp(stringText(world), worldName) == 0 &&
        strcmp(stringText(episode), episodeName) == 0) {
        alignas(8) Byte entry[160];
        reinterpret_cast<MakeLevelName>(image + makeLevelName)(entry, entryPoint);
        makeLoadingParameters(result, mode, world, episode, entry, true, saveSlot);
        destroyString(entry);
        return result;
    }
    return makeLoadingParameters(result, mode, world, episode, jumpPoint, loadJumpPointLayer, saveSlot);
}

void reportRoster(int count, int slot)
{
    if (count == lastCount && slot == lastSlot)
        return;
    lastCount = count;
    lastSlot = slot;
    char status[160];
    const char* role = hosting ? "host" : "join";
    if (count > 0)
        sprintf_s(status, "Control LAN %s | %s:%hu | lobby players: %d | local slot: %d", role, address, port, count, slot);
    else
        sprintf_s(status, "Control LAN %s | %s:%hu | waiting for lobby roster", role, address, port);
    logMessage(status);
    if (!lobbyWindow) {
        if (const void* window = gameWindow()) {
            lobbyWindow = windowHandle(window);
            if (lobbyWindow)
                DefWindowProcW(lobbyWindow, WM_GETTEXT, ARRAYSIZE(originalTitle), reinterpret_cast<LPARAM>(originalTitle));
        }
    }
    // CSRM's input subclass uses both ANSI and Unicode window procedures.
    // Use the window's Unicode title storage directly, for both get and set.
    wchar_t title[ARRAYSIZE(status)];
    if (lobbyWindow && MultiByteToWideChar(CP_UTF8, 0, status, -1, title, ARRAYSIZE(title)))
        DefWindowProcW(lobbyWindow, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(title));
}

void updateLobby(void* state)
{
    reinterpret_cast<Update>(image + lobbyTick)(state);
    if (!sessionRequested)
        return;
    auto lobby = static_cast<Byte*>(state);
    const void* session = gameSession(*reinterpret_cast<void**>(lobby + 0x10));
    if (!session)
        return;
    // The server's roster includes the in-process host. Until the first
    // roster arrives, the guest's transport also reports slot zero.
    int count = *reinterpret_cast<const int*>(lobby + 0xD8);
    int slot = count > 0 ? clientIndex(session) : -1;
    reportRoster(count, slot);
    if (!hosting || !startLevel || count < 2 || slot != 0 || lobby[0x19])
        return;

    if (!selectionRequested) {
        selectionRequested = true;
        alignas(8) Byte world[160], episode[160];
        auto makeName = reinterpret_cast<MakeLevelName>(image + makeLevelName);
        makeName(world, worldName);
        makeName(episode, episodeName);
        reinterpret_cast<SelectLevel>(image + selectLobbyLevel)(lobby, world, episode);
        reinterpret_cast<SelectMode>(image + selectLobbyMode)(lobby, gameMode);
        destroyString(episode);
        destroyString(world);
        logMessage("Requested gameworld / hub from the LAN lobby.");
        return;
    }

    // These are updated by the server's selection callback. Both RPCs must
    // have taken effect before the original Start Game handler runs.
    if (lobby[0x228] == gameMode && strcmp(stringText(lobby + 0xE8), worldName) == 0 &&
        strcmp(stringText(lobby + 0x188), episodeName) == 0) {
        logMessage("Server confirmed gameworld / hub; requesting level start.");
        reinterpret_cast<Update>(image + startLobbyLevel)(lobby);
    }
}

void enterLoading(void* state)
{
    reinterpret_cast<Update>(image + loadingEnter)(state);
    auto loading = static_cast<Byte*>(state);
    loadingLanWorld = *reinterpret_cast<const int*>(loading + 40) == 3 &&
        strcmp(stringText(loading + 48), worldName) == 0 && strcmp(stringText(loading + 208), episodeName) == 0;
    if (loadingLanWorld) {
        if (!hosting)
            at<Byte>(serverStreamingReady) = 0;
        char status[192];
        sprintf_s(status, "ClientStateLoadingLevel: %.40s / %.40s / %.40s | local slot: %d",
                  stringText(loading + 48), stringText(loading + 208), stringText(loading + 368), lastSlot);
        logMessage(status);
    }
}

void updateLoading(void* state)
{
    if (!hosting && loadingLanWorld && !at<Byte>(serverStreamingReady)) {
        const void* session = gameSession(*reinterpret_cast<void**>(static_cast<Byte*>(state) + 0x10));
        if (session && avatarSelectionFinished(session)) {
            // In retail the server sets this process-local flag on entering
            // episode streaming. Its later avatar-selection reply (including
            // "no avatar") is observable on a remote client. The loader still
            // checks its own layers, streaming jobs and textures afterward.
            at<Byte>(serverStreamingReady) = 1;
            logMessage("Host finished level setup; continuing guest episode streaming.");
        }
    }
    reinterpret_cast<Update>(image + loadingTick)(state);
}

void enterInGame(void* state)
{
    reinterpret_cast<Update>(image + inGameEnter)(state);
    if (loadingLanWorld) {
        const void* session = gameSession(*reinterpret_cast<void**>(static_cast<Byte*>(state) + 0x10));
        const void* controller = session ? playerController(session) : nullptr;
        void* avatar = controller ? avatarObject(controller) : nullptr;
        if (avatar) {
            // Retail only instantiates the locomotion and animation input components
            // on the server. Consume its states for the local avatar's mixer too.
            setAvatarPrediction(avatar, false);
            // The campaign camera follows the character manager's primary
            // instance, which otherwise belongs to whichever Jesse loaded last.
            if (auto characters = at<Byte*>(clientCharacters)) {
                auto instance = *reinterpret_cast<const uint32_t*>(static_cast<Byte*>(avatar) + 40);
                *reinterpret_cast<uint32_t*>(characters + 20) = instance;
                // Reconnect the follow target, previous transform and input
                // pins. Changing the primary handle alone only changes aim.
                auto camera = at<void**>(playerCameraState);
                if (camera && camera[146] && camera[147]) // tail and first-person camera states
                    reinterpret_cast<void* (*)()>(image + connectPlayerCamera)();
            }
        } else if (!hosting && controller && at<int>(activeCamera) == 1 && at<void*>(playerCamera)) {
            // Camera 0 already follows the replicated character. Only change
            // the view; leave the guest's controller and input ownership alone.
            at<int>(activeCamera) = 0;
            logMessage("Guest observing the host through the player camera.");
        }
        char status[128];
        sprintf_s(status, "Entered ClientStateInGame | local slot: %d | local avatar: %s | ID: %016llx", lastSlot,
                  avatar ? "present" : "none", avatar ? *reinterpret_cast<const uint64_t*>(static_cast<Byte*>(avatar) + 24) : 0ULL);
        logMessage(status);
        loadingLanWorld = false;
    }
}

void* leaveLobby(void* state)
{
    if (sessionRequested) {
        if (lobbyWindow)
            DefWindowProcW(lobbyWindow, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(originalTitle));
        lobbyWindow = nullptr;
        sessionRequested = false;
        logMessage("Left the LAN lobby.");
    }
    return reinterpret_cast<LeaveLobby>(image + lobbyLeave)(state);
}

bool matchesBuild(HMODULE module, DWORD timestamp, DWORD size)
{
    if (!module)
        return false;
    auto base = reinterpret_cast<const Byte*>(module);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    auto pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    return pe->FileHeader.TimeDateStamp == timestamp && pe->OptionalHeader.SizeOfImage == size;
}

bool install()
{
    constexpr char stockProfile[] = "%s\\Remedy\\Control\\";
    constexpr char hostProfile[sizeof(stockProfile)] = "%s\\Remedy\\CSRM-LH\\";
    constexpr char joinProfile[sizeof(stockProfile)] = "%s\\Remedy\\CSRM-LJ\\";
    constexpr char missingPage[] = "uiresources\\northlight\\multiplayerLobby.ui";
    constexpr char packagedPage[sizeof(missingPage)] = "uiresources\\p7\\index.ui";

    if (at<OpenArchive>(openArchiveSlot) != openArchive || at<Update>(selectAvatarsSlot) != selectAvatars ||
        at<Teleport>(teleportSlot) != teleport ||
        at<AIFrame>(aiEndFrameSlot) != updateEndOfFrame || at<Update>(aiWaitSlot) != waitForAIJobs ||
        at<WorldBaseline>(worldBaselineSlot) != createWorldBaseline ||
        at<decltype(sendManagerReady)>(managerReadySlot) != sendManagerReady ||
        at<ClientAction>(clientActionSlot) != sendClientAction ||
        at<GameCondition>(developerModeSlot) != reinterpret_cast<GameCondition>(image + developerMode) ||
        at<Update>(outfitInitSlot) != reinterpret_cast<Update>(image + outfitInit) ||
        memcmp(image + profileFormat, stockProfile, sizeof(stockProfile)) != 0 ||
        memcmp(image + lobbyPagePath, missingPage, sizeof(missingPage)) != 0 ||
        at<Mutex>(instanceMutexSlot) != originalMutex ||
        at<EnableManager>(enableManagerSlot) != enableManager ||
        at<ServerAction>(serverActionSlot) != sendServerAction ||
        at<LoadingParameters>(loadingParametersSlot) != makeLoadingParameters ||
        at<Update>(soundUpdateSlot) != reinterpret_cast<Update>(image + soundUpdate) ||
        at<Update>(loadPageSlot) != loadPage ||
        at<Update>(loadingEnterSlot) != reinterpret_cast<Update>(image + loadingEnter) ||
        at<Update>(loadingTickSlot) != reinterpret_cast<Update>(image + loadingTick) ||
        at<Update>(inGameEnterSlot) != reinterpret_cast<Update>(image + inGameEnter) ||
        at<Update>(menuTickSlot) != reinterpret_cast<Update>(image + menuTick) ||
        at<Update>(lobbyTickSlot) != reinterpret_cast<Update>(image + lobbyTick) ||
        at<LeaveLobby>(lobbyLeaveSlot) != reinterpret_cast<LeaveLobby>(image + lobbyLeave))
        return false;

    // XInput loads plugins on the startup thread before these states exist.
    // Obtain every writable region before changing the first one. The menu
    // and lobby vtables share one read-only page in this version.
    WritableRegion states(inGameEnterSlot, menuTickSlot - inGameEnterSlot + sizeof(Update));
    WritableRegion mutex(instanceMutexSlot, sizeof(Mutex));
    WritableRegion subscriptions(enableManagerSlot, sizeof(EnableManager));
    WritableRegion ai(aiEndFrameSlot, sizeof(AIFrame));
    WritableRegion baseline(worldBaselineSlot, sizeof(WorldBaseline));
    WritableRegion focus(clientActionSlot, sizeof(ClientAction));
    WritableRegion backgroundWindow(developerModeSlot, sizeof(GameCondition));
    WritableRegion outfit(outfitInitSlot, sizeof(Update));
    WritableRegion actions(serverActionSlot, sizeof(ServerAction));
    WritableRegion loading(loadingParametersSlot, sizeof(LoadingParameters));
    WritableRegion sound(soundUpdateSlot, sizeof(Update));
    WritableRegion pageLoader(loadPageSlot, sizeof(Update));
    WritableRegion profile(profileFormat, sizeof(stockProfile));
    WritableRegion page(lobbyPagePath, sizeof(missingPage));
    WritableRegion archives(openArchiveSlot, sizeof(OpenArchive));
    WritableRegion avatars(selectAvatarsSlot, sizeof(Update));
    WritableRegion placement(teleportSlot, sizeof(Teleport));
    if (!states.writable || !mutex.writable || !subscriptions.writable || !actions.writable || !loading.writable ||
        !sound.writable || !pageLoader.writable || !profile.writable || !page.writable ||
        !ai.writable || !baseline.writable || !focus.writable || !backgroundWindow.writable || !outfit.writable ||
        !archives.writable || !avatars.writable || !placement.writable)
        return false;

    memcpy(image + profileFormat, hosting ? hostProfile : joinProfile, sizeof(stockProfile));
    memcpy(image + lobbyPagePath, packagedPage, sizeof(missingPage));
    at<Mutex>(instanceMutexSlot) = &createProfileMutex;
    if (startLevel) {
        at<Update>(selectAvatarsSlot) = &selectPlayerAvatars;
        at<GameCondition>(developerModeSlot) = &allowBackgroundWindow;
        at<AIFrame>(aiEndFrameSlot) = &finishServerAIFrame;
        at<EnableManager>(enableManagerSlot) = &enableLevelManager;
    }
    if (!hosting) {
        at<Update>(outfitInitSlot) = &initializeGuestOutfit;
        at<WorldBaseline>(worldBaselineSlot) = &createGuestWorldBaseline;
        at<ServerAction>(serverActionSlot) = &dispatchServerAction;
        at<Update>(soundUpdateSlot) = &updateGuestSound;
        at<Update>(loadPageSlot) = &loadGuestPage;
    }
    if (startLevel || !hosting) {
        at<OpenArchive>(openArchiveSlot) = &openPlayerLayer;
        at<Teleport>(teleportSlot) = &placeAtJumpPoint;
        at<ClientAction>(clientActionSlot) = &dispatchClientAction;
        at<LoadingParameters>(loadingParametersSlot) = &makeLevelParameters;
    }
    at<Update>(loadingTickSlot) = &updateLoading;
    at<Update>(loadingEnterSlot) = &enterLoading;
    at<Update>(inGameEnterSlot) = &enterInGame;
    at<Update>(lobbyTickSlot) = &updateLobby;
    at<LeaveLobby>(lobbyLeaveSlot) = &leaveLobby;
    at<Update>(menuTickSlot) = &updateMenu;
    return true;
}

void initialize()
{
    HMODULE exe = GetModuleHandleW(nullptr);
    if (exe != GetModuleHandleW(L"Control_DX11.exe"))
        return;
    char guest[INET_ADDRSTRLEN];
    DWORD hostLength = GetEnvironmentVariableA("CSRM_LAN_HOST", address, sizeof(address));
    DWORD joinLength = GetEnvironmentVariableA("CSRM_LAN_JOIN", guest, sizeof(guest));
    if (!hostLength && !joinLength)
        return;
    hosting = hostLength != 0;
    if ((hostLength && joinLength) || hostLength >= sizeof(address) || joinLength >= sizeof(guest)) {
        logMessage("Specify exactly one LAN role and IPv4 address.");
        return;
    }
    if (!hosting)
        strcpy_s(address, guest);
    char start[2]{};
    startLevel = hosting && GetEnvironmentVariableA("CSRM_LAN_START_LEVEL", start, sizeof(start)) == 1 && start[0] == '1';
    IN_ADDR ip{};
    if (InetPtonA(AF_INET, address, &ip) != 1 || ip.S_un.S_un_b.s_b1 == 0 || ip.S_un.S_un_b.s_b1 >= 224) {
        logMessage("Invalid unicast IPv4 address.");
        return;
    }
    HMODULE core = GetModuleHandleW(L"coregame_rmdwin7_f.dll");
    HMODULE net = GetModuleHandleW(L"network_rmdwin7_f.dll");
    HMODULE rl = GetModuleHandleW(L"rl_rmdwin7_f.dll");
    HMODULE ui = GetModuleHandleW(L"ui_rmdwin7_f.dll");
    HMODULE bonsai = GetModuleHandleW(L"bonsai_rmdwin7_f.dll");
    if (!matchesBuild(exe, 0x5D63A177, 0x12A0000) || !matchesBuild(core, 0x5D63A089, 0x8E1000) ||
        !matchesBuild(net, 0x5D63A02F, 0xF0000) || !matchesBuild(rl, 0x5D639FB7, 0x3D4000)) {
        logMessage("Unsupported Control build.");
        return;
    }
    image = reinterpret_cast<Byte*>(exe);
    coreImage = reinterpret_cast<Byte*>(core);
    originalMutex = exported<Mutex>(rl, "??0NamedMutex@r@@QEAA@AEBV?$InplaceString@$0IA@@1@_N@Z");
    namedMutex = exported<NamedMutex>(rl, "??0NamedMutex@r@@QEAA@PEBD_N@Z");
    makeAddress = exported<MakeAddress>(net, "??0NetworkAddress@net@@QEAA@PEBDG@Z");
    updateEndOfFrame = exported<AIFrame>(bonsai, "?updateEndOfFrame@BonsaiManager@bonsai@@QEAAXM@Z");
    waitForAIJobs = exported<Update>(bonsai, "?waitForAIJobs@BonsaiManager@bonsai@@QEAAXXZ");
    createWorldBaseline = exported<WorldBaseline>(net, "?createWorldStateBaseline@NetworkStateFacade@net@@QEAAXW4NetworkRole@2@@Z");
    sendManagerReady = exported<decltype(sendManagerReady)>(net, "?sendManagerReady@NetworkGameClient@net@@QEAAXE@Z");
    destroyAddress = exported<decltype(destroyAddress)>(net, "??1NetworkAddress@net@@QEAA@XZ");
    destroyString = exported<decltype(destroyString)>(rl, "??1String@r@@IEAA@XZ");
    makeLoadingParameters = exported<LoadingParameters>(core, "??0ProgramFlowLoadingStateParameters@coregame@@QEAA@V?$OSPEnum@W4Mode@ProgramFlowLoadingStateParameters@coregame@@@r@@AEBVString@3@11_NH@Z");
    avatarSelectionFinished = exported<decltype(avatarSelectionFinished)>(core, "?isAvatarSelectionFinished@ClientGameSession@coregame@@QEBA_NXZ");
    playerController = exported<decltype(playerController)>(core, "?getPlayerController@ClientGameSession@coregame@@QEAAPEAVClientPlayerController@2@XZ");
    avatarObject = exported<decltype(avatarObject)>(core, "?getAvatarObject@ClientPlayerController@coregame@@QEAAPEAVEntityState@2@XZ");
    setAvatarPrediction = exported<decltype(setAvatarPrediction)>(rl, "?setClientSidePrediction@GameObjectState@r@@UEAAX_N@Z");
    openArchive = exported<OpenArchive>(rl, "??0FileArchive@r@@QEAA@AEAVBaseFile@1@W4Endianness@1@@Z");
    teleport = exported<Teleport>(core, "?teleport@TransformComponentState@coregame@@QEAAXVSIMDTransform@m@@0@Z");
    allocateGameMemory = exported<decltype(allocateGameMemory)>(rl, "?allocateMemory@r@@YAPEAX_K0@Z");
    makeMemoryFile = exported<decltype(makeMemoryFile)>(rl, "??0BufferedMemoryFile@r@@QEAA@PEBD_K@Z");
    globalIDMap = exported<decltype(globalIDMap)>(rl, "?getInstance@GlobalIDMap@r@@SAPEAV12@XZ");
    findObject = exported<decltype(findObject)>(rl, "?getPointer@GlobalIDMap@r@@QEBAPEAXAEBVGlobalID@2@@Z");
    serverController = exported<decltype(serverController)>(core, "?getPlayerController@ServerGameSession@coregame@@QEAAPEAVServerPlayerController@2@H@Z");
    serverPlayerCount = exported<decltype(serverPlayerCount)>(core, "?getPlayerCount@ServerGameSession@coregame@@QEBAHXZ");
    bindAvatar = exported<decltype(bindAvatar)>(core, "?setAvatarObject@ServerPlayerController@coregame@@QEAAXAEBV?$GameObjectStatePointer@VEntityState@coregame@@U?$enable_if@$00X@std@@@r@@@Z");
    selectAvatars = exported<Update>(core, "?trySelectAvatarForAllPlayers@ServerGameSession@coregame@@QEAAXXZ");
    enableManager = exported<EnableManager>(net, "?set@ManagerMask@net@@QEAAXE@Z");
    loadPage = exported<Update>(ui, "?loadPage@Page@ui@@QEAAXXZ");
    sendServerAction = exported<ServerAction>(core, "?sendAction@GameServerBase@coregame@@QEAAXAEBUID@StateMachineDefinition@r@@PEAUEventParameters@45@@Z");
    serverRunning = exported<decltype(serverRunning)>(core, "?isRunning@GameServerBase@coregame@@QEBA_NXZ");
    gameSession = exported<decltype(gameSession)>(core, "?getGameSession@GameClientBase@coregame@@QEBAPEBVClientGameSession@2@XZ");
    clientIndex = exported<decltype(clientIndex)>(core, "?getClientIndex@ClientGameSession@coregame@@QEBAHXZ");
    gameWindow = exported<decltype(gameWindow)>(core, "?getInstance@GameWindow@coregame@@SAPEAV12@XZ");
    windowHandle = exported<decltype(windowHandle)>(core, "?getHWND@GameWindow@coregame@@QEBAPEAUHWND__@@XZ");
    sendClientAction = exported<ClientAction>(core, "?sendActionThreadSafe@GameClientBase@coregame@@QEAAXAEBUID@StateMachineDefinition@r@@@Z");
    if (!originalMutex || !namedMutex || !makeAddress || !destroyAddress || !destroyString ||
        !makeLoadingParameters || !avatarSelectionFinished || !enableManager || !sendServerAction ||
        !serverRunning || !gameSession || !clientIndex || !playerController || !avatarObject || !setAvatarPrediction ||
        !gameWindow || !windowHandle || !updateEndOfFrame || !waitForAIJobs || !createWorldBaseline ||
        !sendManagerReady || !loadPage || !sendClientAction || !openArchive || !allocateGameMemory || !makeMemoryFile ||
        !globalIDMap || !findObject || !serverController || !serverPlayerCount || !bindAvatar || !selectAvatars ||
        !teleport || !install()) {
        logMessage("LAN setup did not match this build. No changes applied.");
        return;
    }
    logMessage("LAN launch armed.");
}
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        initialize();
    return TRUE;
}
