# Closing catalog applications

When Toolbox confirms that an application is running, Close replaces Run. A fresh check identifies the application before requesting closure. The default request uses .NET `Process.CloseMainWindow` and needs an available application window. Some tray applications hide their window when it closes and keep running until you choose Quit.

Updates use the same Close workflow. Automatic updates request graceful closure. If the application stays running, Toolbox postpones the update and retries later. Manual updates can offer the Force Close confirmation. Toolbox checks application exit before starting the update. If a shared runtime cannot identify the application, finish its session before updating.

The Force Close prompt explains whether Toolbox could not find a window, could not complete the close request, or the application stayed running. If the request was attempted, Toolbox gives the application 15 seconds to exit. The prompt defaults to keeping the application running. Use the application's own Quit action when available.

After approval, Force Close stops the application and its child processes. Unsaved work can be lost. Toolbox verifies the captured process identity before forcing closure and checks application exit afterward. Cancellation preserves the application. A changed installation or an unidentified process requires another check or manual closure.

Application owners can override the default request in `Toolbox.json`. Declare either `closeCommand` or `closeMcp`. The [shared manifest types](../../UnrealToolbox.ToolManifest/ToolMcpCloseCommand.cs), [validator](../../UnrealToolbox.ToolManifest/ToolManifestValidator.cs) and generated schema describe these fields. Existing manifests retain the default behavior.

## A direct command or helper

```json
{
  "closeCommand": {
    "fileName": "CloseHelper.exe",
    "arguments": ["request-shutdown"],
    "workingDirectory": "."
  }
}
```

The helper reaches the existing application through its own pipe, RPC or other interface. It owns authentication and requests graceful closure. It must exit after dispatching the request. Toolbox verifies application exit separately. The command uses the normal application directory and direct argument array. Launch profiles, workspace expansion and terminal helpers do not apply to close commands.

## An already-running MCP server

```json
{
  "closeMcp": {
    "url": "http://127.0.0.1:8123/mcp",
    "tool": "request_shutdown",
    "arguments": {
      "save": true
    },
    "headerEnvironmentVariables": {
      "Authorization": "MY_TOOL_MCP_AUTHORIZATION"
    }
  }
}
```

Toolbox connects to the declared server and calls the exact MCP tool with the declared arguments. It uses the installed MCP client's HTTP transport, which supports Streamable HTTP and fallback to the older SSE transport. The URL can contain environment references such as `%MY_TOOL_MCP_URL%`. Header mappings name environment variables whose values supply the complete header, such as `Bearer <token>`. Keep credential values outside the manifest. The tool owns its endpoint, credentials and shutdown behavior. No application-specific Toolbox adapter is required.

A stdio server's streams belong to its launching client. To reach an existing server through a tool-owned bridge, replace `url` with `proxyCommand`:

```json
{
  "closeMcp": {
    "proxyCommand": {
      "fileName": "MyToolMcpProxy.exe",
      "arguments": ["connect-existing"]
    },
    "tool": "request_shutdown"
  }
}
```

The proxy is a temporary MCP connection helper. It connects to the existing application and owns any pipe or RPC authentication. Toolbox does not attach to another client's stdio streams. A successful MCP reply does not replace verification that the application exited. A custom close request cannot authorize Force Close. Toolbox always asks separately.

Toolbox logs close attempts, refusal, timeouts, confirmation and observed exit. MCP failures include transport or protocol error codes when available. Credentials, arguments and server response text are excluded from these records.
