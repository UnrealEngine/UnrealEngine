// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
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
	/// Covers catalog state, update behavior, dependency projection, workspace launch profiles,
	/// and the related view-model behavior.
	///
	/// Tests use direct catalog seams where possible and the background update pipeline where required.
	/// By default, the fixture clears <see cref="SynchronizationContext"/> so posted snapshot updates execute inline.
	/// Individual tests may install a custom context when they need to exercise deferred snapshot behavior.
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
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);
		}

		ToolCatalog CreateCatalog(Action requestCleanup, params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, requestCleanup);
		}

		ToolCatalog CreateCatalogWithContexts(IProjectContextService projectContextService, params IToolMarketplace[] marketplaces)
			=> CreateCatalogWithContexts(projectContextService, NullToolLaunchSettingsService.Instance, marketplaces);

		ToolCatalog CreateCatalogWithContexts(IProjectContextService projectContextService, IToolLaunchSettingsService launchSettingsService, params IToolMarketplace[] marketplaces)
			=> CreateCatalogWithContexts(projectContextService, launchSettingsService, new WorkspaceProfileGenerator(), marketplaces);

		ToolCatalog CreateCatalogWithContexts(IProjectContextService projectContextService, IToolLaunchSettingsService launchSettingsService, IWorkspaceProfileGenerator profileGenerator, params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, launchSettingsService, projectContextService, profileGenerator, _configFile, _toolsDir);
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

		sealed class SuppressingSynchronizationContext : SynchronizationContext
		{
			public override void Post(SendOrPostCallback d, object? state)
			{
			}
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

		static MarketplaceToolDeployment MakeWorkspaceMarketplaceDeployment()
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000003")), "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
						{
						  "runCommand": {
						    "workspaceTool": true,
						    "name": "$(DisplayName)",
						    "fileName": "LauncherTool.exe",
						    "arguments": ["$(ProjectFile)"]
						  }
						}
						""");
					return Task.CompletedTask;
				},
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

		sealed class ImmediateMarketplace : IToolMarketplace
		{
			readonly IReadOnlyList<MarketplaceTool> _tools;

			public ImmediateMarketplace(params MarketplaceTool[] tools)
			{
				_tools = tools;
			}

#pragma warning disable CS0067 // Interface-required event; this fake is polled directly.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public bool IsConfigured => true;

			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
				=> Task.FromResult(_tools);
		}

		sealed class SequenceProjectContextService : IProjectContextService
		{
			readonly Queue<ProjectContextSnapshot> _snapshots;
			readonly TaskCompletionSource _firstRefresh = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ProjectContextSnapshot _current = ProjectContextSnapshot.Empty;
			int _refreshCount;

			public int RefreshCount => Volatile.Read(ref _refreshCount);
			public Task FirstRefresh => _firstRefresh.Task;

			public SequenceProjectContextService(params ProjectContextSnapshot[] snapshots)
			{
				_snapshots = new Queue<ProjectContextSnapshot>(snapshots);
			}

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(_current);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _refreshCount);
				_firstRefresh.TrySetResult();
				if (_snapshots.Count > 0)
				{
					_current = _snapshots.Dequeue();
				}
				return Task.FromResult(_current);
			}
		}

		sealed class CancellingProjectContextService : IProjectContextService
		{
			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
				=> Task.FromException<ProjectContextSnapshot>(new OperationCanceledException(cancellationToken));
		}

		sealed class BlockingProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public Task Started => _started.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				return ProjectContextSnapshot.Empty;
			}
		}

		sealed class TrackingToolLaunchSettingsService : IToolLaunchSettingsService
		{
			public int GetAdditionalArgumentsCount { get; private set; }

			public IReadOnlyList<string> GetAdditionalArguments(ToolId toolId)
			{
				GetAdditionalArgumentsCount++;
				return Array.Empty<string>();
			}

			public void SetAdditionalArguments(ToolId toolId, IReadOnlyList<string> arguments)
			{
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
		public async Task CancelledFirstRefreshCompletesInitialRefreshGate()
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

				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(timeoutSource.Token);
				Assert.Equal(ToolboxTelemetryStartupCatalogState.Skipped, summary.StartupCatalogState);

				marketplace.Complete(MakeTool(new ToolId("fresh-tool"), "Fresh Tool"));
			}
			finally
			{
				marketplace.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task InitialRefreshCompletesBeforeOptionalProjectContextRefresh()
		{
			BlockingProjectContextService contextService = new BlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(new ToolId("workspace-tool"), "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(5.0));
				await contextService.Started.WaitAsync(timeoutSource.Token);

				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(timeoutSource.Token);
				Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
				Assert.Equal(1, summary.ToolCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CatalogRefreshesProjectContextsOnceAndGeneratesOnlyRunnableProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			TaskCompletionSource projectContextsUpdated = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			catalog.OnItemsChanged += () =>
			{
				if (contextService.RefreshCount > 0)
				{
					projectContextsUpdated.TrySetResult();
				}
			};

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				await projectContextsUpdated.Task.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(context.Id, profile.Id.ProjectContextId);
				Assert.Equal("Sample A", profile.Name);
				Assert.True(item.CanRun);
				Assert.Equal(1, contextService.RefreshCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		sealed class CountingWorkspaceProfileGenerator : IWorkspaceProfileGenerator
		{
			public int GenerateCount { get; private set; }

			public IReadOnlyList<WorkspaceToolProfile> GenerateProfiles(ToolCommand template, IReadOnlyList<ProjectContext> contexts)
			{
				GenerateCount++;
				return new WorkspaceProfileGenerator().GenerateProfiles(template, contexts);
			}
		}

		[Fact]
		public async Task WorkspaceProfilesAreGeneratedBeforeMainThreadAccess()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(context));
			CountingWorkspaceProfileGenerator profileGenerator = new CountingWorkspaceProfileGenerator();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				NullToolLaunchSettingsService.Instance,
				profileGenerator,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(1, profileGenerator.GenerateCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Single(item.GetProfiles());
				Assert.Equal(1, profileGenerator.GenerateCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task ProjectContextRefreshPropagatesCancellation()
		{
			await using ToolCatalog catalog = CreateCatalogWithContexts(new CancellingProjectContextService());
			MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			await Assert.ThrowsAsync<OperationCanceledException>(async () =>
			{
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await refreshTask;
			});
		}

		[Fact]
		public async Task MarketplaceRefreshSummarySurvivesProjectContextCancellation()
		{
			// Marketplace state is durable catalog data. Optional project discovery must not discard its refresh summary.
			ToolId toolId = new ToolId("workspace-tool");
			await using ToolCatalog catalog = CreateCatalogWithContexts(
				new CancellingProjectContextService(),
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<ToolCatalogRefreshSummary> pollTask = (Task<ToolCatalogRefreshSummary>)pollMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
			ToolCatalogRefreshSummary summary = await pollTask;
			Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
			Assert.Equal(1, summary.ToolCount);

			await using ToolCatalog reloadedCatalog = CreateCatalog();
			Assert.Equal(toolId, Assert.Single(((IToolCatalog)reloadedCatalog).Items).Id);
		}

		[Fact]
		public async Task WorkspaceToolWithoutApplicableProfilesOffersInstalledFolderFallback()
		{
			ToolId toolId = new ToolId("workspace-tool");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot());
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == toolId);
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);

				Assert.False(viewModel.ShowRun);
				Assert.False(viewModel.HasProfiles);
				Assert.True(viewModel.ShowOpenFolder);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CatalogDoesNotDiscoverProjectContextsWithoutInstalledWorkspaceTool()
		{
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(MakeProjectContext("provider", "workspace-a", "Sample A")));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(new ToolId("regular-tool"), "Regular Tool", current: MakeCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(0, contextService.RefreshCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task InstallingWorkspaceToolDiscoversProjectContextsImmediately()
		{
			ToolId toolId = new ToolId("workspace-tool");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(MakeProjectContext("provider", "workspace-a", "Sample A")));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", latest: MakeWorkspaceMarketplaceDeployment())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				Assert.Equal(0, contextService.RefreshCount);

				IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == toolId);
				item.Install();

				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(5.0));
				Assert.Equal(1, contextService.RefreshCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task SuccessfulWorkspaceInstallRemainsCompletedWhenContextRefreshIsCancelled()
		{
			// Project discovery is follow-up work. Its cancellation must not undo or misreport a completed installation.
			ToolId toolId = new ToolId("workspace-tool");
			MarketplaceToolDeployment deployment = MakeWorkspaceMarketplaceDeployment();
			await using ToolCatalog catalog = CreateCatalogWithContexts(new CancellingProjectContextService());
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task updateTask = (Task)updateMethod.Invoke(catalog, new object[]
			{
				item,
				deployment,
				new ToolDeploymentInfo(deployment.Id, deployment.Version),
				CancellationToken.None
			})!;
			await updateTask;

			Assert.NotNull(item.Current);
			Assert.Null(item.Pending);
			await using ToolCatalog reloadedCatalog = CreateCatalog();
			Assert.NotNull(Assert.Single(((IToolCatalog)reloadedCatalog).Items).Current);
		}

		[Fact]
		public async Task MultipleWorkspaceProfilesRequireExplicitSelection()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(firstContext, secondContext));
			TrackingToolLaunchSettingsService launchSettingsService = new TrackingToolLaunchSettingsService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				launchSettingsService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Equal(2, item.GetProfiles().Count);
				Assert.False(item.CanRun);
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
				Assert.True(viewModel.ShowAdditionalArguments);

				item.Run();

				Assert.Equal(0, launchSettingsService.GetAdditionalArgumentsCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MultipleToolDefinedProfilesRequireExplicitSelection()
		{
			await using ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("profile-tool");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "First", FileName = "First.exe" },
						new ToolCommand { Name = "Second", FileName = "Second.exe" }
					}
				}
			};

			ApplyAndFlush(catalog, MakeTool(toolId, "Profile Tool", current: MakeCurrent(config: config)));

			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single());
			Assert.Equal(2, item.GetProfiles().Count);
			Assert.False(item.CanRun);
		}

		[Fact]
		public async Task ContextRefreshReplacesProfilesAndRejectsStaleProfileIdentity()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(firstContext), MakeSnapshot(secondContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfileId firstProfileId = Assert.Single(item.GetProfiles()).Id;
				TaskCompletionSource<ToolLaunchProfile> refreshedProfile = new TaskCompletionSource<ToolLaunchProfile>(TaskCreationOptions.RunContinuationsAsynchronously);
				item.OnItemChanged += () =>
				{
					ToolLaunchProfile? profile = item.GetProfiles().SingleOrDefault();
					if (profile?.Id.ProjectContextId == secondContext.Id)
					{
						refreshedProfile.TrySetResult(profile);
					}
				};

				catalog.RequestUpdate();
				ToolLaunchProfile secondProfile = await refreshedProfile.Task.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(secondContext.Id, secondProfile.Id.ProjectContextId);
				Assert.NotEqual(firstProfileId, secondProfile.Id);
				Assert.False(item.RunProfile(firstProfileId));
				Assert.Equal(2, contextService.RefreshCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task ContextRefreshNotifiesExpandedProfilesToCollapseWhenOnlyOneRemains()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			SequenceProjectContextService contextService = new SequenceProjectContextService(
				MakeSnapshot(firstContext, secondContext),
				MakeSnapshot(secondContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
				viewModel.ToggleProfileExpansion();
				Assert.True(viewModel.ShowProfiles);

				List<string?> changedProperties = new List<string?>();
				viewModel.PropertyChanged += (_, args) => changedProperties.Add(args.PropertyName);
				TaskCompletionSource refreshed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				item.OnItemChanged += () =>
				{
					if (item.GetProfiles().Count == 1)
					{
						refreshed.TrySetResult();
					}
				};

				catalog.RequestUpdate();
				await refreshed.Task.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.False(viewModel.HasProfiles);
				Assert.False(viewModel.ShowProfiles);
				Assert.Contains(nameof(ToolsWindowItemViewModel.ShowProfiles), changedProperties);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		static CurrentToolDeploymentInfo MakeWorkspaceCurrent()
		{
			return MakeCurrent(config: new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" }
				}
			});
		}

		static ProjectContextSnapshot MakeSnapshot(params ProjectContext[] contexts)
		{
			return new ProjectContextSnapshot
			{
				Contexts = contexts
			};
		}

		static ProjectContext MakeProjectContext(string providerId, string workspaceKey, string displayName)
		{
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = providerId, WorkspaceKey = workspaceKey };
			string projectFile = Path.Combine(_staticTempPath, $"{workspaceKey}.uproject");
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
			{
				["DisplayName"] = displayName,
				["ProjectFile"] = projectFile
			};
			return new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = Path.GetFileName(projectFile) },
				Workspace = new SourceWorkspace
				{
					Id = workspaceId,
					RootDirectory = _staticTempPath,
					DisplayName = displayName,
					Properties = properties
				},
				ProjectFile = projectFile,
				Availability = ProjectContextAvailability.Available,
				Properties = properties
			};
		}

		static readonly string _staticTempPath = Path.GetTempPath();

		[Fact]
		public async Task ProfileLaunchIsRejectedWhileOperationIsPending()
		{
			ToolId toolId = new ToolId("pending-tool");
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000030")), "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
				},
			};
			ToolConfig config = new ToolConfig { RunCommand = new ToolCommand { FileName = "SampleTool.exe" } };
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Pending Tool", current: MakeCurrent(config: config), latest: deployment));

			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
			Assert.True(item.CanRun);

			try
			{
				item.Install();
				await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				catalog.UpdateMainThread();

				Assert.NotNull(item.Pending);
				Assert.False(item.RunProfile(profile.Id));
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
				Assert.False(viewModel.ShowRun);
			}
			finally
			{
				releaseExtract.TrySetResult();
			}
		}

		[Fact]
		public async Task InstallCommandHonorsDeclaredWorkingDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to report the process working directory.");

			DirectoryReference.CreateDirectory(_tempRoot);
			string packageDir = Path.Combine(_tempRoot.FullName, "Package");
			string subDir = Path.Combine(packageDir, "Sub");
			Directory.CreateDirectory(subDir);
			ToolCommand command = new ToolCommand
			{
				FileName = "cmd.exe",
				Arguments = new List<string> { "/c", "cd > result.txt" },
				WorkingDirectory = "Sub"
			};
			await using ToolCatalog catalog = CreateCatalog();
			MethodInfo runCommandMethod = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<int> runTask = (Task<int>)runCommandMethod.Invoke(catalog, new object[] { "install-test", command, packageDir, false, true, CancellationToken.None })!;
			int exitCode = await runTask.WaitAsync(TimeSpan.FromSeconds(30));

			Assert.Equal(0, exitCode);
			string resultFile = Path.Combine(subDir, "result.txt");
			Assert.True(File.Exists(resultFile), $"Expected {resultFile} to be written in the declared working directory.");
			Assert.Equal(subDir, File.ReadAllText(resultFile).Trim(), ignoreCase: true);
		}

		[Fact]
		public async Task InstallCommandResolvesExecutableFromDeclaredWorkingDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses a copied cmd.exe to exercise Windows executable lookup.");

			DirectoryReference.CreateDirectory(_tempRoot);
			string packageDir = Path.Combine(_tempRoot.FullName, "Package");
			string subDir = Path.Combine(packageDir, "Sub");
			Directory.CreateDirectory(subDir);

			string commandShell = Environment.GetEnvironmentVariable("ComSpec")
				?? throw new InvalidOperationException("The ComSpec environment variable is required for this test.");
			File.Copy(commandShell, Path.Combine(subDir, "tool-cmd.exe"));

			ToolCommand command = new ToolCommand
			{
				FileName = "tool-cmd.exe",
				Arguments = new List<string> { "/c", "cd > result.txt" },
				WorkingDirectory = "Sub"
			};
			await using ToolCatalog catalog = CreateCatalog();
			MethodInfo runCommandMethod = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<int> runTask = (Task<int>)runCommandMethod.Invoke(catalog, new object[] { "install-test", command, packageDir, false, true, CancellationToken.None })!;
			int exitCode = await runTask.WaitAsync(TimeSpan.FromSeconds(30));

			Assert.Equal(0, exitCode);
			string resultFile = Path.Combine(subDir, "result.txt");
			Assert.True(File.Exists(resultFile), $"Expected {resultFile} to be written by the executable in the declared working directory.");
			Assert.Equal(subDir, File.ReadAllText(resultFile).Trim(), ignoreCase: true);
		}

		[Fact]
		public async Task InstallCommandRejectsRootedButNotFullyQualifiedWorkingDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path qualification rules.");

			ToolCommand command = new ToolCommand
			{
				FileName = "cmd.exe",
				WorkingDirectory = @"\Config"
			};
			await using ToolCatalog catalog = CreateCatalog();
			MethodInfo runCommandMethod = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<int> runTask = (Task<int>)runCommandMethod.Invoke(catalog, new object[]
			{
				"invalid-working-directory-test",
				command,
				_tempRoot.FullName,
				false,
				true,
				CancellationToken.None
			})!;

			await Assert.ThrowsAsync<ArgumentException>(async () => await runTask);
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
		public async Task PrunedCatalogItemDoesNotRemainInProfileCache()
		{
			// Capture a context that drops posted updates so the cache remains populated until the explicit flush below.
			SynchronizationContext.SetSynchronizationContext(new SuppressingSynchronizationContext());
			ToolCatalog catalog;
			try
			{
				catalog = CreateCatalog();
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(null);
			}
			await using (catalog)
			{
				ToolId toolId = new ToolId("pruned-tool");
				ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
				ToolConfig config = new ToolConfig
				{
					RunCommand = new ToolCommand { Name = "Profile", FileName = "Tool.exe" }
				};

				catalog.SetMarketplaceTools(
					new[] { MakeTool(toolId, "Pruned Tool", current: MakeCurrent(config: config), source: hordeSource) },
					new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
				catalog.UpdateMainThread();
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single());
				Assert.Single(item.GetProfiles());
				Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> profileCache =
					(Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>>)typeof(ToolCatalog)
						.GetField("_mainThreadProfileCache", BindingFlags.Instance | BindingFlags.NonPublic)!
						.GetValue(catalog)!;
				Assert.True(profileCache.ContainsKey(toolId));

				MethodInfo uninstallMethod = typeof(ToolCatalog).GetMethod("UninstallAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task<bool> uninstallTask = (Task<bool>)uninstallMethod.Invoke(catalog, new object[] { item, CancellationToken.None })!;
				Assert.True(await uninstallTask);

				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
				catalog.UpdateMainThread();

				Assert.False(profileCache.ContainsKey(toolId));
			}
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
