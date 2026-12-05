# Control native LAN multiplayer

Two players can join the same Northlight lobby by IP and load the Executive Sector entrance (`gameworld / hub / Entry_Lobby`). The host and guest each control their own Jesse with a separate third-person camera. Each window shows both characters when they are in view.

## Run

Use the 64-bit DX11 release `0.0.269.9979` on both PCs. The launcher checks the SHA-256 hashes of the executable and its supporting game DLLs. DX12 and other releases are unsupported.

1. Build `Multiplayer\ControlMultiplayer.vcxproj` as `Release|x64` in Visual Studio 2022, or run this from its Developer PowerShell at the repository root:

   ```powershell
   msbuild .\Multiplayer\ControlMultiplayer.vcxproj /p:Configuration=Release /p:Platform=x64
   ```

2. With the CSRM `xinput1_4.dll` loader in each game directory, copy the same `Multiplayer\bin\x64\Release\ControlMultiplayer.dll` into each `plugins` folder. Both copies load the second player from their own packaged assets. The plugin uses the game's own server; `Server.exe` is not needed.

3. On the host, pass the host PC's LAN IPv4 address. The native server listens on UDP `10000` on all local IPv4 interfaces. On the guest, pass the **same host address**. For example:

   ```powershell
   # Host: wait for the guest, then enter the level together
   .\Multiplayer\Start-ControlMultiplayer.ps1 Host 192.168.1.50 -StartLevel

   # Guest: run after the host's log reports "lobby players: 1"
   .\Multiplayer\Start-ControlMultiplayer.ps1 Join 192.168.1.50
   ```

   To run both windows on one PC, use the same installation and host address for both commands. Omit `-StartLevel` to stay in the lobby. Both roles open in resizable windows and use separate saves under `%LOCALAPPDATA%\Remedy\CSRM-LH` and `CSRM-LJ`. The default game directory is `D:\games\Control`; add `-GameDirectory 'C:\path\to\Control'` to use another. Incoming UDP `10000` must be reachable from the guest. An ordinary game launch does not activate the plugin.

## What to look for

The blue links are Remedy's shipped **CONTROL - DEV** page (`uiresources/p7/index.ui`). The plugin selects it because the referenced `uiresources/northlight/multiplayerLobby.ui` is missing. Those links are not multiplayer controls.

The **game window title** shows the lobby roster. `ControlMultiplayer-host.log` and `ControlMultiplayer-join.log` in the game directory also record level loading. For a level launch, look for these lines:

```text
# Host
Control LAN host | 192.168.1.50:10000 | lobby players: 2 | local slot: 0
Server confirmed gameworld / hub; requesting level start.
Bound separate server avatars to LAN slots 0 and 1.
Entered ClientStateInGame | local slot: 0 | local avatar: present | ID: a95cabe04e68409c

# Guest
ClientStateLoadingLevel: gameworld / hub / Entry_Lobby | local slot: 1
Entered ClientStateInGame | local slot: 1 | local avatar: present | ID: b95cabe04e68409c
```

The two Jesses start about 1.3 metres apart. On one PC, focus either window and use the normal movement and jump controls (**WASD**, **Space** by default). The other window continues simulating. The CSRM menu starts hidden; **Home** toggles it in the focused window. Exit the game and run the launcher again to retry or change roles.

## Verification and limits

- Tested from `D:\games\Control` with two DX11 processes on one PC using its Ethernet IPv4 address. Walking in either window moved that Jesse and her camera together; the other character and camera stayed still. After five uninterrupted minutes in the level, each player jumped about 0.82 metres. Both windows showed the airborne pose, ground contact and return to standing, and both clients agreed with the server on each landing position.
- The plugin adds one entity and 75 distinctly identified components to an **in-memory** copy of the supported shared layer. It does not write game packfiles. If the stock layer is replaced by a content mod, look for `local avatar: none` in the guest log: that window is observing, not controlling a second player.
- The guest's campaign HUD is omitted because the retail page expects a local server inventory. Dynamically spawned campaign objects are excluded from network replication. Campaign progression, co-op combat and connections across two physical PCs have not been verified.
