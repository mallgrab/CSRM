#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>
#include <windows.h>

#include "PlayerLayer.h"

struct NLClientSession;
struct NLGameClient;
struct NLPage;
struct NLString;

namespace lobby {
constexpr size_t startupOptionsPtr = 0x1166E20, sessionManagerPtr = 0x1166ED0;
constexpr size_t loadingParametersSlot = 0xCDBAC8;
constexpr size_t makeLevelName = 0x651A0;
constexpr size_t menuLeaveSlot = 0xD75C50;
constexpr size_t loadPageSlot = 0xCE1168, bindEventSlot = 0xCE11D8;
constexpr size_t creationResultSlot = 0xCDBB38, readResourceSlot = 0xF3EF0;
constexpr size_t lobbyPagePath = 0xD8C470;
constexpr char missingPage[] = "uiresources\\northlight\\multiplayerLobby.ui";
constexpr char worldName[] = "gameworld";

struct Sector {
    const char* episode;
    const char* label;
    const char* survivalJump;
    const char* arena;
    uint64_t encounter;
    bool useEncounterFloor;
};

struct Destination {
    const Sector& sector;
    const char* jumpPoint;
    const char* label;
};

typedef void (*ClearString)(NLString*);
typedef const NLClientSession* (*GetGameSession)(const NLGameClient*);
typedef bool (*ReadyForBindings)(const NLPage*);

extern bool hosting;
extern std::atomic<playerLayer::Mode> activeMode;
extern ClearString clearString;
extern GetGameSession gameSession;
extern ReadyForBindings readyForBindings;

const Destination* findDestination(const char* world, const char* episode);
const Destination* findTravelDestination(const char* sector, const char* jumpPoint);
const Destination* takeTravelRequest();
const char* jumpPointForMode(const Destination& map);
int localSlot();
HWND gameWindowHandle();
void updateWindowTitle(const NLGameClient* client);
void logMessage(const char* message);

bool readLaunchArguments(int count, wchar_t** args, double& fps, bool& forceWindowed, int& latencyMs, bool& headless);
bool prepare(HMODULE plugin, HMODULE exe, HMODULE core, HMODULE net, HMODULE rl, HMODULE ui);
bool validateHooks();
// The startup installer makes all hook regions writable first.
void installHooks(void (*resetGameplay)(), void (*bindLobbyPins)(), void (*bindPlayerPins)(playerLayer::Mode));
}
