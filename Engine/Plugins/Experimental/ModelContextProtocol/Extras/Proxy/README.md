# unreal-mcp-proxy

Stdio bridge between an MCP client and the Unreal Editor MCP server. Keeps the client-facing session alive across editor restarts and emits `notifications/tools/list_changed` on upstream reconnect so the client refreshes its tool catalog automatically.

## Install / uninstall

```
Bin/<Platform>/unreal_mcp_proxy[.exe] [--mcp-json PATH] install
Bin/<Platform>/unreal_mcp_proxy[.exe] [--mcp-json PATH] uninstall
```

Run from this directory (the `Proxy` directory). On Windows you may need the explicit `.\` prefix (e.g. `.\Bin\Win64\unreal_mcp_proxy.exe install`) since `PATH` lookup does not include the current directory by default.

`install` rewrites `.mcp.json` to launch the proxy in place of UE's http entry, embedding UE's full entry under `_upstreamEntry` so `uninstall` can restore it verbatim.

`--mcp-json PATH` points at a specific `.mcp.json` and is required when the proxy binary does not live inside the same workspace tree as the project (e.g. licensees with the engine and their project in separate trees). The path is baked into the registered command's args so the runtime proxy receives it without needing to rediscover the file.

Without `--mcp-json`, the proxy walks up from the binary's directory looking for `.mcp.json`.

If an in-editor integration rewrites `.mcp.json` on activation (e.g. the `ClaudeCode` plugin's `Edit > Editor Preferences > Claude Code > Write Client Configuration`), disable that setting so the editor stops clobbering the proxy entry.

## Usage

After `install`, restart the MCP client. The proxy is spawned via stdio and runs transparently: it answers `initialize` locally, lazily connects to UE, reconnects on session loss, and surfaces clean JSON-RPC errors when UE is unreachable. Logs go to stderr; pass `-v` for debug output.

## Build

```
go run ./cmd/build_all
```

Produces statically linked binaries under `Bin/{Win64,Mac,Linux}/`. No runtime dependencies.

## Checks

Run before submitting. `goimports` and `staticcheck` need a one-time `go install`; the rest ship with the Go toolchain.

```
go install golang.org/x/tools/cmd/goimports@latest
go install honnef.co/go/tools/cmd/staticcheck@latest

gofmt -l .
goimports -l .
go vet ./...
staticcheck ./...
go test ./...
```

Empty output from `gofmt` / `goimports` / `vet` / `staticcheck` is the pass signal. Add `-w` to `gofmt` / `goimports` to rewrite in place.

Tests live alongside the implementation under `cmd/unreal_mcp_proxy/`: `config_test.go` covers `.mcp.json` discovery and atomic write semantics, `proxy_test.go` covers proxyState transitions (init/reconnect, probe epoch ownership) and the forward path (happy, synthetic-catalog fallback, `ErrSessionMissing` retry, write failure handling) via a fake `mcp.Connection`.
