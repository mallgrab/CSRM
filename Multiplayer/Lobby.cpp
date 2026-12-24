#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include "Lobby.h"
#include "Hacks.h"
#include "MultiplayerInternal.h"

namespace lan {
bool appendPageControls(NLResourceHandler*, std::string&, const char*, const char*);
const char* hudControls();
}

namespace lobby {
using lan::destroyString;
using lan::DestroyString;
using lan::loadLanPage;
using lan::loadPage;
using lan::LoadPage;
using lan::LoadingParameters;
using lan::makeLevelParameters;
using lan::makeLoadingParameters;

bool hosting;
std::atomic<playerLayer::Mode> activeMode{playerLayer::cooperative};
ClearString clearString;
GetGameSession gameSession;
ReadyForBindings readyForBindings;

namespace {
using Byte = unsigned char;
using Join = void (*)(NLMainMenuState* menu, const NLNetworkAddress* address);
using MakeAddress = NLNetworkAddress* (*)(NLNetworkAddress* result, const char* ip, unsigned short port);

using MakeLevelName = NLLevelName* (*)(NLLevelName* result, const char* text);
using SelectLevel = void (*)(NLLobbyState* lobby, const NLLevelName* world, const NLLevelName* episode);
using SelectMode = void (*)(NLLobbyState* lobby, Byte mode);

using ReadResource = void (*)(NLResourceHandler* handler, NLUIGTRequest* request, NLUIGTResponse* response);
using BindEvent = void (*)(NLPage* page, int kind, const NLString64* name, NLEventHandler* handler);

// RVAs in the supported executable. These are native menu handlers; the game
// constructs, submits and destroys its own GameSessionParameters.
constexpr size_t hostFromMenu = 0x4DECB0;
constexpr size_t joinFromMenu = 0x4DED40;
constexpr size_t menuTick = 0x4DE2F0, menuTickSlot = 0xD75C38;
constexpr size_t menuEnter = 0x4DE580, menuEnterSlot = 0xD75C48;
constexpr size_t menuLeave = 0x4DE790;

constexpr size_t lobbyTick = 0x55230, lobbyTickSlot = 0xD75868;
constexpr size_t lobbyEnter = 0x4DCB20, lobbyEnterSlot = 0xD75878, assignPlayerNames = 0x4DD0F0;
constexpr size_t lobbyLeave = 0x4DCD70, lobbyLeaveSlot = 0xD75880;
constexpr size_t selectLobbyLevel = 0x4DCFF0, selectLobbyMode = 0x4DD030, startLobbyLevel = 0x4DCFA0;
constexpr size_t mainMenuVtable = 0xD8CD20, lobbyPageVtable = 0xD8C4A8;
constexpr size_t readResourceRva = 0x2AFC0; // ui_rmdwin7_f.dll

constexpr size_t menuFailureReturn = 0x4DEF85;
constexpr size_t defaultServerPort = 0x1189540;
constexpr unsigned short port = 10000;
constexpr char packagedLobbyPage[sizeof(missingPage)] = "uiresources\\p7\\index.ui";

constexpr Sector sectors[] = {
    {"hub", "Executive Sector", "Mail_Corridor", "Pneumatics", 0x2812D8B6BB80C09C, true},
    {"maintenance", "Maintenance", "Quarry", "Black Rock Quarry", 0x29CC5C3F4B8F009C, true},
    {"research", "Research", "Thresmold_Hub", "The Pit", 0x275BE0C6F22B409C, false},
    {"containment", "Containment", "Archive_Langston_Office", "Archives", 0x1A5509D450CA809C, true}
};

constexpr Destination destinations[] = {
    {sectors[0], "control_point_hub::PublicInterface", "Central Executive"},
    {sectors[0], "Dead_Letter_Department", "Dead Letters"},
    {sectors[0], "Pipe_mail_room", "Pneumatics"},
    {sectors[0], "control_point_Mail_Room::PublicInterface", "Mail Room"},
    {sectors[0], "Entry_Lobby", "Entrance Lobby"},
    {sectors[1], "control_point_004_map_room::PublicInterface", "Atlas Chamber"},
    {sectors[1], "control_point_005_quarry::PublicInterface", "Quarry Entrance"},
    {sectors[1], "control_point_007_ahti::PublicInterface", "Foundation"},
    {sectors[1], "control_point_010_powerplant::PublicInterface", "NSC Power Plant"},
    {sectors[1], "WaterCave_Main", "NSC Coolant Pumps"},
    {sectors[2], "Parapsychology_ControlPoint", "Parapsychology"},
    {sectors[2], "Ritual_ControlPoint", "Ritual Division"},
    {sectors[2], "control_point_Central::PublicInterface", "Central Research"},
    {sectors[3], "Logistics_Lobby", "Logistics"},
    {sectors[3], "Transport_Corridor", "Transit Corridor"},
    {sectors[3], "Ordinary_Entrance", "Ordinary AWE"},
    {sectors[3], "Threshold_Clock_Room", "Sealed Threshold Hall"},
    {sectors[3], "Panopticon_Elevator", "Panopticon"}
};

Byte* image;
Byte* uiImage;
char address[INET_ADDRSTRLEN];
bool sessionRequested;
bool connectPressed;
std::atomic_bool connectionFailed{false};

bool autoStart;
bool autoLobby;
playerLayer::Mode launchMode = playerLayer::cooperative;
bool startPressed;
bool selectionRequested;
playerLayer::Mode selectedMode = playerLayer::cooperative;
const Destination* selected = &destinations[0];

const Destination* menuTravel;

std::atomic_bool mainMenuDocument{true};
std::atomic_bool lobbyDocument{false};
std::string setupHtml, lobbyHtml, travelControls[2];

char roster[128];
ULONGLONG nextTitleUpdate;
int lastCount = -1;
int lastSlot = -1;

MakeAddress makeAddress;
typedef void (*DestroyAddress)(NLNetworkAddress* address);
DestroyAddress destroyAddress;

ReadResource readResource;
BindEvent bindEvent;
typedef void (*TriggerEvent)(NLPage*, const char*);
TriggerEvent triggerEvent;

typedef const char* (*CreationResult)(unsigned int result);
typedef int (*ClientIndex)(const NLClientSession* session);
using GetPingMs = float (*)(const NLNetworkClient*);
typedef NLGameWindow* (*GetGameWindow)(void);
typedef HWND (*WindowHandle)(const NLGameWindow* window);
CreationResult creationResult;
ClientIndex clientIndex;
GetPingMs getPingMs;
GetGameWindow gameWindow;
WindowHandle windowHandle;

void (*resetGameplay)();
void (*bindLobbyPins)();
void (*bindPlayerPins)(playerLayer::Mode);

template<typename T>
T& at(size_t rva)
{
    return *(T*)(image + rva);
}

template<typename State, typename... Args>
void callStateMethod(size_t rva, State* state, Args... args)
{
    ((void (*)(State*, Args...))(image + rva))(state, args...);
}

template<typename T>
T exported(HMODULE module, const char* name)
{
    return (T)GetProcAddress(module, name);
}

bool validAddress(const char* text)
{
    IN_ADDR ip{};

    return text && InetPtonA(AF_INET, text, &ip) == 1 && ip.S_un.S_un_b.s_b1 > 0 && ip.S_un.S_un_b.s_b1 < 224;
}

bool prepareMenu(HMODULE plugin)
{
    HRSRC resource = FindResourceW(plugin, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));

    if (!resource)
        return false;

    const char* const html = (const char*)LockResource(LoadResource(plugin, resource));

    if (!html)
        return false;

    setupHtml.assign(html, SizeofResource(plugin, resource));
    lobbyHtml = setupHtml;

    constexpr char marker[] = "/*CSRM_CONFIG*/ {}";
    size_t index = setupHtml.find(marker);

    if (index == std::string::npos)
        return false;

    // All interpolated strings are from the table above or a validated IPv4.
    std::string config;

    if (hosting)
        config = "{host:true";
    else
        config = "{host:false";

    if (autoStart)
        config += ",autoStart:true";
    else
        config += ",autoStart:false";

    config += ",mode:";
    config += (char)('0' + launchMode);
    config.append(",address:'").append(address);
    config.append("',world:'").append(worldName);
    config += "',maps:[";

    for (const Destination& map : destinations) {
        config.append("{episode:\"").append(map.jumpPoint);
        config.append("\",label:\"").append(map.sector.label);
        config.append("\",spawn:\"").append(map.label);
        config.append("\",arena:\"").append(map.sector.arena);
        config += "\"},";
    }

    config += "],lobby:";
    setupHtml.replace(index, sizeof(marker) - 1, config + "false}");
    lobbyHtml.replace(index, sizeof(marker) - 1, config + "true}");

    for (int survival = 0; hosting && survival < 2; survival++) {
        std::string& controls = travelControls[survival];
        controls = "<aside style='position:absolute;right:8%;top:10%;z-index:100;color:white;font:2.4vh Arial'>"
            "<style>#lan-sectors button,#lan-travel{background:#242424;color:white;border:1px solid #aaa;"
            "padding:.7em 1em;font:inherit;cursor:pointer}#lan-sectors button:hover,#lan-travel:hover{background:#71352f}</style>"
            "<button id='lan-travel' onclick=\"var p=document.getElementById('lan-sectors');"
            "if (p.style.display === 'none') p.style.display = 'block'; "
            "else p.style.display = 'none';\">Change sector</button>"
            "<div id='lan-sectors' style='display:none;background:#232323;padding:.5em'>Travel together to:";
        for (const Sector& sector : sectors) {
            if (!survival) {
                controls += "<button style='display:block;width:100%' onclick=\"var a=this.nextElementSibling;"
                    "var open=a.style.display==='none';var groups=this.parentNode.getElementsByTagName('section');"
                    "for(var i=0;i<groups.length;i++)groups[i].style.display='none';"
                    "a.style.display=open?'block':'none'\">";
                controls.append(sector.label).append("</button><section style='display:none'>");
            }
            for (const Destination& map : destinations) {
                if (&map.sector != &sector)
                    continue;
                controls.append("<button style='display:block;width:100%' onclick=\"engine.trigger('OnLevelSelected','gameworld','")
                    .append(map.jumpPoint).append("','');engine.trigger('OnResumeClicked')\">")
                    .append(survival ? sector.arena : map.label).append("</button>");
                if (survival)
                    break;
            }
            if (!survival)
                controls += "</section>";
        }
        controls += "</div></aside>";
    }

    return true;
}

void readMenuResource(NLResourceHandler* handler, NLUIGTRequest* request, NLUIGTResponse* response)
{
    const char* url = request->methods->url(request);
    const std::string* html = nullptr;
    std::string packagedPage;

    if (strcmp(url, "coui://base/uiresources/p7/menu.html") == 0) {
        if (mainMenuDocument)
            html = &setupHtml;
        else if (hosting && lan::appendPageControls(handler, packagedPage, "uiresources/p7/menu.html", travelControls[activeMode == playerLayer::survival].c_str()))
            html = &packagedPage;
    } else if (lobbyDocument && strcmp(url, "coui://base/uiresources/p7/index.html") == 0) {
        html = &lobbyHtml;
    } else if (strcmp(url, "coui://base/uiresources/p7/hud.html") == 0) {
        if (lan::appendPageControls(handler, packagedPage, "uiresources/p7/hud.html", lan::hudControls()))
            html = &packagedPage;
    }

    if (!html) {
        readResource(handler, request, response);
        return;
    }

    NLUIGTResponseMethods* methods = response->methods;

    methods->status(response, 200);
    methods->length(response, html->size());
    methods->write(response, html->data(), html->size());
    methods->finish(response);
    methods->release(response);

    if (html == &setupHtml)
        logMessage("Opened the LAN setup menu.");
    else if (html == &lobbyHtml)
        logMessage("Opened the LAN lobby menu.");
}

void hostPressed(NLPage*)
{
    if (hosting)
        connectPressed = true;
}

void joinPressed(NLPage*, const NLString64* ip)
{
    if (!hosting && ip->string.length < sizeof(address) && validAddress(ip->string.text)) {
        strcpy_s(address, ip->string.text);
        connectPressed = true;
    }
}

void mapPressed(NLPage*, const NLLevelName* world, const NLLevelName* episode)
{
    const Destination* const map = findDestination(world->string.text, episode->string.text);

    if (hosting && map && map != selected) {
        selected = map;
        selectionRequested = false;
        startPressed = autoStart;
    }
}

void startLevelPressed(NLPage*)
{
    if (hosting)
        startPressed = true;
}

void modePressed(NLPage*, Byte mode)
{
    if (hosting && mode >= playerLayer::cooperative && mode <= playerLayer::survival && mode != selectedMode) {
        selectedMode = (playerLayer::Mode)mode;
        selectionRequested = false;
        startPressed = autoStart;
    }
}

void travelPressed(NLPage*, const NLString64* world, const NLString64* episode, const NLString64*)
{
    menuTravel = findDestination(world->string.text, episode->string.text);
}

void bindLanEvent(NLPage* page, int kind, const NLString64* name, NLEventHandler* handler)
{
    // Keep Coherent's native argument decoding and ownership. Only replace
    // the member entry point on the matching page, before it is registered.
    if (page->vtable == image + mainMenuVtable && mainMenuDocument) {
        if (strcmp(name->string.text, "OnJoinServer") == 0)
            handler->callback = (void (*)())&joinPressed;
        else if (strcmp(name->string.text, "OnCreateServer") == 0)
            handler->callback = (void (*)())&hostPressed;
    } else if (hosting && page->vtable == image + mainMenuVtable && strcmp(name->string.text, "OnLevelSelected") == 0) {
        handler->callback = (void (*)())&travelPressed;
    } else if (page->vtable == image + lobbyPageVtable) {
        if (strcmp(name->string.text, "uiOnSelectedLevelChanged") == 0)
            handler->callback = (void (*)())&mapPressed;
        else if (strcmp(name->string.text, "uiOnSelectedGameModeChanged") == 0)
            handler->callback = (void (*)())&modePressed;
        else if (strcmp(name->string.text, "uiOnStartGamePressed") == 0)
            handler->callback = (void (*)())&startLevelPressed;
    }

    bindEvent(page, kind, name, handler);
}

void enterMenu(NLMainMenuState* menu)
{
    resetGameplay();
    menuTravel = nullptr;

    mainMenuDocument = true;
    nextTitleUpdate = 0;

    callStateMethod(menuEnter, menu);
}

void leaveMenu(NLMainMenuState* menu)
{
    mainMenuDocument = false;

    callStateMethod(menuLeave, menu);
}

const char* describeCreationResult(unsigned int result)
{
    const char* text = creationResult(result);

    if (_ReturnAddress() == image + menuFailureReturn) {
        logMessage(text);
        connectionFailed = true;
    }

    return text;
}

void updateMenu(NLMainMenuState* state, float deltaTime)
{
    callStateMethod(menuTick, state, deltaTime);
    updateWindowTitle(nullptr);

    if (connectionFailed && sessionRequested) {
        // A failed direct connection leaves its ClientGameSession allocated.
        // Use the same deferred teardown as Leave Lobby before offering retry.
        if (state->state.client->session) {
            state->state.client->disconnectRequested = true;
            return;
        }

        if (at<NLSessionManager*>(sessionManagerPtr)->sessionActive ||
            !state->page || !readyForBindings(&state->page->base.page))
            return;

        state->sessionPending = false;
        sessionRequested = false;
        connectionFailed = false;

        triggerEvent(&state->page->base.page, "CSRMConnectionFailed");
        logMessage("Connection failed; the LAN setup menu is ready to retry.");
    }

    if (autoLobby && !state->sessionPending && state->page && readyForBindings(&state->page->base.page)) {
        autoLobby = false;
        connectPressed = true;
    }
    if (!connectPressed)
        return;

    connectPressed = false;

    if (state->sessionPending)
        return;

    if (hosting && at<int>(defaultServerPort) != port) {
        logMessage("The game's default server port has changed; expected UDP 10000.");
        triggerEvent(&state->page->base.page, "CSRMConnectionFailed");
        return;
    }

    char message[128];

    if (hosting)
        sprintf_s(message, "Requesting LAN host at %s:%hu", address, port);
    else
        sprintf_s(message, "Requesting direct-IP join to %s:%hu", address, port);
    logMessage(message);

    sessionRequested = true;
    selected = &destinations[0];
    selectedMode = launchMode;
    selectionRequested = false;
    startPressed = autoStart;
    lastCount = lastSlot = -1;

    if (hosting) {
        callStateMethod(hostFromMenu, state);
    } else {
        NLNetworkAddress serverAddress;

        makeAddress(&serverAddress, address, port);
        ((Join)(image + joinFromMenu))(state, &serverAddress);
        destroyAddress(&serverAddress);
    }
}

void reportRoster(int count, int slot)
{
    if (count == lastCount && slot == lastSlot)
        return;

    lastCount = count;
    lastSlot = slot;

    if (count > 0)
        sprintf_s(roster, " | %s:%hu | lobby players: %d | local slot: %d", address, port, count, slot);
    else
        sprintf_s(roster, " | %s:%hu | waiting for lobby roster", address, port);

    nextTitleUpdate = 0;
    char status[160];
    sprintf_s(status, "Control LAN %s%s", hosting ? "host" : "join", roster);
    logMessage(status);
}

void enterLobby(NLLobbyState* lobby)
{
    bindLobbyPins();
    // This state survives a disconnect. Only a roster and selection from
    // this session may enable Start, including on an automatic launch.
    NLVector emptyNames{};
    using AssignNames = NLVector* (*)(NLVector*, const NLVector*);

    ((AssignNames)(image + assignPlayerNames))(&lobby->playerNames, &emptyNames);
    clearString(&lobby->world.string);
    clearString(&lobby->episode.string);

    lobby->gameMode = 0;
    activeMode = playerLayer::cooperative;
    lobbyDocument = true;

    callStateMethod(lobbyEnter, lobby);
}

void updateLobby(NLLobbyState* lobby, float deltaTime)
{
    // The native lobby tick can construct the initial loading parameters
    // before leaving this state. Use the server-confirmed selection here.
    if (lobby->gameMode >= playerLayer::cooperative && lobby->gameMode <= playerLayer::survival)
        activeMode = (playerLayer::Mode)lobby->gameMode;

    callStateMethod(lobbyTick, lobby, deltaTime);

    if (!sessionRequested)
        return;

    const NLClientSession* const session = gameSession(lobby->state.client);

    if (!session)
        return;

    if (hosting && lobby->state.client->closing) {
        // The host cannot wait for the local server to expel its own slot.
        // Finish the Leave operation on the next client update, after the
        // normal handler has installed its return-to-menu callback.
        lobby->state.client->disconnectRequested = true;
        return;
    }

    // The server's roster includes the in-process host. Until the first
    // roster arrives, the guest's transport also reports slot zero.
    int count = (int)lobby->playerNames.count;
    int slot = -1;

    if (count > 0)
        slot = clientIndex(session);

    reportRoster(count, slot);
    updateWindowTitle(lobby->state.client);

    if (count != 2)
        startPressed = autoStart;

    if (!hosting || slot != 0 || lobby->startPending)
        return;

    if (!selectionRequested) {
        selectionRequested = true;

        NLLevelName world, episode;
        MakeLevelName makeName = (MakeLevelName)(image + makeLevelName);

        makeName(&world, worldName);
        // The native lobby broadcasts two names. Use the unique jump name
        // until makeLevelParameters resolves it on each machine.
        makeName(&episode, selected->jumpPoint);

        ((SelectLevel)(image + selectLobbyLevel))(lobby, &world, &episode);
        ((SelectMode)(image + selectLobbyMode))(lobby, selectedMode);

        destroyString(&episode.string);
        destroyString(&world.string);

        char status[160];
        sprintf_s(status, "Requested %s / %s, mode %u from the LAN lobby.", worldName, selected->jumpPoint, (unsigned)selectedMode);
        logMessage(status);
        return;
    }

    // These are updated by the server's selection callback. Both RPCs must
    // have taken effect before the original Start Game handler runs.
    if (startPressed && count == 2 && lobby->gameMode == selectedMode &&
        findDestination(lobby->world.string.text, lobby->episode.string.text) == selected) {
        // Flow connections cache their callbacks when the level is loaded.
        bindPlayerPins(selectedMode);
        activeMode = selectedMode;

        char status[160];
        sprintf_s(status, "Server confirmed %s / %s, mode %u; requesting level start.", worldName, selected->jumpPoint, (unsigned)selectedMode);
        logMessage(status);

        startPressed = false;
        callStateMethod(startLobbyLevel, lobby);
    }
}

void leaveLobby(NLLobbyState* lobby)
{
    if (lobby->gameMode == playerLayer::deathmatch || lobby->gameMode == playerLayer::survival)
        activeMode = (playerLayer::Mode)lobby->gameMode;
    else
        activeMode = playerLayer::cooperative;

    lobbyDocument = false;

    if (sessionRequested) {
        roster[0] = 0;
        nextTitleUpdate = 0;
        sessionRequested = false;
        logMessage("Left the LAN lobby.");
    }

    callStateMethod(lobbyLeave, lobby);
}
}

const Destination* findDestination(const char* world, const char* episode)
{
    if (strcmp(world, worldName) == 0) {
        for (const Destination& map : destinations) {
            if (strcmp(map.jumpPoint, episode) == 0 || strcmp(map.sector.episode, episode) == 0)
                return &map;
        }
    }

    return nullptr;
}

const char* jumpPointForMode(const Destination& map)
{
    if (activeMode == playerLayer::survival)
        return map.sector.survivalJump;

    return map.jumpPoint;
}

void logMessage(const char* message)
{
    SYSTEMTIME now;
    GetLocalTime(&now);

    char line[256];
    sprintf_s(line, "%02u:%02u:%02u [pid %lu] %s\r\n",
              now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId(), message);

    OutputDebugStringA(line);

    const wchar_t* logPath = L"ControlMultiplayer-join.log";

    if (hosting)
        logPath = L"ControlMultiplayer-host.log";

    HANDLE file = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    if (file != INVALID_HANDLE_VALUE) {
        DWORD written;

        WriteFile(file, line, (DWORD)strlen(line), &written, nullptr);
        CloseHandle(file);
    }
}

bool readLaunchArguments(int count, wchar_t** args, double& fps, bool& forceWindowed, int& latencyMs, bool& headless)
{
    constexpr wchar_t addressOption[] = L"-csrm-address=", capOption[] = L"-csrm-frame-cap=";
    const wchar_t* ip = nullptr;
    const wchar_t* cap = nullptr;
    constexpr wchar_t latencyOption[] = L"-csrm-latency-ms=";
    constexpr wchar_t modeOption[] = L"-csrm-mode=";
    const wchar_t* latency = nullptr;
    bool joining = false;
    const wchar_t* mode = nullptr;
    bool autoJoin = false;

    for (int i = 1; i < count; i++) {
        const wchar_t* arg = args[i];

        if (!_wcsicmp(arg, L"-csrm-host"))
            hosting = true;
        else if (!_wcsicmp(arg, L"-csrm-join"))
            joining = true;
        else if (!_wcsicmp(arg, L"-csrm-start-level"))
            autoStart = true;
        else if (!_wcsicmp(arg, L"-csrm-auto-join"))
            autoJoin = true;
        else if (!_wcsnicmp(arg, modeOption, _countof(modeOption) - 1))
            mode = arg + _countof(modeOption) - 1;
        else if (!_wcsicmp(arg, L"-csrm-windowed"))
            forceWindowed = true;
        else if (!_wcsicmp(arg, L"-csrm-headless"))
            headless = true;
        else if (!_wcsnicmp(arg, addressOption, _countof(addressOption) - 1))
            ip = arg + _countof(addressOption) - 1;
        else if (!_wcsnicmp(arg, capOption, _countof(capOption) - 1))
            cap = arg + _countof(capOption) - 1;
        else if (!_wcsnicmp(arg, latencyOption, _countof(latencyOption) - 1))
            latency = arg + _countof(latencyOption) - 1;
    }

    if (!hosting && !joining)
        return false;

    if ((hosting && joining) || (joining && autoStart)) {
        logMessage("Specify one LAN role. Only the host can start the level.");
        return false;
    }

    if (hosting && !ip)
        ip = L"127.0.0.1";

    if (headless) {
        forceWindowed = true;
        autoStart = hosting;
        autoJoin = joining;
    }

    if ((mode && !hosting) || (autoJoin && (!joining || !ip))) {
        logMessage("Use -csrm-mode on the host; auto-join requires a guest and -csrm-address.");
        return false;
    }
    if (mode) {
        if (!_wcsicmp(mode, L"deathmatch")) launchMode = playerLayer::deathmatch;
        else if (!_wcsicmp(mode, L"survival")) launchMode = playerLayer::survival;
        else if (_wcsicmp(mode, L"coop")) {
            logMessage("Invalid -csrm-mode. Expected coop, deathmatch or survival.");
            return false;
        }
    }
    autoLobby = mode || autoJoin || headless;

    if (ip && (!WideCharToMultiByte(CP_UTF8, 0, ip, -1, address, sizeof(address), nullptr, nullptr) || !validAddress(address))) {
        logMessage("Invalid unicast IPv4 address.");
        return false;
    }

    if (latency) {
        wchar_t* end;
        long value = wcstol(latency, &end, 10);
        if (*latency < L'0' || *latency > L'9' || *end || value > 1000) {
            logMessage("Invalid -csrm-latency-ms. Expected 0 to 1000 milliseconds.");
            return false;
        }
        latencyMs = (int)value;
    }
    if (cap) {
        wchar_t* end;
        fps = wcstod(cap, &end);
        if (*end || !(fps >= 1 && fps <= 1000)) {
            logMessage("Invalid -csrm-frame-cap. Expected 1 to 1000 FPS.");
            return false;
        }
    } else if (headless) {
        fps = 60;
    }

    return true;
}

const Destination* findTravelDestination(const char* sector, const char* jumpPoint)
{
    for (const Destination& map : destinations)
        if (!strcmp(map.sector.episode, sector) && !strcmp(jumpPointForMode(map), jumpPoint))
            return &map;
    return nullptr;
}

const Destination* takeTravelRequest()
{
    const Destination* map = menuTravel;
    menuTravel = nullptr;
    return map;
}

int localSlot()
{
    return lastSlot;
}

HWND gameWindowHandle()
{
    NLGameWindow* window = gameWindow();
    return window ? windowHandle(window) : nullptr;
}

void updateWindowTitle(const NLGameClient* client)
{
    ULONGLONG now = GetTickCount64();
    if (now < nextTitleUpdate)
        return;
    nextTitleUpdate = now + 1000;

    HWND window = gameWindowHandle();
    if (!window)
        return;

    wchar_t ping[32] = L"--";
    if (client && client->session && client->session->connected && !client->closing) {
        NLMultiplayerClient* transport = (NLMultiplayerClient*)client->transport;
        if (transport && transport->vtable == image + lan::multiplayerClientVtable &&
            transport->networkClient && transport->networkClient->connection) {
            float ms = getPingMs(transport->networkClient);
            if (ms > 0)
                swprintf_s(ping, L"%.0f ms", ms);
        }
    }

    // Use Unicode title storage directly across the mixed ANSI/Unicode input subclasses.
    wchar_t title[192];
    swprintf_s(title, L"Control | %s | Ping: %s%hs", hosting ? L"Host" : L"Client", ping, roster);
    DefWindowProcW(window, WM_SETTEXT, 0, (LPARAM)title);
}

bool prepare(HMODULE plugin, HMODULE exe, HMODULE core, HMODULE net, HMODULE rl, HMODULE ui)
{
    image = (Byte*)exe;
    uiImage = (Byte*)ui;

    readResource = (ReadResource)(uiImage + readResourceRva);
    bindEvent = exported<BindEvent>(ui, "?bind@Page@ui@@AEAAXW4BindType@Binding@2@AEBV?$InplaceString@$0EA@@r@@PEAVIEventHandler@UIGT@Coherent@@@Z");
    creationResult = exported<CreationResult>(core, "?getCreationResultString@GameSession@coregame@@SAPEBDW4GameSessionCreationResult@2@@Z");
    triggerEvent = exported<TriggerEvent>(ui, "?triggerEvent@Page@ui@@IEAAXPEBD@Z");
    readyForBindings = exported<ReadyForBindings>(ui, "?isReadyForBindings@Page@ui@@IEBA_NXZ");

    makeAddress = exported<MakeAddress>(net, "??0NetworkAddress@net@@QEAA@PEBDG@Z");

    destroyAddress = exported<DestroyAddress>(net, "??1NetworkAddress@net@@QEAA@XZ");
    destroyString = exported<DestroyString>(rl, "??1String@r@@IEAA@XZ");
    clearString = exported<ClearString>(rl, "?clear@String@r@@QEAAXXZ");

    makeLoadingParameters = exported<LoadingParameters>(core, "??0ProgramFlowLoadingStateParameters@coregame@@QEAA@V?$OSPEnum@W4Mode@ProgramFlowLoadingStateParameters@coregame@@@r@@AEBVString@3@11_NH@Z");
    loadPage = exported<LoadPage>(ui, "?loadPage@Page@ui@@QEAAXXZ");
    gameSession = exported<GetGameSession>(core, "?getGameSession@GameClientBase@coregame@@QEBAPEBVClientGameSession@2@XZ");
    clientIndex = exported<ClientIndex>(core, "?getClientIndex@ClientGameSession@coregame@@QEBAHXZ");
    getPingMs = exported<GetPingMs>(net, "?getPingMs@NetworkGameClient@net@@QEBAMXZ");

    gameWindow = exported<GetGameWindow>(core, "?getInstance@GameWindow@coregame@@SAPEAV12@XZ");
    windowHandle = exported<WindowHandle>(core, "?getHWND@GameWindow@coregame@@QEBAPEAUHWND__@@XZ");

    return makeAddress && destroyAddress && destroyString && clearString && makeLoadingParameters &&
           gameSession && clientIndex && getPingMs && gameWindow && windowHandle && loadPage && bindEvent &&
           creationResult && triggerEvent && readyForBindings && prepareMenu(plugin);
}

bool validateHooks()
{
    return memcmp(image + lobbyPagePath, missingPage, sizeof(missingPage)) == 0 &&
           at<LoadingParameters>(loadingParametersSlot) == makeLoadingParameters &&
           at<LoadPage>(loadPageSlot) == loadPage && at<BindEvent>(bindEventSlot) == bindEvent &&
           at<CreationResult>(creationResultSlot) == creationResult &&
           *(ReadResource*)(uiImage + readResourceSlot) == readResource &&
           at<const Byte*>(menuEnterSlot) == image + menuEnter && at<const Byte*>(menuTickSlot) == image + menuTick &&
           at<const Byte*>(menuLeaveSlot) == image + menuLeave &&
           at<const Byte*>(lobbyEnterSlot) == image + lobbyEnter && at<const Byte*>(lobbyTickSlot) == image + lobbyTick &&
           at<const Byte*>(lobbyLeaveSlot) == image + lobbyLeave;
}

void installHooks(void (*reset)(), void (*bindLobby)(), void (*bindPlayers)(playerLayer::Mode))
{
    resetGameplay = reset;
    bindLobbyPins = bindLobby;
    bindPlayerPins = bindPlayers;
    memcpy(image + lobbyPagePath, packagedLobbyPage, sizeof(missingPage));

    at<LoadPage>(loadPageSlot) = &loadLanPage;
    at<BindEvent>(bindEventSlot) = &bindLanEvent;
    at<CreationResult>(creationResultSlot) = &describeCreationResult;
    *(ReadResource*)(uiImage + readResourceSlot) = &readMenuResource;

    at<LoadingParameters>(loadingParametersSlot) = &makeLevelParameters;

    at<void (*)(NLLobbyState*, float)>(lobbyTickSlot) = &updateLobby;
    at<void (*)(NLLobbyState*)>(lobbyEnterSlot) = &enterLobby;
    at<void (*)(NLLobbyState*)>(lobbyLeaveSlot) = &leaveLobby;

    at<void (*)(NLMainMenuState*, float)>(menuTickSlot) = &updateMenu;
    at<void (*)(NLMainMenuState*)>(menuEnterSlot) = &enterMenu;
    at<void (*)(NLMainMenuState*)>(menuLeaveSlot) = &leaveMenu;
}
}
