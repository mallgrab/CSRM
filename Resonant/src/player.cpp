#include "player.h"

Speed Speedometer::sample(Address activeWorld, Entity avatar, Vec3 position, Vec3 upAxis, float seconds, bool flying)
{
    if (!activeWorld || !avatar || !position.valid())
    {
        *this = {};
        return {};
    }

    Vec3 delta = position - previous;
    float distance = delta.length();
    Speed reading{};

    // Sample simulation ticks, independent of Present and generated frames.
    // Rebase across missing ticks, respawns and large scripted jumps.
    if (world != activeWorld || player != avatar || !(seconds > 0 && seconds <= .25f) ||
        (!flying && distance > 150.f * seconds))
    {
        *this = {};
        world = activeWorld;
        player = avatar;
    }
    else
    {
        // The cross product with unit up measures travel parallel to the current floor.
        reading = {delta.cross(upAxis).length() / seconds, distance / seconds};
    }

    previous = position;
    return reading;
}

uint32_t PlayerControls::occupied()
{
    return savedMask;
}

void PlayerControls::reset(Address currentWorld, Entity currentPlayer)
{
    if (world != currentWorld)
        savedMask = 0;

    if (world != currentWorld || player != currentPlayer)
        hovering = false;

    world = currentWorld;
    player = currentPlayer;
}

Label PlayerControls::update(PlayerAccess& access, PlayerQueue& commands, FlightInput input, bool canFly)
{
    Label notice;
    bool moved = false;

    if (!canFly && hovering)
    {
        hovering = false;
        notice = "Noclip off: player controller unavailable";
    }

    for (uint32_t i = 0; i < commands.count; i++)
    {
        PlayerCommand& cmd = commands.items[i];

        if (cmd.kind == PlayerCommand::toggleFlight && hovering)
        {
            Vec3 target = anchor;
            hovering = false;

            if (access.teleport(target))
                access.stopBodies();

            notice = "Noclip off";
            continue;
        }

        if (cmd.slot >= _countof(slots))
            continue;

        Location& slot = slots[cmd.slot];
        uint32_t bit = 1u << cmd.slot;

        if (cmd.kind == PlayerCommand::load)
        {
            if (!(savedMask & bit))
            {
                notice = formatLabel("Slot %u is empty", cmd.slot + 1);
                continue;
            }

            if (!access.teleport(slot.camera.position))
            {
                hovering = false;
                return "Could not teleport player";
            }

            access.stopBodies();

            if (hovering)
                anchor = slot.camera.position;

            moved = true;

            bool gravity = access.restoreGravity(slot.gravity);
            bool camera = access.restoreCamera(slot);
            char* status = "";

            if (!camera)
                status = " - camera unavailable";

            if (!gravity)
                status = " - gravity unavailable";

            notice = formatLabel("Loaded slot %u%s", cmd.slot + 1, status);

            continue;
        }

        if (cmd.kind == PlayerCommand::toggleFlight && !canFly)
        {
            notice = "Noclip unavailable: no matching player controller";
            continue;
        }

        Location here;

        if (!access.readLocation(here) || !here.camera.valid() || !here.look.valid())
        {
            notice = "Player or camera unavailable";
            continue;
        }

        if (cmd.kind == PlayerCommand::save)
        {
            if (hovering)
                here.camera.position = anchor;

            here.gravity = access.gravity();
            slot = here;
            savedMask |= bit;
            notice = formatLabel("Saved slot %u", cmd.slot + 1);
            continue;
        }

        anchor = here.camera.position;
        hovering = true;
        access.stopBodies();
        notice = "Noclip on";
    }

    if (hovering && !moved)
    {
        // The authoritative point is independent of gravity, walking input and
        // collision corrections. Holding still must never re-sample a falling player.
        if (input.forward || input.right || input.up)
        {
            Location here;

            if (access.readLocation(here) && here.camera.valid())
            {
                Vec3 direction = here.camera.rotate({input.right, 0, input.forward}) + input.upAxis * input.up;
                float speed = 6.f;

                if (input.fast)
                    speed = 24.f;

                if (input.leftMouse)
                    speed *= 10.f;

                if (input.rightMouse)
                    speed *= 10.f;

                float dt = fminf(fmaxf(input.seconds, 0.f), 0.05f);
                anchor = anchor + direction * (speed * dt / fmaxf(1.f, direction.length()));
            }
        }

        if (!anchor.valid() || !access.teleport(anchor))
        {
            hovering = false;
            return "Noclip off: player unavailable";
        }
    }

    return notice;
}
