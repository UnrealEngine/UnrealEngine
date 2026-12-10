// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	// Both the diagnostics SDK and Console.OutputEncoding are process-wide state.
	[Collection("Sentry")]
	public sealed class ToolExtensionDiagnosticsTests
	{
		public static bool IsWindows => OperatingSystem.IsWindows();

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ProcessRunnerPreservesUtf8OutputWithLegacyParentEncoding(bool throughCommandShell)
		{
			const string StandardOutput = "Installed \u2713 caf\u00E9 \u65E5\u672C\u8A9E\r\n";
			const string StandardError = "\u00D7 Failed to add marketplace: r\u00E9sum\u00E9 \U0001F6AB\r\n";
			string script = $"$stdout = [Convert]::FromBase64String('{Convert.ToBase64String(Encoding.UTF8.GetBytes(StandardOutput))}'); "
				+ $"$stderr = [Convert]::FromBase64String('{Convert.ToBase64String(Encoding.UTF8.GetBytes(StandardError))}'); "
				+ "[Console]::OpenStandardOutput().Write($stdout, 0, $stdout.Length); "
				+ "[Console]::OpenStandardError().Write($stderr, 0, $stderr.Length); exit 17";
			string executable = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
			List<string> arguments = new List<string> { "-NoProfile", "-NonInteractive", "-EncodedCommand", Convert.ToBase64String(Encoding.Unicode.GetBytes(script)) };
			if (throughCommandShell)
			{
				arguments.InsertRange(0, new[] { "/d", "/c", executable });
				executable = Path.Combine(Environment.SystemDirectory, "cmd.exe");
			}

			ToolExtensionProcessRunner runner = new ToolExtensionProcessRunner(NullLogger<ToolExtensionProcessRunner>.Instance);
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
			Encoding originalEncoding = Console.OutputEncoding;
			ToolExtensionProcessResult result;
			try
			{
				// Host output must not inherit the parent's legacy Windows decoding.
				Console.OutputEncoding = Encoding.Latin1;
				result = await runner.RunAsync(executable, arguments, timeout.Token);
			}
			finally
			{
				Console.OutputEncoding = originalEncoding;
			}

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal(StandardOutput, result.StandardOutput);
			Assert.Equal(StandardError, result.StandardError);
		}

		[Theory]
		[InlineData("preInstall", false)]
		[InlineData("preInstall", true)]
		[InlineData("install", false)]
		[InlineData("install", true)]
		[InlineData("uninstall", false)]
		[InlineData("uninstall", true)]
		public async Task FailedCommandsCreateOneIssueWithoutSendingChildOutput(string phase, bool logsAndTracingEnabled)
		{
			using SentryTestScope scope = new SentryTestScope(logsAndTracingEnabled, logsEnabled: logsAndTracingEnabled);
			ScriptedProcessRunner runner = new ScriptedProcessRunner();
			if (phase == "install")
			{
				runner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			}
			runner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, SecretDetail, SecretDetail));
			using ServiceProvider services = CreateServices(runner, scope.Sentry);
			IToolExtensionManager manager = services.GetRequiredService<IToolExtensionManager>();
			string action = phase == "uninstall" ? "uninstall" : "install";

			ToolExtensionInstallResult result = action == "uninstall"
				? await manager.UninstallAsync(CreateExtension(), CancellationToken.None)
				: await manager.InstallAsync(CreateExtension(), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Contains(SecretDetail, result.Message, StringComparison.Ordinal);
			Assert.Equal(phase == "install" ? 2 : 1, runner.RunCount);
			await scope.FlushAsync();
			JsonElement failure = Assert.Single(scope.Transport.Events);
			Assert.Equal("error", failure.GetProperty("level").GetString());
			Assert.Equal($"toolExtension.{action}", failure.GetProperty("tags").GetProperty("operation").GetString());
			JsonElement context = failure.GetProperty("contexts").GetProperty($"toolExtension.{action}");
			Assert.Equal("sample-host", context.GetProperty("extensionHost").GetString());
			Assert.Equal("sample-plugin", context.GetProperty("extensionId").GetString());
			Assert.Equal("1.2.3", context.GetProperty("extensionVersion").GetString());
			Assert.Equal("processFailed", context.GetProperty("errorKind").GetString());
			Assert.Equal(17, context.GetProperty("exitCode").GetInt32());
			Assert.DoesNotContain("synthetic-secret-marker", failure.GetRawText(), StringComparison.Ordinal);
			Assert.False(failure.TryGetProperty("exception", out _));
		}

		[Theory]
		[InlineData("missingHost", "MissingHost", null, "missingHost")]
		[InlineData("timeout", "Timeout", null, "timeout")]
		[InlineData("processFailed", "ProcessFailed", 17, "processFailed")]
		public async Task PostInstallVerificationFailureReportsBoundedSentryContext(string failureType, string expectedErrorKind, int? expectedExitCode, string expectedSentryErrorKind)
		{
			using SentryTestScope scope = new SentryTestScope();
			ScriptedProcessRunner runner = new ScriptedProcessRunner { WaitForQueryCancellation = failureType == "timeout" };
			runner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			// Install completes before the verification query fails.
			runner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			if (failureType == "missingHost")
			{
				runner.Results.Enqueue(new ToolExtensionProcessResult(-1, false, SecretDetail));
			}
			else if (failureType == "processFailed")
			{
				runner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", SecretDetail));
			}
			using ServiceProvider services = CreateServices(runner, scope.Sentry, failureType == "timeout" ? TimeSpan.FromMilliseconds(50) : null);

			ToolExtensionInstallResult result = await services.GetRequiredService<IToolExtensionManager>()
				.InstallAsync(CreateExtension(), CancellationToken.None)
				.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.False(result.Success);
			Assert.Equal(Enum.Parse<ToolboxTelemetryErrorKind>(expectedErrorKind, ignoreCase: false), result.ErrorKind);
			Assert.Equal(expectedExitCode, result.ExitCode);
			if (failureType != "timeout")
			{
				Assert.Contains("synthetic-secret-marker", result.Message, StringComparison.Ordinal);
			}
			await scope.FlushAsync();

			JsonElement failure = Assert.Single(scope.Transport.Events);
			JsonElement context = failure.GetProperty("contexts").GetProperty("toolExtension.install");
			Assert.Equal(expectedSentryErrorKind, context.GetProperty("errorKind").GetString());
			if (expectedExitCode.HasValue)
			{
				Assert.Equal(expectedExitCode.Value, context.GetProperty("exitCode").GetInt32());
			}
			else
			{
				Assert.False(context.TryGetProperty("exitCode", out _));
			}
			Assert.DoesNotContain("synthetic-secret-marker", failure.GetRawText(), StringComparison.Ordinal);
			Assert.False(failure.TryGetProperty("exception", out _));
		}

		[Fact]
		public async Task HostSetupFailureCreatesIssueWithoutSendingSetupUrl()
		{
			using SentryTestScope scope = new SentryTestScope();
			ScriptedProcessRunner runner = new ScriptedProcessRunner
			{
				OpenResult = new ToolExtensionProcessResult(-1, false, SecretDetail),
			};
			using ServiceProvider services = CreateServices(runner, scope.Sentry);
			ToolExtensionInstallResult result = await services.GetRequiredService<IToolExtensionManager>()
				.InstallHostAsync(CreateExtension(), CancellationToken.None);

			Assert.False(result.Success);
			await scope.FlushAsync();
			JsonElement failure = Assert.Single(scope.Transport.Events);
			Assert.Equal("toolExtension.installHost", failure.GetProperty("tags").GetProperty("operation").GetString());
			Assert.DoesNotContain("synthetic-secret-marker", failure.GetRawText(), StringComparison.Ordinal);
		}

		[Fact]
		public async Task MissingProviderReportsFailureWithUnsafeMetadataRedacted()
		{
			using SentryTestScope scope = new SentryTestScope();
			using ServiceProvider services = CreateServices(new ScriptedProcessRunner(), scope.Sentry);
			ToolExtensionInfo extension = CreateExtension() with
			{
				Host = "https://user:synthetic-secret-marker@example.invalid/",
				Id = @"C:\synthetic-secret-marker\plugin",
				Version = "version with synthetic-secret-marker",
			};
			ToolExtensionInstallResult result = await services.GetRequiredService<IToolExtensionManager>()
				.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.MissingHost, result.ErrorKind);
			await scope.FlushAsync();
			JsonElement failure = Assert.Single(scope.Transport.Events);
			Assert.DoesNotContain("synthetic-secret-marker", failure.GetRawText(), StringComparison.Ordinal);
			Assert.Equal("missingHost", failure.GetProperty("contexts").GetProperty("toolExtension.install").GetProperty("errorKind").GetString());
		}

		[Fact]
		public async Task ThrownActionFailureIsReportedOnceWithoutChangingTheException()
		{
			using SentryTestScope scope = new SentryTestScope();
			IOException expected = new IOException(SecretDetail);
			ScriptedProcessRunner runner = new ScriptedProcessRunner { Failure = expected };
			using ServiceProvider services = CreateServices(runner, scope.Sentry);

			IOException actual = await Assert.ThrowsAsync<IOException>(() => services.GetRequiredService<IToolExtensionManager>()
				.InstallAsync(CreateExtension(), CancellationToken.None));

			Assert.Same(expected, actual);
			await scope.FlushAsync();
			JsonElement failure = Assert.Single(scope.Transport.Events);
			Assert.Equal("io", failure.GetProperty("contexts").GetProperty("toolExtension.install").GetProperty("errorKind").GetString());
			Assert.DoesNotContain("synthetic-secret-marker", failure.GetRawText(), StringComparison.Ordinal);
		}

		[Fact]
		public async Task SuccessfulActionsAndRecurringQueryFailuresDoNotCreateIssues()
		{
			using SentryTestScope scope = new SentryTestScope();
			ScriptedProcessRunner runner = new ScriptedProcessRunner();
			runner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			runner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			runner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "[{\"id\":\"sample-plugin\",\"version\":\"1.2.3\"}]"));
			using ServiceProvider services = CreateServices(runner, scope.Sentry);
			IToolExtensionManager manager = services.GetRequiredService<IToolExtensionManager>();
			ToolExtensionInfo extension = CreateExtension();

			Assert.True((await manager.InstallAsync(extension, CancellationToken.None)).Success);
			Assert.True((await manager.UninstallAsync(extension, CancellationToken.None)).Success);
			Assert.True((await manager.InstallHostAsync(extension, CancellationToken.None)).Success);
			runner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", SecretDetail));
			Assert.Equal(ToolExtensionStateKind.Unknown, (await manager.GetStateAsync(extension, CancellationToken.None)).Kind);
			await scope.FlushAsync();

			Assert.Empty(scope.Transport.Events);
		}

		[Fact]
		public async Task CancellationPreservesTheTokenAndDoesNotCreateAnIssue()
		{
			using SentryTestScope scope = new SentryTestScope();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			OperationCanceledException expected = new OperationCanceledException(SecretDetail, cancellation.Token);
			ScriptedProcessRunner runner = new ScriptedProcessRunner { Failure = expected };
			using ServiceProvider services = CreateServices(runner, scope.Sentry);

			OperationCanceledException actual = await Assert.ThrowsAsync<OperationCanceledException>(() => services.GetRequiredService<IToolExtensionManager>()
				.InstallAsync(CreateExtension(), cancellation.Token));

			Assert.Same(expected, actual);
			Assert.Equal(cancellation.Token, runner.LastToken);
			await scope.FlushAsync();
			Assert.Empty(scope.Transport.Events);
		}

		[Fact]
		public async Task CancelledResultDoesNotCreateAnIssue()
		{
			using SentryTestScope scope = new SentryTestScope();
			CancelledResultProvider provider = new CancelledResultProvider();
			ToolExtensionManager manager = new ToolExtensionManager(new[] { provider }, new ScriptedProcessRunner(), ToolExtensionHostRegistry.Create(), scope.Sentry);

			ToolExtensionInstallResult result = await manager.InstallAsync(CreateExtension(), CancellationToken.None);

			Assert.Equal(ToolboxTelemetryErrorKind.Cancelled, result.ErrorKind);
			await scope.FlushAsync();
			Assert.Empty(scope.Transport.Events);
		}

		[Fact]
		public async Task DisabledAndDisposedOwnersCannotReportThroughAnotherActiveHub()
		{
			ToolboxSentry disposedOwner;
			using (SentryTestScope previous = new SentryTestScope())
			{
				disposedOwner = previous.Sentry;
			}
			using SentryTestScope scope = new SentryTestScope();
			foreach (ToolboxSentry owner in new[] { ToolboxSentry.Disabled, disposedOwner })
			{
				ScriptedProcessRunner runner = new ScriptedProcessRunner();
				runner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", SecretDetail));
				using ServiceProvider services = CreateServices(runner, owner);
				Assert.False((await services.GetRequiredService<IToolExtensionManager>().InstallAsync(CreateExtension(), CancellationToken.None)).Success);
			}
			await scope.FlushAsync();

			Assert.Empty(scope.Transport.Events);
		}

		[Fact]
		public async Task DroppedDiagnosticsCannotChangeTheActionResult()
		{
			using SentryTestScope scope = new SentryTestScope(configure: options => options.SetBeforeSend(_ => null));
			ScriptedProcessRunner runner = new ScriptedProcessRunner();
			runner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", SecretDetail));
			using ServiceProvider services = CreateServices(runner, scope.Sentry);

			ToolExtensionInstallResult result = await services.GetRequiredService<IToolExtensionManager>()
				.InstallAsync(CreateExtension(), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(17, result.ExitCode);
			Assert.Contains(SecretDetail, result.Message, StringComparison.Ordinal);
			await scope.FlushAsync();
			Assert.Empty(scope.Transport.Events);
		}

		const string SecretDetail = "https://user:synthetic-secret-marker@example.invalid/path?token=synthetic-secret-marker";

		static ToolExtensionInfo CreateExtension() => new ToolExtensionInfo
		{
			Host = "sample-host",
			Kind = "pluginPackage",
			Id = "sample-plugin",
			Version = "1.2.3",
			Management = "install",
		};

		static ServiceProvider CreateServices(ScriptedProcessRunner runner, ToolboxSentry sentry, TimeSpan? queryTimeout = null)
		{
			ToolExtensionHostInfo host = new ToolExtensionHostInfo
			{
				Host = "sample-host",
				SetupUrl = SecretDetail,
				Adapter = new ToolExtensionHostAdapterDeploySettings
				{
					Type = "command",
					SupportedKinds = new List<string> { "pluginPackage" },
					Commands = new List<ToolExtensionCommandCandidateDeploySettings> { new ToolExtensionCommandCandidateDeploySettings { FileName = "sample-host" } },
					InstallTargets = new List<ToolExtensionInstallTargetDeploySettings>
					{
						new ToolExtensionInstallTargetDeploySettings { Kind = "pluginPackage", Template = "$(id)" },
					},
					PreInstall = new List<ToolExtensionCommandDeploySettings>
					{
						new ToolExtensionCommandDeploySettings { Name = "Register marketplace", Arguments = new List<string> { "register" } },
					},
					Install = new ToolExtensionCommandDeploySettings { Name = "Install plugin", Arguments = new List<string> { "install", "$(installTarget)" } },
					Uninstall = new ToolExtensionCommandDeploySettings { Name = "Uninstall plugin", Arguments = new List<string> { "uninstall", "$(installTarget)" } },
					Query = new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "list" }, Parser = "jsonArray", IdTemplate = "$(id)", IdProperty = "id" },
				},
			};
			ServiceCollection services = new ServiceCollection();
			// Match the application's type registrations and existing process-owned diagnostics instance.
			services.AddSingleton(sentry);
			services.AddSingleton<IToolExtensionProcessRunner>(runner);
			services.AddSingleton<IToolExtensionInstallStateStore>(NullToolExtensionInstallStateStore.Instance);
			services.AddSingleton<IReadOnlyList<ToolExtensionHostInfo>>(new[] { host });
			services.AddSingleton(new ToolExtensionHostRegistry(new[] { host }));
			services.AddLogging();
			if (queryTimeout.HasValue)
			{
				services.AddSingleton<IToolExtensionProvider>(new ConfiguredToolExtensionProvider(
					runner,
					NullToolExtensionInstallStateStore.Instance,
					new[] { host },
					NullLogger<ConfiguredToolExtensionProvider>.Instance,
					TimeSpan.FromSeconds(30),
					queryTimeout.Value));
			}
			else
			{
				services.AddSingleton<IToolExtensionProvider, ConfiguredToolExtensionProvider>();
			}
			services.AddSingleton<IToolExtensionManager, ToolExtensionManager>();
			return services.BuildServiceProvider();
		}

		sealed class ScriptedProcessRunner : IToolExtensionProcessRunner
		{
			public Queue<ToolExtensionProcessResult> Results { get; } = new Queue<ToolExtensionProcessResult>();
			public ToolExtensionProcessResult OpenResult { get; init; } = new ToolExtensionProcessResult(0, true, null);
			public Exception? Failure { get; init; }
			public bool WaitForQueryCancellation { get; init; }
			public int RunCount { get; private set; }
			public CancellationToken LastToken { get; private set; }

			public async Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken)
			{
				RunCount++;
				LastToken = cancellationToken;
				if (Failure != null)
				{
					throw Failure;
				}
				if (WaitForQueryCancellation && arguments.Count == 1 && arguments[0] == "list")
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				return Results.Count > 0 ? Results.Dequeue() : new ToolExtensionProcessResult(0, true, null, "[]");
			}

			public Task<ToolExtensionProcessResult> OpenUrlAsync(string url, CancellationToken cancellationToken) => Task.FromResult(OpenResult);
		}

		sealed class CancelledResultProvider : IToolExtensionProvider
		{
			public bool CanInstall(ToolExtensionInfo extension) => true;
			public bool CanUninstall(ToolExtensionInfo extension) => true;
			public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(ToolExtensionState.NotInstalled);
			public void InvalidateStateCache()
			{
			}
			public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
				=> Task.FromResult(new ToolExtensionInstallResult(false, SecretDetail) { ErrorKind = ToolboxTelemetryErrorKind.Cancelled });
			public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => InstallAsync(extension, cancellationToken);
		}
	}
}
