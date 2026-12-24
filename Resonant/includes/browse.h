#pragma once

#include "world.h"

inline float ranges[] = {15, 35, 75, 150, 300};
inline float collisionRanges[] = {5, 10, 20, 35};
inline char* filters[] = {"All triggers", "Enter / exit", "Script links", "Hazards", "Load / transition", "Saved"};
inline char* orders[] = {"Crosshair", "Distance", "Name", "Loads first"};

enum TriggerFilter : uint32_t
{
    loadFilter = 4,
    savedFilter = 5,
};

struct Options
{
    bool enabled{};
    bool showHidden{};
    bool selectedOnly{};
    bool collision{};
    bool details{true};
    bool spawns{true};
    bool enemies{};
    bool fight{true};
    bool speedometer{};
    bool speed2D{true};
    bool speed3D{true};
    uint32_t filter{};
    uint32_t range{1};
    uint32_t page{};
    uint32_t order{};
    uint32_t collisionRange{1};

    bool hud()
    {
        return enabled || collision || spawns || enemies || speedometer;
    }
};

struct BrowseCommand
{
    enum Kind
    {
        scroll,
        bookmark,
        automatic
    } kind;

    int32_t steps{};
};

struct Visible
{
    Trigger* trigger;
    char* sortName{};
    float distance;
    float score{};
    bool saved{};
};

// Only counts cross back to the menu thread, never the projected entity pointers.
struct TriggerSummary
{
    size_t visible{};
    size_t saved{};
    bool eventsAvailable{};
};

struct TriggerView
{
    // Borrows the browser's projections and the snapshot until the next update.
    Visible* items{};
    uint32_t count{};
    size_t position{};
    size_t savedCount{};
    bool manual{};
    bool eventsAvailable{};
    Label notice;

    uint32_t drawCount(Options& options)
    {
        if (!options.enabled)
            return 0;

        if (options.selectedOnly && count)
            return 1;

        return count;
    }

    TriggerSummary summary()
    {
        return {count, savedCount, eventsAvailable};
    }
};

struct Bookmarks
{
    Entity* items{};
    uint32_t count{};
    uint32_t capacity{};

    ~Bookmarks();
    bool contains(Entity id);
    bool toggle(Entity id);
};

struct BrowseQueue
{
    BrowseCommand items[128];
    uint32_t count{};

    void add(BrowseCommand command)
    {
        if (count < _countof(items))
            items[count++] = command;
    }
};

class TriggerBrowser
{
    Address world{};
    Entity focus{};
    bool manual{};
    uint32_t filter{};
    uint32_t order{};
    Bookmarks ids;
    Bookmarks handles;
    Names sortNames;
    Visible* items{};
    uint32_t capacity{};

    Bookmarks& bookmarkSet(Trigger& trigger, Entity& id);

  public:
    ~TriggerBrowser();
    TriggerView update(
        Snapshot& snapshot, Camera& camera, Options& options, float width, float height, BrowseQueue& commands);
};
