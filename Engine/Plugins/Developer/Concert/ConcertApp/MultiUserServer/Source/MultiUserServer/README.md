---
name: MultiUserServer
purpose: 'Slate UI plugin module loaded exclusively by the `UnrealMultiUserSlateServer` program to visualize live sessions, clients, package transmission, and logs on a running Concert server.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`; module only loads inside the `UnrealMultiUserSlateServer` program'
---

## Purpose

The plugin's `SupportedPrograms` list contains only `UnrealMultiUserSlateServer`; the sibling headless `UnrealMultiUserServer` program does not load this module. This is the "server has a window" build, not the console-only server.

## Usage Notes

- The host program compiles with `bCompileAgainstEngine = false`; there is no `UWorld` and no editor. Everything here must work against `Core` / `CoreUObject` / `Slate` alone.
- Entry point on the program side is `IMultiUserServerModule::InitSlateForServer()`, invoked before the server loop. Adding new startup work should hook this call rather than the module `StartupModule` (which runs too early — before Slate is initialized in the program).
- `ConcertSyncServer` is `DynamicallyLoadedModuleNames` in this module's `.Build.cs`: it is loaded on demand by the running program, not linked into it. Do not add a hard link.
- The console command executor and log viewer expect the `OutputLog` module. Removing `OutputLog` or `WorkspaceMenuStructure` from the dep list breaks the log tab silently.

## Dependencies

- Private only, no public API. Depends on `Concert`, `ConcertServer`, `ConcertSharedSlate`, `ConcertSyncCore`, `ConcertTransport`, plus program-shell modules (`ApplicationCore`, `StandaloneRenderer`, `Slate`/`SlateCore`, `ToolMenus`, `OutputLog`).
- Must not depend on `Engine`, `UnrealEd`, or any editor plugin. Any such dependency breaks the standalone-program link.

## Adding new code

- New session-visualization tab? `Private/Widgets/SessionTabs/` (matching the existing archived/live split).
- New client-monitor widget (transfer graph, logging, package transmission)? `Private/Widgets/Clients/`.
- Server-side behavior (sessions, activity persistence, admission)? Wrong module — put it in `ConcertSyncServer` or `ConcertServer`. This module is UI-only.

## Deviations

- Ships as a plugin module rather than as part of the standalone program's own source tree, even though it only ever loads inside that one program. Reason: keeping the UI in a plugin lets non-UI server variants (`UnrealMultiUserServer`) link against the same Concert servers without dragging Slate into a headless build.

## See also

- `Engine/Source/Programs/UnrealMultiUserSlateServer/` — the hosting program's `.Target.cs` / launch module.
- `Engine/Source/Programs/UnrealMultiUserServer/` — the sibling headless server that intentionally does *not* load this plugin.
- `../../../ConcertSync/ConcertSyncServer/README.md` — the sync server that this UI observes.
