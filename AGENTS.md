If reverse engineering use AGENTS_RE.md if writing code use this md file.

Before working on Control multiplayer, read `RE/MULTIPLAYER-NOTES.md` and record new multiplayer findings there.
Assume the host and guest use the same LAN plugin build. Compatibility with older LAN builds is not required.
Always build `ControlMultiplayer.dll` directly into the game's plugins folder (`D:\games\Control\plugins`). Use the project's default `OutDir`; do not stage the DLL in a separate output folder.
Launch automated Control playtests on a private desktop with `python Multiplayer/tests/window_input.py <test-script> [args ...]`. Send input only to the selected game window without changing focus.

Tell me about unanswered questions as they arise. If you haven't verified whether the engine already provides a feature, say so before implementing a replacement.

Write minimal, C-like C++ that a C programmer could read. Don't add complexity the code doesn't need.

- No exceptions, no RTTI, no C++ modules.
- No iostream/stringstream. Use UE_LOG or FString::Printf.
- Avoid STL types that allocate memory. Use the UE equivalents.
- When a C header is needed, use <stdio.h>/<math.h>, not <cstdio>/<cmath>.
- Use templates and metaprogramming only where they clearly reduce complexity.
- Don't adopt newly introduced C++ standard features unless the project already uses them.
- ALWAYS keep line endings consistent with the file as it originally was.  This project typically uses standard Windows CRLF line endings.
- Do not add a new line to a file where there wasn't one already.
- Unless told otherwise, treat the project as read-only.  Only review and analyze code and propose changes before making them.
- When making changes, keep them as minimal and simple as possible.
- Once drafting an implementation, try to optimize and simplify it.  Reduce linecount or edits to the original source when possible.
- Verify that a reference could be None before writing a check for it.  E.g. don't check if Pawn.PC != None if there's no codepath or real-world test case where that could be possible.
