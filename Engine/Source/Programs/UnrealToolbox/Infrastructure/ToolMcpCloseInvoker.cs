// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using Microsoft.Extensions.Logging;
using ModelContextProtocol;
using ModelContextProtocol.Client;
using ModelContextProtocol.Protocol;

namespace UnrealToolbox
{
	/// <summary>Invokes an explicitly declared MCP close tool without application-specific adapters.</summary>
	static class ToolMcpCloseInvoker
	{
		internal static async Task CallAsync(ToolMcpCloseCommand command, ProcessStartInfo? proxy,
			ILogger logger, CancellationToken cancellationToken)
		{
			if ((command.Url == null) == (proxy == null) || String.IsNullOrWhiteSpace(command.Tool))
			{
				throw new InvalidOperationException("The MCP close action requires a tool name and either a URL or a proxy command.");
			}
			using HttpClient? ownedClient = command.Url != null ? new HttpClient { Timeout = ToolCloseProcesses.GracePeriod } : null;
			string stage = "preparing";
			try
			{
				IClientTransport transport;
				if (command.Url != null)
				{
					Uri endpoint = new Uri(Environment.ExpandEnvironmentVariables(command.Url), UriKind.Absolute);
					if (endpoint.Scheme is not ("http" or "https") || endpoint.UserInfo.Length != 0)
					{
						throw new InvalidOperationException("The MCP close URL must use HTTP or HTTPS without embedded credentials.");
					}
					Dictionary<string, string> headers = new Dictionary<string, string>();
					foreach ((string header, string variable) in command.HeaderEnvironmentVariables ?? new Dictionary<string, string>())
					{
						headers.Add(header, Environment.GetEnvironmentVariable(variable)
							?? throw new InvalidOperationException("A declared MCP header environment variable is unavailable."));
					}
					transport = new HttpClientTransport(new HttpClientTransportOptions
					{
						Endpoint = endpoint,
						AdditionalHeaders = headers,
						ConnectionTimeout = ToolCloseProcesses.GracePeriod,
						EnableStandaloneGetStream = false,
					}, ownedClient!, ownsHttpClient: false);
				}
				else
				{
					transport = new StdioClientTransport(new StdioClientTransportOptions
					{
						Command = proxy!.FileName,
						Arguments = proxy.ArgumentList.ToArray(),
						WorkingDirectory = proxy.WorkingDirectory,
						ShutdownTimeout = TimeSpan.FromSeconds(1),
					});
				}
				await using HttpClientTransport? httpTransport = transport as HttpClientTransport;
				logger.LogInformation("MCP close tool {Tool} connecting through {Transport}", command.Tool, command.Url != null ? "http" : "stdio-proxy");
				stage = "connecting";
				await using ModelContextProtocol.Client.McpClient client = await ModelContextProtocol.Client.McpClient.CreateAsync(transport, cancellationToken: cancellationToken).ConfigureAwait(false);
				Dictionary<string, object?> arguments = command.Arguments?.ToDictionary(pair => pair.Key, pair => (object?)pair.Value) ?? new Dictionary<string, object?>();
				stage = "calling";
				CallToolResult result = await client.CallToolAsync(command.Tool, arguments, cancellationToken: cancellationToken).ConfigureAwait(false);
				logger.LogInformation("MCP close tool {Tool} returned error {IsError}, content blocks {ContentCount}", command.Tool, result.IsError == true, result.Content.Count);
				if (result.IsError == true)
				{
					throw new InvalidOperationException("The declared MCP close tool returned an error.");
				}
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception exception)
			{
				// Server exception text can contain the request's credentials or arguments.
				logger.LogWarning("MCP close invocation failed at {Stage} with {FailureType}, HTTP status {HttpStatus}, protocol code {ProtocolCode}",
					stage, exception.GetType().Name, exception is HttpRequestException http ? (int?)http.StatusCode : null,
					exception is McpProtocolException protocol ? (int?)protocol.ErrorCode : null);
				throw new InvalidOperationException("The MCP close request failed. Review the Toolbox log.");
			}
		}
	}
}
