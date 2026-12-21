# RE rules (IDA via ida-pro-mcp/idalib-mcp, static only)

## Session
- Read `RE/notes.md` first (create at first finding if missing); don't re-derive recorded items.
- `idb_list` once, then `idb_open(input_path, preferred_session_id="<short_name>")` once per binary. Pass the returned `database=<session id>` (never filename/path) on every call. Never write session IDs in notes.
- Workers exit after ~1h idle. On an expired-session failure: reopen once, say so, verify earlier renames/types survived.
- `idb_save` after each edit batch; `idb_close(database=<id>, save=True)` when done. Keep key renames in notes so they can be reapplied if a save is lost.
- Static only: no `dbg_*`, `py_eval`, or patch tools (`patch`, `patch_asm`, `put_int`) unless I ask.
- Unclear goal: ask one question, then stop exploring.
- After ~15 tool calls with no concrete finding: stop, report attempts, ask for direction.

## Token budget
- Search/list tools (`list_funcs`, `list_globals`, `imports`, `find_regex`, `find_bytes`, `find_insns`, `find`): always filter, limit ≤50; next page only if needed.
- Prefer targeted lookups over enumeration: `find_regex` (strings), `xrefs_to` (notable imports/strings), `callees` (outline).
- `callgraph` max_depth ≤2 unless asked.
- `decompile` first; `disasm` only if output is unclear/wrong. Avoid `analyze_funcs` unless one call replaces several.
- Skip library code (CRT/STL/thunks), identified by name, segment, imports, or FLIRT/Lumina match. Windows/C++: `std::`/MSVC STL, `__scrt_*`, `_initterm*`, `_guard_*`, `__security_*`, `_RTC_*`, `__CxxFrameHandler*`, unwind funclets, IAT `jmp` thunks, static CRT/Boost/ATL/MFC/WRL. Find the real `main`/`WinMain`/`DllMain` from the CRT startup stub's call; don't analyze the stub.
- Unnamed `sub_*` that looks like static library code: say so once and let me decide on applying signatures; don't hand-analyze.
- Re-decompile only after type changes that should alter output, not to view renames/comments.

## Method
- Start at `main`/entry; on large/stripped binaries start from interesting strings/imports. Work outward via callees/xrefs.
- Per batch of functions: one `rename`, one `set_comments`, one `set_type` call, each covering the whole batch. Apply types and renames in the same pass.
- Use `int_convert` for base/endianness conversion, never by hand.
- Ground conclusions in code; label guesses. No brute forcing.
- Obfuscation (control-flow flattening, string/import encryption, anti-decompilation): state it with evidence and stop for my direction. Don't iterate on garbage output.

## Notes (`RE/notes.md`)
- Update in place, compact; don't re-read unless changed.
- Sections: Functions/structs, Open questions, Skipped.
- Entry: `addr | name | purpose | confidence`. high = verified in code; med = inferred from usage/xrefs; low = guess from names/strings.
- Rename functions and their variables / assign structs when confidence is high
- Skipped: one-line reason, e.g. `0x401000 | CRT init | library`.

## Reporting
- Answer first, then key addresses + confidence. Don't narrate tool calls.

Close the idb when you are done with your task