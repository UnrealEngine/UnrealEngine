---
name: unreal-mcp
description: How to use Unreal's MCP server well in UE 5.9 - discovery, long calls, several editors, restarts, PIE, cooked and web builds, and the traps that cost agents time.
---

# Unreal MCP in UE 5.9

The editor's MCP server (plugin `ModelContextProtocol`, Streamable HTTP at `http://127.0.0.1:<port>/mcp`) exposes every
toolset in the Toolset Registry through four tools: `list_toolsets`, `describe_toolsets`, `describe_tools`, `call_tool`. Toolset tools are
`<Toolset>.<Tool>`; skills (like this one) come from `ToolsetRegistry.AgentSkillToolset` (`ListSkills`, `GetSkills`).

## Start here

1. `list_toolsets`, then `describe_toolsets` for the toolsets you need, then `describe_tools` for the tools you will call
   (`describe_toolsets` leaves out input and output schemas unless `include_schemas` is true). The schema is the contract
   (argument names, defaults, `readOnlyHint`/`accessMode`). Unknown arguments are refused.
2. Prefer read tools first; write tools change the open level or assets and are undoable through the editor's undo.
3. Read `ListSkills` once per session: plugins ship their own skills (`/Skills/<Plugin>/...`).

## Pages

- [Setup and ports](setup.md): one editor per port, `-ModelContextProtocolPort`, the token, read-only mode, client
  configuration, the stdio bridge.
- [Several editors, restarts](instances.md): the instance registry, `ue_mcp_bridge.py`, `restart_editor`.
- [Long calls](long-calls.md): `start_job`/`wait_job`/`cancel_job` for calls longer than your client's timeout.
- [Traps](traps.md): the failures agents hit most often and how to avoid them.

## Rules of thumb

- One question per call; batch only through tools that are made for it.
- Never sleep-poll a file to learn whether a call finished: use the long-call pattern.
- Record anything missing with the `unreal-mcp-gap-log` skill (`/Skills/ModelContextProtocol/unreal-mcp-gap-log`).
