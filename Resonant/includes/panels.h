#pragma once

#include "browse.h"
#include "collision.h"
#include "player.h"
#include <imgui.h>

void setupFonts(ImGuiIO& io);
void setupToolStyle();

struct MaterialView;

enum class ToolPage
{
    triggers,
    warp,
    combat,
    player,
    scripts,
    keys
};

struct ToolMenu
{
    ToolPage page{ToolPage::triggers};
    int32_t warpTab{};
    bool openCoordinates{};
    int32_t filter{};
    char query[128]{};
    Address world{};
    Entity jump{};
    float xyz[3]{};
    Entity gravity{};
    bool coordinatesSet{};
    JumpPoint** matches{};
    uint32_t capacity{};

    ~ToolMenu()
    {
        free(matches);
    }

    bool needsLua()
    {
        return page == ToolPage::scripts || (page == ToolPage::warp && warpTab == 1);
    }
};

bool beginTools(ToolMenu& menu, bool& open);
void endTools();
void triggerControls(Options& settings, TriggerSummary summary, CollisionFrame* collision);
void combatControls(Options& settings, Survey* survey, PlayerStats& player);
void playerControls(Options& settings, PlayerStats& player, bool noclip, PlayerQueue& commands, MaterialView& material);
void warpControls(ToolMenu& menu, Survey* survey, PlayerStats& player, bool nativeJump, WarpRequest& request);

// A completed script-tools frame contains only CPU drawing commands. Neither
// a game VM pointer nor a reference to a swap-chain resource crosses threads.
class PanelFrame
{
  public:
    PanelFrame() = default;
    PanelFrame(PanelFrame&) = delete;

    PanelFrame& operator=(PanelFrame&) = delete;
    ~PanelFrame();
    void capture(ImDrawData& source, ToolPage current);

    bool fits(ImVec2 display)
    {
        return size.x == display.x && size.y == display.y;
    }

    ToolPage page{};
    void appendTo(ImDrawData& destination, ImTextureID font);

  private:
    ImDrawList** lists{};
    int32_t listCount{};
    int32_t capacity{};
    ImVec2 size;
};
