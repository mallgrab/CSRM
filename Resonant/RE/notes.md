# Resonant — CONTROL Resonant x64

Original image VA unless marked RVA; image base `0x140000000`. Static findings.

## Functions/structs

`addr | name | purpose | confidence`

- `0x141A13B60 | nl_is_trigger | authored trigger component 0x6D14AE32 | high`
- `0x141A13C00 | nl_is_transition_trigger | transition component 0xF9A33F38 | high`
- `0x141A13CA0 | nl_trigger_world_bound_box | transformation of collision bounds | high`
- `0x141A13E60 | nl_trigger_local_bound_box | shape+0x130 holds low/high float3 | high`
- `0x141A1F5D0 | Lua_RequireCollisionTemplate | collision template 88-byte stride; shape pointer first | high`
- `0x141A217A0 | ECS_FindWorldTransformBySlot | world pose, quaternion then position, stride 32 | high`
- `0x14180F560 | ECS group iteration | count at *(world+0x58478)+8, bases +0x50, rows +0x10448, 32-byte descriptors +0x18448, handles at base+16 | high`
- `world+0x58530 | entity locations | 8-byte records, low 16-bit group and high 32-bit row; compare full handle to reject recycled slots | high`
- `0x141A15670 | nl_add_event_handler | Lua event registration | high`
- `0x141A20080 | Lua_GetEventTables | LuaEvents environment; entity table at +0, global at +8 | high`
- `0x141A07910 | LuaEvents_InsertHandler | table+96 active array; 32-byte event/ref/next/next/source/owner records | high`
- `0x141A08EC0 | LuaEvents_UnregisterHandler | free indices array at table+112 | high`
- `0x141A01C10 | LuaEvents_HashName | event IDs from case-sensitive FNV-1a | high`
- `0x141A0A390 | Lua_FindCallingScriptEntity | listener owner | high`
- `0x141A216F0 | ECS_FindLuaScriptBySlot | LuaScript component, stride 24 | high`
- `0x1431CE370 | Resource_GetPathView | view at *(resource+88)+40 | high`
- `0x1417F8E90 | Trigger_QueueCollisionEvents | enter/exit event production | high`
- `0x141809ED0 | Trigger_ApplyEnabled | trigger enable state | high`
- `0x141809FA0 | Trigger_UpdateFromPhysics | TriggerObjects stride 288, current overlap list at +0 | high`
- `0x141A1A1C0 / 0x1400324B0 | nl_player / ActiveAvatar query | resolve player handle | high`
- `0x1418033F0 | OutOfBoundsTriggerComponent | 0x9FCBAF15; rigid-body OOB handling | high`
- `0x141BA8240 / 0x141BAE4A0 | Camera_GetActiveView / Camera_UpdateActiveView | select perspective or orthographic view | high`
- `0x14178B900 / 0x1431D9CE0 / 0x1419CBB80 | pose / projection / nl_camera_project_point | row-vector double view, pose, projection at active view+8 | high`
- `0x141A3A770 / 0x141A2E220 / 0x141BCEFD0 | 1.4.2 | local bounds, handler insertion, active view | high`
- `0x141A95A00 / 0x141A89460 / 0x141C2CC70 | 1.5.0 | local bounds, handler insertion, active view | high`
- `RVA 0x5C20FE0 / 0x5C2C020 / 0x5C2C300 / 0x5C2C5E9 | original | world wrapper slot, perspective, orthographic, selector | high`
- `RVA 0x5C187B0 / 0x5C23AC0 / 0x5C23DA0 / 0x5C23819 | 1.4.2 | same slots | high`
- `RVA 0x5EC14F0 / 0x5ECC470 / 0x5ECC750 / 0x5ECCA39 | 1.5.0 | same slots | high`
- `RVA 0x1A13EE4 / 0x1A3A7F4 / 0x1A95A84 | trigger bounds signature | identical 32 bytes across original / 1.4.2 / 1.5.0 IDBs; production identify() replayed with each IDB's 14-byte world and 26-byte camera windows at a relocated base, all versions and four RVAs matched in tests/trigger_tests.cpp | high`
- `RVA 0x3151480 / 0x32C4860 / 0x19FEAB0 / 0x19B4C44 | existing Bink mod | original format, bool, ImGui loader, Luau update sites; bytes checked against installed EXE | high`
- `0x14005D710 / 0x14005DB40 / 0x14005E150 | CmdLine_InitSkipSplash | original / 1.4.2 / 1.5.0 construct skipsplashscreen with initial value false | high`
- `0x1432C4860 / 0x143313DF0 / 0x1433C6890 | CmdLine_ConstructBool | TD_CommandBool initial +0xB8 and current +0xB9 both from argument 6 | high`
- `RVA 0x3D3626 / 0x3EF916 / 0x4133C6 | GameClass startup splash check | skipsplashscreen current byte at RVA 0x5C288B9 / 0x5C1E479 / 0x5EC8DB9, then separate skipvideos check; either bypasses boot.tex. First flag also read at 0x142502A39 and 0x142506DEE in original | high`
- `sl.interposer.dll | CreateDXGIFactory1 / D3D12CreateDevice | imported by CONTROLResonant.exe | high`
- `USER32.dll | SetCursorPos / GetCursorPos / SetCapture / ReleaseCapture / ShowCursor / GetRawInputData / RegisterRawInputDevices | original EXE imports for mouse handling | high`
- `0x1403E1D90 / 0x1403E6B40 / 0x1403E09D0 | WindowInput_PumpMessages / WindowInput_WindowProc / WindowInput_DispatchMessage | GetMessage, TranslateMessage + DispatchMessage, then drain pending commands. Handles normal and system key pairs | high`
- `0x1403E12A0 / 0x1403E1170 / 0x1403E5E70 | WindowInput_QueueKey / WindowInput_ReleaseHeldKeys / WindowInput_OnKillFocus | TD_KeyboardInput pressed[256] at +32, resolves sided modifiers; repeats omit type-9 edges; losing focus outside module releases held keys | high`
- `0x1403E1590 / 0x1403E1700 | WindowInput_QueueButton / WindowInput_QueueMotion | queues type-11 button and type-12 motion events | high`
- `0x1403E5AF0 | WindowInput_UpdateButtonCapture | TD_WindowInput: capture HWND +0x1D0, five button flags +0x1D8. Releases capture when last pressed button clears; OS ReleaseCapture alone does not clear these flags | high`
- `0x1403E60A0 | WindowInput_QueueRawInput | copies raw packets to the window input queue | high`
- `0x1403E6B00 / 0x1403E6B70 / 0x1403E6C80 | WindowInput_ApplyCursor / WindowCommand_UpdateCursorUnderPointer / WindowCommand_ApplyCursorVisibility | applies window or fallback SetCursor and separate ShowCursor command | high`
- `0x142970100 / 0x1429717B0 / 0x1429722E0 | Mouse_AdvanceInputFrame / Mouse_SetRelativeMode / Mouse_RecenterClient | TD_MouseInput: +0x624 enables per-update centering (+0x61C last target); copies +0x608 to +0x614 on entry, restores saved position on exit | high`
- `Files2/107208 / 045850 / 045892 / 022792 | entity_killer / enemy_death_trigger / damaging_surface / out_of_bounds_area | conditional kill, filtered kill, toxic damage and OOB logic; script link alone cannot establish player death | high`
- `RVA 0x19B4C44 / 0x19DB554 / 0x1A36154 | Luau tick | original / 1.4.2 / 1.5.0, RCX = L before context clear; L+0x78 -> ctx, world at ctx+0 | high`
- `RVA 0x19FEAB0 / 0x1A253C0 / 0x1A80330 | ImGui loader | VM deltas 0 / 0x4AF80 / 0xFCEF0; script lookup RVAs 0x1A216F0 / 0x1A48000 / 0x1AA3290 | high`
- `ctx+0x18 / +0x20 / +0x28 / +0x30 | live scripts | control, slots, count, mask; 12-byte entity/ref pairs; use current registry table for exported fields and update_gui | high`
- `0x142C4EC50 / 0x142C4E410 | tagged Luau light userdata | nl_player pushes tag 1 with full 64-bit entity; byte gate on push routine for native jumps | high`
- `0x141A11A20 / 0x141A0E8B0 / 0x141A0E9E0 | nl_teleport / nl_world_position / nl_world_rotation | set pose, then teleport to update history and mark Teleported 0xC55AE319 | high`
- `0x142385900 / 0x1419EE2F0 | camera_look_direction / nl_body_linear_velocity | camera controller direction; velocity takes body handles, not entities | high`
- `0x14195ACB0 / 0x14195AE50 / 0x141C16960 | movement before/after animation and physics events | teleport path resets motion; player camera local +Z forward per Files2/001469 | high`
- `0x141B98950 | CharacterController_Move | CharacterController 0x9B382C56, CharacterCollisions 0x51D983CF; CL read from collision row+27 before flag tests, RSI+R15 = controller column + row*32 | high`
- `RVA 0x1B990CC / 0x1BBFE5C / 0x1C1D6EC | controller branch | matching 42-byte windows in all three IDBs; limit to current world, full player handle and matching row | high`
- `0x141A1A950 / 0x141A1A9F0 / 0x141A1AA40 | nl_is_jump_point / nl_game_loading / nl_game_jump_to | validates live entity; JumpPointComponent key 0x79B14CE7, stride 40; default jump resolves name with normal streaming | high`
- `0x14081CC20 / 0x14081D1B0 | JumpPointComponent_ReadJSON / writer | startUp +8, name +12 (packed storage header, length +16, inline or indirect at +20), development +36 | high`
- `Files2/022788 / 022795 / 045852 / 074962 | game_testing_jumppoint / set_world_state / facts_on_jumppoint / debug_jp_cfd_start | jump_point_jump_completed callbacks set world facts | high`
- `Files2/000076 / 074839–074843 / 074848 | world-state controller panels | seven shipped update_gui callbacks with state presets; embed begin_window/button/end_window while selected | high`
- `Files2/074830 / 074847 / 074887 / 074896 / 074901 / 074912 | load trigger associations | resolve exported entity field and match owner plus trigger_enter/exit; generic transition/name matches are hints | med`
- `0x14261C930 / 0x142609CA1 / 0x141190280 | ECS_LookupEncounterSpawnPoint / caller / EncounterSpawnPointComponent_ReadJSON | authored 0x7C255FB2 and world transform 0x6CFBB2A9, both row*32; npcID +8, spawnWaves +16 | high`
- `0x142380520 | Heron_GetCurrentPlayerMode | string; Files2/022877 and 031638 compare combat vs adventure/other modes | high`
- `0x142398D70 / 0x14237E530 / 0x14237EFE0 | Lua_RequireEncounterData / Heron_GetEncounterCurrentWave / Heron_GetEncounterWaveCount | 0x7087A9B2 stride 384, current +88 plus one, total +8 | high`
- `0x14237F0E0 / 0x142609530 | Heron_EncounterWaveEnemyRemainingCount / Encounter_CountRemaining | second list enabled; sum dword +12 in 16-byte entries of arrays at +32 and +48 | high`
- `0x14237F020 | Heron_EncounterIsCompleted | saved-state threshold, not live fight status | high`
- `Files2/045888:219-247 / 022857:43-56 / 074834:685-687 | enemy tag and range query | Challenge mode enumerates tag "enemy". nl_entities_with_tag returns an iterator function. nl_query_with_tags(position, radius, tag) returns a one-based array of entities. Underpass 1 (v1.3.3) returned zero within 35 m and four at 300 m, all named <unknown> with spore_script, level 5, health 1.0 and health_max 2199 | high`
- `Files2/074825:53 / 074817:17 / 022875:477-478 | heron enemy stats | health is compared to fractional thresholds, health_max supplies a full heal, get_npc_level reports level. Direct attachment uses the entity's LuaScript component, distinct from event listeners | high for script usage`
- `PhysX_64.dll / PhysXCommon_64.dll | PxGetPhysics / PxMeshQuery | installed 5.6.1.0; standalone SDK scene verified primitives, cooked triangles and trigger exclusion | high`

## Open questions

- F10 playtest (2026-12-20, original): Windows reported 10,000/10,000 USER handles after 9,963 suppressed WM_INPUT packets; ordinary motion continued, raw stopped before close 86. Keep WM_INPUT intact through DispatchMessage and filter mouse packets in the HWND subclass. Check live `user`/`peak` after the fix; the host uses simulated packets.
- Live game validation of camera alignment, overlap timing and presentation with frame generation. The original build's splash skip callback fired during the playtest.
- Check camera roll persistence, controller flight, warp streaming, loaded state callbacks and encounter counters in gameplay. Populated counters do not identify which encounter the player is fighting.
- Original executable verified against the runtime detector. Newer builds have static Luau/controller fixtures; native jump push ABI checked at runtime. Parameter hooks remain original-only.

## Skipped

- `0x141A13FF0 | nl_trigger_debug_draw | no-op`
- `0x142395250 | debug_activate_world_state_config | xor eax,eax; ret in original; use live script presets`

# Functions/structs

001462_early_reflections_manager.binlua | Luau resource sample | 5241 bytes; first byte 00 is resource prefix, remainder starts 06 03 (Luau bytecode version 6, type version 3). Removing prefix allowed jte/lua-decompiler v0.6.0 to produce source and disassembly; correctness of reconstructed source not independently verified | high for sample format and tool output
0x141E870D0 | QuestHUDSystemRegistration | Initializes stack-local default QuestHUD; 0x141E8720E moves it to arena via 0x141E90540, then inserts returned pointer into a1 registry: sorted u32 keys pointer +0xF8, count +0x100, values pointer +0x108, hash 0xF465B9BE; destroys moved-from stack temporary | high
0x141E90540 | QuestHUD_AllocateAndMoveToEnvironmentArena | Uses arena at registration a1+0xA8, reserves 8-byte-aligned 0x138 bytes, obtains 0x10000-byte backing allocation from 0x141D48000 if needed, move-constructs and returns QuestHUD address | high
0x141E95660 | QuestHUD_MoveConstruct | Moves 312-byte QuestHUD fields from source, nulling transferred owner pointers | high
0x141E95B60 | QuestHUD_Destroy | Destroys QuestHUD owned dynamic containers | high
0x141E91C40 | QuestHUD_DestroyArenaSlot | Aligns arena slot, calls QuestHUD_Destroy, returns next slot at +0x138 if in bounds | high
0x14264EBD0 | sub_14264EBD0 | Registration dispatcher passes same context to QuestHUDSystemRegistration at 0x14264F653 and many other registrations | high
0x141E90820 | UpdatedUntrackedECSCallback | Dispatches QuestHUD and NotificationSystem to 0x141E8CFD0; QuestHUD pointer = *(void **)(*(void **)(arg3+0x58)+0) | high
0x141E8CFD0 | UpdatedUntrackedQuestUpdate | Iterates QuestHUD hash table at +160 with 184-byte entries; changes entry state 1 to 2 subject to notification/timing checks | high
0x141E91230 | QuestRequestECSCallback | Dispatches to 0x141E88B70 | high
0x141E88B70 | QuestHUDRequestProcessor | Consumes 8-byte type/hash records; type 0 inserts eligible missing quest, 1 marks existing entry state 2, 2 erases existing entry, 3 clears map if nonempty; resets request count | high
0x141E889E0 | QuestHUDEntryRemovalTransition | Finds quest by hash; either erases it or marks state 2 and resets timing fields | high
0x141EA5230 | Append8ByteRequest | Appends an 8-byte record to a growable array; shared utility, not quest-specific | high
0x142381190 | SetQuestTracked | Lua binding enqueues type 0 to track or type 1 to untrack when applicable, with 32-bit quest name hash | high
0x141E99460 | ToggleQuestTracking | Enqueues type 2 for an already tracked hash or type 0 for an eligible untracked hash | high
0x141E8B3D0 | QuestHUDBindingUpdate | Passes QuestHUD +160 table to UI binding for active_updated_untracked_quests | high
0x1400D3260 | UpdatedUntrackedUIPathInitializer | Registers hud/quest/active_updated_untracked_quests/{} | high
0x1421DCA10 | QuestECSSystemRegistration | Registers quest_removed and journal_entry_removed with QueryRemoved | high
0x1421E7160 | QuestRemovedECSCallback | Iterates removed quest query via 0x1421DDBE0 | med
0x1421DDBE0 | RemovedQuestCleanup | Removes entries from QuestDatabase containers and processes associated journal entries | med
0x142381110 | IsQuestActive | Hashes Lua quest argument and tests lookup against invalid entity sentinel | high
0x142C2E010 | sub_142C2E010 | Lua-family bytecode VM dispatch loop, likely Luau; handles opcodes and debugger hooks | med
0x1431DCAD0 | Packfile_SelectAndOpenTOC | Constructs data_pack2/{}/{}-{}[-development].rmdtoc; tests development first then regular and opens selected existing TOC | high
0x1431DDD10 | Packfile_RegistryOpenTOC | Registry openTOC helper starts asynchronous TOC open | high
0x1431DDE60 | Packfile_InitializeTOC | Builds table views from TOC offsets and counts; header +32/+36 gives 32-byte records, +48/+52 gives 8-byte records | high
0x1431E06F0 | Packfile_CreateBlobObjects | Creates one Packfile Blob object per 24-byte descriptor | high
0x1431E0DA0 | TOC_ReadDataBlocks | Reads block descriptors; decoded size at +8, file offset is first qword >> 24; kind 0 reads raw, others dispatch decompression | high
0x1431E1AE0 | TOC_TranslateBlockDescriptor | Kind 0x10 uses compressed size at descriptor +12 and compression mode 1; sample block is LZ4 | high for fields, med for LZ4 association (verified on sample)
0x1431DA540 | TOC_RemapMetadataTypeIndices | Metadata header +4 count; rewrites first u32 of each 8-byte entry using TOC type-name registry | high
0x1431E2500 | Packfile_CopyAssetToFile | Iterates asset block descriptors; at 0x1431E2650-0x1431E265C selects blob from TOC's blob array using 16-bit descriptor bits 8..23, then reads via 0x1431E7850 | high
0x1431E27F0 | Packfile_ReadAsset | Reads asset block descriptors and selects blob using descriptor bits 8..23, supports partial reads | high
base-en.rmdtoc | v3 sample TOC | Header +8/+12 descriptor offset/size; +32/+36 32-byte asset records; +40/+44 strings; +48/+52 8-byte type names; +56/+60 metadata. Asset +12/+16 name offset/length; +24/+28 metadata offset/length. 1671 entries; names sometimes concatenate components without separators | high
base-en.rmdtoc | sample asset data mapping | Header +16/+20 blob descriptor offset/count; +80/+84 asset block descriptor table offset/size. Asset +0/+4 block descriptor offset/size, +20 decoded byte count. Sample single blob descriptor +0/+4 name offset/length, +8 8-byte identifier matches blob header +8. Block +0 low byte encoding, qword >>24 blob offset; +8 decoded size, +12 compressed size. Raw kind 0 and LZ4 kind 0x10 verified against sample | high for sample
0x1432ECE50 | ResolveLuaLibsDirectory | Returns configured override or resolves northlight/lualibs using development and data directory candidates | high
0x1432EDD80 | sub_1432EDD80 | Resolves data/lualibs and code/northlight/lualibs candidate directories | high
0x14322B5A0 | Lua_LooseModuleLoader | Converts module dots to backslashes, reads root/module.lua, compiles, loads and executes | high
0x14322D080 | Lua_ReadSourceFile | Opens loose source with r::File and reads it into buffer | high
0x143229050 | Lua_CompileAndLoadSource | Compiles source then passes resulting bytecode to Luau VM loader | high
0x143229550 | Lua_RegisterModuleLoader | Appends directory-bound module loader to _LOADERS | high
0x1432278E0 | sub_1432278E0 | Creates Luau state and installs module loaders and require | high
0x1403DAF00 | sub_1403DAF00 | Checks data/shaders and data/lualibs path relationships; exact policy unresolved | med
0x140711DB0 | LuaScriptResource_RequestLoad | Calls generic asynchronous resource load with contentcore and LuaScriptResource_ReadData callback | high
0x140711D30 | LuaScriptResource_BlockingLoad | Calls generic blocking resource load with same callback | high
0x140712150 | LuaScriptResource_ReadData | Reads one byte into resource +184, then remaining file bytes into buffer at +160 (length +164) | high
0x1431CEF20 | sub_1431CEF20 | Generic asynchronous loadResourceData; wraps file callback and delegates 0x1431CF050 | high
0x1431CF050 | sub_1431CF050 | Generic resource-data request, passes resource path and callback into IO dispatcher 0x14324F0E0 | high
0x14324FD30 | sub_14324FD30 | Blocking IO dispatcher tests ordered registered providers and invokes first accepting provider | high
0x1419C3730 | LuaScript_LoadResourceBytecode | Constructs resource-derived chunk name; loads resource +160 buffer and +164 length directly through Luau loader | high
0x143229280 | Lua_LoadBytecodeWithError | Calls Luau bytecode loader 0x142C27B70 and copies error on failure | high
0x1419C2050 | LuaScript_GetOrLoadCachedChunk | Checks cache by resource key, loads bytecode on miss and stores VM reference | high
0x1419C4310 | LuaScript_LoadAndExecuteForEntity | Creates script environment with self, obtains cached chunk, sets environment and invokes protected call | high
0x1419C4D60 | LuaScript_ProcessThrottledLoads | Processes entity loads and preloads using chunk cache and budget | high
0x140711E90 | sub_140711E90 | Derives @ chunk name from resource path, strips lua_scripts prefix when found | high
0x14238CDB0 | Lua_ShowTutorial | Lua show_tutorial binding; a1 is Lua state, argument 1 tutorial name; validates hash and queues type 4 request | high
0x1423AA1D0 | Lua_ValidateTutorialName | Looks up tutorial hash in player tutorial table and raises Lua type error if absent | high
0x14238CED0 | Lua_CompleteTutorial | Lua complete_tutorial binding; validates tutorial name and queues type 3 request | high
0x142380C80 | Lua_GetQuestEntity | Lua get_quest_entity binding; hashes argument 1, looks up and validates entity handle, pushes handle or nil | high
0x14239B5C0 | Lua_GetQuestDatabase | Retrieves ECS environment keyed 0xDC831897 from Lua context's world environment registry | high
0x141E96820 | FindQuestEntityByHash | Quest database hash table: +0 control bytes pointer, +8 slot pointer, +0x10 count, +0x18 mask; 12-byte slots contain 32-bit quest hash and 64-bit entity handle | high
0x1421DC6D0 | FindActiveQuestByHash | Looks up hash in database then checks entity handle membership in tree rooted at database +0x30; returns handle or -1 | high
QuestDatabase +0x30/+0x38 | active-lookup entity tree / uint64 node count | Removal 0x1421DDE45 calls 0x1421EE0B0 -> 0x14040F060, which decrements tree +8 count; count equality to player-visible active quests not proven | high for count, med for active count interpretation
0x141E88FA0 | QuestHUD_ReconcileActiveQuests | Scans HUD tables +0x10/+0x70 against active quests; removes from +0x10 when invalid, exempts last type-4 record hash; syncs ECS quest component +0x9C bit 0x80 to +0x10 membership and queues record on 0-to-1 | high
0x141E914C0 | QuestHUD_ReconcileECSCallback | Builds ECS query context and dispatches to QuestHUD_ReconcileActiveQuests | high
0x1400D5330 | QuestHUD_ActiveQuestObjectivesUIPath | Registers hud/quest/active_quests/{}/objectives; other paths expose prompt objective title, element_id, used and is_here | high
0x141E85610 | QuestHUD_CollectObjectiveHandles | Collects 8-byte handles from qualifying type-3 records for a HUD quest | med
0x141E85A70 | sub_141E85A70 | Resolves objective handles to 264-byte journal entry components, sends +0x58 field to UI, and calls objective progress calculator | med
0x141E88460 | QuestHUD_CalculateObjectiveProgress | journal +4 nonzero returns 0; matches 56-byte records by journal +18/+20. Positive record +34 sets target and sums min(1, evaluation) over +20/+28 conditions; otherwise +10/+18 conditions add adjusted targets and min(target,evaluation). Boolean target=1, numeric mode 2 adds 0.1 and mode 4 subtracts 0.1. Returns 0 if no match or boolean encountered and target <=1; otherwise 2 for integral target <=10, else 1 (ordered values). Caller initializes doubles to zero; positive threshold overwrites target | high
0x141E87E60 | QuestHUD_EvaluateObjectiveCondition | Looks up 16-byte condition key via 0x141DA78D0; absent/incompatible returns 0. Type 0 compares value bytes and returns 0/1. For numeric type 1, reads state +18 and +28 as doubles: mode 0 returns baseline-current if current < baseline else baseline+current; modes 2/3 return current+baseline; other modes baseline-current | high
0x141DA78D0 | sub_141DA78D0 | Hash lookup of 16-byte condition key in state +0x18 map; returns value pointer or null | high
0x141E85A70 | objective UI progress use | Initializes current/target to zero, computes current/target or zero, clamps ratio to [0,1] for scaleX; publishes calculator return classification and target separately | high
0x1421E14D0 | sub_1421E14D0 | Iterates 160-byte quest components; flag +0x9C bit 0x20 inserts entity into DB +0x30 tree at 0x1421E16CF, bit 0x40 removes at 0x1421E175B and inserts into other trees; at both call sites RDI=current component, dword [RDI] is quest identifier passed to notification code, likely quest hash | high for mechanics, med for hash identity
0x1421E16CF / 0x1421E175B | quest active-tree add/remove call sites | mid-hook fields: component +0 u32 quest id, +4 u32 state, +0x9C u16 flags; current entity handle = [r15+rsi*8+0x10] | high
0x1421E3540 | sub_1421E3540 | Inserts iterator's 64-bit entity handle into tree if absent; returns insertion success | high
0x1421EE9A0 | sub_1421EE9A0 | Removes matching 64-bit entity handle from tree; returns number erased | high
0x1421DDBE0 | removed entity hash recovery | At 0x1421DDD8D, cleanup has scanned DB hash slots for removed entity; local v61[0..3] holds slot's 32-bit quest hash before removal | high

Files2/022839_loot_crate.luau:147-151 | open_loot_crate | Pops lid, then calls heron.request_reward(self,"chest") after reward_spawn_delay. Completed interactables return before registering opening handlers on stream-in | high
0x142389CD0 | Lua_RequestReward | Validates entity and category; chest queues to RewardRequests and returns zero Lua values. 0x14020F0B0 maps enemy/chest/quest/bounty/challenge/district/encounter to 0..6 | high
0x14219DBC0 | Reward_AppendRequest | Appends 128-byte record: entity +0, category byte +8, extra dword +12, optional data flag +112; Lua chest passes zero/no optional data | high
0x14219DD00 | Reward_AppendQueuedEnemyRequest | Lua enemy path sets RewardQueue +16 flag and appends same record format | high
0x1421A1F60 | Reward_ProcessRequests | Chest reads entity's 56-byte RewardComponent: +8 guaranteedRewardIDs, +24 lootRewardIDs, +40 spawnOffset (names verified at 0x140D06CB0). Passes IDs to resolver at 0x1421A2B6F | high
0x1421A0BA0 | Reward_InitializeDatabase | Builds 7 category records of 104 bytes; guaranteed sets and loot decks keyed inside category. 0x140CF81C0 identifies authored deck fields resonantCycle, drawCount, emptyCards, totalCards | high
0x1421A1325 | inline loot deck creation in Reward_InitializeDatabase | Zeroes next 48-byte deck slot and increments stack length by 0x1421A1372; copies cycle/draw/total/empty counts and clears usage at 0x1421A1379–0x1421A139C. Card loop converts 8-byte authored entries to 12-byte runtime entries, appending at 0x1421A14A9–0x1421A14B8 | high
0x140CF8610 | RewardDatabaseDef layout | 72-byte authored definition: +8 lootDeckStacks, +24 guaranteedRewardSets, +40 rewardCategories, +56 rewardPickupCategories. RewardIndexRef is {rewardID, index} per 0x140CF7390; index selects definition, rewardID keys category map. Runtime category +96 is pickup-list membership, +97 category | high
0x1421A0BA0 | Reward_InitializeDatabase IDA types and locals | RewardInitQuery row selects RewardDatabaseDef; output RewardDatabase has seven RewardCategory records. Key locals: runtimeCategory, loot_ref, stack_def, loot_slot, deck_def, deck_stack, appended_deck_end (one past new deck), card_def, runtime_set, entry_def, temporary_entry. 0x140CF7BD0 identifies guaranteed definition fields; runtime copy adds claimed at +104 | high
0x1421A1379 | RewardDeckDef → RewardLootDeck | Authored 40-byte deck +32 name copied to 48-byte runtime deck +44. RewardCardDef {id, amount} (0x140CF7160) becomes RewardDeckCard {id, copiesDrawn, amount}; same type for inline emptyCard. Reward_DrawLootDeckCards typed with RewardLootDeckStack and RewardDrawResult (u32 ID array) | high
0x1421A0350 | Reward_ResolveRewardIDs | Guaranteed IDs: first unclaimed 112-byte entry in matching set, else final entry; marks +104 and grants via 0x14219F3B0. Loot IDs: matching deck stack passed to 0x14219FF60 | high
0x14219FCD0 | Reward_DrawLootDeckCards | 48-byte decks: +16 empty-card entry, +28 minimum cycle, +32 drawCount, +36 used, +40 total. First cycle-eligible nonexhausted deck, else reset last deck; use initial deck's drawCount. Each draw chooses modulo remaining cards, increments selected entry and deck usage | high
0x14219FF60 | Reward_DistributeLootDeckDraw | Groups repeated IDs, skips empty ID 1582029052 (set at 0x1421A1394), passes quantities to 0x14219EE40 for pickup/direct grant dispatch | high
0x14219E9D0 | Reward_RequestPickupSpawn | Sets pickup transform, attaches grant payload, tracks 12-byte pending record in RewardDatabase +728 | high
0x1421A19E0 | Reward_HandleCollectedPickup | When pickup state signals collection, erases matching pending record if found and calls Reward_ApplyGrant | high
0x14219EB60 | Reward_ApplyGrant | Routes grant payload by type to currency, charm, outfit or core upgrade paths | high

Files2/031669_cine_dq_s3p6_back_to_zero_controller.luau:3-23 | Back to Zero cinematic | play_cine resumes back_to_zero_master_timeline; timeline_start/skipped/end dispatch cine callbacks. Timeline also covers interaction VFX (Files2/022826_vfx_gap_object_interaction_handler.luau:8-21) | high

Files2/022802_cinematic_template.luau:18-31 | cine_active | Template sets global fact on timeline start and clears it on end; gameplay scripts read nl_global_fact("cine_active") | high
Files2/074896_con_broken_broken_conduit_controller.luau:777-780 | nl_timeline_is_playing | Controller polls individual keyhole timelines by entity. Cinematic template instead subscribes to timeline_end on the same entity it passes to nl_timeline_play_cine (Files2/022802_cinematic_template.luau:3-16) | high
Files2/022849_audio_cinematic_system.luau:9-191 | Audio Cinematic Manager | Tracks one registered timeline handle plus registration entity debug name/path; public getter returns active boolean. Debug UI displays name/path; overlay prefers debug_timeline_name. End/reset clears only matching timeline | high

0x141A1BA70 | nl_timeline_play_cine | Reads timeline entity from Lua arg 1, resolves TimelineStateMachine, parses options from arg 2. At 0x141A1BACC changes state 1/3 to playing (2); sets bytes +21 loop=0, +22 skippable, +23 cinematic=1, +26 audio_clock. Unless no_dialogue_reset, calls 0x141B173B0 to append a 120-byte type-5 request. Returns zero Lua values | high
0x141A1BA98 / 0x141A1BACC | play_cine observation sites | At first site RDX=validated handle (loaded at 0x141A1BA90), RSI=L. At second site only state 1/3 transitions arrive; RBX=TimelineStateMachine, RSI=L, qword at original site RSP+0x98=handle. Binding never reads the GlobalID component | high
0x14004B350 | cinematic option table initializer | hide_hud=1, skippable=2, no_dialogue_reset=4, audio_clock=8; binding has no observed test of bit 1 | high
0x141A1F8A0 | Lua_RequireTimelineStateMachine | Returns 28-byte component for entity; missing-component error at 0x141A220B0 names coregame::component::TimelineStateMachine | high
0x141A1B9C0 | nl_timeline_play | Ordinary timeline binding uses same state 1/3 to 2 transition, sets loop from options and clears cinematic byte +23 | high
0x14183D790 | Timeline_RegisterUpdateStateMachine | Registers coregame::timeline::updateStateMachine; callbacks 0x14183A900 and 0x14183B550 dispatch to 0x141831480 | high
0x141831480 | Timeline_UpdateStateMachine | State 2 advances playhead +16 by 30 * elapsed seconds, clamps to end, applies optional audio clock correction; at end, nonlooping timeline returns to state 1 | high
0x14183BEC0 | Timeline_ResolveUpdateGroupColumnOffsets | Looks up GlobalID first and stores its column offset at output +0; Timeline, TimelinePlayhead, TimelineStateMachine, LocalTimeScale follow. Update wrappers pass corresponding column pointers in group +0x20 through +0x40 | high
0x14183154F | playing-row observation | Reached after state==2 check. R14=group, RDI=row, RDX+R11=current 0x1C-byte state machine. GlobalID=qword[ptr[R14+0x20]+8*RDI] when column present; state machine +0x17=cinematic flag. Fires per playing row per update | high
0x14184A430 | TimelineCinematicsControl registration | Registers zero-initialized four-byte coregame::env::TimelineCinematicsControl under ECS environment key 0x24EC7D4B. Callback 0x14184AA20 passes it as first argument to applyEvent | high
0x14184A8F0 | four-byte arena initialization helper | Registration passes arena in RCX and address of zero dword in RDX at call 0x14184A467. Helper initializes object via mov [rax],ecx at 0x14184A9E6; on return at 0x14184A46C RAX is the new TimelineCinematicsControl pointer | high
0x14184A760 | timeline_cinematics_control::applyEvent | At 0x14184A8D8 writes byte +0 of TimelineCinematicsControl to whether the 40-byte record list at TimelineActions +816/+824 is nonempty. This tests cinematic control activity; coverage of all play_cine timelines not established | high
0x14184A787–0x14184A822 | applyEvent trace inputs | R8=TimelineActions at entry. Record pointer +0x330, u32 count +0x338; other u32 count +0x268 suppresses options loop if nonzero. Record stride 0x28, event options object=*(*(record+0x10)+0x10). These are native pointers, not timeline entity handles | high
0x1406BA3B0 / 0x14184A760 | cinematic control flags | Serialization names event bytes +96/+97/+98 m_hideHUD/m_disablePlayerControls/m_resetDialogue. applyEvent clears runtime +1/+2 together at 0x14184A781 and sets +2 at 0x14184A813 for an applicable event with m_disablePlayerControls | high
0x1428B3DE0 | animation_player_control::update_mode_states | Passes (entity TimelineAnimationControl byte +0 != 0 OR TimelineCinematicsControl byte +2 != 0) to LogicData mode setter 0x1422960C0 with mask 0x2000000000. Getter 0x142295BB0 tests mode record byte at 40*log2(mask)+28 for bit 2; for this mode, LogicData+0x5E4 & 2. Not established as an all-inputs-disabled predicate | high
0x14184AA20 | applyEvent runtime pointer | Wrapper loads argument table from [r8+0x58], then RCX from table[0] before tail jump. At 0x14184A760 entry RCX is control pointer; at 0x14184A8D8 R14 is same pointer, R15B new flag. Generic world environment lookup (0x14239B5C0): keys pointer at world+0x585B0, u32 count +0x585B8, values pointer +0x585C0; find matching u32 key and read corresponding pointer | high
0x145C20FE0 / 0x145C20FE8 | g_MainEcsWorldWrapper / g_TimelineEcsWorldWrapper | Module RVAs 0x5C20FE0 / 0x5C20FE8. GameServer initialization labels worlds "main world" / "timeline world" and publishes their wrappers at 0x141AC54AB / 0x141AC54B2. Read world pointer from wrapper+8; 0x1418633A0 follows main wrapper to world and looks up an environment. Both globals cleared at 0x1403D7C26 / 0x1403D7C2D | high
0x14210B040 | save::update_auto_save_blocked_reasons::system | Third argument is TimelineCinematicsControl. At 0x14210B237 tests its first byte, setting or clearing bit 0x08 in AutoSaveState byte +41 accordingly | high

0x1404684B0 | Lua_CheckLiveEntityHandle | Reads tagged Lua entity value; low 32 bits index a world slot, high 32 must match that slot’s validity value; outputs full 64-bit handle. Used by play_cine and nl_debug_name | high
0x141A19A30 | nl_debug_name | Returns entity’s full debug path for true second arg, shortened name by default; falls back to "<unknown>" when absent | high
0x141A0A270 | Lua_LookupEntityDebugNameView | Looks up ECS component key 197789533 on entity index; copies optional 16-byte pointer/length view, used by nl_debug_name | high

0x142C4E410 | Lua tagged value read | Positive arg slots are 24 bytes, base at L+0x10, top at L+8. For entity arg 1, base < top, u32[base+0x10]==2 and u32[base+8]==1; payload is qword[base] | high
0x141A09DF0 | Lua context fallback | If context at L+0x78 is null, gets main state from ptr[ptr[L+0x18]+0xAF8], uses main state's +0x78 context and caches it on L | high
0x141A0A270 | debug-name lookup layout | world=*context; location table at world+0x58530 indexed by handle low32; loc low16=group, high32=row. With S=world+8, descriptor D=S+32*(group+0xC22), find key 0x0BCA075D among u32s at ptr[D+8], count at D+0x1C. offsets=ptr[S+32*group+0x18450]; name view at ptr[S+8*group+0x48]+offsets[keyIndex]+16*row | high

0x141A19BF0 | nl_debug_resource_name | Requires tag-3 resource, not the tag-1 entity from nl_timeline_play_cine. Audio overlay label instead comes from Lua registration record debug_timeline_name or short debug name of record.entity | high

0x140467400 | ECS_FindGlobalIDBySlot | world W; location = qword at ptr[W+0x58530]+8*slot; group g=low16 (0xFFFF aborts), row=high32. D=W+0x20*(g+0xC22); find key 0x58372DC9 among u32s at ptr[D+0x10], u32 count D+0x24. Absent returns null. At 0x14046746D–0x14046747D ID address = ptr[W+0x50+8*g] + u32[ptr[W+0x18458+0x20*g]+4*keyIndex] + 8*row | high
0x1404684F3–0x14046851A | live timeline entity handle checks | After rejecting zero handle, requires low32 slot < qword[world+0x58510], u32[ptr[world+0x584E8]+8*slot] == high32 generation, slot != 0xFFFFFFFF | high
0x1404687E0 | GlobalID copy via Lua world context | Fetches context from L+0x78 or fallback, passes address of local world pointer to 0x140467400 and unconditionally copies qword through returned pointer | high

0x142D9A46D | Steam SDK initialization | Passes version-list start 0x144D86930 to SteamInternal_SteamAPI_Init. Matchmaking and networking versions are interior strings. All eight direct SteamInternal_FindOrCreateUserInterface callers request Friends, User, Utils, RemoteStorage, Screenshots, HTTP, Apps or UserStats | high
0x143152380–0x143152440 | Winsock datagram wrappers | sendto/recvfrom are present; eight next-level wrappers at 0x1431B17A0–0x1431B1A60 have no direct code callers in IDA. No player or gameplay traffic identified | high for xrefs
0x144CC02F0 / 0x144DEDBA8 | misleading multiplayer search hits | SessionStart belongs to heron::analytics; "NRD:Debug Splitscreen Ratio" is alongside denoiser debug settings | high
0x1419F93F0 | native Lua module registration | imgui (0x1419FEAB0) and implot (0x1419FEA90) each push one fresh empty Lua table via 0x142C4F290(L,0,0) and return it without registering functions | high
0x1419B4C44 | luaFixedUpdate pre-context-clear site | RCX is main VM for this world; 0x1419B4BE6 previously installs the synced world. Filter context world against main-world wrapper+8. Entity environment map at context+0x18 confirmed by 0x1419AD650; control bytes/slots/count/mask at map+0/+8/+16/+24. Slots {u64 entity, int registryRef}, stride 12. 0x141A0A4B0 distinguishes not-yet-initialized script state <3 | high
0x14322BA00 | game require | Module cache is registry[-10000 pseudo-index, field "_MODULES"]; cached result returned directly. 0x142C4EAD0 pushes named C closures, 0x142C4F030 raw-gets string field, 0x142C4F6E0 sets field, 0x142C4F1D0 raw-gets integer key, 0x142C4FC90 protected call. Type 4 vector has four floats (0x142C4E880), type 6 table, 7 function | high
Files2/*.luau | ImGui inventory | 806 scripts, 52 import imgui; 51 contain one begin_window each, and 022833_door_generic draws text without a window. 130 editable-widget call sites: 72 checkboxes, 38 sliders, 8 combos, 10 numeric inputs, 2 text inputs. Six distinct literal nl_debug_tweakable names in the importing scripts. Files/ contributes no additional window definitions | high for static counts
0x141A1A140 / 0x141A1A150 | nl_debug_tweakable / nl_debug_tweakable_reset | Registered in coregame at 0x141A1C0C0; both immediately return zero Lua values | high
0x143171020 | native tweakable registry | Appends object to array at 0x145F51BA0 when count at 0x145F59BA8 < 4096. 0x143170F20 initializes type/index but does not store supplied name | high
0x1403AC6A0 | ExposureHistogram:Draw Histogram initializer | Registers boolean at object 0x145ED8060, defaults off; native histogram renderer 0x14313E110 tests value at 0x145ED8078 and references AutoExposureHistogram.rfx. Same setting requested via stubbed Lua binding in Files2/001470_nl_exposure_tools.luau:51 | high

0x140D3C720 | authored journal entry fields | Serializes name, activationFact, completionFact, completeQuest (defaults false), isHidden, hideProgressUI, notes, titleLocID and rewards | high
0x1421E0840 | Quest_UpdateJournalEntryNodes | In 264-byte JournalEntry, +0 word flags, +8 activation fact key, +0x18 completion fact key, +0x28 parent entity. True boolean activation fact requests 0x20 if not active. True boolean completion fact requests 0x40 at 0x1421E0AAC only when active (0x04) or pending activation (0x20); skips entries with 0x08/0x10 set | high
0x1421E0BE0 | Quest_ApplyPendingJournalActions | Commits 0x20 to 0x04 at 0x1421E0D54, then 0x40 to 0x08 at 0x1421E0F20, preserving active bit. Both can occur in same pass. Updates +0x40 timestamp and queues entity event; completion branch also requests reward if parent resolves | high
0x1423813C0 | Lua_JournalEntryState | heron.journal_entry_state(questName, entryName): traverses parent entries by +0x50 name hash. Parent state can short-circuit to inactive. JournalEntry_IsCompleted (0x1421DC620): flags & 0x0C == 0x0C. JournalEntry_IsActive (0x1421DC5F0): 0x04 set and 0x08 clear | high
0x1421E12A0 | Quest_UpdateFromJournalEntries | Tests entry byte +2 and committed bits 0x04 and 0x08, sets parent Quest +0x9C bit 0x40 at 0x1421E13D3. A single terminal entry suffices; consistent with authored completeQuest flag | high for behavior
0x141D97A50 / 0x141D98690 / 0x141D98800 | WorldState_TestCondition / WorldState_EvaluateNode / WorldState_ApplyCompletedNodes | Boolean equality or numeric comparison for keyed facts. World-state node combines nonempty all-of group and threshold group per requireBothConditions; already-true node fact also qualifies. Apply writes true to matching boolean fact at 0x141D989A2 and marks node processed | high
Files2/031664_dq_s1p1_wake_up_controller.luau:85-98 | Wake Up gameplay fact producers | Encounter-ended callbacks set separate soldier/artillery facts on success; entering office trigger sets wf_visited_directors_office. Specific journal entry consuming each fact not established | high for producers

## LiveSplit signatures: original and 1.4.2

Each signature matched exactly once in each IDB. Addresses below are module RVAs; use `SigScanTarget(0, pattern)` for all rows. Hook signatures start at the displaced instruction.

| Site | Original RVA | 1.4.2 RVA | Signature |
| --- | --- | --- | --- |
| `questAdd` | `0x21E16C8` | `0x221BE18` | `48 8D 55 ?? C5 F8 77 E8 ?? ?? ?? ?? 41 B8 79 BD D4 D0 49 8B 54 F7 10` |
| `questRemoved` | `0x21E1754` | `0x221BEA4` | `48 8D 55 ?? C5 F8 77 E8 ?? ?? ?? ?? 48 8B 4D ?? 48 83 C1 40 4C 8D 44 24 ?? 48 8D 55 ?? E8 ?? ?? ?? ??` |
| `cutsceneSite` | `0x184A7F8` | `0x186F008` | `C5 FB 11 44 24 ?? 48 8B 48 10 44 38 69 60 74 ?? 41 C6 46 01 01 44 38 69 61` |
| `timelineSite` | `0x1A1BA98` | `0x1A423A8` | `41 B8 01 00 00 00 48 8B CE E8 ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? BA 02 00 00 00 48 8B CE 48 8B D8 E8 ?? ?? ?? ?? 8B 13` |
| `Quest_UpdatePendingActiveTransitions` | `0x21E14D0` | `0x221BC20` | `4C 89 4C 24 ?? 4C 89 44 24 ?? 48 89 54 24 ?? 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 ?? 48 81 EC 28 01 00 00` |
| `Quest_InsertEntityIntoTree` | `0x21E3540` | `0x221DC90` | `48 89 5C 24 ?? 48 89 74 24 ?? 48 89 7C 24 ?? 4C 89 74 24 ?? 41 57 48 83 EC 50 49 8B D8 48 8B F2` |
| `Quest_EraseEntityFromTree` | `0x21EE9A0` | `0x22290F0` | `48 89 5C 24 ?? 48 89 74 24 ?? 57 48 83 EC 20 48 8B 39 48 8B DA 48 8B F1 4C 8B DF` |
| `TimelineCinematicsControl_ApplyEvent` | `0x184A760` | `0x186EF70` | `4C 8B DC 55 56 57 41 54 41 56 41 57 48 81 EC 88 00 00 00 0F B6 69 03 4C 8B F1` |
| `nl_timeline_play_cine` | `0x1A1BA70` | `0x1A42380` | `40 53 56 48 83 EC 78 48 8B F1 48 8B D1 48 8D 8C 24 98 00 00 00 41 B8 01 00 00 00 E8 ?? ?? ?? ?? 48 8B 94 24 98 00 00 00 41 B8 01 00 00 00` |

1.4.2 patch sites retain the ASL's instruction boundaries and registers:

- `questAdd` / `questRemoved`: 12 bytes (`lea rdx,[rbp+disp8]; vzeroupper; call rel32`); call displacement at `+8`, current Quest component in `RDI`. `questRemoved` erases the active-tree entry.
- `cutsceneSite`: 14 bytes (`vmovsd; mov rcx,[rax+0x10]; cmp [rcx+0x60],r13b`), followed by `je`. `R14` is `TimelineCinematicsControl*`. ASL's watcher reads `R14+1` (hide HUD); `R14+0` is the record-list activity flag.
- `timelineSite`: 14 bytes (`mov r8d,1; mov rcx,rsi; call rel32`); call displacement at `+10`. `RSI` is `lua_State*`; `RDX` is the full validated entity handle and `EDX` is its low 32-bit slot.

0x1404838E0 | ECS_FindGlobalIDBySlot (1.4.2) | Original `0x140467400`; all ASL lookup offsets and widths match. Read `u64 location = ptr[world+0x58530][slot]`; low 16 bits group (`0xFFFF` invalid), high 32 bits row. Descriptor = `world + 0x20*(group+0xC22)`; search `u32` keys at pointer `+0x10`, count `u32 +0x24` for `0x58372DC9`. Read `u32 columnOffset` from `ptr[world+0x18458+0x20*group][keyIndex]`; read `u64 GlobalID` at `ptr[world+0x50+8*group]+columnOffset+8*row` | high
0x140484CC0 | Lua_CopyEntityGlobalID (1.4.2) | Reads context at `L+0x78`, falls back through `0x141A30700` to main Lua state `ptr[ptr[L+0x18]+0xAF8]`, caches that state's `+0x78` on `L`, dereferences context to world, calls `ECS_FindGlobalIDBySlot`, copies qword | high
0x140484990 | Lua_CheckLiveEntityHandle (1.4.2) | Called immediately before timeline hook; verifies slot `< u64[world+0x58510]`, slot `!= 0xFFFFFFFF`, and high 32 bits match `u32[ptr[world+0x584E8]+8*slot]`. ASL captures only the slot and reads later, so recycled slots and stale Lua/world pointers remain possible | high

## Current ControlRESONANT.asl signature audit

Module RVAs below are for the exact patterns in `C:\Projects\ResonantAsl\ControlRESONANT.asl`, all with scan offset 0. Each listed match is unique in its IDB (high confidence).

| Site | Original RVA | 1.4.2 RVA | 1.5.0 RVA |
| --- | --- | --- | --- |
| `questAdd` | `0x21E16C8` | `0x221BE18` | `0x2295DB5` |
| `questRemoved` (anchor) | `0x21E1764` | `0x221BEB4` | `0x2295E60` |
| `posHook` | `0x1F29682` | `0x1F53F02` | `0x1FC2752` |
| `cutsceneSite` | `0x184A7F8` | `0x186F008` | `0x18C5FB8` |
| `timelineSite` | `0x1A1BA70` | `0x1A42380` | `0x1A9D610` |
| `findGlobalID` | `0x467400` | `0x4838E0` | `0x4A8350` |

- `questAdd` in all three builds and `questRemoved` in original/1.4.2: 12-byte sequence, `RDI` holds current Quest; cave replaces `RDX` only until replayed `lea`, calls the original target using the signed displacement at `+8`, and resumes at `+12`.
- `0x142295E4C` (1.5.0) | quest active-tree removal hook site | Quest stays in `RDI`; action is gated by flags at Quest `+0xA4` bit `0x40`. Bytes `48 8D 54 24 50 C5 F8 77 E8 37 D4 00 00` encode a five-byte `lea rdx,[rsp+0x50]`, `vzeroupper`, then call `0x1422A3290`. Both quest hooks scan forward for `C5 F8 77 E8` to locate the call; here that yields 13 displaced bytes, eight replay bytes before the call, signed displacement at `+9`, and resume at `0x142295E59` | high
- `0x1421E1764` / `0x14221BEB4` / `0x142295E60` | shared questRemoved anchor (original / 1.4.2 / 1.5.0) | `48 83 C1 40 4C 8D 44 24 30 48 8D 55 ?? E8 ?? ?? ?? ??` matches exactly once per IDB, starting at `add rcx,0x40` after active-tree erase. ASL scans the preceding 20 bytes for `C5 F8 77 E8`, then locates `lea rdx` within the five bytes before that marker. Resolved patch sites are `0x1421E1754` / `0x14221BEA4` / `0x142295E4C` | high
- `posHook` in all three builds: 18-byte sequence; captured base `RCX+RAX` is the base of the displaced `[rcx+rax+0x10]` read. Both `je` paths are preserved, and the cave replays the original `mov eax,[rdx+disp8]` (`0x58` original, `0x50` in 1.4.2/1.5.0).
- `cutsceneSite` in all three builds: same 14 displaced bytes. Cave saves `R14` on the path that sets hide-HUD at `[r14+1]`, leaves comparison flags intact, and resumes at the original `je`.
- Current `timelineSite` is the function entry, 0x28 bytes before the earlier mid-function signature; the first 32 bytes end on the entity-validation call boundary in all three builds. Only the two timeline-related signatures were audited here.

## Menu/loading state

`0F 8F ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 45 ?? 48 8D 55 ?? 48 8D 8F A8 00 00 00 E8 ?? ?? ?? ?? 90` matches once per IDB in game-flow initialization. Scan offset `+9` selects the signed RIP-relative LEA displacement; add four bytes and the displacement to resolve the `ptrToMenuState` slot. Read the dword at `*slot + 0x40` (not `+0x30` from the pointer target). IDB pointer defaults land on all three former hardcoded state addresses (high confidence, static).

| Build | Signature RVA | Pointer slot RVA | State RVA in inline storage |
| --- | --- | --- | --- |
| Original | `0x1B4AFD4` | `0x5A18BE0` | `0x5A18C30` |
| 1.4.2 | `0x1B71BF4` | `0x5A0CC40` | `0x5A0CC90` |
| 1.5.0 | `0x1BCF864` | `0x5CB4C90` | `0x5CB4CE0` |

`0x141B4BD00` (original) registers the pointer slot as the game-flow `TransitionRequest` environment entry. `0x141B4C8D0` destroys its 72-byte elements and resets the storage pointer to inline storage at `slot + 0x10`, so the ASL follows the slot on each update.

## Startup arguments

0x1403DB0A0 (original) / 0x1403F7390 (1.4.2) | WinMain_0 | If the process argument tail is empty, choose the first existing CommandLine.txt: EXE directory, `%LOCALAPPDATA%\Remedy\heron\live` (original) or `release` (1.4.2), `%LOCALAPPDATA%\Remedy\heron`, `%LOCALAPPDATA%\Remedy_Development`. Read at most 1023 bytes; CR/LF becomes NUL, so only the first line enters the normal argument parser. Renamed locals commandLineFileBytes and commandLineFileReadLength in both IDBs | high
0x14315D630 / 0x1431AC840 (1.4.2) | CmdLine_GetProcessArguments | Copies GetCommandLineA tail after skipping the executable token | high
0x1432ED370 / 0x14333C920 (1.4.2) | GetExecutableDirectory | Cached EXE directory from GetModuleFileNameW | high
0x1432C6AC0 / 0x143316050 (1.4.2: CmdLine_ParseArguments) | Startup argument parser | Space-separated switches accept `-` or `/`. In 1.4.2 values use `=` or `:`, with double quotes for embedded spaces; unknown names do not invoke a switch handler | high
0x14005B650 / 0x14005BA80 (1.4.2) | disablebackgroundgamepad initializer | Enabled registration in both builds; parsed bool is consumed by gamepad update at 0x141AC5C64 / 0x141AEC834 | high
0x143313760 (1.4.2) | Parameter registration gate | Only registers if the availability callback returns true. In 1.4.2 `window`, `w`, `h`, `res`, `enablewindowresizing`, `nosound`, `novsync`, and `skipsplashscreen` all have false callbacks. `help` and `paramsfile` are also unregistered in both checked builds (original 0x1403AEF60 / 0x1403AF120; 1.4.2 0x1403CB250 / 0x1403CB410) | high
0x14029C270 (1.4.2) | CmdLine_InitEnableAnalytics | `enableAnalytics` registers; analytics code ORs parsed bool at 0x145CFB289 with its separate enable setting (e.g. 0x142909C13) | high
0x14005DCC0 (1.4.2) | CmdLine_InitStartupPassword | `startuppassword` registers; 0x141AEC3E0 reads the parsed string only when a startup password is configured, then validates it normally. Original initializer at 0x14005D890 also registers | high

## Hook: trigger visibility, gravity and fullbright

Addresses below are Original / 1.4.2 / 1.5.0.

0x141A1F6C0 / 0x141A45FD0 / 0x141AA1260 | Lua_RequireHideReason | coregame::component::HideReason, key 0xED87AC3B, 4 bytes per entity. Original Lua_InitHideReasonNames 0x14004B600 registers script=2, any=-1 | high
0x141A0CEA0 / 0x141A337B0 / 0x141A8EA40 | Lua_HideEntity | nl_hide ORs 2; Lua_ShowEntity (0x141A0CCA0 / 0x141A335B0 / 0x141A8E840) clears only 2. Lua_IsEntityHidden (0x141A0D0A0 / 0x141A339B0 / 0x141A8EC40) tests mask & reasons | high
0x1424B5960 / 0x1424F7510 / 0x142592D50 | Gravity_UpdateAnomalyEvents | PlayerAnomalyData 0x4BFF44F4, stride 80, +0 active entity (UINT64_MAX for none). Compares against volume for gravity_anomaly_enter / exit | high
Files2/022887_gravity_anomaly_footstep_system.luau:13-18,90-95 | nl_world_axis_y(nl_player()) | Gravity footsteps compare the live player up axis to world +Y. The indicator checks the same axis on the volume (022819_gravity_anomaly_indicator_data_sdf.luau:25-26) | high
0x142382A60 / 0x1423C3370 / 0x14245D080 | Heron_ForceImmediatePlayerGravityAnomaly | Heron_RequestPlayerGravityAnomaly (0x1423A6540 / 0x1423E7030 / 0x142481C50) checks position against AnomalyData 0x920EBB97 stride 48. Immediate(true) uses flags 0x0E and explicit zero duration | high
0x1424A86A0 / 0x1424EA0F0 / 0x1425855B0 | Gravity_QueuePlayerAnomaly | PlayerAnomalyRequest 0x441BA2F5 stride 36, +8 pending, +9 flags, +12 entity, +20/+28 optional arguments. Original Gravity_UpdateActivePlayerAnomaly 0x1424AE0C0 clears active for UINT64_MAX, else matches requested handle, consumes pending | high
0x1402E4D70 / 0x140300ED0 / 0x140324C20 | Renderer_InitMaterialDebugMode | MaterialID:Debug Mode, g_materialDebugMode 0x145E77C58 / 0x145E744B8 / 0x14612BAE8. Index 16 = diffuse color in all three lists; 0 = off | high
0x143048600 / 0x143095D60 / 0x143148590 | Renderer_UsesMaterialDebugView | Loads mode via RIP-relative mov eax. Renderer_DrawMaterialDebugView (0x143048680 / 0x143095DE0 / 0x143148610) invokes materialid.rfx debugmaterial; shader switches on g_uMaterialDebugMode | high
0x142F1B6C0 / 0x142F68AE0 / 0x14301B8E0 | Renderer_BindLightBuffers | composeOpaque loads diffuse/specular by pixel; default textures from Renderer_CreateDefaultTextures (0x142F19380 / 0x142F667A0 / 0x143019580) are only 1x1 | high

# Open questions

- Check gravity restoration after streaming and the material view under HDR/RT in gameplay. HideReason bits beyond script are unnamed by the Lua mask table.

- Determine which producers populate updated-untracked QuestHUD +160 and the notification type meanings.
- Distinguish quest entity creation/deletion from HUD tracking requests and identify exact pending quest action semantics.
- Find UI rendering fields and names for the 184-byte quest HUD entries.
- Determine whether quest database hash table includes inactive or completed quests.
- Trace registration context's QuestHUD registry transfer to runtime world and stable root; registration-time a1+0xF8/+0x100/+0x108 lookup is verified, runtime equivalence unproven.
- Identify meaning of quest component byte +0x95, flag +0x9C bit 0x80, type-4 exception and queued event 0xCC26279C in QuestHUD_ReconcileActiveQuests.
- Match named gameplay facts to individual authored journal entries and trace exact trigger/semantics of Quest Updated notification.
- Confirm quest component +0 dword equals DB quest-name hash; current evidence is its use as notification identifier on add/completion transitions.
- Identify objective progress display classification names and numeric condition mode semantics; mode 0 formula is unusual but confirmed in disassembly.
- Trace packfile descriptor serialization, blob filenames, lookup, compression and asset reads; no complete format established.
- Connect IO provider dispatch 0x14324F0E0/0x14324FD30 to exact packfile blob read; identify first byte of LuaScriptResource data and loose-versus-pack precedence.
- Identify a specific crate entity's authored reward IDs and actual deck composition; the Lua caller only supplies the chest category. Save field names indicate deck and uncollected-reward state; exact save/reload behavior not traced.

# Skipped

- CRT, STL and allocator helpers | library.
- 0x142C2E010 | Lua-family VM interpreter, likely static library | library; signatures not checked.
