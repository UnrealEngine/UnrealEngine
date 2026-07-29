// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers catalog dependency state: installed tools that declare <c>DependencyIds</c>
	/// should appear in each dependency's <c>RequiredByNames</c>. This feeds the
	/// "Required by:" UI line and the disabled-Remove guard.
	///
	/// Tests drive <see cref="ToolCatalog.SetMarketplaceTools"/> directly where possible.
	/// The fixture clears <see cref="SynchronizationContext"/> so main-thread snapshots flush synchronously.
	/// </summary>
	public class ToolCatalogTests : IDisposable
	{
		readonly SynchronizationContext? _previousSyncContext;
		readonly DirectoryReference _tempRoot;
		readonly FileReference _configFile;
		readonly DirectoryReference _toolsDir;

		public ToolCatalogTests()
		{
			_previousSyncContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
			_tempRoot = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolCatalogTests), Guid.NewGuid().ToString("N")));
			_configFile = FileReference.Combine(_tempRoot, "Tools.json");
			_toolsDir = DirectoryReference.Combine(_tempRoot, "Tools");
		}

		public void Dispose()
		{
			SynchronizationContext.SetSynchronizationContext(_previousSyncContext);
			if (DirectoryReference.Exists(_tempRoot))
			{
				Directory.Delete(_tempRoot.FullName, recursive: true);
			}
		}

		ToolCatalog CreateCatalog(params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, _configFile, _toolsDir);
		}

		ToolCatalog CreateCatalog(Action requestCleanup, params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, _configFile, _toolsDir, requestCleanup);
		}

		DirectoryReference WriteInstalledState(ToolId toolId, ToolDeploymentId deploymentId, string? msiProductId = null)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Sample Tool",
						description = "Test tool",
						msiProductId,
						current = new { id = deploymentId.ToString(), version = "1.0.1" },
						isPinned = true,
					}
				}
			});
			FileReference.WriteAllText(_configFile, state);
			return DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString());
		}

		static CurrentToolDeploymentInfo MakeCurrent(string version = "1.0", ToolConfig? config = null)
		{
			return new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				version,
				new DirectoryReference(Path.Combine(Path.GetTempPath(), "ToolCatalogTests")),
				config ?? new ToolConfig());
		}

		/// <summary>
		/// Applies marketplace tools and flushes the main-thread snapshot synchronously.
		/// </summary>
		static void ApplyAndFlush(ToolCatalog catalog, params MarketplaceTool[] tools)
		{
			catalog.SetMarketplaceTools(tools);
			catalog.UpdateMainThread();
		}

		[Fact]
		public async Task InjectedStateFileControlsLoadedCatalogState()
		{
			// Tests must not read or write the user's catalog under Program.DataDir.
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new { autoUpdate = false, items = Array.Empty<object>() });
			FileReference.WriteAllText(_configFile, state);

			await using ToolCatalog catalog = CreateCatalog();

			Assert.False(catalog.AutoUpdate);
		}

		[Fact]
		public async Task CachedMarketplaceDeploymentCannotInstallUntilLiveRefresh()
		{
			ToolId toolId = new ToolId("cached-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000020"));
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Cached Tool",
						description = "Cached metadata",
						latestMarketplace = new { id = deploymentId.ToString(), version = "2.0" },
					}
				}
			});
			FileReference.WriteAllText(_configFile, state);

			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem cachedItem = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.NotNull(cachedItem.Latest);
			Assert.False(cachedItem.IsInstallReady);

			ApplyAndFlush(catalog, MakeTool(toolId, "Cached Tool", latest: MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0")));

			IToolCatalogItem refreshedItem = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(refreshedItem.IsInstallReady);
		}

		[Fact]
		public async Task MissingNonMsiDeploymentIsReconciledAsUninstalled()
		{
			// Persisted state must not show an extracted tool as installed after its deployment directory disappears.
			ToolId toolId = new ToolId("sample-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000010"));
			WriteInstalledState(toolId, deploymentId);

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ExistingDeploymentLoadsManifest()
		{
			// A deployment with its payload intact remains installed and keeps its declared run action.
			ToolId toolId = new ToolId("sample-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000011"));
			DirectoryReference toolDir = WriteInstalledState(toolId, deploymentId);
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), "{ \"runCommand\": { \"fileName\": \"SampleTool.exe\" } }");

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			Assert.Equal("SampleTool.exe", item.Current.Config.RunCommand?.FileName);
		}

		[Fact]
		public async Task MissingMsiDeploymentRetainsInstalledState()
		{
			// MSI payloads are installed outside the catalog directory, so a missing cache directory is not proof of removal.
			ToolId toolId = new ToolId("msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000012"));
			WriteInstalledState(toolId, deploymentId, "00000000-0000-0000-0000-000000000001");

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
		}

		[Fact]
		public async Task UninstallPersistsClearedStateBeforeCleanupCanBeInterrupted()
		{
			// Simulate exit at the cleanup boundary. The catalog must already be durable and the payload can remain for a later cleanup pass.
			ToolId toolId = new ToolId("sample-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000013"));
			DirectoryReference toolDir = WriteInstalledState(toolId, deploymentId);
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), "{}");

			TaskCompletionSource<bool> cleanupBoundary = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			await using ToolCatalog catalog = CreateCatalog(() =>
			{
				try
				{
					byte[] state = FileReference.ReadAllBytes(_configFile);
					using JsonDocument document = JsonDocument.Parse(state);
					JsonElement current = document.RootElement.GetProperty("items")[0].GetProperty("current");
					cleanupBoundary.TrySetResult(current.ValueKind == JsonValueKind.Null);
				}
				catch (Exception ex)
				{
					cleanupBoundary.TrySetException(ex);
				}
				throw new OperationCanceledException();
			});

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();

			Assert.True(await cleanupBoundary.Task.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.True(DirectoryReference.Exists(toolDir));
		}

		static MarketplaceTool MakeTool(
			ToolId id,
			string name,
			CurrentToolDeploymentInfo? current = null,
			IReadOnlyList<ToolId>? deps = null,
			MarketplaceToolDeployment? latest = null,
			ToolSourceInfo? source = null)
		{
			return new MarketplaceTool(
				id,
				name,
				$"{name} desc",
				MsiProductId: null,
				LatestDeployment: latest,
				Source: source,
				CurrentDeployment: current,
				DependencyIds: deps);
		}

		static MarketplaceToolDeployment MakeMarketplaceDeployment(string id = "000000000000000000000002", string version = "1.0")
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(id)), version)
			{
				ExtractAsync = (_, _) => Task.CompletedTask,
			};

		sealed class BlockingMarketplace : IToolMarketplace
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<IReadOnlyList<MarketplaceTool>> _completion = new TaskCompletionSource<IReadOnlyList<MarketplaceTool>>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly Action _onStarted;
			readonly Action _onFinished;
			readonly TaskCompletionSource _secondStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _callCount;

			public BlockingMarketplace(Action onStarted, Action onFinished)
			{
				_onStarted = onStarted;
				_onFinished = onFinished;
			}

			public Task Started => _started.Task;
			public Task SecondStarted => _secondStarted.Task;

#pragma warning disable CS0067 // Interface-required event; this fake is polled directly.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public bool IsConfigured => true;

			public async Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
			{
				int callCount = Interlocked.Increment(ref _callCount);
				_onStarted();
				_started.TrySetResult();
				if (callCount == 2)
				{
					_secondStarted.TrySetResult();
				}
				try
				{
					return await _completion.Task.WaitAsync(cancellationToken);
				}
				finally
				{
					_onFinished();
				}
			}

			public void Complete(params MarketplaceTool[] tools)
			{
				_completion.TrySetResult(tools);
			}
		}

		[Fact]
		public async Task InitialRefreshPollsMarketplacesInParallelThenAppliesOnce()
		{
			int activePollCount = 0;
			BlockingMarketplace firstMarketplace = new BlockingMarketplace(
				() => Interlocked.Increment(ref activePollCount),
				() => Interlocked.Decrement(ref activePollCount));
			BlockingMarketplace secondMarketplace = new BlockingMarketplace(
				() => Interlocked.Increment(ref activePollCount),
				() => Interlocked.Decrement(ref activePollCount));

			ToolId firstId = new ToolId("parallel-first");
			ToolId secondId = new ToolId("parallel-second");
			ToolCatalog catalog = CreateCatalog(firstMarketplace, secondMarketplace);
			TaskCompletionSource catalogUpdated = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			catalog.OnItemsChanged += () =>
			{
				IReadOnlyList<IToolCatalogItem> items = ((IToolCatalog)catalog).Items;
				if (items.Any(item => item.Id == firstId) && items.Any(item => item.Id == secondId))
				{
					catalogUpdated.TrySetResult();
				}
			};

			try
			{
				catalog.Start();

				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(5.0));
				await firstMarketplace.Started.WaitAsync(timeoutSource.Token);
				await secondMarketplace.Started.WaitAsync(timeoutSource.Token);
				Assert.Equal(2, Volatile.Read(ref activePollCount));

				firstMarketplace.Complete(MakeTool(firstId, "Parallel First"));
				secondMarketplace.Complete(MakeTool(secondId, "Parallel Second"));

				await catalogUpdated.Task.WaitAsync(timeoutSource.Token);

				IReadOnlyList<IToolCatalogItem> items = ((IToolCatalog)catalog).Items;
				Assert.Contains(items, item => item.Id == firstId);
				Assert.Contains(items, item => item.Id == secondId);
			}
			finally
			{
				firstMarketplace.Complete();
				secondMarketplace.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CancelledFirstRefreshDoesNotCompleteInitialRefreshGate()
		{
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolCatalog catalog = CreateCatalog(marketplace);

			try
			{
				catalog.Start();

				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(5.0));
				await marketplace.Started.WaitAsync(timeoutSource.Token);

				catalog.RequestUpdate();
				await marketplace.SecondStarted.WaitAsync(timeoutSource.Token);

				Assert.False(((IToolCatalog)catalog).InitialRefreshCompletedTask.IsCompleted);

				marketplace.Complete(MakeTool(new ToolId("fresh-tool"), "Fresh Tool"));
				await ((IToolCatalog)catalog).InitialRefreshCompletedTask.WaitAsync(timeoutSource.Token);
			}
			finally
			{
				marketplace.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public void SetMarketplaceToolsKeepsCachedRowsForNonPrunableSource()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId cachedId = new ToolId("cached-horde-tool");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");

			catalog.SetMarketplaceTools(
				new[] { MakeTool(cachedId, "Cached Horde Tool", latest: MakeMarketplaceDeployment(), source: hordeSource) },
				new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
			catalog.UpdateMainThread();

			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind>());
			catalog.UpdateMainThread();

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == cachedId);
			Assert.Equal("Cached Horde Tool", item.Name);
			Assert.NotNull(item.Latest);
		}

		[Fact]
		public void SetMarketplaceToolsPrunesCachedRowsForPrunableSource()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId cachedId = new ToolId("cached-horde-tool");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");

			catalog.SetMarketplaceTools(
				new[] { MakeTool(cachedId, "Cached Horde Tool", latest: MakeMarketplaceDeployment(), source: hordeSource) },
				new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
			catalog.UpdateMainThread();

			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
			catalog.UpdateMainThread();

			Assert.DoesNotContain(((IToolCatalog)catalog).Items, x => x.Id == cachedId);
		}

		[Fact]
		public void SetMarketplaceToolsNoDependenciesAllItemsHaveEmptyRequiredBy()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId aId = new ToolId("a");
			ToolId bId = new ToolId("b");

			ApplyAndFlush(catalog,
				MakeTool(aId, "Alpha"),
				MakeTool(bId, "Bravo"));

			IReadOnlyList<IToolCatalogItem> items = ((IToolCatalog)catalog).Items;
			Assert.True(items.Count >= 2, $"Expected >=2 items but found {items.Count}: [{String.Join(", ", items.Select(i => i.Id.ToString()))}]");
			IToolCatalogItem alpha = items.Single(i => i.Id == aId);
			IToolCatalogItem bravo = items.Single(i => i.Id == bId);
			Assert.Empty(alpha.RequiredByNames);
			Assert.Empty(bravo.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsInstalledConsumerPopulatesRequiredByOnProvider()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			// RequiredBy only includes installed consumers.
			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Equal(new[] { "Consumer" }, provider.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsUninstalledConsumerDoesNotPopulateRequiredBy()
		{
			// Dependency declarations from uninstalled tools should not block removal.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: null, deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Empty(provider.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsMultipleConsumersAllRecordedOnProvider()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId c1 = new ToolId("consumer-one");
			ToolId c2 = new ToolId("consumer-two");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(c1, "ConsumerOne", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(c2, "ConsumerTwo", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Contains("ConsumerOne", provider.RequiredByNames);
			Assert.Contains("ConsumerTwo", provider.RequiredByNames);
			Assert.Equal(2, provider.RequiredByNames.Count);
		}

		[Fact]
		public void SetMarketplaceToolsConsumerWithMultipleDepsPopulatesAllProviders()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId p1 = new ToolId("provider-one");
			ToolId p2 = new ToolId("provider-two");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { p1, p2 }),
				MakeTool(p1, "ProviderOne"),
				MakeTool(p2, "ProviderTwo"));

			IToolCatalogItem p1Item = ((IToolCatalog)catalog).Items.Single(i => i.Id == p1);
			IToolCatalogItem p2Item = ((IToolCatalog)catalog).Items.Single(i => i.Id == p2);
			Assert.Equal(new[] { "Consumer" }, p1Item.RequiredByNames);
			Assert.Equal(new[] { "Consumer" }, p2Item.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsTransitivelyInstalledChainOnlyDirectRequirersListed()
		{
			// Reverse dependencies are direct only: A -> B -> C does not make A require C.
			ToolCatalog catalog = CreateCatalog();
			ToolId aId = new ToolId("a");
			ToolId bId = new ToolId("b");
			ToolId cId = new ToolId("c");

			ApplyAndFlush(catalog,
				MakeTool(aId, "Atop",   current: MakeCurrent(), deps: new[] { bId }),
				MakeTool(bId, "Bridge", current: MakeCurrent(), deps: new[] { cId }),
				MakeTool(cId, "Cellar", current: MakeCurrent()));

			Assert.Empty(((IToolCatalog)catalog).Items.Single(i => i.Id == aId).RequiredByNames);
			Assert.Equal(new[] { "Atop" }, ((IToolCatalog)catalog).Items.Single(i => i.Id == bId).RequiredByNames);
			Assert.Equal(new[] { "Bridge" }, ((IToolCatalog)catalog).Items.Single(i => i.Id == cId).RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsReplacingToolsRecomputesRequiredByFromScratch()
		{
			// Re-applying marketplace tools must clear stale RequiredBy state.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));
			Assert.Equal(new[] { "Consumer" },
				((IToolCatalog)catalog).Items.Single(i => i.Id == providerId).RequiredByNames);

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: null),
				MakeTool(providerId, "Provider"));
			Assert.Empty(((IToolCatalog)catalog).Items.Single(i => i.Id == providerId).RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsDependencyOnUnknownToolIsTolerated()
		{
			// Unknown dependency IDs should not create phantom catalog items or crash.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId unknownId = new ToolId("never-registered");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { unknownId }));

			IToolCatalogItem consumer = ((IToolCatalog)catalog).Items.Single(i => i.Id == consumerId);
			Assert.Empty(consumer.RequiredByNames);
			Assert.DoesNotContain(((IToolCatalog)catalog).Items, i => i.Id == unknownId);
		}

		[Fact]
		public void ToolConfigDeserializesToolExtensions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions
			{
				PropertyNameCaseInsensitive = true,
				AllowTrailingCommas = true,
				ReadCommentHandling = JsonCommentHandling.Skip,
			};
			string json = "{ \"toolExtensions\": [ { \"host\": \"sampleHost\", \"kind\": \"samplePlugin\", \"id\": \"sample-extension\", \"displayName\": \"Sample Extension\", \"policy\": \"recommended\", \"management\": \"informational\" } ] }";

			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(json, options)!;

			Assert.NotNull(config.ToolExtensions);
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("sampleHost", extension.Host);
			Assert.Equal("samplePlugin", extension.Kind);
			Assert.Equal("sample-extension", extension.Id);
			Assert.Equal("Sample Extension", extension.DisplayName);
			Assert.Equal("recommended", extension.Policy);
			Assert.Equal("informational", extension.Management);
		}

		[Fact]
		public void SetMarketplaceToolsInstalledToolProjectsToolExtensions()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("producer");
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "sampleHost",
						Kind = "samplePlugin",
						Id = "sample-extension",
						DisplayName = "Sample Extension",
						Icon = "icons/sample-extension.png",
						Policy = "recommended",
						Management = "informational",
					}
				},
			};

			ApplyAndFlush(catalog, MakeTool(toolId, "Producer", current: MakeCurrent(config: config)));

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(i => i.Id == toolId);
			ToolExtensionInfo extension = Assert.Single(item.ToolExtensions);
			Assert.Equal(toolId, extension.ToolId);
			Assert.Equal("Producer", extension.ToolName);
			Assert.NotNull(extension.ToolDir);
			Assert.Equal(Path.Combine(Path.GetTempPath(), "ToolCatalogTests"), extension.ToolDir.FullName);
			Assert.Equal("sampleHost", extension.Host);
			Assert.Equal("samplePlugin", extension.Kind);
			Assert.Equal("sample-extension", extension.Id);
			Assert.Equal("Sample Extension", extension.DisplayName);
			Assert.Equal("icons/sample-extension.png", extension.Icon);
			Assert.Equal("recommended", extension.Policy);
			Assert.Equal("informational", extension.Management);
		}

		[Fact]
		public void SetMarketplaceToolsToolExtensionParametersTolerateCaseCollisions()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("producer");
			Dictionary<string, string> parameters = new Dictionary<string, string>
			{
				["scope"] = "user",
				["Scope"] = "project",
			};
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "sampleHost",
						Kind = "samplePlugin",
						Id = "sample-extension",
						Parameters = parameters,
					}
				},
			};

			ApplyAndFlush(catalog, MakeTool(toolId, "Producer", current: MakeCurrent(config: config)));

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(i => i.Id == toolId);
			ToolExtensionInfo extension = Assert.Single(item.ToolExtensions);
			Assert.Single(extension.Parameters);
			Assert.True(extension.Parameters.ContainsKey("scope"));
			Assert.True(extension.Parameters.ContainsKey("Scope"));

			// The manifest is malformed, so the surviving value is not meaningful. The important behavior is that projection collapses case variants without throwing.
			Assert.Contains(extension.Parameters["scope"], new[] { "user", "project" });
		}

		[Fact]
		public void SetMarketplaceToolsUninstalledToolHasNoToolExtensions()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("producer");

			ApplyAndFlush(catalog, MakeTool(toolId, "Producer"));

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(i => i.Id == toolId);
			Assert.Empty(item.ToolExtensions);
		}
	}
}
