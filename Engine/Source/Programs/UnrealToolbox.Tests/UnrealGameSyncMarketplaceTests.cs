// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public class UnrealGameSyncMarketplaceTests : IDisposable
	{
		sealed class FakeUnrealGameSyncInterop : UnrealGameSyncInterop
		{
			readonly int _listExitCode;
			public string ListOutput { get; set; }

			public FileNotFoundException? ListFailure { get; set; }
			public int UpdateCheckCount { get; private set; }
			public int UpdateExitCode { get; set; }
			public string UpdateOutput { get; set; } = String.Empty;
			public bool HangUpdateCheck { get; set; }
			public TimeSpan CommandTimeout { get; set; } = TimeSpan.FromMilliseconds(25);
			internal override TimeSpan DiscoveryTimeout => CommandTimeout;

			public FakeUnrealGameSyncInterop(int listExitCode = 0, string? listOutput = null)
				: base(NullLogger<UnrealGameSyncInterop>.Instance)
			{
				_listExitCode = listExitCode;
				ListOutput = listOutput ?? String.Empty;
				UgsExe = OperatingSystem.IsWindows() ? "ugs.exe" : "ugs";
			}

			internal override async Task<(int ExitCode, string Output, string ErrorOutput)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (ListFailure != null)
				{
					throw ListFailure;
				}
				if (arguments == "tools -List -CheckAvailableUpdates")
				{
					UpdateCheckCount++;
					if (HangUpdateCheck)
					{
						await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
					}
					return (_listExitCode != 0 ? _listExitCode : UpdateExitCode, ListOutput + "\n" + UpdateOutput, String.Empty);
				}
				int exitCode = arguments == "tools -List" ? _listExitCode : 0;
				string output = arguments == "tools -List" ? ListOutput : String.Empty;
				return (exitCode, output, String.Empty);
			}
		}

		sealed class HangingUnrealGameSyncInterop : UnrealGameSyncInterop
		{
			public HangingUnrealGameSyncInterop(TimeSpan discoveryTimeout)
				: base(NullLogger<UnrealGameSyncInterop>.Instance)
			{
				DiscoveryTimeout = discoveryTimeout;
			}

			internal override TimeSpan DiscoveryTimeout { get; }

			internal override async Task<(int ExitCode, string Output, string ErrorOutput)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
			{
				if (arguments == "tools -List" || arguments == "tools -List -CheckAvailableUpdates")
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				return (0, String.Empty, String.Empty);
			}
		}

		sealed class WarningLogger : ILogger<UnrealGameSyncMarketplace>
		{
			public ConcurrentQueue<string> Warnings { get; } = new ConcurrentQueue<string>();
			public TaskCompletionSource FirstWarning { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Warning)
				{
					Warnings.Enqueue(formatter(state, exception));
					FirstWarning.TrySetResult();
				}
			}
		}

		readonly DirectoryReference _tempRoot = new DirectoryReference(Path.Combine(TestDirectories.GetTempPath(), "UnrealToolbox.Tests", nameof(UnrealGameSyncMarketplaceTests), Guid.NewGuid().ToString("N")));

		public void Dispose()
		{
			if (DirectoryReference.Exists(_tempRoot))
			{
				Directory.Delete(_tempRoot.FullName, recursive: true);
			}
		}

		[Fact]
		public async Task InstalledIdSnapshotIsUnknownUntilSuccessAndRetainedAcrossFailures()
		{
			FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: "bb58deca-a8a7-498d-9bf7-97e44fa1b8f9\tExampleTool\tTrue\tHorde CLI");
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			Assert.Null(marketplace.LastAuthoritativeInstalledToolIds);

			await marketplace.GetToolsAsync(CancellationToken.None);
			IReadOnlySet<ToolId> installed = Assert.IsAssignableFrom<IReadOnlySet<ToolId>>(marketplace.LastAuthoritativeInstalledToolIds);
			Assert.Contains(new ToolId("exampletool"), installed);

			interop.ListOutput = String.Empty;
			interop.UpdateExitCode = 1;
			await marketplace.GetToolsAsync(CancellationToken.None);
			Assert.False(marketplace.LastRefreshWasAuthoritative);
			Assert.Same(installed, marketplace.LastAuthoritativeInstalledToolIds);

			interop.UpdateExitCode = 0;
			await marketplace.GetToolsAsync(CancellationToken.None);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
			Assert.Empty(Assert.IsAssignableFrom<IReadOnlySet<ToolId>>(marketplace.LastAuthoritativeInstalledToolIds));
		}

		// Migration and card hiding act on these mappings, so a failed refresh must not erase or invent them.
		[Fact]
		public async Task ToolboxMappingsAreUnknownUntilSuccessRetainedAcrossFailuresAndInvalidOnesLoggedOnce()
		{
			const string MappedRow = "bb58deca-a8a7-498d-9bf7-97e44fa1b8f9\tExampleTool\tTrue\tHorde CLI\t\texample-tool\tHorde\t\t";
			const string InvalidRow = "3f0c9a2e-6d41-4b8e-a7c5-2e9d81b4f607\tExtraTool\tTrue\tExtra Tool\t\textra-tool\tPerforce\t\t";
			FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: MappedRow + "\n" + InvalidRow);
			WarningLogger logger = new WarningLogger();
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop, logger);
			Assert.Null(marketplace.LastAuthoritativeToolboxMappings);

			await marketplace.GetToolsAsync(CancellationToken.None);
			IReadOnlyList<ToolMigrationEntry> mappings = Assert.IsAssignableFrom<IReadOnlyList<ToolMigrationEntry>>(marketplace.LastAuthoritativeToolboxMappings);
			ToolMigrationEntry mapping = Assert.Single(mappings);
			Assert.Equal(new ToolId("exampletool"), mapping.UgsToolId);
			Assert.Equal(new ToolId("example-tool"), mapping.TargetToolId);
			Assert.Single(logger.Warnings, warning => warning.Contains("extratool", StringComparison.Ordinal));

			interop.ListOutput = String.Empty;
			interop.UpdateExitCode = 1;
			await marketplace.GetToolsAsync(CancellationToken.None);
			Assert.Same(mappings, marketplace.LastAuthoritativeToolboxMappings);

			interop.ListOutput = MappedRow + "\n" + InvalidRow;
			interop.UpdateExitCode = 0;
			await marketplace.GetToolsAsync(CancellationToken.None);
			Assert.Single(logger.Warnings, warning => warning.Contains("extratool", StringComparison.Ordinal));

			interop.ListOutput = "bb58deca-a8a7-498d-9bf7-97e44fa1b8f9\tExampleTool\tTrue\tHorde CLI\t";
			await marketplace.GetToolsAsync(CancellationToken.None);
			Assert.Empty(Assert.IsAssignableFrom<IReadOnlyList<ToolMigrationEntry>>(marketplace.LastAuthoritativeToolboxMappings));
		}

		UnrealGameSyncMarketplace CreateMarketplace(UnrealGameSyncInterop interop, ILogger<UnrealGameSyncMarketplace>? logger = null, ToolboxSentry? sentry = null)
			=> new UnrealGameSyncMarketplace(
				new UnrealGameSyncMarketplaceDeploySettings(),
				interop,
				FileReference.Combine(_tempRoot, "UnrealGameSyncMarketplace.json"),
				logger ?? NullLogger<UnrealGameSyncMarketplace>.Instance, sentry);

		ToolCatalog CreateCatalog(IToolMarketplace marketplace)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null,
				FileReference.Combine(_tempRoot, "Tools.json"), DirectoryReference.Combine(_tempRoot, "Tools"));
		}

		static void SeedCachedTool(UnrealGameSyncMarketplace marketplace)
		{
			FieldInfo cachedToolsField = typeof(UnrealGameSyncMarketplace).GetField("_cachedTools", BindingFlags.Instance | BindingFlags.NonPublic)!;
			ParsedToolInfo cachedTool = new ParsedToolInfo(
				new ToolId("cached-ugs-tool"),
				new Guid("11111111-1111-1111-1111-111111111111"),
				"Cached UGS Tool",
				"Cached before the current discovery attempt",
				true,
				Array.Empty<string>());
			cachedToolsField.SetValue(marketplace, new List<ParsedToolInfo> { cachedTool });
		}

		[Theory]
		[InlineData(0, "", false, ToolCatalogRefreshResult.Success)]
		[InlineData(1, "", false, ToolCatalogRefreshResult.Failed)]
		[InlineData(0, "Error while polling Horde for available tools: unavailable", false, ToolCatalogRefreshResult.Failed)]
		[InlineData(0, "Error while polling Perforce for available tools: unavailable", false, ToolCatalogRefreshResult.Failed)]
		[InlineData(0, "", true, ToolCatalogRefreshResult.Failed)]
		public async Task ManualRefreshRequiresSuccessfulVersionCheck(int exitCode, string output, bool hang, ToolCatalogRefreshResult expected)
		{
			SynchronizationContext? previousContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
			try
			{
				FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: "11111111-1111-1111-1111-111111111111\tInstalledTool\tTrue\tInstalled tool");
				await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
				await using ToolCatalog catalog = CreateCatalog(marketplace);
				catalog.AutoUpdate = false;
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5));

				interop.UpdateExitCode = exitCode;
				interop.UpdateOutput = output;
				interop.HangUpdateCheck = hang;
				Assert.Equal(expected, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				// A failed combined command retains the previous inventory without claiming it is fresh.
				Assert.Equal(expected == ToolCatalogRefreshResult.Success, marketplace.LastRefreshWasAuthoritative);
				catalog.UpdateMainThread();
				Assert.Equal("InstalledTool", Assert.Single(((IToolCatalog)catalog).Items).Name);

				interop.UpdateExitCode = 0;
				interop.UpdateOutput = String.Empty;
				interop.HangUpdateCheck = false;
				Assert.Equal(ToolCatalogRefreshResult.Success, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousContext);
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task DiscoveryTimeoutReportsHandledErrorWithFallbackContext(bool tracingEnabled, bool hasCachedInventory)
		{
			using SentryTestScope scope = new SentryTestScope(tracingEnabled);
			FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop { HangUpdateCheck = true };
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop, sentry: scope.Sentry);
			if (hasCachedInventory)
			{
				SeedCachedTool(marketplace);
			}

			IReadOnlyList<MarketplaceTool> tools;
			using (scope.Sentry.StartOperation("test.refresh"))
			{
				tools = await marketplace.GetToolsAsync(CancellationToken.None);
			}

			Assert.Equal(1, interop.UpdateCheckCount);
			Assert.False(marketplace.LastRefreshWasAuthoritative);
			Assert.Equal(ToolCatalogRefreshResult.Failed, marketplace.LastRefreshResult);
			if (hasCachedInventory)
			{
				MarketplaceTool cached = Assert.Single(tools);
				Assert.Equal(new ToolId("cached-ugs-tool"), cached.Id);
				Assert.NotNull(cached.CurrentDeployment);
			}
			else
			{
				Assert.Empty(tools);
			}

			await scope.FlushAsync();
			JsonElement payload = Assert.Single(scope.Transport.Events);
			Assert.Equal("ugs.discovery", payload.GetProperty("tags").GetProperty("operation").GetString());
			JsonElement exception = Assert.Single(payload.GetProperty("exception").GetProperty("values").EnumerateArray());
			Assert.EndsWith(nameof(TimeoutException), exception.GetProperty("type").GetString(), StringComparison.Ordinal);
			Assert.True(exception.GetProperty("mechanism").GetProperty("handled").GetBoolean());
			Assert.Contains("RunDiscoveryCommandAsync", exception.GetProperty("stacktrace").GetRawText(), StringComparison.Ordinal);
			JsonElement context = payload.GetProperty("contexts").GetProperty("ugs.discovery");
			Assert.Equal("tools -List -CheckAvailableUpdates", context.GetProperty("command").GetString());
			Assert.True(context.GetProperty("elapsed_ms").GetDouble() > 0);
			Assert.Equal(interop.DiscoveryTimeout.TotalMilliseconds, context.GetProperty("timeout_ms").GetDouble());
			Assert.Equal(hasCachedInventory ? 1 : 0, context.GetProperty("cached_inventory_count").GetInt32());
			Assert.Equal(hasCachedInventory ? "cached_inventory" : "no_cached_inventory", context.GetProperty("fallback").GetString());
			Assert.Empty(scope.Transport.Logs);
			if (tracingEnabled)
			{
				JsonElement transaction = Assert.Single(scope.Transport.Transactions);
				Assert.Equal(transaction.GetProperty("contexts").GetProperty("trace").GetProperty("trace_id").GetString(),
					payload.GetProperty("contexts").GetProperty("trace").GetProperty("trace_id").GetString());
			}
			else
			{
				Assert.Empty(scope.Transport.Transactions);
			}
		}

		[Fact]
		public async Task CombinedDiscoveryKeepsCurrentToolsCurrentAndFindsAvailableUpdates()
		{
			using SentryTestScope scope = new SentryTestScope(tracingEnabled: false);
			FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput:
				"11111111-1111-1111-1111-111111111111\tCurrentTool\tTrue\tAlready current\n"
				+ "22222222-2222-2222-2222-222222222222\tOlderTool\tTrue\tNeeds update")
			{
				UpdateOutput = "22222222-2222-2222-2222-222222222222\tOlderTool\tUpdate available"
			};
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop, sentry: scope.Sentry);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Equal(1, interop.UpdateCheckCount);
			Assert.Equal(2, tools.Count);
			MarketplaceTool current = tools.Single(tool => tool.Name == "CurrentTool");
			MarketplaceTool older = tools.Single(tool => tool.Name == "OlderTool");
			Assert.Equal(current.CurrentDeployment!.Id, current.LatestDeployment!.Id);
			Assert.NotEqual(older.CurrentDeployment!.Id, older.LatestDeployment!.Id);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
			Assert.Equal(ToolCatalogRefreshResult.Success, marketplace.LastRefreshResult);
			await scope.FlushAsync();
			Assert.Empty(scope.Transport.Events);
		}

		[Fact]
		public async Task UpdateCheckCancellationIsNotReportedAsRefreshFailure()
		{
			using SentryTestScope scope = new SentryTestScope(tracingEnabled: false);
			FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop { HangUpdateCheck = true, CommandTimeout = Timeout.InfiniteTimeSpan };
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop, sentry: scope.Sentry);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			Task<IReadOnlyList<MarketplaceTool>> refresh = marketplace.GetToolsAsync(cancellationSource.Token);
			Assert.False(refresh.IsCompleted);
			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => refresh);
			await scope.FlushAsync();
			Assert.Empty(scope.Transport.Events);
		}

		[Fact]
		public async Task MissingCliRetainsInstalledToolsSkipsUpdateCheckAndWarnsOnceUntilRecovery()
		{
			using SentryTestScope scope = new SentryTestScope(tracingEnabled: false);
			FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: "11111111-1111-1111-1111-111111111111\tInstalledTool\tTrue\tInstalled tool")
			{
				ListFailure = new FileNotFoundException("UGS CLI missing"),
			};
			WarningLogger logger = new WarningLogger();
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop, logger, scope.Sentry);
			SeedCachedTool(marketplace);
			await logger.FirstWarning.Task.WaitAsync(TimeSpan.FromSeconds(5));

			for (int attempt = 0; attempt < 2; attempt++)
			{
				MarketplaceTool cachedTool = Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None));
				Assert.Equal(new ToolId("cached-ugs-tool"), cachedTool.Id);
				Assert.NotNull(cachedTool.CurrentDeployment);
				Assert.True(marketplace.IsConfigured);
				Assert.False(marketplace.LastRefreshWasAuthoritative);
				Assert.Equal(ToolCatalogRefreshResult.Failed, marketplace.LastRefreshResult);
			}
			Assert.Equal(0, interop.UpdateCheckCount);
			Assert.Contains("Cached installed tools are retained", Assert.Single(logger.Warnings));

			// An installed or restored CLI can recover on the next refresh without restarting Toolbox.
			interop.ListFailure = null;
			Assert.Equal("InstalledTool", Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None)).Name);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
			Assert.Equal(ToolCatalogRefreshResult.Success, marketplace.LastRefreshResult);
			Assert.Equal(1, interop.UpdateCheckCount);

			interop.ListFailure = new FileNotFoundException("UGS CLI removed again");
			Assert.Equal("InstalledTool", Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None)).Name);
			Assert.Equal(ToolCatalogRefreshResult.Failed, marketplace.LastRefreshResult);
			Assert.Equal(2, logger.Warnings.Count);
			Assert.Equal(1, interop.UpdateCheckCount);
			await scope.FlushAsync();
			Assert.Empty(scope.Transport.Events);
		}

		[Fact]
		public async Task MissingCliPreservesPersistedInstalledCardAcrossRefreshAndRestart()
		{
			ToolId toolId = new ToolId("persisted-ugs-tool");
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(FileReference.Combine(_tempRoot, "Tools.json"), JsonSerializer.Serialize(new
			{
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Installed UGS Tool",
						current = new { id = "000000000000000000000001", version = "11111111-1111-1111-1111-111111111111" },
						sourceKind = ToolSourceKind.UnrealGameSync,
						sourceDetail = "UnrealGameSync",
					}
				}
			}));

			SynchronizationContext? previousContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
			try
			{
				for (int restart = 0; restart < 2; restart++)
				{
					// Each new marketplace starts without an in-memory inventory and encounters a real process-start failure.
					UnrealGameSyncInterop interop = new UnrealGameSyncInterop(NullLogger<UnrealGameSyncInterop>.Instance)
					{
						UgsExe = Path.Combine(_tempRoot.FullName, "missing-ugs.exe"),
					};
					await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
					await using ToolCatalog catalog = CreateCatalog(marketplace);
					catalog.AutoUpdate = false;
					catalog.Start();
					await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5));

					Assert.Equal(ToolCatalogRefreshResult.Failed, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
					Assert.False(marketplace.LastRefreshWasAuthoritative);
					catalog.UpdateMainThread();
					IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
					Assert.Equal(toolId, item.Id);
					Assert.NotNull(item.Current);
				}
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousContext);
			}
		}

		[Fact]
		public async Task FailedDiscoveryPreservesCachedToolsAndIsNonAuthoritative()
		{
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listExitCode: 1);
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			SeedCachedTool(marketplace);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Single(tools);
			IToolMarketplaceRefreshState refreshState = Assert.IsAssignableFrom<IToolMarketplaceRefreshState>(marketplace);
			Assert.False(refreshState.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task TimedOutDiscoveryPreservesCachedToolsAndIsNonAuthoritative()
		{
			UnrealGameSyncInterop interop = new HangingUnrealGameSyncInterop(TimeSpan.FromMilliseconds(25.0));
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			SeedCachedTool(marketplace);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Single(tools);
			IToolMarketplaceRefreshState refreshState = Assert.IsAssignableFrom<IToolMarketplaceRefreshState>(marketplace);
			Assert.False(refreshState.LastRefreshWasAuthoritative);
		}

		[Theory]
		[InlineData("Perforce", false)]
		[InlineData("Horde", false)]
		[InlineData("Perforce", true)]
		[InlineData("Horde", true)]
		public async Task ZeroExitBackendFailurePreservesCachedInventory(string backend, bool includesPartialResults)
		{
			// UGS can print a backend error and still exit zero. Neither empty nor partial output is authoritative.
			string output = $"Retrieving tools information, please wait.\nError while polling {backend} for available tools: unavailable\nAvailable Tools:\n"
				+ "Id\tName\tEnabled\tDescription\tDependencies\n";
			if (includesPartialResults)
			{
				output += "22222222-2222-2222-2222-222222222222\tPartialTool\tTrue\tIncomplete inventory\t\n";
			}
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(new FakeUnrealGameSyncInterop(listOutput: output));
			SeedCachedTool(marketplace);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Equal(new ToolId("cached-ugs-tool"), Assert.Single(tools).Id);
			Assert.False(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task BackendErrorWordsInToolDescriptionDoNotInvalidateDiscovery()
		{
			string output = "11111111-1111-1111-1111-111111111111\tLogViewer\tTrue\tExplains Error while polling Horde for available tools: failures\t";
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(new FakeUnrealGameSyncInterop(listOutput: output));

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Single(tools);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task DiscoveredUgsUninstallResolvesThePlatformExecutable()
		{
			// The installed UGS bundle can contain both an extensionless ELF binary and the Windows executable.
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(FileReference.Combine(_tempRoot, "ugs"), "non-Windows executable fixture");
			FileReference.WriteAllText(FileReference.Combine(_tempRoot, "ugs.exe"), "Windows executable fixture");
			string output = "11111111-1111-1111-1111-111111111111\tInstalledTool\tTrue\tAlready installed\t";
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(new FakeUnrealGameSyncInterop(listOutput: output));

			MarketplaceTool tool = Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None));
			ToolCommand command = Assert.IsType<ToolCommand>(Assert.IsType<CurrentToolDeploymentInfo>(tool.CurrentDeployment).Config.UninstallCommand);
			string expectedName = OperatingSystem.IsWindows() ? "ugs.exe" : "ugs";

			Assert.Equal(expectedName, command.FileName);
			Assert.Equal(Path.Combine(_tempRoot.FullName, expectedName), ToolCommand.ResolveExecutablePath(_tempRoot.FullName, _tempRoot.FullName, command.FileName));
		}

		[Fact]
		public async Task DiscoveredUninstallUsesTheSameExplicitCliAsDiscoveryAndInstallation()
		{
			string executable = Path.Combine(_tempRoot.FullName, "custom-ugs.exe");
			FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: "11111111-1111-1111-1111-111111111111\tInstalledTool\tTrue\tAlready installed") { UgsExe = executable };
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);

			MarketplaceTool tool = Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None));

			Assert.Equal(executable, Assert.IsType<ToolCommand>(Assert.IsType<CurrentToolDeploymentInfo>(tool.CurrentDeployment).Config.UninstallCommand).FileName);
		}

		[Fact]
		public async Task SuccessfulEmptyDiscoveryClearsCachedToolsAndIsAuthoritative()
		{
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop();
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			SeedCachedTool(marketplace);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			IToolMarketplaceRefreshState refreshState = Assert.IsAssignableFrom<IToolMarketplaceRefreshState>(marketplace);
			Assert.True(refreshState.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task DiscoveryReturnsOnlyToolsAlreadyInstalledThroughUnrealGameSync()
		{
			string output = "11111111-1111-1111-1111-111111111111\tInstalledTool\tTrue\tAlready installed\n"
				+ "22222222-2222-2222-2222-222222222222\tAvailableTool\tFalse\tNot installed";
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: output);
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			MarketplaceTool installedTool = Assert.Single(tools);
			Assert.Equal("InstalledTool", installedTool.Name);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(installedTool.CurrentDeployment);
			Assert.Null(current.Dir);
			Assert.NotNull(current.Config.UninstallCommand);
			Assert.False(Directory.Exists(Path.Combine(_tempRoot.FullName, "Tools")));
		}

		[Fact]
		public async Task DiscoveryWithOnlyAvailableToolsReturnsAuthoritativeEmptySnapshot()
		{
			string output = "22222222-2222-2222-2222-222222222222\tAvailableTool\tFalse\tNot installed";
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: output);
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Theory]
		[InlineData(1, false)]
		[InlineData(0, false)]
		public async Task CatalogNeverShowsCachedUninstalledUnrealGameSyncTools(int listExitCode, bool expectedPresent)
		{
			// Cached uninstalled UGS tools must remain hidden even when discovery fails or the item was pinned.
			ToolId toolId = new ToolId("cached-pinned-ugs-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listExitCode);
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.SetMarketplaceTools(new[] { new MarketplaceTool(toolId, "Cached UGS Tool", "Cached before refresh", null, null, source) });
			catalog.UpdateMainThread();
			catalog.SetPinned(toolId, true);
			catalog.UpdateMainThread();

			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5));
			catalog.UpdateMainThread();

			Assert.Equal(expectedPresent, ((IToolCatalog)catalog).Items.Any(item => item.Id == toolId));
		}

		[Fact]
		public async Task DiscoveryCancellationIsNotSwallowed()
		{
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop();
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => marketplace.GetToolsAsync(cancellationSource.Token));
		}

		[Fact]
		public async Task DiscoveryCancellationDuringCommandIsNotReportedAsTimeout()
		{
			// Caller cancellation must not race the separate discovery timeout.
			UnrealGameSyncInterop interop = new HangingUnrealGameSyncInterop(Timeout.InfiniteTimeSpan);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			Task<List<ParsedToolInfo>> discoveryTask = interop.ListToolsAsync(cancellationSource.Token);
			Assert.False(discoveryTask.IsCompleted);
			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => discoveryTask);
		}
	}
}
