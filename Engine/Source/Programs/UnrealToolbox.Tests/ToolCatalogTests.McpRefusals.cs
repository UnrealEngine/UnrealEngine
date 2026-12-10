// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		sealed class LevelCapturingLogger : ILogger<ToolCatalog>
		{
			readonly List<(LogLevel Level, string Message, Exception? Exception)> _entries = new List<(LogLevel Level, string Message, Exception? Exception)>();

			public IReadOnlyList<(LogLevel Level, string Message, Exception? Exception)> Entries
			{
				get
				{
					lock (_entries)
					{
						return _entries.ToArray();
					}
				}
			}

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				lock (_entries)
				{
					_entries.Add((logLevel, formatter(state, exception), exception));
				}
			}
		}

		static object GetCatalogItemObject(ToolCatalog catalog, ToolId toolId)
		{
			FieldInfo itemsField = typeof(ToolCatalog).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!;
			object items = itemsField.GetValue(catalog)!;
			return items.GetType().GetProperty("Item")!.GetValue(items, new object[] { toolId })!;
		}

		static object CreateMcpOperationContext()
		{
			Type contextType = typeof(ToolCatalog).GetNestedType("ToolOperationContext", BindingFlags.NonPublic)!;
			object context = Activator.CreateInstance(contextType)!;
			contextType.GetProperty("RequestedByMcp")!.SetValue(context, true);
			return context;
		}

		static Task InvokeCatalogAsync(ToolCatalog catalog, string methodName, params object?[] arguments)
			=> Assert.IsAssignableFrom<Task>(typeof(ToolCatalog).GetMethod(methodName, BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(catalog, arguments));

		// A refusal is an expected outcome. It is not logged as an error, and telemetry reports it as refused rather than failed. Only a missing MSI hash
		// reaches Sentry, once per tool and session, because it can mean a source stopped supplying hashes. MCP and msiexec refusals stay out of it.
		[Theory]
		[InlineData("mcp")]
		[InlineData("unhashed")]
		[InlineData("msiexec")]
		public async Task RefusalsStayOutOfErrorLogsAndAreReportedAsRefused(string refusal)
		{
			using SentryTestScope sentry = new SentryTestScope();
			ToolId toolId = new ToolId("launchit-refusal-reporting");
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			CapturingTelemetry telemetry = new CapturingTelemetry("refusal-reporting");
			LevelCapturingLogger logger = new LevelCapturingLogger();
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				(FileReference _, out string code) =>
				{
					code = ManifestProductCode;
					return true;
				},
				code => code == ManifestProductCode && Volatile.Read(ref runnerCalls) > 0,
				() => true,
				() => TestSystemMsiExecPath,
				telemetry: telemetry, sentry: sentry.Sentry, logger: logger, processRunner: processRunner);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = refusal switch
			{
				"mcp" => MakeHashedMsiDeployment("000000000000000000000320", directory => WriteLaunchItPackage(directory, legacyMsi: false)),
				"msiexec" => MakeMarketplaceDeployment("000000000000000000000320", "1.0.0", directory =>
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"msiexec","arguments":["/i","package.msi"]}}""")),
				_ => new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000320")), "1.0.0")
				{
					ExtractAsync = (directory, _) =>
					{
						WriteLaunchItPackage(directory, legacyMsi: false);
						return Task.CompletedTask;
					},
				},
			};
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: deployment, source: s_verifiedArchiveSource));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			// Two attempts, so the Sentry limit for a missing hash is exercised too.
			for (int attempt = 0; attempt < 2; attempt++)
			{
				if (refusal == "mcp")
				{
					item.InstallFromMcp();
				}
				else
				{
					item.Install();
				}
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
			}

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Null(processRunner.AwaitableLaunch);
			Assert.True(item.Pending?.Failed);
			Assert.False(item.Pending?.ShowLogLink);
			IReadOnlyList<ToolboxTelemetryEvent> completed = GetCompletionEvents(telemetry).ToArray();
			Assert.Equal(2, completed.Count);
			foreach (ToolboxTelemetryEvent attempt in completed)
			{
				Assert.Equal(refusal switch { "mcp" => "mcpInstallerRefused", "msiexec" => "invalidManifest", _ => "msiHashUnavailable" }, attempt.Properties["errorKind"]);
				Assert.Equal(false, attempt.Properties["success"]);
				Assert.Equal(true, attempt.Properties["refused"]);
				Assert.False(attempt.Properties.ContainsKey("failureStage"));
			}
			Assert.DoesNotContain(logger.Entries, entry => entry.Level >= LogLevel.Error);
			Assert.Contains(logger.Entries, entry => entry.Level == (refusal == "mcp" ? LogLevel.Information : LogLevel.Warning) && entry.Message.StartsWith("Refused", StringComparison.Ordinal) && entry.Exception == null);
			await sentry.FlushAsync();
			if (refusal == "unhashed")
			{
				Assert.Single(sentry.Transport.Events);
			}
			else
			{
				Assert.Empty(sentry.Transport.Events);
			}
			Assert.DoesNotContain(sentry.Transport.Transactions, transaction => transaction.GetProperty("contexts").GetProperty("trace").GetProperty("status").GetString() == "internal_error");
		}

		// Toolbox remembers an MCP refusal for the deployment, so an agent is told up front instead of downloading the same package again.
		// It is kept in memory only, and a newer release is not covered by it.
		[Fact]
		public async Task McpRefusalIsRememberedForTheRefusedDeploymentOnly()
		{
			ToolId toolId = new ToolId("launchit-remembered-refusal");
			int extractions = 0;
			ToolCatalog Create() => CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("An MCP request must not run msiexec."),
				(FileReference _, out string code) =>
				{
					code = ManifestProductCode;
					return true;
				},
				_ => false,
				() => true,
				() => TestSystemMsiExecPath);
			MarketplaceToolDeployment refused = MakeHashedMsiDeployment("000000000000000000000321", directory =>
			{
				Interlocked.Increment(ref extractions);
				WriteLaunchItPackage(directory, legacyMsi: false);
			});
			await using (ToolCatalog catalog = Create())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: refused, source: s_verifiedArchiveSource));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.False(item.RunsWindowsInstallerOrElevates);

				item.InstallFromMcp();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();

				Assert.Equal(1, Volatile.Read(ref extractions));
				Assert.True(item.RunsWindowsInstallerOrElevates);

				ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: MakeHashedMsiDeployment("000000000000000000000322", directory => WriteLaunchItPackage(directory, legacyMsi: false)), source: s_verifiedArchiveSource));
				Assert.False(item.RunsWindowsInstallerOrElevates);
			}

			// A restart forgets the refusal.
			await using ToolCatalog restarted = Create();
			restarted.AutoUpdate = false;
			ApplyAndFlush(restarted, MakeTool(toolId, "LaunchIt", latest: refused, source: s_verifiedArchiveSource));
			Assert.False(Assert.Single(((IToolCatalog)restarted).Items).RunsWindowsInstallerOrElevates);
		}

		// The direct entry points refuse an MCP context too, so a path that skips the earlier decision still starts no installer.
		[Fact]
		public async Task MsiCheckpointsRefuseAnMcpContextWhenCalledDirectly()
		{
			ToolId toolId = new ToolId("launchit-mcp-checkpoints");
			List<string> operations = new List<string>();
			bool installed = false;
			MsiCommandRunner runner = (_, start, _) =>
			{
				lock (operations)
				{
					operations.Add(start.ArgumentList[0]);
				}
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				(FileReference _, out string code) =>
				{
					code = ManifestProductCode;
					return true;
				},
				code => code == ManifestProductCode && Volatile.Read(ref installed),
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: MakeHashedMsiDeployment("000000000000000000000323", directory => WriteLaunchItPackage(directory, legacyMsi: false)), source: s_verifiedArchiveSource));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			DirectoryReference toolDir = current.Dir!;
			object catalogItem = GetCatalogItemObject(catalog, toolId);
			MsiInstallerDeclaration declaration = Assert.IsType<MsiInstallerDeclaration>(MsiInstallerManifest.LoadForRuntimeIfPresent(FileReference.Combine(toolDir, "Toolbox.json"), toolDir));
			ProcessStartInfo removal = new ProcessStartInfo(TestSystemMsiExecPath) { ArgumentList = { "/x", $"{{{ManifestProductCode}}}" } };

			await Assert.ThrowsAsync<ToolCatalog.McpInstallerRefusedException>(() => InvokeCatalogAsync(catalog, "InstallManifestMsiAsync",
				catalogItem, toolDir, new ToolDeploymentInfo(current.Id, current.Version), declaration, ToolboxTelemetryInstallKind.Msi, CreateMcpOperationContext(), null, CancellationToken.None));
			await Assert.ThrowsAsync<ToolCatalog.McpInstallerRefusedException>(() => InvokeCatalogAsync(catalog, "UninstallManifestMsiAsync",
				catalogItem, current, CreateMcpOperationContext(), CancellationToken.None));
			await Assert.ThrowsAsync<ToolCatalog.McpInstallerRefusedException>(() => InvokeCatalogAsync(catalog, "RunMsiCommandWithSemaphoreHeldAsync",
				catalogItem, new PendingToolDeploymentInfo(false, "Running installer...", current), removal, CreateMcpOperationContext(), CancellationToken.None));
			catalog.UpdateMainThread();

			Assert.Equal(new[] { "/I" }, operations);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Null(item.Pending);
		}

		// Repair is not offered through MCP, but its operation carries the origin so the shared checkpoint can still refuse it.
		[Fact]
		public async Task RepairCarriesItsOriginToTheMsiCheckpoint()
		{
			int repairs = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, start, _) =>
			{
				if (start.ArgumentList[0] == "/favums")
				{
					Interlocked.Increment(ref repairs);
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			Assert.True(item.CanRepair);

			typeof(ToolCatalog).GetMethod("QueueMsiRepair", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(catalog, new object[] { GetCatalogItemObject(catalog, item.Id), true });
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref repairs));
			Assert.Equal($"Repair unavailable: {ToolCatalog.McpInstallerRefusedException.RefusalMessage}", item.Pending?.Message);
			Assert.Null(item.LifecycleError);
			using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				Assert.False(saved.RootElement.GetProperty("items")[0].TryGetProperty("msiLifecycleIntent", out _));
			}

			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			Assert.Equal(1, Volatile.Read(ref repairs));
		}

		// An agent's refresh can find a newer release, but only a Toolbox pass, such as the timer's, starts the automatic update.
		[Fact]
		public async Task McpRefreshStartsNoAutomaticUpdate()
		{
			ToolId toolId = new ToolId("mcp-refresh-auto-update");
			int extractions = 0;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000324", "2.0", _ => Interlocked.Increment(ref extractions));
			await using ToolCatalog catalog = CreateCatalog(new ImmediateMarketplace(MakeTool(toolId, "Auto Update", current: MakeCurrent("1.0"), latest: latest)));
			catalog.AutoUpdate = false;
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.AutoUpdate = true;

			Assert.Equal(ToolCatalogRefreshResult.Success, await catalog.RequestUpdateFromMcpAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));

			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, Volatile.Read(ref extractions));

			Assert.Equal(ToolCatalogRefreshResult.Success, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));

			ToolCatalog.DeploymentTask automatic = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			Assert.True(automatic.IsAutomaticUpdate);
			await WaitForDeploymentTaskAsync(automatic);
			Assert.Equal(1, Volatile.Read(ref extractions));
		}

		// Returns its tools at once, except on the second poll, which waits until the catalog cancels it.
		sealed class CancelledSecondPollMarketplace(params MarketplaceTool[] tools) : IToolMarketplace
		{
			readonly TaskCompletionSource _secondPollStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _pollCount;

			public Task SecondPollStarted => _secondPollStarted.Task;

#pragma warning disable CS0067 // Interface-required event; this fake is polled directly.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public bool IsConfigured => true;

			public async Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
			{
				if (Interlocked.Increment(ref _pollCount) == 2)
				{
					_secondPollStarted.TrySetResult();
					await Task.Delay(Timeout.Infinite, cancellationToken);
				}
				return tools;
			}
		}

		// A Toolbox refresh that supersedes an agent's refresh leaves the agent's request to the next pass. That pass serves the agent too, so it
		// starts no automatic update either.
		[Fact]
		public async Task SupersededMcpRefreshStartsNoAutomaticUpdateWhenItIsServed()
		{
			ToolId toolId = new ToolId("mcp-refresh-superseded");
			int extractions = 0;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000357", "2.0", _ => Interlocked.Increment(ref extractions));
			CancelledSecondPollMarketplace marketplace = new CancelledSecondPollMarketplace(MakeTool(toolId, "Auto Update", current: MakeCurrent("1.0"), latest: latest));
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.AutoUpdate = false;
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.AutoUpdate = true;

			Task<ToolCatalogRefreshResult> mcpRefresh = catalog.RequestUpdateFromMcpAsync(CancellationToken.None);
			await marketplace.SecondPollStarted.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.RequestUpdate();

			Assert.Equal(ToolCatalogRefreshResult.Success, await mcpRefresh.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, Volatile.Read(ref extractions));

			// The release is eligible, so a later Toolbox pass still starts the automatic update.
			Assert.Equal(ToolCatalogRefreshResult.Success, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			ToolCatalog.DeploymentTask automatic = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			Assert.True(automatic.IsAutomaticUpdate);
			await WaitForDeploymentTaskAsync(automatic);
		}

		sealed class RefreshOnMergeMarketplace(params MarketplaceTool[] tools) : IToolMarketplace, IReadOnlyList<MarketplaceTool>
		{
			public Action? BeforeMerge { get; set; }
			public int Count => tools.Length;
			public MarketplaceTool this[int index] => tools[index];
			public bool IsConfigured => true;

#pragma warning disable CS0067 // Interface-required event; this fake is polled directly.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
				=> Task.FromResult<IReadOnlyList<MarketplaceTool>>(this);

			public IEnumerator<MarketplaceTool> GetEnumerator()
			{
				Action? beforeMerge = BeforeMerge;
				BeforeMerge = null;
				beforeMerge?.Invoke();
				return ((IEnumerable<MarketplaceTool>)tools).GetEnumerator();
			}

			System.Collections.IEnumerator System.Collections.IEnumerable.GetEnumerator() => GetEnumerator();
		}

		[Fact]
		public async Task McpRefreshSupersedesOrdinaryRefreshBeforeItStartsAutomaticUpdates()
		{
			ToolId toolId = new ToolId("mcp-refresh-before-merge");
			int extractions = 0;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000358", "2.0", _ => Interlocked.Increment(ref extractions));
			RefreshOnMergeMarketplace marketplace = new RefreshOnMergeMarketplace(MakeTool(toolId, "Auto Update", current: MakeCurrent("1.0"), latest: latest));
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.AutoUpdate = false;
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.AutoUpdate = true;

			Task<ToolCatalogRefreshResult>? mcpRefresh = null;
			// Merging enumerates the completed poll results before the catalog applies automatic updates.
			marketplace.BeforeMerge = () => mcpRefresh = catalog.RequestUpdateFromMcpAsync(CancellationToken.None);
			Assert.Equal(ToolCatalogRefreshResult.Success, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.NotNull(mcpRefresh);
			Assert.Equal(ToolCatalogRefreshResult.Success, await mcpRefresh.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, Volatile.Read(ref extractions));

			Assert.Equal(ToolCatalogRefreshResult.Success, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			ToolCatalog.DeploymentTask automatic = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			Assert.True(automatic.IsAutomaticUpdate);
			await WaitForDeploymentTaskAsync(automatic);
			Assert.Equal(1, Volatile.Read(ref extractions));
		}

		// The catalog copies a source's hash map into the platform's comparer, so a source that compares case-insensitively cannot widen the lookup.
		[Fact]
		public async Task MsiLookupComparesPathsLikeThePlatformWhicheverMapTheSourceReturns()
		{
			ToolId toolId = new ToolId("launchit-platform-comparer");
			int runnerCalls = 0;
			CapturingTelemetry telemetry = new CapturingTelemetry("platform-comparer");
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) =>
				{
					Interlocked.Increment(ref runnerCalls);
					return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
				},
				(FileReference _, out string code) =>
				{
					code = ManifestProductCode;
					return true;
				},
				code => code == ManifestProductCode && Volatile.Read(ref runnerCalls) > 0,
				() => true,
				() => TestSystemMsiExecPath,
				telemetry: telemetry);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000325")), "1.0.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("Toolbox must use the hashed extraction when the source provides it."),
				ExtractWithMsiHashesAsync = (directory, _) =>
				{
					WriteLaunchItPackage(directory, legacyMsi: false);
					return Task.FromResult<IReadOnlyDictionary<string, string>>(new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
					{
						[Path.Combine("NESTED", "LAUNCHIT.MSI")] = Convert.ToHexString(SHA256.HashData(Array.Empty<byte>())),
					});
				},
			};
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: deployment, source: s_verifiedArchiveSource));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			// Windows compares paths case-insensitively, so the key names the package. Elsewhere it names a different file.
			Assert.Equal(OperatingSystem.IsWindows() ? 1 : 0, Volatile.Read(ref runnerCalls));
			Assert.Equal(OperatingSystem.IsWindows(), item.Current != null);
			Assert.Equal(OperatingSystem.IsWindows() ? "none" : "msiHashMismatch", Assert.Single(GetCompletionEvents(telemetry)).Properties["errorKind"]);
		}
	}
}
