// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

extern alias ToolboxCli;

using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Xunit;
using CliProgram = ToolboxCli::UnrealToolbox.Cli.Program;
using CliToolUpdateProtocol = ToolboxCli::UnrealToolbox.ToolUpdateProtocol;
using CliToolUpdateRequest = ToolboxCli::UnrealToolbox.ToolUpdateRequest;
using CliToolUpdateResponse = ToolboxCli::UnrealToolbox.ToolUpdateResponse;

namespace UnrealToolbox.Tests
{
	public sealed class ToolUpdateCommandTests
	{
		const string ToolName = "Test-Tool";
		const string DeploymentId = "000000000000000000000002";

		[Fact]
		public void OlderStatusDoesNotImplyFirstInstallEligibility()
		{
			CliToolUpdateResponse? response = JsonSerializer.Deserialize<CliToolUpdateResponse>(
				"""{"ok":true,"state":"ready","message":"Catalog status","toolId":"Test-Tool"}""",
				CliToolUpdateProtocol.JsonOptions);
			Assert.NotNull(response);
			Assert.Null(response.CanInstall);
			Assert.Null(response.InstallBlockReason);
		}

		[Fact]
		public async Task CliPreservesFirstInstallEligibilityInJsonOutput()
		{
			using StringWriter output = new StringWriter();
			int exitCode = await CliProgram.RunToolAsync(new[] { "status", ToolName },
				(_, _) => Task.FromResult(new CliToolUpdateResponse(true, "ready", "Catalog status", ToolName,
					LatestVersion: "2.0.0", DeploymentId: DeploymentId, CanInstall: true)), output);
			Assert.Equal(0, exitCode);
			using JsonDocument document = JsonDocument.Parse(output.ToString());
			Assert.True(document.RootElement.GetProperty("canInstall").GetBoolean());
			Assert.False(document.RootElement.GetProperty("updateAvailable").GetBoolean());
			Assert.Equal(JsonValueKind.Null, document.RootElement.GetProperty("installedVersion").ValueKind);
		}

		[Theory]
		[InlineData("cli", true)]
		[InlineData("cli/", true)]
		[InlineData("standalone", false)]
		public void RunLocalUsesTheParentOnlyForTheBundledCliDirectory(string directoryName, bool bundled)
		{
			string root = Path.Combine(Path.GetTempPath(), "ToolUpdateCommandTests", Guid.NewGuid().ToString("N"));
			string cliDirectory = Path.Combine(root, directoryName);
			Directory.CreateDirectory(cliDirectory);
			try
			{
				string executable = Path.Combine(root, OperatingSystem.IsWindows() ? "UnrealToolbox.exe" : "UnrealToolbox");
				File.WriteAllBytes(executable, Array.Empty<byte>());
				if (bundled)
				{
					Assert.Equal(executable, CliProgram.ResolveToolboxExecutable(null, cliDirectory));
				}
				else
				{
					Assert.Throws<FileNotFoundException>(() => CliProgram.ResolveToolboxExecutable(null, cliDirectory));
				}
			}
			finally
			{
				Directory.Delete(root, recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void RunLocalPreservesConfiguredAndColocatedExecutablePrecedence(bool configured)
		{
			string root = Path.Combine(Path.GetTempPath(), "ToolUpdateCommandTests", Guid.NewGuid().ToString("N"));
			string cliDirectory = Path.Combine(root, "cli");
			Directory.CreateDirectory(cliDirectory);
			try
			{
				string fileName = OperatingSystem.IsWindows() ? "UnrealToolbox.exe" : "UnrealToolbox";
				string bundledExecutable = Path.Combine(root, fileName);
				string colocatedExecutable = Path.Combine(cliDirectory, fileName);
				string configuredExecutable = Path.Combine(root, "configured-" + fileName);
				File.WriteAllBytes(bundledExecutable, Array.Empty<byte>());
				File.WriteAllBytes(colocatedExecutable, Array.Empty<byte>());
				File.WriteAllBytes(configuredExecutable, Array.Empty<byte>());
				Assert.Equal(configured ? configuredExecutable : colocatedExecutable,
					CliProgram.ResolveToolboxExecutable(configured ? configuredExecutable : null, cliDirectory));
			}
			finally
			{
				Directory.Delete(root, recursive: true);
			}
		}

		[Theory]
		[InlineData("status")]
		[InlineData("UPDATE")]
		public async Task InvalidCommandUsesJsonAndAFailingExitCode(string operation)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(Environment.GetEnvironmentVariable("DOTNET_HOST_PATH") ?? "dotnet")
			{
				UseShellExecute = false,
				CreateNoWindow = true,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
			};
			startInfo.ArgumentList.Add(typeof(CliProgram).Assembly.Location);
			startInfo.ArgumentList.Add("TOOL");
			startInfo.ArgumentList.Add(operation);
			using Process process = Process.Start(startInfo) ?? throw new InvalidOperationException("Could not start the CLI test process.");
			try
			{
				Task<string> output = process.StandardOutput.ReadToEndAsync();
				Task<string> error = process.StandardError.ReadToEndAsync();
				await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Equal(1, process.ExitCode);
				Assert.Empty(await error);
				CliToolUpdateResponse? response = JsonSerializer.Deserialize<CliToolUpdateResponse>(await output, new JsonSerializerOptions(JsonSerializerDefaults.Web));
				Assert.NotNull(response);
				Assert.False(response.Ok);
				Assert.Equal("invalid_request", response.State);
				Assert.False(String.IsNullOrWhiteSpace(response.Message));
			}
			finally
			{
				if (!process.HasExited)
				{
					process.Kill(entireProcessTree: true);
					await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
				}
			}
		}

		[Theory]
		[InlineData("status")]
		[InlineData("STATUS")]
		public void StatusNormalizesTheOperationWithoutChangingTheToolId(string operation)
		{
			CliToolUpdateRequest request = CliProgram.ParseToolUpdateRequest(new[] { operation, ToolName });
			Assert.Equal("status", request.Operation);
			Assert.Equal(ToolName, request.ToolId);
			Assert.Null(request.DeploymentId);
			Assert.NotNull(request.WaitPids);
			Assert.Empty(request.WaitPids);
		}

		public static TheoryData<string[]> UpdateArguments => new TheoryData<string[]>
		{
			new[] { "update", ToolName, "--deployment", DeploymentId, "--wait-pid", "1234", "--wait-pid", "5678" },
			new[] { "UPDATE", ToolName, "--DEPLOYMENT=" + DeploymentId, "--WAIT-PID=1234", "--WAIT-PID=5678" },
			new[] { "update", "--wait-pid=1234", ToolName, "--deployment", DeploymentId, "--wait-pid", "5678" },
		};

		[Theory]
		[MemberData(nameof(UpdateArguments))]
		public void UpdateAcceptsTheExistingCliOptionConventions(string[] args)
		{
			CliToolUpdateRequest request = CliProgram.ParseToolUpdateRequest(args);
			Assert.Equal("update", request.Operation);
			Assert.Equal(ToolName, request.ToolId);
			Assert.Equal(DeploymentId, request.DeploymentId);
			Assert.Equal(new[] { 1234, 5678 }, request.WaitPids);
		}

		public static TheoryData<string[]> InvalidArguments => new TheoryData<string[]>
		{
			Array.Empty<string>(),
			new[] { "install", ToolName },
			new[] { "status" },
			new[] { "status", " " },
			new[] { "status", ToolName, "extra" },
			new[] { "status", ToolName, "--wait-pid=1234" },
			new[] { "status", ToolName, "--deployment=" + DeploymentId },
			new[] { "update", ToolName },
			new[] { "update", "--deployment=" + DeploymentId, "--wait-pid=1234" },
			new[] { "update", ToolName, "--wait-pid=1234" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId },
			new[] { "update", ToolName, "--deployment=", "--wait-pid=1234" },
			new[] { "update", ToolName, "--deployment= ", "--wait-pid=1234" },
			new[] { "update", ToolName, "--deployment", "--wait-pid=1234" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId, "--wait-pid" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId, "--wait-pid=" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId, "--wait-pid=0" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId, "--wait-pid=-1" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId, "--wait-pid=abc" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId, "--wait-pid=2147483648" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId, "--wait-pid=1234", "--unknown=value" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId, "--wait-pid=1234", "extra" },
			new[] { "update", ToolName, "--deployment", DeploymentId, "--DEPLOYMENT=" + DeploymentId, "--wait-pid=1234" },
			new[] { "update", ToolName, "--deployment=" + DeploymentId }.Concat(Enumerable.Repeat("--wait-pid=1234", 65)).ToArray(),
		};

		[Theory]
		[MemberData(nameof(InvalidArguments))]
		public void InvalidRequestsAreRejectedBeforeTheyCanBeSent(string[] args)
		{
			Assert.Throws<ArgumentException>(() => CliProgram.ParseToolUpdateRequest(args));
		}

		[Fact]
		public void UpdateAcceptsTheMaximumProcessCount()
		{
			string[] args = new[] { "update", ToolName, "--deployment=" + DeploymentId }
				.Concat(Enumerable.Range(1, 64).Select(id => "--wait-pid=" + id)).ToArray();
			CliToolUpdateRequest request = CliProgram.ParseToolUpdateRequest(args);
			Assert.Equal(Enumerable.Range(1, 64), request.WaitPids);
		}

		[Theory]
		[InlineData(true, "queued")]
		[InlineData(false, "unavailable")]
		public async Task ServerResponsesArePreserved(bool ok, string state)
		{
			CliToolUpdateRequest request = new CliToolUpdateRequest("update", ToolName, DeploymentId, new[] { 1234 });
			CliToolUpdateResponse expected = new CliToolUpdateResponse(ok, state, "server message", ToolName, DeploymentId: DeploymentId);
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			CliToolUpdateResponse actual = await CliProgram.SendToolUpdateRequestAsync(request, (sent, cancellationToken) =>
			{
				Assert.Same(request, sent);
				Assert.Equal(timeout.Token, cancellationToken);
				return Task.FromResult(expected);
			}, timeout.Token);
			Assert.Same(expected, actual);
		}

		[Theory]
		[InlineData("json", "invalid_response")]
		[InlineData("framing", "invalid_response")]
		[InlineData("platform", "unsupported")]
		[InlineData("access", "access_denied")]
		[InlineData("io", "unreachable")]
		[InlineData("identity", "identity_unavailable")]
		public async Task ClientFailuresKeepActionableFailureStates(string failure, string expectedState)
		{
			Exception exception = failure switch
			{
				"json" => new JsonException(),
				"framing" => new InvalidDataException(),
				"platform" => new PlatformNotSupportedException(),
				"access" => new UnauthorizedAccessException(),
				"io" => new IOException(),
				"identity" => new SecurityException(),
				_ => throw new ArgumentException("Unknown test failure."),
			};
			CliToolUpdateResponse response = await CliProgram.SendToolUpdateRequestAsync(new CliToolUpdateRequest("status", ToolName),
				(_, _) => Task.FromException<CliToolUpdateResponse>(exception), CancellationToken.None);
			Assert.False(response.Ok);
			Assert.Equal(expectedState, response.State);
			Assert.Equal(ToolName, response.ToolId);
			Assert.False(String.IsNullOrWhiteSpace(response.Message));
		}

		[Fact]
		public async Task ExpiredRequestReportsTimeout()
		{
			using CancellationTokenSource timeout = new CancellationTokenSource();
			timeout.Cancel();
			CliToolUpdateResponse response = await CliProgram.SendToolUpdateRequestAsync(new CliToolUpdateRequest("status", ToolName),
				(_, cancellationToken) => Task.FromCanceled<CliToolUpdateResponse>(cancellationToken), timeout.Token);
			Assert.False(response.Ok);
			Assert.Equal("timeout", response.State);
			Assert.Equal(ToolName, response.ToolId);
		}

		[Theory]
		[InlineData("queued", "another-tool", DeploymentId)]
		[InlineData("queued", ToolName, "another-deployment")]
		[InlineData("ready", ToolName, DeploymentId)]
		[InlineData("queued", ToolName, null)]
		public async Task UpdateSuccessMustAcknowledgeTheExactConfirmedDeployment(string state, string toolId, string? deploymentId)
		{
			CliToolUpdateRequest request = new CliToolUpdateRequest("update", ToolName, DeploymentId, new[] { 1234 });
			CliToolUpdateResponse response = await CliProgram.SendToolUpdateRequestAsync(request,
				(_, _) => Task.FromResult(new CliToolUpdateResponse(true, state, "acknowledgement", toolId, DeploymentId: deploymentId)), CancellationToken.None);
			Assert.False(response.Ok);
			Assert.Equal("invalid_response", response.State);
			Assert.Contains("may already be queued", response.Message);
		}

		[Fact]
		public async Task StatusSuccessMustReferToTheRequestedTool()
		{
			CliToolUpdateResponse response = await CliProgram.SendToolUpdateRequestAsync(new CliToolUpdateRequest("status", ToolName),
				(_, _) => Task.FromResult(new CliToolUpdateResponse(true, "ready", "status", "another-tool")), CancellationToken.None);
			Assert.False(response.Ok);
			Assert.Equal("invalid_response", response.State);
		}

		[Fact]
		public async Task LostUpdateAcknowledgementDoesNotClaimThatNothingWasQueued()
		{
			CliToolUpdateRequest request = new CliToolUpdateRequest("update", ToolName, DeploymentId, new[] { 1234 });
			CliToolUpdateResponse response = await CliProgram.SendToolUpdateRequestAsync(request,
				(_, _) => Task.FromException<CliToolUpdateResponse>(new IOException("Peer disconnected after accepting the request.")), CancellationToken.None);
			Assert.False(response.Ok);
			Assert.Contains("may already be queued", response.Message);
			Assert.Contains("Check Toolbox before retrying", response.Message);
		}

		[Fact]
		public async Task UnrelatedCancellationIsNotReportedAsARequestTimeout()
		{
			await Assert.ThrowsAsync<OperationCanceledException>(() => CliProgram.SendToolUpdateRequestAsync(new CliToolUpdateRequest("status", ToolName),
				(_, _) => Task.FromException<CliToolUpdateResponse>(new OperationCanceledException()), CancellationToken.None));
		}

		[Theory]
		[InlineData(null)]
		[InlineData("")]
		[InlineData(" ")]
		public void MissingIdentityCannotSelectASharedPipe(string? userSid)
		{
			Assert.Throws<SecurityException>(() => CliToolUpdateProtocol.GetPipeName(userSid));
		}

		[Fact]
		public void ValidIdentityKeepsTheExistingUserScopedEndpoint()
		{
			Assert.Equal("UnrealToolbox.ToolUpdates.v1.S-1-5-21-123-456-789-1001",
				CliToolUpdateProtocol.GetPipeName("S-1-5-21-123-456-789-1001"));
		}

		[Theory]
		[InlineData("status", false)]
		[InlineData("status", true)]
		[InlineData("update", false)]
		[InlineData("update", true)]
		public async Task IdentityFailuresUseJsonAndAFailingExitCode(string operation, bool missingIdentity)
		{
			Task<CliToolUpdateResponse> FailSend(CliToolUpdateRequest _, CancellationToken cancellationToken)
			{
				if (missingIdentity)
				{
					CliToolUpdateProtocol.GetPipeName(null);
					throw new InvalidOperationException("A missing identity must not select a pipe.");
				}
				throw new SecurityException("Sensitive operating-system details.");
			}
			string[] args = operation == "status" ? new[] { operation, ToolName }
				: new[] { operation, ToolName, "--deployment", DeploymentId, "--wait-pid", "1234" };
			using StringWriter output = new StringWriter();
			Assert.Equal(1, await CliProgram.RunToolAsync(args, FailSend, output));
			CliToolUpdateResponse? response = JsonSerializer.Deserialize<CliToolUpdateResponse>(output.ToString(), CliToolUpdateProtocol.JsonOptions);
			Assert.NotNull(response);
			Assert.False(response.Ok);
			Assert.Equal("identity_unavailable", response.State);
			Assert.Equal(ToolName, response.ToolId);
			Assert.Contains("Windows", response.Message);
			Assert.DoesNotContain("Sensitive", output.ToString());
		}

		[Fact]
		public async Task UnrelatedInvalidOperationIsNotReportedAsAnIdentityFailure()
		{
			InvalidOperationException failure = new InvalidOperationException("Injected unrelated client bug.");
			Assert.Same(failure, await Assert.ThrowsAsync<InvalidOperationException>(() =>
				CliProgram.SendToolUpdateRequestAsync(new CliToolUpdateRequest("status", ToolName),
					(_, _) => Task.FromException<CliToolUpdateResponse>(failure), CancellationToken.None)));
		}
	}
}
