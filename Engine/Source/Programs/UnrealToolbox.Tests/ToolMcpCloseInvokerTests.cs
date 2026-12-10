// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class ToolMcpCloseInvokerTests
	{
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task RunningMcpServerReceivesTheDeclaredCloseToolAndApplicationExitIsVerified(bool discovery)
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			await using RunningMcpServer server = await RunningMcpServer.StartAsync(async token =>
			{
				child.Process.StandardInput.Close();
				await child.Process.WaitForExitAsync(token);
			});
			server.SupportsDiscovery = discovery;
			ToolMcpCloseCommand command = new ToolMcpCloseCommand
			{
				Url = server.Url, Tool = "request_shutdown",
				Arguments = new Dictionary<string, JsonElement>
				{
					["save"] = JsonSerializer.SerializeToElement(true),
					["windows"] = JsonSerializer.SerializeToElement(new[] { "main", "work" }),
				},
			};
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			int prompts = 0;
			CloseLogger logger = new CloseLogger();
			ToolCloseResult result = await processes.CloseAsync(token => ToolMcpCloseInvoker.CallAsync(command, null, logger, token),
				(_, _) => { prompts++; return Task.FromResult(false); }, _ => Task.FromResult(true), logger);
			Assert.True(result.Closed, String.Join(Environment.NewLine, logger.Records) + Environment.NewLine + server.Failure);
			Assert.True(child.Process.HasExited);
			Assert.Equal(0, prompts);
			Assert.Equal("request_shutdown", server.Call.GetProperty("name").GetString());
			Assert.True(server.Call.GetProperty("arguments").GetProperty("save").GetBoolean());
			Assert.Equal("work", server.Call.GetProperty("arguments").GetProperty("windows")[1].GetString());
		}

		[Fact]
		public async Task StdioProxyCallsTheAlreadyRunningServerWithoutAnApplicationSpecificAdapter()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Native Windows PowerShell proxy fixture.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			await using RunningMcpServer server = await RunningMcpServer.StartAsync(async token =>
			{
				child.Process.StandardInput.Close();
				await child.Process.WaitForExitAsync(token);
			});
			string script = Path.Combine(TestDirectories.GetTempPath(), "ToolboxCloseProxy-" + Guid.NewGuid().ToString("N") + ".ps1");
			File.WriteAllText(script, """
				param([string]$closeEndpoint)
				$ErrorActionPreference = 'Stop'
				$ProgressPreference = 'SilentlyContinue'
				while ($null -ne ($closeMessage = [Console]::ReadLine())) {
				    $closeReply = Invoke-WebRequest -UseBasicParsing -Uri $closeEndpoint -Method Post -Body $closeMessage -ContentType 'application/json'
				    if ($closeReply.Content) { [Console]::WriteLine($closeReply.Content) }
				}
				""");
			try
			{
				ToolMcpCloseCommand command = new ToolMcpCloseCommand
				{
					Tool = "request_shutdown",
					ProxyCommand = new ToolCommand
					{
						FileName = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "WindowsPowerShell", "v1.0", "powershell.exe"),
						Arguments = new List<string> { "-NoLogo", "-NoProfile", "-NonInteractive", "-File", script, server.Url },
					},
					Arguments = new Dictionary<string, JsonElement> { ["save"] = JsonSerializer.SerializeToElement(true) },
				};
				ProcessStartInfo proxy = command.ProxyCommand.CreateStartInfo(Path.GetDirectoryName(script)!, null);
				using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
				await ToolMcpCloseInvoker.CallAsync(command, proxy, NullLogger.Instance, timeout.Token);
				Assert.True(child.Process.HasExited);
				Assert.Equal("request_shutdown", server.Call.GetProperty("name").GetString());
				Assert.True(server.Call.GetProperty("arguments").GetProperty("save").GetBoolean());
			}
			finally
			{
				File.Delete(script);
			}
		}

		[Fact]
		public async Task AuthenticationAndErrorContentRemainPrivateWhileFailureIsLogged()
		{
			string variable = "TOOLBOX_CLOSE_TEST_" + Guid.NewGuid().ToString("N");
			const string secret = "Bearer close-fixture-secret";
			Environment.SetEnvironmentVariable(variable, secret);
			try
			{
				await using RunningMcpServer server = await RunningMcpServer.StartAsync();
				server.ToolError = secret;
				CloseLogger logger = new CloseLogger();
				ToolMcpCloseCommand command = new ToolMcpCloseCommand
				{
					Url = server.Url, Tool = "request_shutdown",
					HeaderEnvironmentVariables = new Dictionary<string, string> { ["Authorization"] = variable },
					Arguments = new Dictionary<string, JsonElement> { ["private"] = JsonSerializer.SerializeToElement("private-argument") },
				};
				await Assert.ThrowsAsync<InvalidOperationException>(() => ToolMcpCloseInvoker.CallAsync(command, null, logger, CancellationToken.None));
				Assert.Equal(secret, server.Authorization);
				Assert.True(logger.Records.Any(line => line.Contains("returned error True", StringComparison.Ordinal)), String.Join(Environment.NewLine, logger.Records));
				Assert.DoesNotContain(logger.Records, line => line.Contains(secret, StringComparison.Ordinal) || line.Contains("private-argument", StringComparison.Ordinal));
			}
			finally
			{
				Environment.SetEnvironmentVariable(variable, null);
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task TransportAndProtocolFailuresLogTheirCodes(bool httpFailure)
		{
			await using RunningMcpServer server = await RunningMcpServer.StartAsync();
			server.RejectHttp = httpFailure;
			server.ProtocolError = !httpFailure;
			CloseLogger logger = new CloseLogger();
			ToolMcpCloseCommand command = new ToolMcpCloseCommand { Url = server.Url, Tool = "request_shutdown" };
			await Assert.ThrowsAsync<InvalidOperationException>(() => ToolMcpCloseInvoker.CallAsync(command, null, logger, CancellationToken.None));
			Assert.True(logger.Records.Any(line => line.Contains(httpFailure ? "401" : "-32601", StringComparison.Ordinal)), String.Join(Environment.NewLine, logger.Records));
			Assert.DoesNotContain(logger.Records, line => line.Contains("server-private-error", StringComparison.Ordinal));
		}

		sealed class CloseLogger : ILogger
		{
			public List<string> Records { get; } = new List<string>();
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel level) => true;
			public void Log<TState>(LogLevel level, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
				=> Records.Add(formatter(state, exception));
		}

		internal sealed class RunningMcpServer : IAsyncDisposable
		{
			readonly WebApplication _app;
			readonly Func<CancellationToken, Task>? _close;
			public string Url => _app.Urls.Single().TrimEnd('/') + "/mcp";
			public JsonElement Call { get; private set; }
			public string? Authorization { get; private set; }
			public string? ToolError { get; set; }
			public bool RejectHttp { get; set; }
			public bool ProtocolError { get; set; }
			public bool SupportsDiscovery { get; set; } = true;
			public Exception? Failure { get; private set; }

			RunningMcpServer(WebApplication app, Func<CancellationToken, Task>? close)
			{
				_app = app;
				_close = close;
				app.MapPost("/mcp", async (HttpContext context) =>
				{
					try
					{
						await HandleAsync(context);
					}
					catch (Exception exception)
					{
						Failure = exception;
						throw;
					}
				});
			}

			public static async Task<RunningMcpServer> StartAsync(Func<CancellationToken, Task>? close = null)
			{
				WebApplicationBuilder builder = WebApplication.CreateSlimBuilder(new WebApplicationOptions { Args = Array.Empty<string>() });
				builder.Logging.ClearProviders();
				builder.WebHost.UseUrls("http://127.0.0.1:0");
				WebApplication app = builder.Build();
				RunningMcpServer server = new RunningMcpServer(app, close);
				await app.StartAsync();
				return server;
			}

			async Task HandleAsync(HttpContext context)
			{
				Authorization = context.Request.Headers.Authorization.ToString();
				if (RejectHttp)
				{
					context.Response.StatusCode = StatusCodes.Status401Unauthorized;
					return;
				}
				using JsonDocument request = await JsonDocument.ParseAsync(context.Request.Body, cancellationToken: context.RequestAborted);
				JsonElement message = request.RootElement;
				if (!message.TryGetProperty("id", out JsonElement id))
				{
					context.Response.StatusCode = StatusCodes.Status202Accepted;
					return;
				}
				object result;
				string? method = message.GetProperty("method").GetString();
				if (method == "server/discover")
				{
					if (!SupportsDiscovery)
					{
						await context.Response.WriteAsJsonAsync(new { jsonrpc = "2.0", id, error = new { code = -32601, message = "Method not found" } });
						return;
					}
					result = new { supportedVersions = new[] { "2026-07-28" }, capabilities = new { tools = new { listChanged = false } }, ttlMs = 0, cacheScope = "private" };
				}
				else if (method == "initialize")
				{
					result = new
					{
						protocolVersion = message.GetProperty("params").GetProperty("protocolVersion").GetString(),
						capabilities = new { tools = new { listChanged = false } }, serverInfo = new { name = "running-close-fixture", version = "1" },
					};
				}
				else
				{
					Assert.Equal("tools/call", method);
					Call = message.GetProperty("params").Clone();
					if (ProtocolError)
					{
						await context.Response.WriteAsJsonAsync(new { jsonrpc = "2.0", id, error = new { code = -32601, message = "server-private-error" } });
						return;
					}
					if (_close != null)
					{
						await _close(context.RequestAborted);
					}
					result = new { isError = ToolError != null, content = new[] { new { type = "text", text = ToolError ?? "closed" } } };
				}
				await context.Response.WriteAsJsonAsync(new { jsonrpc = "2.0", id, result });
			}

			public async ValueTask DisposeAsync()
			{
				await _app.StopAsync();
				await _app.DisposeAsync();
			}
		}
	}
}
