#pragma once

#include "browse.h"
#include <imgui.h>
#include "collision.h"
#include "player.h"

struct OverlayFrame
{
    TriggerView triggers;
    CollisionFrame* collision{};
    Survey* survey{};
    PlayerStats player;
    Label notice;
};

enum HudColor : uint32_t
{
    hudMint = 0x49E9B3,
    hudAmber = 0xFFCA61,
    hudBlue = 0x78BAFF,
    hudCoral = 0xFF736E,
    hudWhite = 0xF7F7F7,
    hudMuted = 0xBDBDBD,
    hudPanel = 0x121212,
    hudRed = 0xFC4145,
    hiddenTint = 0xA1ABB6,
    loadTint = 0xC8A1FF,
    queryTint = 0xADB5C6,
    fixedTint = 0x49DBF5,
    movingTint = 0xFF9B53,
    dividerTint = 0x424242,
};

// Matches wire_vs.hlsl. Collision segments use just center and axes[0].
struct Wire
{
    Clip center;
    Clip axes[3];
    uint32_t color;
};

struct WireView
{
    float halfWidth;
    float halfHeight;
    float scale;
    uint32_t lines;
};

float hudScale();
uint32_t buildWires(Wire* wires, OverlayFrame& frame, Camera& camera, Options& options, uint32_t lines);

struct Rect
{
    float left;
    float top;
    float right;
    float bottom;

    bool overlaps(Rect other)
    {
        return left < other.right + 4 && right + 4 > other.left && top < other.bottom + 4 && bottom + 4 > other.top;
    }
};

class Hud
{
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    float screenWidth = ImGui::GetIO().DisplaySize.x;
    float screenHeight = ImGui::GetIO().DisplaySize.y;
    float scale = hudScale();
    Options& options;
    Camera& camera;

    enum : uint32_t
    {
        maxEncounterLabels = 10
    };

    Rect occupied[maxEncounterLabels + 3]; // Speed, notice, details and encounter labels.
    uint32_t occupiedCount{};

    bool overlaps(Rect rect);

    void reserve(Rect rect);
    ImVec2 screen(Clip point);

    void fill(Rect rect);
    float measure(char* text, float size);

    void text(float leftPos, float topPos, float right, char* str, uint32_t rgb, float size = 14);
    void encounterMarker(Vec3 position, char* name, bool start, uint32_t& labeled);
    void encounters(Survey& survey);
    Rect floatingText(float leftPos, float topPos, char* value, float size);
    void speedometer(PlayerStats& player);
    Rect detail(TriggerView& view);

  public:
    Hud(Options& settings, Camera& view);
    void render(OverlayFrame& frame);
};

// Appends geometry to a private draw list for the current D3D12 render pass.
void drawOverlay(OverlayFrame& frame, Camera& camera, Options& options);
