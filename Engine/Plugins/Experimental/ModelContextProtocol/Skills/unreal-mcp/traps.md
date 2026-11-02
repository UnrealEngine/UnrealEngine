# Traps

1. **Modal dialogs.** While a modal dialog is open the server answers `ping` and `initialize` but refuses tool calls with
   `modalDialogOpen`. Run agent editors with `-unattended` so dialogs answer themselves.
2. **Slow tasks.** During a slow task (a long load or save) tool calls are refused with `slowTaskInProgress`; retry after it.
3. **Background and minimized editors.** Viewport captures go stale when the editor is not in front
   (`bThrottleCPUWhenNotForeground`); agent editors should run with `-RenderOffscreen`.
4. **PIE.** Asset and actor tools target the editor world unless the tool takes a world argument; capture the game
   viewport with the scene capture toolset, not the editor viewport.
5. **Git Bash rewrites `/Game/...`** arguments into `C:/Program Files/Git/...`. Pass JSON from a file or stdin, use
   PowerShell, or set `MSYS_NO_PATHCONV=1`.
6. **Tool names changed from 5.8.** 5.8's Python core toolsets (`editor_toolset.toolsets.*`) became C++ `EditorToolset.*`
   toolsets; LogsToolset moved to ConsoleToolset. Re-discover with `describe_toolsets` instead of hard-coding names.
7. **Settings moved modules.** `[/Script/ModelContextProtocolEngine.ModelContextProtocolSettings]` is remapped to
   `[/Script/ModelContextProtocol.ModelContextProtocolSettings]` by `Engine/Config/ConfigRedirects.ini`.
8. **Python stdout** is lost when a script raises; print progress early and return a result value instead.
