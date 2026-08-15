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

		CurrentToolDeploymentInfo MakeCurrent(string version = "1.0", ToolConfig? config = null)
		{
			DirectoryReference currentDir = DirectoryReference.Combine(_tempRoot, "Current");
			DirectoryReference.CreateDirectory(currentDir);
			return new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				version,
				currentDir,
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

		static async Task WaitForProfilesAsync(ToolCatalog catalog, IToolProfileCatalogItem item, int expectedCount)
		{
			TaskCompletionSource profilesReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Action onItemChanged = () =>
			{
				if (item.GetProfiles().Count == expectedCount)
				{
					profilesReady.TrySetResult();
				}
			};

			item.OnItemChanged += onItemChanged;
			try
			{
				catalog.UpdateMainThread();
				onItemChanged();
				await profilesReady.Task.WaitAsync(TimeSpan.FromSeconds(5.0));
			}
			finally
			{
				item.OnItemChanged -= onItemChanged;
			}
		}

		static Task GetProjectContextRefreshTask(ToolCatalog catalog)
		{
			FieldInfo refreshTaskField = typeof(ToolCatalog).GetField("_projectContextRefreshTask", BindingFlags.Instance | BindingFlags.NonPublic)!;
			return Assert.IsAssignableFrom<Task>(refreshTaskField.GetValue(catalog));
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
		public async Task DisabledUnrealGameSyncMarketplacePrunesAndPersistsStaleCachedEntries()
		{
			// A disabled UGS source must not retain uninstalled cached cards or stale install metadata.
			ToolId uninstalledId = new ToolId("cached-ugs-tool");
			ToolId pinnedId = new ToolId("pinned-ugs-tool");
			ToolId installedId = new ToolId("installed-ugs-tool");
			ToolDeploymentId uninstalledDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000021"));
			ToolDeploymentId pinnedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000022"));
			ToolDeploymentId installedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000023"));
			DirectoryReference installedDir = DirectoryReference.Combine(_toolsDir, installedId.ToString(), installedDeploymentId.ToString());
			DirectoryReference.CreateDirectory(installedDir);
			FileReference.WriteAllText(FileReference.Combine(installedDir, "Toolbox.json"), "{}");

			DirectoryReference.CreateDirectory(_tempRoot);
			object[] items =
			{
				new
				{
					id = uninstalledId.ToString(),
					name = "Cached UGS Tool",
					description = "Uninstalled UGS tool",
					current = (object?)null,
					latestMarketplace = new { id = uninstalledDeploymentId.ToString(), version = "1.0" },
					sourceKind = ToolSourceKind.UnrealGameSync,
					sourceDetail = "UnrealGameSync",
					isPinned = false,
				},
				new
				{
					id = pinnedId.ToString(),
					name = "Pinned UGS Tool",
					description = "Pinned UGS tool",
					current = (object?)null,
					latestMarketplace = new { id = pinnedDeploymentId.ToString(), version = "1.0" },
					sourceKind = ToolSourceKind.UnrealGameSync,
					sourceDetail = "UnrealGameSync",
					isPinned = true,
				},
				new
				{
					id = installedId.ToString(),
					name = "Installed UGS Tool",
					description = "Installed UGS tool",
					current = (object)new { id = installedDeploymentId.ToString(), version = "1.0" },
					latestMarketplace = new { id = installedDeploymentId.ToString(), version = "1.0" },
					sourceKind = ToolSourceKind.UnrealGameSync,
					sourceDetail = "UnrealGameSync",
					isPinned = false,
				},
			};
			string state = JsonSerializer.Serialize(new { autoUpdate = false, items });
			FileReference.WriteAllText(_configFile, state);

			await using ToolCatalog catalog = CreateCatalog();
			IReadOnlyList<IToolCatalogItem> catalogItems = ((IToolCatalog)catalog).Items;

			Assert.DoesNotContain(catalogItems, item => item.Id == uninstalledId);
			IToolCatalogItem pinnedItem = Assert.Single(catalogItems, item => item.Id == pinnedId);
			Assert.True(pinnedItem.IsPinned);
			Assert.Null(pinnedItem.Latest);
			IToolCatalogItem installedItem = Assert.Single(catalogItems, item => item.Id == installedId);
			Assert.NotNull(installedItem.Current);
			Assert.Null(installedItem.Latest);

			// The startup reconciliation must survive shutdown before the asynchronous refresh saves state.
			byte[]? persistedData = FileTransaction.ReadAllBytes(_configFile);
			Assert.NotNull(persistedData);
			using JsonDocument persistedState = JsonDocument.Parse(persistedData);
			JsonElement[] persistedItems = persistedState.RootElement.GetProperty("items").EnumerateArray().ToArray();
			Assert.DoesNotContain(persistedItems, item => item.GetProperty("id").GetString() == uninstalledId.ToString());
			JsonElement persistedPinnedItem = Assert.Single(persistedItems, item => item.GetProperty("id").GetString() == pinnedId.ToString());
			Assert.Equal(JsonValueKind.Null, persistedPinnedItem.GetProperty("latestMarketplace").ValueKind);
			JsonElement persistedInstalledItem = Assert.Single(persistedItems, item => item.GetProperty("id").GetString() == installedId.ToString());
			Assert.Equal(JsonValueKind.Null, persistedInstalledItem.GetProperty("latestMarketplace").ValueKind);
		}

		[Fact]
		public async Task DisabledUnrealGameSyncMarketplacePrunesStaleCacheWhenStartupPersistenceFails()
		{
			// A failed cache rewrite must not prevent startup after stale UGS state has been removed in memory.
			ToolId toolId = new ToolId("cached-ugs-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000024"));
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Cached UGS Tool",
						description = "Uninstalled UGS tool",
						current = (object?)null,
						latestMarketplace = new { id = deploymentId.ToString(), version = "1.0" },
						sourceKind = ToolSourceKind.UnrealGameSync,
						sourceDetail = "UnrealGameSync",
						isPinned = false,
					},
				}
			});
			FileReference.WriteAllText(_configFile, state);
			Directory.CreateDirectory(_configFile.FullName + ".incoming");

			await using ToolCatalog catalog = CreateCatalog();

			Assert.Empty(((IToolCatalog)catalog).Items);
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

		static MarketplaceToolDeployment MakeWorkspaceMarketplaceDeployment(string deploymentId = "000000000000000000000003")
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(deploymentId)), "1.0")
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

		static MarketplaceToolDeployment MakeWorkspaceMarketplaceDeploymentWithoutProfiles(string deploymentId)
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(deploymentId)), "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
						{
						  "runCommand": {
						    "workspaceTool": true,
						    "name": "$(DisplayName)",
						    "fileName": "LauncherTool.exe",
						    "arguments": ["$(ProjectFile)"],
						    "requiredProjectPaths": ["Missing/Required.txt"]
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
				_current = snapshots.FirstOrDefault() ?? ProjectContextSnapshot.Empty;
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

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;
		}

		sealed class CancellingProjectContextService : IProjectContextService
		{
			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
				=> Task.FromException<ProjectContextSnapshot>(new OperationCanceledException(cancellationToken));

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;
		}

		sealed class FaultingProjectContextService : IProjectContextService
		{
			readonly ProjectContextSnapshot _snapshot;
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public FaultingProjectContextService(ProjectContextSnapshot snapshot)
			{
				_snapshot = snapshot;
			}

			public Task Started => _started.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(_snapshot);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				await _release.Task.WaitAsync(cancellationToken);
				throw new InvalidOperationException("Perforce refresh failed.");
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;

			public void Complete()
			{
				_release.TrySetResult();
			}
		}

		sealed class FaultingStopProjectContextService : IProjectContextService
		{
			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.FromException(new InvalidOperationException("Project context stop failed."));
		}

		sealed class FaultingStopBlockingProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public Task Started => _started.Task;
			public Task CancellationObserved => _cancellationObserved.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				try
				{
					await _release.Task.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					_cancellationObserved.TrySetResult();
					await _release.Task;
					throw;
				}
				return ProjectContextSnapshot.Empty;
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.FromException(new InvalidOperationException("Project context stop failed."));

			public void Release()
				=> _release.TrySetResult();
		}

		sealed class BlockingProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public Task Started => _started.Task;
			public Task CancellationObserved => _cancellationObserved.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				try
				{
					await _release.Task.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					_cancellationObserved.TrySetResult();
					throw;
				}
				return ProjectContextSnapshot.Empty;
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;

			public void Complete()
			{
				_release.TrySetResult();
			}
		}

		sealed class BlockingStartupProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _completeCancellation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _refreshCount;

			public Task Started => _started.Task;
			public Task CancellationObserved => _cancellationObserved.Task;
			public int RefreshCount => Volatile.Read(ref _refreshCount);

			public async Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				try
				{
					await _release.Task.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					_cancellationObserved.TrySetResult();
					await _completeCancellation.Task;
					throw;
				}
				return ProjectContextSnapshot.Empty;
			}

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _refreshCount);
				return Task.FromResult(ProjectContextSnapshot.Empty);
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;

			public void CompleteCancellation()
			{
				_completeCancellation.TrySetResult();
			}

			public void Release()
			{
				_release.TrySetResult();
				_completeCancellation.TrySetResult();
			}
		}

		sealed class BlockingProjectContextProvider : IProjectContextProvider
		{
			readonly TaskCompletionSource<ProjectContextDiscoveryResult> _release = new TaskCompletionSource<ProjectContextDiscoveryResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _discoveryCount;

			public string ProviderId => "blocking";
			public int DiscoveryCount => Volatile.Read(ref _discoveryCount);
			public Task Started => _started.Task;

			public async Task<ProjectContextDiscoveryResult> DiscoverAsync(CancellationToken cancellationToken)
			{
				Interlocked.Increment(ref _discoveryCount);
				_started.TrySetResult();
				return await _release.Task.WaitAsync(cancellationToken);
			}

			public void Complete()
			{
				_release.TrySetResult(new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), true));
			}
		}

		sealed class CachedBlockingProjectContextService : IProjectContextService
		{
			readonly ProjectContextSnapshot _cachedSnapshot;
			readonly ProjectContextSnapshot _refreshedSnapshot;
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public CachedBlockingProjectContextService(ProjectContextSnapshot cachedSnapshot, ProjectContextSnapshot refreshedSnapshot)
			{
				_cachedSnapshot = cachedSnapshot;
				_refreshedSnapshot = refreshedSnapshot;
			}

			public Task Started => _started.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(_cachedSnapshot);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				await _release.Task.WaitAsync(cancellationToken);
				return _refreshedSnapshot;
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;

			public void Complete()
			{
				_release.TrySetResult();
			}
		}

		sealed class BlockingStopProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _stopStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _refreshCount;

			public Task StopStarted => _stopStarted.Task;
			public int RefreshCount => Volatile.Read(ref _refreshCount);

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _refreshCount);
				return Task.FromResult(ProjectContextSnapshot.Empty);
			}

			public async Task StopAsync(CancellationToken cancellationToken = default)
			{
				_stopStarted.TrySetResult();
				await _release.Task.WaitAsync(cancellationToken);
			}

			public void Release()
			{
				_release.TrySetResult();
			}
		}

		sealed class ReorderingProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource<ProjectContextSnapshot> _first = new TaskCompletionSource<ProjectContextSnapshot>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<ProjectContextSnapshot> _second = new TaskCompletionSource<ProjectContextSnapshot>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _firstStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _secondStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _refreshCount;

			public Task FirstStarted => _firstStarted.Task;
			public Task SecondStarted => _secondStarted.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				if (Interlocked.Increment(ref _refreshCount) == 1)
				{
					_firstStarted.TrySetResult();
					return _first.Task;
				}

				_secondStarted.TrySetResult();
				return _second.Task;
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
			{
				Release();
				return Task.CompletedTask;
			}

			public void CompleteFirst(ProjectContextSnapshot snapshot)
			{
				_first.TrySetResult(snapshot);
			}

			public void CompleteSecond(ProjectContextSnapshot snapshot)
			{
				_second.TrySetResult(snapshot);
			}

			public void Release()
			{
				_first.TrySetResult(ProjectContextSnapshot.Empty);
				_second.TrySetResult(ProjectContextSnapshot.Empty);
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
		public async Task CachedWorkspaceProfilesAreAvailableBeforeMarketplaceRefreshCompletes()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000030"));
			DirectoryReference toolDir = WriteInstalledState(toolId, deploymentId);
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), """
				{
				  "runCommand": {
					"workspaceTool": true,
					"name": "$(DisplayName)",
					"fileName": "LauncherTool.exe",
					"arguments": ["$(ProjectFile)"]
				  }
				}
				""");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			ProjectContext refreshedContext = MakeProjectContext("provider", "refreshed", "Refreshed Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				MakeSnapshot(refreshedContext));
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, marketplace);

			try
			{
				catalog.Start();
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.False(catalog.InitialRefreshCompletedTask.IsCompleted);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(cachedContext.Id, profile.Id.ProjectContextId);
				Assert.Equal("Cached Profile", profile.Name);
			}
			finally
			{
				marketplace.Complete();
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StartupProjectContextRefreshDoesNotExposeLoadingState()
		{
			ToolId toolId = new ToolId("workspace-tool");
			BlockingProjectContextService contextService = new BlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.False(profileLoading.IsLoadingWorkspaceProfiles);
				contextService.Complete();
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task WorkspaceProfileLoadingNotificationFailureDoesNotFaultRefresh()
		{
			ToolId toolId = new ToolId("workspace-tool");
			BlockingProjectContextService contextService = new BlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			int throwingNotificationCount = 0;
			int successfulNotificationCount = 0;
			profileLoading.OnWorkspaceProfileLoadingChanged += () =>
			{
				Interlocked.Increment(ref throwingNotificationCount);
				throw new InvalidOperationException("Profile loading notification failed.");
			};
			profileLoading.OnWorkspaceProfileLoadingChanged += () => Interlocked.Increment(ref successfulNotificationCount);
			MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				Assert.Equal(2, throwingNotificationCount);
				Assert.Equal(2, successfulNotificationCount);
				Assert.False(profileLoading.IsLoadingWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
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

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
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

		[Fact]
		public async Task FreshLocallyValidCachedProfilesStartBackgroundPerforceWarmup()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				TaskCompletionSource profilesReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				Action onItemChanged = () =>
				{
					if (item.GetProfiles().Count > 0)
					{
						profilesReady.TrySetResult();
					}
				};
				item.OnItemChanged += onItemChanged;
				try
				{
					onItemChanged();
					await profilesReady.Task.WaitAsync(TimeSpan.FromSeconds(5.0));
				}
				finally
				{
					item.OnItemChanged -= onItemChanged;
				}

				Assert.Equal(context.Id, Assert.Single(item.GetProfiles()).Id.ProjectContextId);
				Assert.Equal(1, contextService.RefreshCount);

				MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				await (Task<ToolCatalogRefreshSummary>)pollMethod.Invoke(catalog, new object[] { CancellationToken.None })!;

				Assert.Equal(1, contextService.RefreshCount);
				Assert.Equal(context.Id, Assert.Single(item.GetProfiles()).Id.ProjectContextId);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MarketplacePublicationReplaysCachedProfilesWithoutStartingProjectContextPreparation()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			ProjectContext refreshedContext = MakeProjectContext("provider", "refreshed", "Refreshed Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeStaleSnapshot(cachedContext),
				MakeSnapshot(refreshedContext));
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, marketplace);
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				marketplace.Complete(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				catalog.UpdateMainThread();
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(cachedContext.Id, profile.Id.ProjectContextId);
				Assert.Equal("Cached Profile", profile.Name);
				Assert.Null(preparationTaskField.GetValue(catalog));
			}
			finally
			{
				marketplace.Complete();
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task FreshAuthoritativeEmptyCacheStillWarmsPerforceCache()
		{
			ToolId toolId = new ToolId("workspace-tool");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot());
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				await (Task<ToolCatalogRefreshSummary>)pollMethod.Invoke(catalog, new object[] { CancellationToken.None })!;

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MissingCachedProjectFileTriggersPerforceDiscoveryAndHidesProfile()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			File.Delete(context.ProjectFile);
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(5.0));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MissingCachedContextWorkingDirectoryTriggersPerforceDiscoveryAndHidesProfile()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" },
					WorkingDirectory = "$(BranchDir)/Missing"
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config)));

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(5.0));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MissingReferencedCachedContextPropertyTriggersPerforceDiscoveryAndHidesProfile()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			Dictionary<string, string> properties = new Dictionary<string, string>(context.Properties, StringComparer.OrdinalIgnoreCase);
			Assert.True(properties.Remove("BranchDir"));
			context = context with { Properties = properties };
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" },
					WorkingDirectory = "$(BranchDir)"
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config)));

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(5.0));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Theory]
		[InlineData(null)]
		[InlineData("$(StillMissing)")]
		public async Task UnresolvedReferencedCachedProviderPropertyTriggersPerforceDiscoveryAndHidesProfile(string? propertyValue)
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			if (propertyValue != null)
			{
				Dictionary<string, string> properties = new Dictionary<string, string>(context.Properties, StringComparer.OrdinalIgnoreCase)
				{
					["SourceControlLine"] = propertyValue
				};
				context = context with { Properties = properties };
			}
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName) - $(SourceControlLine)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" }
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config)));

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(5.0));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MissingRequiredProjectPathIsHandledLocallyAfterPerforceWarmup()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" },
					RequiredProjectPaths = new List<string> { "Config/ToolMarker.json" }
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Theory]
		[InlineData(null, false)]
		[InlineData("$(Executable)", false)]
		[InlineData("LauncherTool.exe", true)]
		public async Task InvalidWorkspaceToolTemplateDoesNotRequestProjectContextRefresh(string? fileName, bool includeNullArgument)
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = fileName!,
					Arguments = includeNullArgument ? new List<string> { null! } : new List<string> { "$(ProjectFile)" }
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config)));

				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				Assert.Equal(0, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task DriveRelativeCachedExecutableIsNotPublishedDuringPerforceWarmup()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Drive-relative executable syntax is Windows-specific.");
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "C:missing.exe",
					Arguments = new List<string> { "$(ProjectFile)" }
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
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
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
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

				Assert.True(profileGenerator.GenerateCount > 0);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				Assert.Single(item.GetProfiles());
				Assert.True(profileGenerator.GenerateCount > 0);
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
		public async Task StartupPreparesProjectContextsWithoutInstalledWorkspaceTool()
		{
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(MakeProjectContext("provider", "workspace-a", "Sample A")));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(new ToolId("regular-tool"), "Regular Tool", current: MakeCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(5.0));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				Assert.Equal(1, contextService.RefreshCount);
				Assert.False(profileLoading.IsLoadingWorkspaceProfiles);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task InstallingWorkspaceToolReusesFreshCachedProjectContexts()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", latest: MakeWorkspaceMarketplaceDeployment())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				Assert.Equal(1, contextService.RefreshCount);

				IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == toolId);
				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				TaskCompletionSource installed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				item.OnItemChanged += () =>
				{
					if (item.Current != null && item.Pending == null && profileItem.GetProfiles().Count == 1)
					{
						installed.TrySetResult();
					}
				};
				item.Install();
				await installed.Task.WaitAsync(TimeSpan.FromSeconds(5.0));
				Assert.Equal(1, contextService.RefreshCount);
				Assert.Equal(1, contextService.RefreshCount);
				Assert.Equal(context.Id, Assert.Single(profileItem.GetProfiles()).Id.ProjectContextId);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task WorkspaceProfilesRegenerateAfterToolDeploymentChanges()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			// This test invokes deployments directly, so automatic marketplace updates would duplicate the second deployment.
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment firstDeployment = MakeWorkspaceMarketplaceDeployment("000000000000000000000003");
			MarketplaceToolDeployment secondDeployment = MakeWorkspaceMarketplaceDeployment("000000000000000000000004");
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: firstDeployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

				Task firstUpdate = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					firstDeployment,
					new ToolDeploymentInfo(firstDeployment.Id, firstDeployment.Version),
					CancellationToken.None
				})!;
				await firstUpdate.WaitAsync(TimeSpan.FromSeconds(5.0));
				Task? firstPreparation = preparationTaskField.GetValue(catalog) as Task;
				if (firstPreparation != null)
				{
					await firstPreparation.WaitAsync(TimeSpan.FromSeconds(5.0));
				}
				catalog.UpdateMainThread();

				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				Assert.Equal(firstDeployment.Id, Assert.Single(profileItem.GetProfiles()).Id.DeploymentId);

				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: secondDeployment));
				Task secondUpdate = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					secondDeployment,
					new ToolDeploymentInfo(secondDeployment.Id, secondDeployment.Version),
					CancellationToken.None
				})!;
				await secondUpdate.WaitAsync(TimeSpan.FromSeconds(5.0));
				Task? secondPreparation = preparationTaskField.GetValue(catalog) as Task;
				if (secondPreparation != null)
				{
					await secondPreparation.WaitAsync(TimeSpan.FromSeconds(5.0));
				}
				catalog.UpdateMainThread();

				Assert.Equal(secondDeployment.Id, Assert.Single(profileItem.GetProfiles()).Id.DeploymentId);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task WorkspaceProfilesRegenerateWhenPreviousDeploymentProducedNoProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment firstDeployment = MakeWorkspaceMarketplaceDeploymentWithoutProfiles("000000000000000000000003");
			MarketplaceToolDeployment secondDeployment = MakeWorkspaceMarketplaceDeployment("000000000000000000000004");
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: firstDeployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

				Task firstUpdate = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					firstDeployment,
					new ToolDeploymentInfo(firstDeployment.Id, firstDeployment.Version),
					CancellationToken.None
				})!;
				await firstUpdate.WaitAsync(TimeSpan.FromSeconds(5.0));
				Task? firstPreparation = preparationTaskField.GetValue(catalog) as Task;
				if (firstPreparation != null)
				{
					await firstPreparation.WaitAsync(TimeSpan.FromSeconds(5.0));
				}
				catalog.UpdateMainThread();

				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				Assert.Empty(profileItem.GetProfiles());

				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: secondDeployment));
				Task secondUpdate = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					secondDeployment,
					new ToolDeploymentInfo(secondDeployment.Id, secondDeployment.Version),
					CancellationToken.None
				})!;
				await secondUpdate.WaitAsync(TimeSpan.FromSeconds(5.0));
				Task? secondPreparation = preparationTaskField.GetValue(catalog) as Task;
				if (secondPreparation != null)
				{
					await secondPreparation.WaitAsync(TimeSpan.FromSeconds(5.0));
				}
				catalog.UpdateMainThread();

				Assert.Equal(secondDeployment.Id, Assert.Single(profileItem.GetProfiles()).Id.DeploymentId);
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
		public async Task WorkspaceToolInstallDoesNotWaitForProjectContextPreparation()
		{
			ToolId toolId = new ToolId("workspace-tool");
			MarketplaceToolDeployment deployment = MakeWorkspaceMarketplaceDeployment();
			BlockingStartupProjectContextService contextService = new BlockingStartupProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				Task updateTask = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					deployment,
					new ToolDeploymentInfo(deployment.Id, deployment.Version),
					CancellationToken.None
				})!;

				await updateTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				Assert.NotNull(item.Current);
				Assert.Null(item.Pending);
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task RefreshEnabledPreparationRequestIsNotDroppedWhileCacheOnlyPreparationRuns()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			BlockingWorkspaceProfileGenerator profileGenerator = new BlockingWorkspaceProfileGenerator();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				NullToolLaunchSettingsService.Instance,
				profileGenerator);
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
			MethodInfo startPreparationMethod = typeof(ToolCatalog).GetMethod("StartProjectContextPreparation", BindingFlags.Instance | BindingFlags.NonPublic)!;
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				startPreparationMethod.Invoke(catalog, new object[] { false });
				await profileGenerator.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				startPreparationMethod.Invoke(catalog, new object[] { true });
				Task preparationTask = Assert.IsAssignableFrom<Task>(preparationTaskField.GetValue(catalog));

				profileGenerator.Release();
				await preparationTask.WaitAsync(TimeSpan.FromSeconds(1.0));

				Assert.Equal(4, profileGenerator.GenerateCount);
			}
			finally
			{
				profileGenerator.Release();
				await catalog.DisposeAsync();
			}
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
				await WaitForProfilesAsync(catalog, item, 2);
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
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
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

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				_ = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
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
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 2);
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

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				_ = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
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

		CurrentToolDeploymentInfo MakeWorkspaceCurrent()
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

		static ProjectContextSnapshot MakeFreshSnapshot(params ProjectContext[] contexts)
		{
			return new ProjectContextSnapshot
			{
				Contexts = contexts,
				LastAuthoritativeRefreshTime = DateTimeOffset.UtcNow
			};
		}

		static ProjectContextSnapshot MakeStaleSnapshot(params ProjectContext[] contexts)
		{
			return new ProjectContextSnapshot
			{
				Contexts = contexts,
				LastAuthoritativeRefreshTime = DateTimeOffset.UtcNow - TimeSpan.FromDays(2.0)
			};
		}

		ProjectContext MakeProjectContext(string providerId, string workspaceKey, string displayName)
		{
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = providerId, WorkspaceKey = workspaceKey };
			string workspaceRoot = Path.Combine(_tempRoot.FullName, "ProjectContexts", providerId, workspaceKey);
			Directory.CreateDirectory(workspaceRoot);
			string projectFile = Path.Combine(workspaceRoot, $"{workspaceKey}.uproject");
			File.WriteAllText(projectFile, String.Empty);
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
			{
				["DisplayName"] = displayName,
				["ProjectFile"] = projectFile,
				["ProjectDir"] = workspaceRoot,
				["WorkspaceRoot"] = workspaceRoot,
				["BranchDir"] = workspaceRoot
			};
			return new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = Path.GetFileName(projectFile) },
				Workspace = new SourceWorkspace
				{
					Id = workspaceId,
					RootDirectory = workspaceRoot,
					DisplayName = displayName,
					Properties = properties
				},
				ProjectFile = projectFile,
				Availability = ProjectContextAvailability.Available,
				Properties = properties
			};
		}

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
		public async Task InitialRefreshCompletesBeforeColdProjectContextDiscovery()
		{
			BlockingProjectContextProvider provider = new BlockingProjectContextProvider();
			await using ProjectContextService contextService = new ProjectContextService(
				new IProjectContextProvider[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromSeconds(1.0),
				null);
			ToolId toolId = new ToolId("workspace-tool");
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(1.0));
				await provider.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				provider.Complete();
				await catalog.DisposeAsync();
			}

			Assert.Equal(1, provider.DiscoveryCount);
		}

		[Fact]
		public async Task StartupProjectContextInitializationStartsOnlyOneRefresh()
		{
			ToolId toolId = new ToolId("workspace-tool");
			SequenceProjectContextService contextService = new SequenceProjectContextService(ProjectContextSnapshot.Empty);
			MarketplaceTool tool = MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent());
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, new ImmediateMarketplace(tool));

			try
			{
				ApplyAndFlush(catalog, tool);
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(1.0));

				Assert.Equal(1, contextService.RefreshCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StartupProjectContextPreparationDoesNotBlockMarketplaceRefresh()
		{
			BlockingStartupProjectContextService contextService = new BlockingStartupProjectContextService();
			ToolId toolId = new ToolId("workspace-tool");
			MarketplaceTool tool = MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent());
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(tool));
			ApplyAndFlush(catalog, tool);

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));

				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
				Assert.Equal(1, summary.ToolCount);
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task DisposeCancelsAndAwaitsStartupProjectContextInitialization()
		{
			BlockingStartupProjectContextService contextService = new BlockingStartupProjectContextService();
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolId toolId = new ToolId("workspace-tool");
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, marketplace);
			Task? disposeTask = null;

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(1.0));

				disposeTask = catalog.DisposeAsync().AsTask();
				await contextService.CancellationObserved.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(disposeTask.IsCompleted);

				contextService.CompleteCancellation();
				await disposeTask.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.Equal(0, contextService.RefreshCount);
			}
			finally
			{
				marketplace.Complete();
				contextService.Release();
				if (disposeTask != null)
				{
					await disposeTask;
				}
				else
				{
					await catalog.DisposeAsync();
				}
			}
		}

		[Fact]
		public async Task DisposeCancelsBackgroundProjectContextRefresh()
		{
			BlockingProjectContextService contextService = new BlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(new ToolId("workspace-tool"), "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				await catalog.DisposeAsync();
				await contextService.CancellationObserved.WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				contextService.Complete();
			}
		}

		[Fact]
		public async Task CallerCancellationDoesNotCancelSharedStop()
		{
			BlockingStopProjectContextService contextService = new BlockingStopProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();

			try
			{
				Task cancelledWait = catalog.StopAsync(cancellationSource.Token);
				await contextService.StopStarted.WaitAsync(TimeSpan.FromSeconds(1.0));
				cancellationSource.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => cancelledWait);

				Task survivingWait = catalog.StopAsync(CancellationToken.None);
				Assert.False(survivingWait.IsCompleted);
				contextService.Release();
				await survivingWait.WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StopContinuesAfterProjectContextCancellationCallbackFailure()
		{
			BlockingStopProjectContextService contextService = new BlockingStopProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			TaskCompletionSource callbackInvoked = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			FieldInfo? cancellationSourceField = typeof(ToolCatalog).GetField("_projectContextRefreshCancellationSource", BindingFlags.Instance | BindingFlags.NonPublic);
			Assert.NotNull(cancellationSourceField);
			CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(cancellationSourceField!.GetValue(catalog));

			try
			{
				using CancellationTokenRegistration registration = cancellationSource.Token.Register(() =>
				{
					callbackInvoked.TrySetResult();
					throw new InvalidOperationException("Cancellation callback failed.");
				});

				Task stop = catalog.StopAsync(CancellationToken.None);
				await callbackInvoked.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				await contextService.StopStarted.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(stop.IsCompleted);

				contextService.Release();
				await stop;
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StopAndDisposeAreIdempotent()
		{
			ToolCatalog catalog = CreateCatalog();

			await catalog.StopAsync(CancellationToken.None);
			await catalog.DisposeAsync();
			await catalog.StopAsync(CancellationToken.None);
			await catalog.DisposeAsync();
		}

		[Fact]
		public async Task DisposeCleansResourcesAfterProjectContextStopFailure()
		{
			ToolCatalog catalog = CreateCatalogWithContexts(new FaultingStopProjectContextService());
			FieldInfo? cancellationSourceField = typeof(ToolCatalog).GetField("_projectContextRefreshCancellationSource", BindingFlags.Instance | BindingFlags.NonPublic);
			FieldInfo? msiSemaphoreField = typeof(ToolCatalog).GetField("_msiSemaphore", BindingFlags.Instance | BindingFlags.NonPublic);
			Assert.NotNull(cancellationSourceField);
			Assert.NotNull(msiSemaphoreField);
			CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(cancellationSourceField!.GetValue(catalog));
			SemaphoreSlim msiSemaphore = Assert.IsType<SemaphoreSlim>(msiSemaphoreField!.GetValue(catalog));

			try
			{
				await Assert.ThrowsAsync<InvalidOperationException>(() => catalog.DisposeAsync().AsTask());
				Assert.Throws<ObjectDisposedException>(() => _ = cancellationSource.Token);
				Assert.Throws<ObjectDisposedException>(() => msiSemaphore.Wait(0));
				await Assert.ThrowsAsync<InvalidOperationException>(() => catalog.DisposeAsync().AsTask());
			}
			finally
			{
				_ = await Record.ExceptionAsync(() => catalog.DisposeAsync().AsTask());
			}
		}

		[Fact]
		public async Task StopAwaitsProjectContextTasksAfterServiceStopFailure()
		{
			FaultingStopBlockingProjectContextService contextService = new FaultingStopBlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			Task? disposeTask = null;

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				disposeTask = catalog.DisposeAsync().AsTask();
				await contextService.CancellationObserved.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(disposeTask.IsCompleted);

				contextService.Release();
				await Assert.ThrowsAsync<InvalidOperationException>(() => disposeTask);
			}
			finally
			{
				contextService.Release();
				if (disposeTask != null)
				{
					_ = await Record.ExceptionAsync(() => disposeTask);
				}
				else
				{
					_ = await Record.ExceptionAsync(() => catalog.DisposeAsync().AsTask());
				}
			}
		}

		[Fact]
		public async Task DisposeContinuesAfterFaultedProjectContextRefresh()
		{
			ToolCatalog catalog = CreateCatalog();
			FieldInfo? refreshTaskField = typeof(ToolCatalog).GetField("_projectContextRefreshTask", BindingFlags.Instance | BindingFlags.NonPublic);
			Assert.NotNull(refreshTaskField);
			refreshTaskField!.SetValue(catalog, Task.FromException(new InvalidOperationException("Refresh failed.")));

			try
			{
				await catalog.DisposeAsync();
			}
			finally
			{
				refreshTaskField.SetValue(catalog, null);
				await catalog.DisposeAsync();
			}
		}

		sealed class BlockingWorkspaceProfileGenerator : IWorkspaceProfileGenerator
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _generateCount;

			public Task Started => _started.Task;
			public int GenerateCount => Volatile.Read(ref _generateCount);

			public IReadOnlyList<WorkspaceToolProfile> GenerateProfiles(ToolCommand template, IReadOnlyList<ProjectContext> contexts)
			{
				if (Interlocked.Increment(ref _generateCount) == 1)
				{
					_started.TrySetResult();
					_release.Task.GetAwaiter().GetResult();
				}

				return new WorkspaceProfileGenerator().GenerateProfiles(template, contexts);
			}

			public void Release()
			{
				_release.TrySetResult();
			}
		}

		[Fact]
		public async Task OlderProjectContextRefreshCannotOverwriteNewerProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext olderContext = MakeProjectContext("provider", "older", "Older Profile");
			ProjectContext newerContext = MakeProjectContext("provider", "newer", "Newer Profile");
			ReorderingProjectContextService contextService = new ReorderingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task olderRefresh = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.FirstStarted.WaitAsync(TimeSpan.FromSeconds(1.0));
				Task newerRefresh = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.SecondStarted.WaitAsync(TimeSpan.FromSeconds(1.0));

				contextService.CompleteSecond(MakeSnapshot(newerContext));
				await newerRefresh;
				contextService.CompleteFirst(MakeSnapshot(olderContext));
				await olderRefresh;
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(newerContext.Id, profile.Id.ProjectContextId);
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CatalogDoesNotStartProjectContextRefreshAfterShutdownBegins()
		{
			BlockingStopProjectContextService contextService = new BlockingStopProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);

			try
			{
				Task stop = catalog.StopAsync(CancellationToken.None);
				await contextService.StopStarted.WaitAsync(TimeSpan.FromSeconds(1.0));

				MethodInfo startMethod = typeof(ToolCatalog).GetMethod("StartProjectContextRefresh", BindingFlags.Instance | BindingFlags.NonPublic)!;
				startMethod.Invoke(catalog, new object[] { CancellationToken.None });

				Assert.Equal(0, contextService.RefreshCount);
				contextService.Release();
				await stop;
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CompleteEmptyProjectContextRefreshRemovesCachedProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				ProjectContextSnapshot.Empty);
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);

				Task refreshTask = GetProjectContextRefreshTask(catalog);
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				catalog.UpdateMainThread();

				Assert.Empty(item.GetProfiles());
				Assert.False(item.CanRun);
				Assert.False(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task IncompleteProjectContextRefreshKeepsCachedProfilesAndMarksThemStale()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				new ProjectContextSnapshot
				{
					Contexts = Array.Empty<ProjectContext>(),
					IsComplete = false
				});
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);
				Assert.False(profileLoading.HasStaleWorkspaceProfiles);

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				catalog.UpdateMainThread();

				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);
				Assert.True(item.CanRun);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StaleCachedSnapshotStartsAuthoritativeRefreshDuringCacheOnlyPreparation()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeStaleSnapshot(cachedContext),
				MakeSnapshot(cachedContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task IncompleteProjectContextRefreshMergesCachedAndRefreshedProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedFirst = MakeProjectContext("provider", "first", "Cached First");
			ProjectContext cachedSecond = MakeProjectContext("provider", "second", "Cached Second");
			ProjectContext refreshedFirst = MakeProjectContext("provider", "first", "Refreshed First");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedFirst, cachedSecond),
				new ProjectContextSnapshot
				{
					Contexts = new[] { refreshedFirst },
					IsComplete = false
				});
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 2);
				Assert.Equal(2, item.GetProfiles().Count);

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				catalog.UpdateMainThread();

				IReadOnlyList<ToolLaunchProfile> profiles = item.GetProfiles();
				Assert.Equal(2, profiles.Count);
				Assert.Equal("Refreshed First", Assert.Single(profiles.Where(profile => profile.Id.ProjectContextId == refreshedFirst.Id)).Name);
				Assert.Equal("Cached Second", Assert.Single(profiles.Where(profile => profile.Id.ProjectContextId == cachedSecond.Id)).Name);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task IncompleteProjectContextRefreshUsesReturnedUnavailableContextWithEquivalentPath()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows project path identity.");
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedFirst = MakeProjectContext("provider", "first", "Cached First");
			ProjectContext cachedSecond = MakeProjectContext("provider", "second", "Cached Second");
			ProjectContext unavailableFirst = cachedFirst with
			{
				Id = cachedFirst.Id with
				{
					ProjectPath = cachedFirst.Id.ProjectPath
						.Replace(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
						.ToLowerInvariant()
				},
				Availability = ProjectContextAvailability.Unavailable,
				UnavailableReason = "Workspace is unavailable."
			};
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedFirst, cachedSecond),
				new ProjectContextSnapshot
				{
					Contexts = new[] { unavailableFirst },
					IsComplete = false
				});
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(cachedSecond.Id, profile.Id.ProjectContextId);
				Assert.True(item.CanRun);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task ExplicitProjectContextRefreshKeepsCachedProfilesAndMarksThemStale()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			FaultingProjectContextService contextService = new FaultingProjectContextService(MakeSnapshot(cachedContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);
				Assert.True(item.CanRun);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task SilentStartupProjectContextRefreshFailureDoesNotExposeStaleStatus()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			FaultingProjectContextService contextService = new FaultingProjectContextService(MakeSnapshot(cachedContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				Task refreshTask = GetProjectContextRefreshTask(catalog);
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(5.0));
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);
				Assert.False(profileLoading.IsLoadingWorkspaceProfiles);
				Assert.False(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StartupProjectContextLoadCannotOverwriteNewerProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			ProjectContext refreshedContext = MakeProjectContext("provider", "refreshed", "Refreshed Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				MakeSnapshot(refreshedContext));
			BlockingWorkspaceProfileGenerator profileGenerator = new BlockingWorkspaceProfileGenerator();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				NullToolLaunchSettingsService.Instance,
				profileGenerator,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				using CancellationTokenSource initializationCancellationSource = new CancellationTokenSource();
				Task initializeTask = Task.Run(async () =>
				{
					Task task = (Task)initializeMethod.Invoke(catalog, new object[] { false, initializationCancellationSource.Token })!;
					await task;
				});
				await profileGenerator.Started.WaitAsync(TimeSpan.FromSeconds(1.0));

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				contextService.Complete();
				await refreshTask;
				catalog.UpdateMainThread();
				IToolProfileCatalogItem refreshedItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Equal(refreshedContext.Id, Assert.Single(refreshedItem.GetProfiles()).Id.ProjectContextId);
				Assert.Equal(2, profileGenerator.GenerateCount);

				initializationCancellationSource.Cancel();
				profileGenerator.Release();
				await initializeTask;
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(refreshedContext.Id, profile.Id.ProjectContextId);
			}
			finally
			{
				profileGenerator.Release();
				await catalog.DisposeAsync();
			}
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
			Assert.Equal(DirectoryReference.Combine(_tempRoot, "Current").FullName, extension.ToolDir.FullName);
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
