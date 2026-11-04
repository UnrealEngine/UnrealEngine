# Migrating MCP clients, scripts and skills from UE 5.8 to UE 5.9

UE 5.9 carries the Unreal MCP stack of `//UE6/Main@59938331` (ToolsetRegistry, ModelContextProtocol, Toolsets). This page
lists what changed for anything written against 5.8's MCP. It is 5.9-only (not in UE6).

## Settings

| 5.8 | 5.9 | Note |
|---|---|---|
| `[/Script/ModelContextProtocolEngine.ModelContextProtocolSettings]` | `[/Script/ModelContextProtocol.ModelContextProtocolSettings]` | remapped automatically by `Engine/Config/ConfigRedirects.ini`; saved per-user values keep working |
| auto-start off unless enabled | `bAutoStartServer=True` for editors (`BaseEditorPerProjectUserSettings.ini`) | games and commandlets still never auto-start; pass `-ModelContextProtocolPort=<port>` to each agent editor |
| `[/Script/ToolsetRegistry.ToolsetRegistrySettings]` in `EditorPerProjectUserSettings` | the same section in `Game` config (checked in, read by cooked games) | the editor warns once when the old file still has values |
| - | `-ModelContextProtocolPort=auto`, `-ModelContextProtocolToken=off|auto|required`, `-ModelContextProtocolReadOnly` | 5.9 additions (instance records, bearer token, read-only) |
| no token | `TokenMode=auto` (default): no token on a loopback-only server; the token is required beyond loopback or with `AdditionalAllowedOrigins` | any local process, and any browser page served from localhost, can call the tools; set `[ModelContextProtocol.UE59] TokenMode=required` in Engine ini (or `-ModelContextProtocolToken=required`) to require the token everywhere |

## Protocol

- Protocol versions 2024-11-05 to 2026-07-28 (5.8: up to 2025-11-25). `MaximumProtocolVersion` caps the newest.
- Default is tool search: `tools/list` returns `list_toolsets`, `describe_toolsets`, `describe_tools`, `call_tool` and
  5.9's job tools (`start_job`, `get_job`, `wait_job`, `cancel_job`, `list_jobs`). Toolset tools are called through
  `call_tool` (`toolset_name`, `tool_name`, `arguments`). 5.8 also had tool search (`describe_toolset`, singular, is now
  `describe_toolsets` with a list).
- `describe_toolsets` leaves out input and output schemas unless `include_schemas` is true; `describe_tools` returns the
  complete schemas of the tools you name.
- Streaming responses use `Transfer-Encoding: chunked` (5.8 closed the connection after the last SSE event).
- Request headers are no longer split at commas; duplicate or ambiguous `Origin` is refused.
- `initialize` carries `_meta["com.epicgames.unrealengine/instance"]` (process id, engine, project).

## Toolset and tool names

5.8's core editor tools were Python (`editor_toolset.toolsets.<module>`); UE6 and 5.9 implement them in C++ as
`EditorToolset.<Name>Toolset`. Re-discover names with `list_toolsets` / `describe_toolsets` rather than hard-coding them.

| 5.8 Python module (`editor_toolset.toolsets.*`) | 5.9 toolset |
|---|---|
| `actor` | `EditorToolset.ActorToolset` |
| `asset` | `EditorToolset.AssetToolset` |
| `scene` | `EditorToolset.LevelToolset` (level and actor placement), `EditorToolset.EditorAppToolset` (PIE, viewport, captures) |
| `object` | `EditorToolset.ObjectToolset` |
| `material`, `material_instance` | `EditorToolset.MaterialToolset`, `EditorToolset.MaterialInstanceToolset` |
| `data_asset`, `data_table`, `curve_table`, `string_table` | `EditorToolset.DataAssetToolset`, `.DataTableToolset`, `.CurveTableToolset`, `.StringTableToolset` |
| `primitive`, `static_mesh`, `skeletal_mesh`, `texture` | `EditorToolset.PrimitiveToolset`, `.StaticMeshToolset`, `.SkeletalMeshToolset`, `.TextureToolset` |
| `blueprint`, `blueprint_dsl`, `blueprint_layout`, `blueprint_node` | `BlueprintToolsets` plugin (Blueprint graph DSL; needs GraphDsl) |
| `programmatic` (`execute_tool_script`) | `EditorToolset` Python scripting tools |
| `EditorToolset.LogsToolset` | `ConsoleToolset.LogsToolset` (also in cooked games) |
| cvar tools of `EditorAppToolset` | `ConsoleToolset` |
| - (new) | `SoundWaveToolset`, `SourceControlToolset`, `UndoHistoryToolset`, `UserDefinedEnumToolset`, `UserDefinedStructToolset`, `CurveAtlasToolset` |

Tool names inside a toolset follow the C++ function names (PascalCase), for example `EditorToolset.EditorAppToolset.StartPIE`.

## In UE 5.9's first batches

Until the UE6 Toolsets folder lands, 5.9 builds without 5.8's AllToolsets, AutomationTestToolset,
EditorToolset, NiagaraToolsets, PCGToolset and SemanticSearchToolset (they used 5.8's `UToolCallAsyncResult`, which the UE6
registry replaced with `AsyncFunctionResult`).
