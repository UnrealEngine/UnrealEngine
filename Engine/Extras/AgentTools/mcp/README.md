# MCP stack smoke (UE 5.9, `Engine/Extras/AgentTools/mcp`, MCP-26)

`mcp_smoke.py` is a standard-library MCP client (Streamable HTTP: initialize, tools/list with paging, one tools/call, session
DELETE) and the start of MCP-26's re-pin gate: one command that proves the MCP stack after every refresh of the UE6 pin.

```bat
python Engine\Extras\AgentTools\mcp\mcp_smoke.py selftest
python Engine\Extras\AgentTools\mcp\mcp_smoke.py wait --port 8111
python Engine\Extras\AgentTools\mcp\mcp_smoke.py live --port 8111 --min-tools 1 [--call <tool> --arguments "{}"] --out <dir>
```

The editor under test is started by the caller on its own port (`-ModelContextProtocolPort=<port>`; 5.9 lanes use their
fixed ports, PLAN.md 2.1). Still to come, as their items land (MCP-26 depends on MCP-4..7): the UE6 automation suites
(`AIAssistant.ModelContextProtocol.*`, `AIAssistant.ToolsetRegistry.*`, `AIAssistant.Toolsets.*`) with `-nullrhi`, a
deliberately broken toolset that must fail the gate, the packaged-game run (MCP-7) and the web bridge (MCP-16). The HTTPServer
and MCP automation tests bind fixed ports (8888, 15872-15885), so they run in one tree at a time (D-17).
