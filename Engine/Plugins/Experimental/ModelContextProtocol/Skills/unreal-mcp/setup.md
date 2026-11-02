# Setup and ports

- **Port.** Default 8000 (Editor Preferences > Plugins > Model Context Protocol). Every editor started by an agent should
  pass `-ModelContextProtocolPort=<port>` so it never collides with a person's editor or another agent's. Commandlets do
  not start the server unless `-ModelContextProtocolStartServer` is passed. Games never auto-start.
- **Bind address.** Loopback only (UE 5.9 pins the MCP listener to 127.0.0.1 even when `[HTTPServer.Listeners]
  DefaultBindAddress` is `any` for Remote Control; `-ModelContextProtocolAllowRemote` opts out and then the token is
  required). Do not widen `AdditionalAllowedOrigins` unless you know why: it widens the DNS-rebinding surface and is not
  authentication.
- **Token (UE 5.9).** The server the editor starts by default (no `-ModelContextProtocolStartServer`) needs
  `Authorization: Bearer <token>`; the token is in the file the instance record names (`tokenFile`, one per project, only
  the user can read it). `-ModelContextProtocolToken=off|auto|required` or `[ModelContextProtocol.UE59] TokenMode` change
  it; an explicit `-ModelContextProtocolStartServer` on loopback keeps UE6's no-token behaviour unless `required`.
  `-ModelContextProtocolReadOnly` runs only read tools (write tools are hidden and refused). Cooked Development/Test
  games are read-only unless started with `-ModelContextProtocolAllowWrite`; Shipping compiles no MCP module.
- **Client configuration.** `ModelContextProtocol.GenerateClientConfig <ClaudeCode|Codex|Cursor|Gemini|VSCode|All>` writes the
  client files. Source builds write them at the engine root; when the project lives elsewhere, start the editor with
  `-ModelContextProtocolConfigRoot=<project folder>` (UE 5.9) so they land in the project tree. When the server needs the
  token, the entry starts the stdio bridge (`Extras/Tools/ue_mcp_bridge.py` on the engine's Python) instead of a URL; no
  token is written into any client file.
- **Clients load servers at session start.** A session started before the editor has no Unreal tools. The stdio bridge
  (`ue_mcp_bridge.py`, see [instances](instances.md)) waits for the editor and keeps one session across restarts. UE6's Go
  proxy (`Extras/Proxy/Bin/<platform>/unreal_mcp_proxy`) does the same with a cached catalog for servers without a token
  (it cannot send one): `unreal_mcp_proxy install --mcp-json <project>/.mcp.json`.
- **Console commands.** `ModelContextProtocol.StartServer [port]`, `ModelContextProtocol.StopServer`,
  `ModelContextProtocol.RefreshTools` (after Live Coding changes a toolset's reflected signature).
- **Protocol versions.** The server speaks 2024-11-05 to 2026-07-28; `MaximumProtocolVersion` in the plugin settings caps it
  if a client misbehaves with the newest.
