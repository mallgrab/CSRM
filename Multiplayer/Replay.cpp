#include "MultiplayerInternal.h"
#include "PropMotion.h"
#include <ctype.h>
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace lan {

constexpr unsigned replayTicks = 90; // Three seconds at the LAN world's 30 Hz.
constexpr size_t serializeInputSlot = 0xCDC9D8;
constexpr size_t deserializeInputSlot = 0xCDCBC8, beginFrameSlot = 0xCDDE40, readLookAxisSlot = 0xCDC790;
constexpr size_t serializeInputBufferSlot = 0xCDAFC0, readInputRingSlot = 0x58E250;
enum ReplayCommand { replayNone, replayRecord, replayPlay, replayDump, replayPlayGuest, replayWaiting };
enum ReplayResult : uint8_t { replayAccepted = 1, replayReset, replayRefused };
constexpr uint32_t replayRequestMagic = 0x52535243;
constexpr uint32_t replayUploadMagic = 0x55535243;
struct ReplayRequest {
    uint32_t magic, request, recording, inputIndex, command;
    float position[3], view[4];
};
static_assert(sizeof(ReplayRequest) == 48);

struct ReplaySample {
    float movement[2], look[2], shoot, aim, view[4];
    uint32_t buttons;
};

struct ReplayUpload {
    uint32_t magic, recording;
    uint8_t tick, half;
    Byte bytes[sizeof(ReplaySample) / 2];
};
static_assert(sizeof(ReplaySample) == 44 && sizeof(ReplayUpload) == 32);

constexpr bool NLCharacterInputFrame::* replayButtons[] = {
    &NLCharacterInputFrame::jump, &NLCharacterInputFrame::jumpHeld, &NLCharacterInputFrame::reload,
    &NLCharacterInputFrame::melee, &NLCharacterInputFrame::slam, &NLCharacterInputFrame::switchWeapon,
    &NLCharacterInputFrame::sprint, &NLCharacterInputFrame::dodge, &NLCharacterInputFrame::ability1,
    &NLCharacterInputFrame::ability2, &NLCharacterInputFrame::secondaryLaunch, &NLCharacterInputFrame::dropLaunch,
    &NLCharacterInputFrame::use, &NLCharacterInputFrame::confirm, &NLCharacterInputFrame::cancel,
    &NLCharacterInputFrame::compel, &NLCharacterInputFrame::crouch, &NLCharacterInputFrame::inventoryLeft,
    &NLCharacterInputFrame::inventoryUp, &NLCharacterInputFrame::inventoryRight, &NLCharacterInputFrame::inventoryDown
};

struct ReplayStart {
    NLTransform pose;
    float view[4];
};

struct ReplayPoseSample {
    NLTransform pose;
    uint32_t inputIndex;
};

volatile LONG replayCommand;
static volatile LONG macroRequested;
static unsigned macroCount, macroNext;
static uint32_t macroStartTick, macroSampleTick, macroSentInput;
static bool macroSampleReady, macroSampleSent;
static NLCharacterInputFrame macroSample;
enum MacroKeyState : Byte { macroUntouched, macroUp, macroDown };
static MacroKeyState macroKeys[256];
struct MacroEvent {
    uint32_t tick;
    Byte key;
    MacroKeyState state;
};
static MacroEvent macroEvents[4096];

bool inputReplayAvailable;
HWND replayWindow;
WNDPROC replayWindowProc;
std::atomic<ReplayCommand> replayMode{replayNone};
std::atomic_bool sharedClipReady{false};
unsigned replayCount;
std::atomic_uint replayFirstTick;
NLCharacterInputFrame replay[replayTicks];
ReplayStart replayStart;
NLCharacterInputFrame replayNeutral;
uint32_t replaySerial, acceptedRecording;
unsigned uploadPart;
bool uploaded;
NLCharacterInputFrame guestPlayback[replayTicks];
float approvedReplayPosition[3];
ReplayRequest outgoingReplayRequest;
ReplayReply replayResetReply;
ULONGLONG replayDeadline;

NLGameServerController* replayGuest;
uint64_t replayGuestAvatar;
ReplayPoseSample replayGuestHistory[48];
unsigned replayGuestSteps;
uint32_t serverReplayRecording;
ReplayStart serverReplayStart;
ReplayRequest serverReplayRequest;
ReplayReply serverReplayReply;
ReplayStart sharedClipStart;
uint32_t sharedRecording;
ReplaySample pendingSamples[replayTicks], sharedSamples[replayTicks];
uint8_t pendingHalves[replayTicks];
unsigned pendingCount;
thread_local bool readingReplayQueue;

using SerializeInput = bool (*)(NLCharacterInputFrame*, NLStream*);
using CopyInput = NLCharacterInputFrame* (*)(NLCharacterInputFrame*, const NLCharacterInputFrame*);
using ReadLookAxis = float (*)(void*, int, bool);
typedef void (*BeginFrame)(void* renderer);
typedef void (*SerializeInputBuffer)(void*, NLStream*);
typedef void (*ReadInputRing)(void*, void*, int);
SerializeInput serializeInput;
SerializeInput deserializeInput;
ReadLookAxis readLookAxis;
BeginFrame beginFrame;
SerializeInputBuffer serializeInputBuffer;
ReadInputRing readInputRing;
thread_local const NLCharacterInputFrame* serverReplayInput;

ReplayHudStatus replayHudStatus()
{
    switch (replayMode.load()) {
    case replayRecord: return replayHudRecording;
    case replayWaiting: return replayHudWaiting;
    case replayPlay: return replayHudPlaying;
    case replayPlayGuest: return replayHudPlayingGuest;
    default: return replayHudIdle;
    }
}

bool guestReplayReady()
{
    return hosting && sharedClipReady.load();
}

ReplayReply inputReplayReply()
{
    ReplayReply reply = serverReplayReply;
    reply.sharedRecording = sharedRecording;
    return reply;
}

static unsigned macroKeyCode(const char* name)
{
    const struct { const char* name; unsigned vk; } namedKeys[] = {
        {"Space", VK_SPACE}, {"Shift", VK_SHIFT}, {"Ctrl", VK_CONTROL}, {"Alt", VK_MENU},
        {"Tab", VK_TAB}, {"Enter", VK_RETURN}, {"Backspace", VK_BACK}, {"Escape", VK_ESCAPE},
        {"Up", VK_UP}, {"Down", VK_DOWN}, {"Left", VK_LEFT}, {"Right", VK_RIGHT}
    };
    if (!name[1]) {
        int c = toupper((unsigned char)name[0]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            return c;
    }
    for (const auto& key : namedKeys)
        if (_stricmp(name, key.name) == 0)
            return key.vk;
    return 0;
}

static unsigned loadInputMacro()
{
    FILE* file;
    if (_wfopen_s(&file, L"ControlMacro.txt", L"rt") != 0) {
        logMessage("Input macro: could not open ControlMacro.txt.");
        return 0;
    }

    char line[256];
    unsigned lineNumber = 0, count = 0, lastTick = 0;
    bool valid = true;
    while (fgets(line, sizeof(line), file)) {
        lineNumber++;
        if (!strchr(line, '\n') && !feof(file)) {
            valid = false;
            break;
        }
        char* text = line;
        if (lineNumber == 1 && strncmp(text, "\xEF\xBB\xBF", 3) == 0)
            text += 3;
        if (char* comment = strstr(text, "//"))
            *comment = '\0';
        while (isspace((unsigned char)*text))
            text++;
        if (!*text)
            continue;

        char* end;
        unsigned long tick = strtoul(text, &end, 10);
        char name[16], state, extra;
        if (!isdigit((unsigned char)*text) || !tick || tick > 0x7FFFFFFF || tick < lastTick ||
            *end != ':' || sscanf_s(end + 1, "%15s %c %c", name, (unsigned)sizeof(name), &state, 1u, &extra, 1u) != 2 ||
            (state != 'u' && state != 'd') || count == _countof(macroEvents)) {
            valid = false;
            break;
        }
        unsigned key = macroKeyCode(name);
        if (!key) {
            valid = false;
            break;
        }
        macroEvents[count++] = {(uint32_t)tick, (Byte)key, state == 'd' ? macroDown : macroUp};
        lastTick = tick;
    }
    if (!valid || ferror(file)) {
        char message[96];
        sprintf_s(message, "Input macro: invalid command on line %u of ControlMacro.txt.", lineNumber);
        logMessage(message);
        count = 0;
    } else if (!count) {
        logMessage("Input macro: ControlMacro.txt has no commands.");
    }
    fclose(file);
    return count;
}

static bool sampleMacroBindings(const MacroKeyState* previous)
{
    Byte* inputImage = (Byte*)GetModuleHandleW(L"input_rmdwin7_f.dll");
    if (!inputImage || (Byte*)GetProcAddress((HMODULE)inputImage, "?readDigital@InputManager@input@@QEAA_NH_N@Z") != inputImage + 0x6100)
        return false;
    Byte* manager = *(Byte**)(inputImage + 0x15790);
    Byte* input = manager ? *(Byte**)(manager + 48) : nullptr;
    if (!input)
        return false;

    // Sample the native keyboard bindings with scoped current/previous key states.
    // Restore both snapshots before gameplay or UI can read the keyboard again.
    auto* currentKeys = (uint16_t*)(input + 10);
    auto* previousKeys = (uint16_t*)(input + 526);
    uint16_t liveCurrent[256], livePrevious[256];
    for (unsigned key = 0; key < _countof(macroKeys); key++) {
        if (macroKeys[key] == macroUntouched)
            continue;
        liveCurrent[key] = currentKeys[key];
        livePrevious[key] = previousKeys[key];
        currentKeys[key] = macroKeys[key] == macroDown ? 0x8000 : 0;
        previousKeys[key] = previous[key] == macroDown ? 0x8000 : 0;
    }
    auto& keyboardDevice = manager[56];
    auto& readMode = *(uint32_t*)(manager + 64);
    Byte liveDevice = keyboardDevice;
    uint32_t liveMode = readMode;
    keyboardDevice = 1;
    readMode = 1; // Read the device directly instead of the render-frame action cache.
    callStateMethod(0x336860, replayController, &macroSample, 0u);
    readMode = liveMode;
    keyboardDevice = liveDevice;
    for (unsigned key = 0; key < _countof(macroKeys); key++) {
        if (macroKeys[key] == macroUntouched)
            continue;
        currentKeys[key] = liveCurrent[key];
        previousKeys[key] = livePrevious[key];
    }
    return true;
}

uint32_t inputReplayTick()
{
    return *(uint32_t*)(at<Byte**>(clientTimeSlot)[hosting ? 1 : 0] + 48);
}

static void updateInputMacro(bool canStart)
{
    bool requested = canStart && InterlockedExchange(&macroRequested, 0);
    if (replayMode != replayNone && replayMode != replayRecord) {
        macroCount = 0;
        macroSampleReady = false;
        return;
    }
    uint32_t tick = inputReplayTick();
    if (macroSampleReady && macroSampleTick == tick)
        return;
    macroSampleReady = macroSampleSent = false;
    if (requested && !macroCount) {
        macroCount = loadInputMacro();
        if (macroCount) {
            macroNext = 0;
            macroStartTick = tick;
            memset(macroKeys, 0, sizeof(macroKeys));
            char message[96];
            sprintf_s(message, "Input macro: started at tick %u (%u commands).", tick, macroCount);
            logMessage(message);
        }
    }
    if (!macroCount)
        return;

    MacroKeyState previous[_countof(macroKeys)];
    memcpy(previous, macroKeys, sizeof(previous));
    uint32_t step = tick - macroStartTick + 1;
    const bool finished = step > macroEvents[macroCount - 1].tick;
    if (finished) {
        for (auto& key : macroKeys)
            if (key == macroDown)
                key = macroUp;
    } else {
        while (macroNext < macroCount && macroEvents[macroNext].tick <= step) {
            const MacroEvent& event = macroEvents[macroNext++];
            macroKeys[event.key] = event.state;
        }
    }
    macroSampleTick = tick;
    macroSampleReady = sampleMacroBindings(previous);
    if (!macroSampleReady || finished) {
        macroCount = 0;
        logMessage(finished ? "Input macro: finished." : "Input macro: native keyboard is unavailable.");
    }
}

static void applyMacroInput(NLCharacterInputFrame* frame)
{
    constexpr size_t movement = offsetof(NLCharacterInputFrame, movement);
    constexpr size_t look = offsetof(NLCharacterInputFrame, cameraInput);
    constexpr size_t actions = offsetof(NLCharacterInputFrame, ability1);
    constexpr size_t view = offsetof(NLCharacterInputFrame, cameraRotation);
    memcpy(frame->movement, macroSample.movement, look - movement);
    memcpy(&frame->ability1, &macroSample.ability1, view - actions);
    memcpy(&frame->inventoryLeft, &macroSample.inventoryLeft, 4);
}

LRESULT CALLBACK inputReplayWindowProc(HWND window, UINT msg, WPARAM key, LPARAM details)
{
    if (msg == WM_KEYDOWN && key == 'B' && followedAvatar) {
        if (!(details & (1L << 30)))
            InterlockedExchange(&macroRequested, 1);
        return 0;
    }
    if (msg == WM_KEYDOWN && key >= VK_F6 && (key <= VK_F8 || (hosting && key == VK_F9))) {
        if (!(details & (1L << 30)))
            InterlockedExchange(&replayCommand, (LONG)(replayRecord + key - VK_F6));
        return 0;
    }
    return CallWindowProcW(replayWindowProc, window, msg, key, details);
}

void enterReplayWindow()
{
    if (!inputReplayAvailable)
        return;
    HWND window = lobby::gameWindowHandle();
    if (window && window != replayWindow) {
        replayWindowProc = (WNDPROC)GetWindowLongPtrW(window, GWLP_WNDPROC);
        if (replayWindowProc && SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)&inputReplayWindowProc))
            replayWindow = window;
    }
}

void stopInputReplay()
{
    if (replayMode == replayRecord)
        replayCount = 0;
    replayMode = replayNone;
    replayController = nullptr;
    outgoingReplayRequest = {};
    replayResetReply = {};
    InterlockedExchange(&replayCommand, replayNone);
    InterlockedExchange(&macroRequested, 0);
    macroCount = 0;
    macroSampleReady = false;
}

void clearLevelReplay()
{
    stopInputReplay();
    replayCount = 0;
    acceptedRecording = 0;
    uploaded = false;
}

void clearServerReplay()
{
    replayGuest = nullptr;
    replayGuestAvatar = 0;
    replayGuestSteps = 0;
    serverReplayRecording = 0;
    serverReplayRequest = {};
    serverReplayReply = {};
    pendingCount = 0;
    memset(pendingHalves, 0, sizeof(pendingHalves));
    sharedRecording = 0;
    sharedClipReady = false;
}

float replayPositionErrorSq(const float* first, const float* second)
{
    float x = first[0] - second[0], y = first[1] - second[1], z = first[2] - second[2];
    return x*x + y*y + z*z;
}

void setReplayView(NLEntity* avatar, const float* q)
{
    NLComponent* camera = avatar ? componentWithTable(avatar, image + 0xD56F98) : nullptr;
    if (camera && validRotation(q)) {
        float* forward = (float*)((Byte*)camera + 184);
        forward[0] = 2 * (q[1] * q[3] + q[0] * q[2]);
        forward[1] = 2 * (q[2] * q[3] - q[0] * q[1]);
        forward[2] = 1 - 2 * (q[1] * q[1] + q[2] * q[2]);
    }
}

bool teleportReplayAvatar(NLEntity* avatar, const ReplayStart& start, ReplayReply* reply)
{
    if (!avatar)
        return false;
    NLTransformComponent* root = entityTransform(avatar);
    auto* health = (NLGameHealth*)componentWithTable(avatar, image + 0xD53110);
    auto* state = (NLCharacterControllerState*)componentWithTable(avatar, coreImage + 0x5AEA18);
    if (!root || !health || health->dead || !state || !state->component.instance)
        return false;
    NLPhysicsController* body = ((NLCharacterController*)state->component.instance)->physics;
    if (!body || !body->capsule)
        return false;

    teleport(root, &start.pose, &start.pose);
    resetCapsule(state, body, start.pose);
    setReplayView(avatar, start.view);
    if (reply) {
        memcpy(reply->position, root->world.position, sizeof(reply->position));
        reply->teleport = root->teleportSequence;
    }
    return true;
}

void sendReplayRequest(ReplayCommand command, uint32_t inputIndex)
{
    replaySerial++;
    outgoingReplayRequest = {replayRequestMagic, replaySerial, acceptedRecording, inputIndex, (uint32_t)command};
    if (command == replayRecord) {
        memcpy(outgoingReplayRequest.position, replayStart.pose.position, sizeof(outgoingReplayRequest.position));
        memcpy(outgoingReplayRequest.view, replayStart.view, sizeof(outgoingReplayRequest.view));
    }
    replayDeadline = GetTickCount64() + 4000;
}

void dumpInputReplay()
{
    if (!replayCount || replayMode == replayRecord) {
        logMessage("Input replay: finish a capture before dumping.");
        return;
    }
    const wchar_t* path = hosting ? L"ControlReplay-host.txt" : L"ControlReplay-join.txt";
    const wchar_t* temporary = hosting ? L"ControlReplay-host.txt.tmp" : L"ControlReplay-join.txt.tmp";
    FILE* file;
    if (_wfopen_s(&file, temporary, L"wt") == 0) {
        const float* p = replayStart.pose.position;
        const float* q = replayStart.view;
        float yaw = atan2f(2 * (q[1]*q[3] + q[0]*q[2]), 1 - 2 * (q[1]*q[1] + q[2]*q[2]));
        float pitch = asinf(fminf(1, fmaxf(-1, 2 * (q[2]*q[3] - q[0]*q[1]))));
        fprintf(file, "Control LAN Input Replay v2\nrole=%s\ntick_rate_hz=30\nticks=%u\n"
                      "start_position=(%.9g, %.9g, %.9g)\nstart_view_wxyz=(%.9g, %.9g, %.9g, %.9g)\n"
                      "start_yaw_deg=%.6f  start_pitch_deg=%.6f\n",
                hosting ? "host" : "guest", replayCount, p[0], p[1], p[2], q[0], q[1], q[2], q[3],
                yaw * 57.2957795f, pitch * 57.2957795f);
        if (!hosting && acceptedRecording)
            fprintf(file, "host_start_position=(%.9g, %.9g, %.9g)\n",
                    approvedReplayPosition[0], approvedReplayPosition[1], approvedReplayPosition[2]);
        for (unsigned i = 0; i < replayCount; i++) {
            const NLCharacterInputFrame& f = replay[i];
            fprintf(file, "\n[tick %03u]\ninput_index=%u  frame_index=%u\n"
                          "move=(%.9g, %.9g)  look=(%.9g, %.9g)  aim=%.9g  shoot=%.9g\n"
                          "view_wxyz=(%.9g, %.9g, %.9g, %.9g)\ncamera_xyz=(%.9g, %.9g, %.9g)\nbuttons=",
                    i, f.inputIndex, f.frameIndex, f.movement[0], f.movement[1], f.cameraInput[0], f.cameraInput[1],
                    f.aim, f.shoot, f.cameraRotation[0], f.cameraRotation[1], f.cameraRotation[2],
                    f.cameraRotation[3], f.cameraPosition[0], f.cameraPosition[1], f.cameraPosition[2]);
            const struct { bool down; const char* name; } buttons[] = {
                {f.jump, "jump"}, {f.jumpHeld, "jump_held"}, {f.reload, "reload"}, {f.melee, "melee"},
                {f.slam, "slam"}, {f.switchWeapon, "switch_weapon"}, {f.sprint, "sprint"}, {f.dodge, "dodge"},
                {f.ability1, "ability_1"}, {f.ability2, "ability_2"}, {f.secondaryLaunch, "secondary_launch"},
                {f.dropLaunch, "drop_launch"}, {f.use, "use"}, {f.confirm, "confirm"}, {f.cancel, "cancel"},
                {f.compel, "compel"}, {f.crouch, "crouch"}, {f.inventoryLeft, "inventory_left"},
                {f.inventoryUp, "inventory_up"}, {f.inventoryRight, "inventory_right"}, {f.inventoryDown, "inventory_down"}
            };
            const char* separator = "";
            for (const auto& button : buttons) {
                if (button.down) {
                    fprintf(file, "%s%s", separator, button.name);
                    separator = ", ";
                }
            }
            fputs(*separator ? "\n" : "none\n", file);
        }
        bool ok = !ferror(file);
        if (fclose(file) == 0 && ok && MoveFileExW(temporary, path, MOVEFILE_REPLACE_EXISTING)) {
            logMessage(hosting ? "Input replay: dumped ControlReplay-host.txt." : "Input replay: dumped ControlReplay-join.txt.");
            return;
        }
        DeleteFileW(temporary);
    }
    logMessage("Input replay: could not write the text file.");
}

static ReplaySample encodeReplaySample(const NLCharacterInputFrame& input)
{
    ReplaySample sample{};
    memcpy(sample.movement, input.movement, sizeof(sample.movement));
    memcpy(sample.look, input.cameraInput, sizeof(sample.look));
    memcpy(sample.view, input.cameraRotation, sizeof(sample.view));
    sample.aim = input.aim;
    sample.shoot = input.shoot;
    for (unsigned i = 0; i < _countof(replayButtons); i++)
        if (input.*replayButtons[i])
            sample.buttons |= 1u << i;
    return sample;
}

static void decodeReplaySample(NLCharacterInputFrame& input, const ReplaySample& sample)
{
    memcpy(input.movement, sample.movement, sizeof(sample.movement));
    memcpy(input.cameraInput, sample.look, sizeof(sample.look));
    memcpy(input.cameraRotation, sample.view, sizeof(sample.view));
    input.aim = sample.aim;
    input.shoot = sample.shoot;
    for (unsigned i = 0; i < _countof(replayButtons); i++)
        input.*replayButtons[i] = (sample.buttons & (1u << i)) != 0;
}

void startReplayPlayback(ReplayCommand mode = replayPlay)
{
    replayFirstTick = inputReplayTick();
    replayMode = mode;
    logMessage(mode == replayPlayGuest ? "Input replay: playing the guest's 90 fixed ticks on the host." :
                                        "Input replay: playing 90 fixed ticks.");
}

void handleReplayCommand(NLEntity* authority = nullptr)
{
    switch (InterlockedExchange(&replayCommand, replayNone)) {
    case replayRecord:
        if (replayMode == replayWaiting)
            break;
        replayCount = 0;
        acceptedRecording = 0;
        uploadPart = 0;
        uploaded = false;
        outgoingReplayRequest = {};
        replayResetReply = {};
        replayMode = replayRecord;
        logMessage("Input replay: recording 90 fixed ticks.");
        break;
    case replayPlay:
        if (replayMode == replayWaiting)
            break;
        if (replayCount != replayTicks) {
            logMessage("Input replay: no completed recording.");
        } else if (hosting) {
            if (teleportReplayAvatar(authority, replayStart, nullptr))
                startReplayPlayback();
            else
                logMessage("Input replay: could not reset the local avatar.");
        } else if (acceptedRecording) {
            replayNeutral = {};
            memcpy(replayNeutral.cameraRotation, replayStart.view, sizeof(replayStart.view));
            replayResetReply = {};
            sendReplayRequest(replayPlay, 0);
            replayMode = replayWaiting;
            logMessage("Input replay: waiting for the host to reset the avatar.");
        } else {
            logMessage("Input replay: the host has not confirmed the recording's start.");
        }
        break;
    case replayDump:
        dumpInputReplay();
        break;
    case replayPlayGuest:
        if (!hosting || replayMode == replayRecord || replayMode == replayPlayGuest)
            break;
        if (!sharedRecording) {
            logMessage("Input replay: no completed guest recording has arrived.");
        } else if (teleportReplayAvatar(authority, sharedClipStart, nullptr)) {
            for (unsigned i = 0; i < replayTicks; i++)
                decodeReplaySample(guestPlayback[i], sharedSamples[i]);
            startReplayPlayback(replayPlayGuest);
        } else {
            logMessage("Input replay: could not reset the host avatar for the guest recording.");
        }
        break;
    }
}

const NLCharacterInputFrame* replayInput()
{
    ReplayCommand mode = replayMode.load();
    if (mode == replayWaiting)
        return &replayNeutral;
    if (mode != replayPlay && mode != replayPlayGuest)
        return nullptr;
    unsigned tick = inputReplayTick() - replayFirstTick;
    if (mode == replayPlayGuest)
        return tick < replayTicks ? &guestPlayback[tick] : nullptr;
    return tick < replayCount ? &replay[tick] : nullptr;
}

void applyReplayInput(NLCharacterInputFrame* frame, const NLCharacterInputFrame* saved)
{
    // Keep the live command IDs and the camera origin in the current world.
    constexpr size_t first = offsetof(NLCharacterInputFrame, movement);
    constexpr size_t origin = offsetof(NLCharacterInputFrame, cameraPosition);
    memcpy((Byte*)frame + first, (const Byte*)saved + first, origin - first);
    memcpy(&frame->inventoryLeft, &saved->inventoryLeft, 4);
}

NLCharacterInputFrame* copyReplayInput(NLCharacterInputFrame* frame, const NLCharacterInputFrame* sample)
{
    if (!hosting && followedAvatar)
        handleReplayCommand();
    NLCharacterInputFrame* result = ((CopyInput)(image + 0x24D0B0))(frame, sample);
    if (const NLCharacterInputFrame* saved = replayInput())
        applyReplayInput(frame, saved);
    else if (!hosting && macroSampleReady && macroSampleTick == inputReplayTick())
        applyMacroInput(frame);
    return result;
}

void recordReplayTick(const NLCharacterInputFrame& frame, NLEntity* avatar)
{
    if (!replayCount) {
        NLTransformComponent* root = avatar ? entityTransform(avatar) : nullptr;
        if (!root || !validRotation(frame.cameraRotation)) {
            replayMode = replayNone;
            logMessage("Input replay: no starting pose is available.");
            return;
        }
        replayStart.pose = root->world;
        memcpy(replayStart.view, frame.cameraRotation, sizeof(replayStart.view));
        if (!hosting)
            sendReplayRequest(replayRecord, frame.inputIndex);
    }
    ((CopyInput)(image + 0x24D0B0))(&replay[replayCount], &frame);
    replayCount++;
    if (replayCount == replayTicks) {
        replayMode = replayNone;
        logMessage("Input replay: captured 90 ticks. F7 plays, F8 dumps.");
    }
}

void updateReplayTick(NLEntity* authority = nullptr)
{
    handleReplayCommand(authority);
    if ((replayMode == replayPlay || replayMode == replayPlayGuest) && !replayInput()) {
        replayMode = replayNone;
        logMessage("Input replay: finished playing.");
    }
}

void receiveReplayReply(const ReplayReply& reply)
{
    if (acceptedRecording && reply.sharedRecording == acceptedRecording)
        uploaded = true;
    if (!outgoingReplayRequest.request || reply.request != outgoingReplayRequest.request)
        return;
    if (outgoingReplayRequest.command == replayRecord && reply.result == replayAccepted) {
        acceptedRecording = reply.request;
        memcpy(approvedReplayPosition, reply.position, sizeof(approvedReplayPosition));
    } else if (replayMode == replayWaiting && reply.result == replayReset) {
        replayResetReply = reply;
    } else {
        if (replayMode == replayWaiting)
            replayMode = replayNone;
        logMessage("Input replay: the host rejected the starting pose or reset.");
    }
    outgoingReplayRequest = {};
}

void beginReplayFrame(void* renderer)
{
    if (_ReturnAddress() == image + 0x434E5D && !hosting && replayController && followedAvatar) {
        updateReplayTick();
        updateInputMacro(false);
        NLEntity* avatar = entityForID(followedAvatar);
        if (replayMode == replayWaiting) {
            NLTransformComponent* root = avatar ? entityTransform(avatar) : nullptr;
            if (replayResetReply.result == replayReset && root && root->teleportSequence == replayResetReply.teleport &&
                replayPositionErrorSq(root->world.position, replayResetReply.position) < 0.01f) {
                setReplayView(avatar, replayStart.view);
                startReplayPlayback();
            } else if (GetTickCount64() >= replayDeadline) {
                outgoingReplayRequest = {};
                replayMode = replayNone;
                logMessage("Input replay: timed out waiting for the authoritative reset.");
            }
        } else if (outgoingReplayRequest.request && GetTickCount64() >= replayDeadline) {
            outgoingReplayRequest = {};
        }
        const NLCharacterInputFrame* saved = replayInput();
        if (saved || macroSampleReady) {
            NLGameClientController* controller = replayController;
            const bool sendMacro = !saved && !macroSampleSent;
            if (controller->publishedInput != &controller->input ||
                (sendMacro && controller->input.inputIndex == macroSentInput)) {
                callStateMethod(0x24CF50, controller, controller->input.frameIndex);
            }
            if (saved) {
                applyReplayInput(&controller->input, saved);
            } else {
                applyMacroInput(&controller->input);
                if (sendMacro) {
                    // The native frame sends once before the client's fixed-step loop.
                    // Send a separate command for each additional macro step.
                    NLGameClient* client = controller->base.session->client;
                    auto* packet = (NLStream*)((Byte*)client + 0x3C8); // GameSessionManager's input stream
                    callStateMethod(0x24D1A0, controller, packet);
                    callStateMethod(0x433620, client->transport, packet);
                }
            }
        }
        if (replayMode == replayRecord)
            recordReplayTick(replayController->input, avatar);
    }
    beginFrame(renderer);
}

bool serializeReplayInput(NLCharacterInputFrame* frame, NLStream* data)
{
    if (_ReturnAddress() == image + 0x24D1E4) {
        // The guest sends the command before its world step. Start here so
        // the first macro tick also reaches the server.
        const bool localGuest = !hosting && replayController && followedAvatar;
        if (localGuest)
            updateInputMacro(true);
        if (const NLCharacterInputFrame* saved = replayInput())
            applyReplayInput(frame, saved);
        else if (localGuest && macroSampleReady) {
            applyMacroInput(frame);
            macroSampleSent = true;
            macroSentInput = frame->inputIndex;
        }
        sampleLaunchInput(*frame);
    }
    return serializeInput(frame, data);
}

void writeReplayInputBuffer(void* input, NLStream* packet)
{
    Byte* first = packet->cursor;
    serializeInputBuffer(input, packet);
    if (hosting || _ReturnAddress() != image + 0x24D1FA || !replayController)
        return;
    bool request = outgoingReplayRequest.request != 0;
    bool share = acceptedRecording && replayCount == replayTicks && !uploaded;
    if (!request && !share)
        return;
    AcquireSRWLockShared(&frameLock);
    bool compatibleHost = receivedGameplay && GetTickCount64() - receivedAt < 1000;
    ReleaseSRWLockShared(&frameLock);
    if (!compatibleHost)
        return;

    size_t size = packet->cursor - first;
    size_t used = packet->cursor - packet->data;
    size_t trailer = request ? sizeof(ReplayRequest) : sizeof(ReplayUpload);
    // Stock input frames are [sample count][byte length][payload], with a 128-byte capacity.
    // The sample count is unchanged; Northlight decodes the normal command at the front.
    if (size < 2 || !first[0] || size != (size_t)first[1] + 2 ||
        first[1] + trailer > 128 || used > packet->capacity || trailer > packet->capacity - used)
        return;
    if (request) {
        ReplayRequest command = outgoingReplayRequest;
        if (command.command == replayPlay)
            command.inputIndex = replayController->input.inputIndex;
        memcpy(packet->cursor, &command, sizeof(command));
    } else {
        // Two small trailers fit even when the native input uses most of
        // the frame. Cycle until the host confirms every step arrived.
        ReplayUpload upload{replayUploadMagic, acceptedRecording, (uint8_t)(uploadPart / 2), (uint8_t)(uploadPart % 2), {}};
        const ReplaySample sample = encodeReplaySample(replay[upload.tick]);
        memcpy(upload.bytes, (const Byte*)&sample + upload.half * sizeof(upload.bytes), sizeof(upload.bytes));
        memcpy(packet->cursor, &upload, sizeof(upload));
        uploadPart = (uploadPart + 1) % (2 * replayTicks);
    }
    packet->cursor += trailer;
    first[1] += (Byte)trailer;
}

static bool receiveReplayUpload(const Byte* data, int length)
{
    if (length < (int)sizeof(ReplayUpload))
        return false;
    ReplayUpload upload;
    memcpy(&upload, data + length - sizeof(upload), sizeof(upload));
    if (upload.magic != replayUploadMagic)
        return false;
    if (!upload.recording || upload.recording != serverReplayRecording || upload.recording == sharedRecording ||
        upload.tick >= replayTicks || upload.half > 1)
        return true;

    uint8_t& halves = pendingHalves[upload.tick];
    const uint8_t bit = 1u << upload.half;
    if (halves & bit)
        return true;
    memcpy((Byte*)&pendingSamples[upload.tick] + upload.half * sizeof(upload.bytes), upload.bytes, sizeof(upload.bytes));
    halves |= bit;
    if (halves != 3)
        return true;

    const ReplaySample& sample = pendingSamples[upload.tick];
    if (!validRotation(sample.view) || !(fabsf(sample.movement[0]) <= 1 && fabsf(sample.movement[1]) <= 1) ||
        !(sample.aim >= 0 && sample.aim <= 1 && sample.shoot >= 0 && sample.shoot <= 1) ||
        !(fabsf(sample.look[0]) < 100000 && fabsf(sample.look[1]) < 100000) ||
        (sample.buttons >> _countof(replayButtons))) {
        halves = 0;
        return true;
    }
    pendingCount++;
    if (pendingCount == replayTicks) {
        memcpy(sharedSamples, pendingSamples, sizeof(sharedSamples));
        sharedClipStart = serverReplayStart;
        sharedRecording = upload.recording;
        sharedClipReady = true;
        logMessage("Input replay: received the guest's complete 90-tick recording. F9 plays it on the host.");
    }
    return true;
}

void readReplayInputRing(void* ring, void* data, int length)
{
    readInputRing(ring, data, length);
    // Only the payload read inside InputFrameBuffer::deserialize has this layout.
    if (!readingReplayQueue || _ReturnAddress() != coreImage + 0xEC548 ||
        length < (int)sizeof(ReplayUpload) || length > 128)
        return;
    if (receiveReplayUpload((const Byte*)data, length) || length < (int)sizeof(ReplayRequest))
        return;
    ReplayRequest request;
    memcpy(&request, (Byte*)data + length - sizeof(request), sizeof(request));
    if (request.magic != replayRequestMagic || !request.request ||
        (int32_t)(request.request - serverReplayReply.request) <= 0 ||
        (serverReplayRequest.request && (int32_t)(request.request - serverReplayRequest.request) <= 0))
        return;
    if (request.command == replayPlay ||
        (request.command == replayRecord && validPosition(request.position) && validRotation(request.view)))
        serverReplayRequest = request;
}

void readReplayInputQueue(NLGameServerController* controller, void* packets)
{
    if (inputReplayAvailable && controller->base.clientIndex == 1) {
        if (controller != replayGuest || controller->base.avatarID != replayGuestAvatar) {
            clearServerReplay();
            replayGuest = controller;
            replayGuestAvatar = controller->base.avatarID;
        }
        readingReplayQueue = true;
    }
    callStateMethod(serverQueueInput, controller, packets);
    readingReplayQueue = false;
}

void checkGuestReplayRequest(NLGameServerController* controller, NLEntity* avatar, const NLTransform& before)
{
    if (!controller->publishedInput)
        return;
    const uint32_t input = controller->input.inputIndex;
    if (!replayGuestSteps || replayGuestHistory[(replayGuestSteps - 1) % _countof(replayGuestHistory)].inputIndex != input)
        replayGuestHistory[replayGuestSteps++ % _countof(replayGuestHistory)] = {before, input};
    const ReplayRequest request = serverReplayRequest;
    if (!request.request || (int32_t)(input - request.inputIndex) < 0)
        return;
    serverReplayRequest = {};
    serverReplayReply = {};
    serverReplayReply.request = request.request;
    serverReplayReply.result = replayRefused;

    if (request.command == replayRecord) {
        // Only remember a pose the guest's own authoritative avatar occupied.
        // The input window allows for the native coalescing of render samples.
        const ReplayPoseSample* best = nullptr;
        float error = .01f;
        int32_t nearest = 17;
        for (unsigned i = 0; i < replayGuestSteps && i < _countof(replayGuestHistory); i++) {
            const ReplayPoseSample& sample = replayGuestHistory[i];
            int32_t steps = (int32_t)(sample.inputIndex - request.inputIndex);
            if (steps < -16 || steps > 16)
                continue;
            steps = abs(steps);
            float distance = replayPositionErrorSq(sample.pose.position, request.position);
            if (distance < error || (distance == error && steps < nearest)) {
                best = &sample;
                error = distance;
                nearest = steps;
            }
        }
        if (best) {
            serverReplayStart.pose = best->pose;
            memcpy(serverReplayStart.view, request.view, sizeof(request.view));
            serverReplayRecording = request.request;
            pendingCount = 0;
            memset(pendingHalves, 0, sizeof(pendingHalves));
            memcpy(serverReplayReply.position, best->pose.position, sizeof(serverReplayReply.position));
            serverReplayReply.result = replayAccepted;
            logMessage("Input replay: saved the guest's authoritative start.");
        }
    } else if (request.recording && request.recording == serverReplayRecording &&
               teleportReplayAvatar(avatar, serverReplayStart, &serverReplayReply)) {
        serverReplayReply.result = replayReset;
        logMessage("Input replay: reset the guest to the recorded start.");
    }
}

bool deserializeReplayInput(NLCharacterInputFrame* frame, NLStream* data)
{
    const void* caller = _ReturnAddress();
    bool read = deserializeInput(frame, data);
    if (read && serverReplayInput && (caller == image + 0x52AB4A || caller == image + 0x52ABA7)) {
        if (serverReplayInput == &macroSample)
            applyMacroInput(frame);
        else
            applyReplayInput(frame, serverReplayInput);
    }
    return read;
}

void readReplayServerInput(NLGameServerController* controller, void* buffer)
{
    bool local = inputReplayAvailable && hosting && followedAvatar && controller->base.clientIndex == 0;
    bool guest = controller == replayGuest && controller->base.avatarID == replayGuestAvatar;
    NLEntity* avatar = (local || guest) ? entityForID(controller->base.avatarID) : nullptr;
    NLTransformComponent* root = guest && avatar ? entityTransform(avatar) : nullptr;
    NLTransform before{};
    if (root)
        before = root->world;
    if (local) {
        updateReplayTick(avatar);
        updateInputMacro(true);
        serverReplayInput = macroSampleReady ? &macroSample : replayInput();
    }
    callStateMethod(serverReadInput, controller, buffer);
    if (local) {
        serverReplayInput = nullptr;
        if (replayMode == replayRecord)
            recordReplayTick(controller->input, avatar);
    }
    if (root)
        checkGuestReplayRequest(controller, avatar, before);
}

float readReplayLookAxis(void* manager, int axis, bool previous)
{
    const void* caller = _ReturnAddress();
    if ((caller == image + 0x3876D5 || caller == image + 0x3876F5) && replayInput())
        return 0;
    return readLookAxis(manager, axis, previous);
}

void showReplayView(const NLCharacterInputFrame& frame)
{
    setReplayView(entityForID(followedAvatar), frame.cameraRotation);
}

bool installInputReplay()
{
    WritableRegion serializer(serializeInputSlot, sizeof(SerializeInput));
    WritableRegion deserializer(deserializeInputSlot, sizeof(SerializeInput));
    WritableRegion inputBuffer(serializeInputBufferSlot, sizeof(serializeInputBuffer));
    WritableRegion inputRing(readInputRingSlot, sizeof(readInputRing), coreImage);
    WritableRegion frameStart(beginFrameSlot, sizeof(beginFrame));
    WritableRegion axes(readLookAxisSlot, sizeof(ReadLookAxis));
    if (!serializer.writable || !deserializer.writable || !inputBuffer.writable || !inputRing.writable ||
        !frameStart.writable || !axes.writable || !installReplayInputCopy(&copyReplayInput))
        return false;

    serializeInput = at<SerializeInput>(serializeInputSlot);
    deserializeInput = at<SerializeInput>(deserializeInputSlot);
    serializeInputBuffer = at<SerializeInputBuffer>(serializeInputBufferSlot);
    readInputRing = *(ReadInputRing*)(coreImage + readInputRingSlot);
    beginFrame = at<BeginFrame>(beginFrameSlot);
    readLookAxis = at<ReadLookAxis>(readLookAxisSlot);
    at<SerializeInput>(serializeInputSlot) = &serializeReplayInput;
    at<SerializeInput>(deserializeInputSlot) = &deserializeReplayInput;
    at<SerializeInputBuffer>(serializeInputBufferSlot) = &writeReplayInputBuffer;
    *(ReadInputRing*)(coreImage + readInputRingSlot) = &readReplayInputRing;
    at<BeginFrame>(beginFrameSlot) = &beginReplayFrame;
    at<ReadLookAxis>(readLookAxisSlot) = &readReplayLookAxis;
    return true;
}
}
