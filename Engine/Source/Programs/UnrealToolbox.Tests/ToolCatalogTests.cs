// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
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
		const string ManifestProductCode = "ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF";
		const string PreviousManifestProductCode = "11111111-2222-4333-8444-555555555555";
		const string LegacyMsiProductCode = "22222222-2222-4222-8222-222222222222";
		const string TestSystemMsiExecPath = @"C:\\Windows\\System32\\msiexec.exe";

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

		record class PersistedToolState(
			ToolId ToolId,
			ToolDeploymentId DeploymentId,
			string? CurrentMsiProductCode = null,
			bool? CurrentMsiManualInstall = null,
			bool? CurrentMsiRequiresElevation = null,
			bool IsPinned = false,
			bool IncludeCurrent = true);

		DirectoryReference WriteState(params PersistedToolState[] persistedItems)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			List<object> items = new List<object>();
			foreach (PersistedToolState persistedItem in persistedItems)
			{
				object? current = persistedItem.IncludeCurrent
					? new
					{
						id = persistedItem.DeploymentId.ToString(),
						version = "1.0.1",
					}
					: null;
				items.Add(new
				{
					id = persistedItem.ToolId.ToString(),
					name = persistedItem.ToolId.ToString(),
					description = "Test tool",
					current,
					currentMsiProductCode = persistedItem.CurrentMsiProductCode,
					currentMsiManualInstall = persistedItem.CurrentMsiManualInstall,
					currentMsiRequiresElevation = persistedItem.CurrentMsiRequiresElevation,
					isPinned = persistedItem.IsPinned,
				});
			}

			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new { autoUpdate = false, items }));
			return DirectoryReference.Combine(_toolsDir, persistedItems[0].ToolId.ToString(), persistedItems[0].DeploymentId.ToString());
		}

		static async Task SaveStateAsync(ToolCatalog catalog)
		{
			MethodInfo saveStateMethod = typeof(ToolCatalog).GetMethod("SaveStateAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task saveTask = Assert.IsAssignableFrom<Task>(saveStateMethod.Invoke(catalog, new object[] { CancellationToken.None }));
			await saveTask;
		}

		static async Task<MsiProcessResult> InvokeMsiCommandRunnerAsync(ToolCatalog catalog, ProcessStartInfo startInfo)
		{
			MethodInfo runMsiCommandMethod = typeof(ToolCatalog).GetMethod("RunMsiCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task<MsiProcessResult> resultTask = Assert.IsAssignableFrom<Task<MsiProcessResult>>(runMsiCommandMethod.Invoke(catalog, new object[] { "test", startInfo, CancellationToken.None }));
			return await resultTask;
		}

		ToolCatalog CreateCatalogWithStateWriter(CatalogStateWriter stateWriter)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				stateWriter: stateWriter);
		}

		ToolCatalog CreateCatalogWithMsiSeams(
			MsiCommandRunner msiCommandRunner,
			MsiPackageProductCodeReader msiPackageProductCodeReader,
			MsiProductRegistrationQuery msiProductRegistrationQuery,
			MsiWindowsPredicate isWindows,
			MsiExecutablePathResolver msiExecutablePath,
			Action? requestCleanup = null,
			CatalogStateWriter? stateWriter = null)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				requestCleanup: requestCleanup,
				stateWriter: stateWriter,
				msiCommandRunner: msiCommandRunner,
				msiPackageProductCodeReader: msiPackageProductCodeReader,
				msiProductRegistrationQuery: msiProductRegistrationQuery,
				isWindows: isWindows,
				msiExecutablePath: msiExecutablePath);
		}

		static void InterlockedMax(ref int location, int value)
		{
			int current;
			do
			{
				current = Volatile.Read(ref location);
				if (current >= value)
				{
					return;
				}
			}
			while (Interlocked.CompareExchange(ref location, value, current) != current);
		}

		static object? GetDeploymentTaskOrNull(ToolCatalog catalog, ToolId toolId)
		{
			FieldInfo itemsField = typeof(ToolCatalog).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!;
			object? items = itemsField.GetValue(catalog);
			Assert.NotNull(items);
			object? item = items!.GetType().GetProperty("Item")?.GetValue(items, new object[] { toolId });
			Assert.NotNull(item);
			FieldInfo deploymentTaskField = item.GetType().GetField("_deploymentTask", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!;
			return deploymentTaskField.GetValue(item);
		}

		static object GetDeploymentTask(ToolCatalog catalog, ToolId toolId)
		{
			object? deploymentTask = GetDeploymentTaskOrNull(catalog, toolId);
			Assert.NotNull(deploymentTask);
			return deploymentTask!;
		}

		static async Task WaitForDeploymentTaskAsync(object deploymentTask)
		{
			FieldInfo taskField = deploymentTask.GetType().GetField("_task", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task task = Assert.IsAssignableFrom<Task>(taskField.GetValue(deploymentTask));
			await task.WaitAsync(TimeSpan.FromSeconds(5));
		}

		static bool GetDeploymentTaskIsCompleted(object deploymentTask)
		{
			PropertyInfo isCompletedProperty = deploymentTask.GetType().GetProperty("IsCompleted", BindingFlags.Instance | BindingFlags.Public)!;
			return Assert.IsType<bool>(isCompletedProperty.GetValue(deploymentTask));
		}

		static object? GetDeploymentTaskCancellationSource(object deploymentTask)
		{
			FieldInfo cancellationSourceField = deploymentTask.GetType().GetField("_cancellationSource", BindingFlags.Instance | BindingFlags.NonPublic)!;
			return cancellationSourceField.GetValue(deploymentTask);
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

		static FileReference WriteManifestMsi(DirectoryInfo toolDirectory, string manifestName, string packageRelativePath, string productCode, bool manualInstall = false, bool requiresElevation = false, bool hidden = false)
		{
			string packagePath = Path.Combine(toolDirectory.FullName, packageRelativePath.Replace('/', Path.DirectorySeparatorChar));
			string packageDirectory = Path.GetDirectoryName(packagePath) ?? throw new InvalidOperationException("The test MSI package path must have a directory.");
			Directory.CreateDirectory(packageDirectory);
			File.WriteAllBytes(packagePath, Array.Empty<byte>());

			string manifest = JsonSerializer.Serialize(new
			{
				manualInstall,
				requiresElevation,
				hidden,
				installer = new
				{
					type = "msi",
					path = packageRelativePath,
					productCode,
				},
				runCommand = new
				{
					fileName = "Tool.exe",
				},
			});
			File.WriteAllText(Path.Combine(toolDirectory.FullName, manifestName), manifest);
			return new FileReference(packagePath);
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

		sealed class SinglePostSynchronizationContext : SynchronizationContext
		{
			readonly object _lockObject = new object();
			TaskCompletionSource _postQueued = CreatePostQueuedSource();
			SendOrPostCallback? _callback;
			object? _state;

			static TaskCompletionSource CreatePostQueuedSource()
				=> new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public override void Post(SendOrPostCallback d, object? state)
			{
				lock (_lockObject)
				{
					_callback = d;
					_state = state;
					_postQueued.TrySetResult();
				}
			}

			public void Reset()
			{
				lock (_lockObject)
				{
					_callback = null;
					_state = null;
					_postQueued = CreatePostQueuedSource();
				}
			}

			public async Task RunPostAsync()
			{
				Task postQueuedTask;
				lock (_lockObject)
				{
					postQueuedTask = _postQueued.Task;
				}
				await postQueuedTask.WaitAsync(TimeSpan.FromSeconds(5));

				SendOrPostCallback callback;
				object? state;
				lock (_lockObject)
				{
					callback = _callback ?? throw new InvalidOperationException("Synchronization callback was not captured.");
					state = _state;
				}
				callback(state);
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
		public async Task DisabledUnrealGameSyncMarketplacePrunesUnavailableCachedEntriesEvenWhenPinned()
		{
			// Pinning must not retain an unavailable UGS card. Installed tools remain so they can still be removed.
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
			Assert.DoesNotContain(catalogItems, item => item.Id == pinnedId);
			IToolCatalogItem installedItem = Assert.Single(catalogItems, item => item.Id == installedId);
			Assert.NotNull(installedItem.Current);
			Assert.Null(installedItem.Latest);

			// The startup reconciliation must survive shutdown before the asynchronous refresh saves state.
			byte[]? persistedData = FileTransaction.ReadAllBytes(_configFile);
			Assert.NotNull(persistedData);
			using JsonDocument persistedState = JsonDocument.Parse(persistedData);
			JsonElement[] persistedItems = persistedState.RootElement.GetProperty("items").EnumerateArray().ToArray();
			Assert.DoesNotContain(persistedItems, item => item.GetProperty("id").GetString() == uninstalledId.ToString());
			Assert.DoesNotContain(persistedItems, item => item.GetProperty("id").GetString() == pinnedId.ToString());
			JsonElement persistedInstalledItem = Assert.Single(persistedItems, item => item.GetProperty("id").GetString() == installedId.ToString());
			Assert.Equal(JsonValueKind.Null, persistedInstalledItem.GetProperty("latestMarketplace").ValueKind);
		}

		[Fact]
		public async Task SuccessfulUninstallRemovesPinnedItemWithoutAvailableDeployment()
		{
			// A pin controls ordering only. It must not leave a dead card after the last usable deployment is removed.
			ToolId toolId = new ToolId("pinned-unavailable-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Pinned Unavailable Tool", current: MakeCurrent(), source: source));
			catalog.SetPinned(toolId, true);
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.IsPinned);
			Assert.Null(item.Latest);
			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();

			item.Uninstall();
			FieldInfo deploymentTaskField = item.GetType().GetField("_deploymentTask", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!;
			object? deploymentTask = deploymentTaskField.GetValue(item);
			Assert.NotNull(deploymentTask);
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();

			Assert.Empty(((IToolCatalog)catalog).Items);
			byte[]? persistedData = FileTransaction.ReadAllBytes(_configFile);
			Assert.NotNull(persistedData);
			using JsonDocument persistedState = JsonDocument.Parse(persistedData);
			Assert.Empty(persistedState.RootElement.GetProperty("items").EnumerateArray().ToArray());
		}

		[Fact]
		public async Task FailedUninstallRemainsVisibleAfterAuthoritativeRefresh()
		{
			// An unavailable tool is still installed until its uninstall command succeeds.
			ToolId toolId = new ToolId("failed-uninstall-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ToolConfig config = new ToolConfig
			{
				UninstallCommand = new ToolCommand { FileName = $"missing-uninstall-{Guid.NewGuid():N}.exe" }
			};

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Failed Uninstall Tool", current: MakeCurrent(config: config), source: source));
			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();

			IToolCatalogItem retainedItem = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(toolId, retainedItem.Id);
			Assert.NotNull(retainedItem.Current);
			Assert.True(retainedItem.Pending?.Failed);
		}

		[Fact]
		public async Task ShutdownWaitsForSuccessfulUninstallStateWrite()
		{
			ToolId toolId = new ToolId("uninstall-shutdown-race-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			TaskCompletionSource stateWriteStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseStateWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			CatalogStateWriter stateWriter = async (file, data, cancellationToken) =>
			{
				using JsonDocument state = JsonDocument.Parse(data);
				if (state.RootElement.GetProperty("items").GetArrayLength() == 0)
				{
					stateWriteStarted.TrySetResult();
					await releaseStateWrite.Task.WaitAsync(cancellationToken);
				}
				FileReference.WriteAllBytes(file, data);
			};

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(stateWriter);
			ApplyAndFlush(catalog, MakeTool(toolId, "Uninstall Shutdown Race", current: MakeCurrent(), source: source));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();
			item.Uninstall();
			await stateWriteStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));

			Task stopTask = catalog.StopAsync(CancellationToken.None);
			try
			{
				Assert.False(stopTask.IsCompleted);
			}
			finally
			{
				releaseStateWrite.TrySetResult();
				await stopTask.WaitAsync(TimeSpan.FromSeconds(5));
			}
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
		public async Task ManifestMsiStateRetainsCurrentAndAppliesPersistedLifecyclePolicyWithoutDeploymentDirectory()
		{
			ToolId toolId = new ToolId("manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000014"));
			WriteState(
				new PersistedToolState(
					toolId,
					deploymentId,
					CurrentMsiProductCode: "ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF",
					CurrentMsiManualInstall: true,
					CurrentMsiRequiresElevation: false));

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			Assert.True(item.Current.Config.ManualInstall);
			Assert.False(item.Current.Config.RequiresElevation);
		}

		[Fact]
		public async Task RefreshReconcilesMissingManifestMsiUsingPersistedProductCode()
		{
			ToolId toolId = new ToolId("missing-manifest-msi-refresh-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000059"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: true,
				IsPinned: true));

			List<string> registrationQueries = new List<string>();
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Refresh reconciliation must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries.Add(productCode);
					return false;
				},
				() => true,
				() => TestSystemMsiExecPath);

			ApplyAndFlush(catalog, MakeTool(toolId, "Missing Manifest MSI Refresh"));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(new[] { PreviousManifestProductCode }, registrationQueries);
			Assert.Null(item.Current);
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Fact]
		public async Task RefreshDefersManifestMsiReconciliationWhileDeploymentTaskIsIncomplete()
		{
			ToolId toolId = new ToolId("in-flight-manifest-msi-refresh-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000060"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000061"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: true));

			bool productIsRegistered = true;
			int registrationQueries = 0;
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("The blocked deployment does not run an MSI.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ =>
				{
					registrationQueries++;
					return productIsRegistered;
				},
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;

			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
				},
			};
			ApplyAndFlush(catalog, MakeTool(toolId, "In-Flight Manifest MSI Refresh", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				int queriesBeforeRefresh = registrationQueries;
				productIsRegistered = false;

				ApplyAndFlush(catalog, MakeTool(toolId, "In-Flight Manifest MSI Refresh", latest: deployment));

				Assert.Equal(queriesBeforeRefresh, registrationQueries);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(previousDeploymentId, current.Id);
				Assert.False(current.Config.ManualInstall);
				Assert.True(current.Config.RequiresElevation);
			}
			finally
			{
				releaseExtract.TrySetResult();
				await WaitForDeploymentTaskAsync(deploymentTask);
			}
		}

		[Fact]
		public async Task RefreshDefersManifestMsiReconciliationAfterTerminalGatePoisoning()
		{
			ToolId toolId = new ToolId("poisoned-manifest-msi-refresh-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000062"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000063"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			bool previousProductIsRegistered = true;
			int registrationQueries = 0;
			MsiCommandRunner runner = (_, _, _) =>
				Task.FromResult(new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed")));
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries++;
					return productCode == PreviousManifestProductCode && previousProductIsRegistered;
				},
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Poisoned Manifest MSI Refresh", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			CurrentToolDeploymentInfo currentBeforeRefresh = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, currentBeforeRefresh.Id);

			registrationQueries = 0;
			previousProductIsRegistered = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Poisoned Manifest MSI Refresh", latest: deployment));

			Assert.Equal(0, registrationQueries);
			CurrentToolDeploymentInfo currentAfterRefresh = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, currentAfterRefresh.Id);
			Assert.False(currentAfterRefresh.Config.ManualInstall);
			Assert.False(currentAfterRefresh.Config.RequiresElevation);
		}

		[Fact]
		public async Task AutomaticManifestMsiUpdateIsSuppressedOffWindowsWithoutExtraction()
		{
			ToolId toolId = new ToolId("off-windows-manifest-msi-auto-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000064"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000065"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			int registrationQueries = 0;
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Off-Windows automatic updates must not start MSI.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Off-Windows automatic updates must not read MSI identity.");
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ =>
				{
					registrationQueries++;
					return false;
				},
				() => false,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = true;

			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (directory, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode);
				},
			};

			object? deploymentTask = null;
			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Off-Windows Manifest MSI Auto Update", latest: deployment));

				deploymentTask = GetDeploymentTaskOrNull(catalog, toolId);
				Assert.Null(deploymentTask);
				Assert.False(extractStarted.Task.IsCompleted);
				Assert.Equal(0, registrationQueries);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(Assert.Single(((IToolCatalog)catalog).Items).Current);
				Assert.Equal(previousDeploymentId, current.Id);
			}
			finally
			{
				releaseExtract.TrySetResult();
				if (deploymentTask != null)
				{
					await WaitForDeploymentTaskAsync(deploymentTask);
				}
			}
		}

		[Fact]
		public async Task AutomaticRefreshDoesNotSupersedeAnActiveUserInstall()
		{
			ToolId toolId = new ToolId("active-user-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000066"));
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			CurrentToolDeploymentInfo current = MakeCurrent();
			ApplyAndFlush(catalog, MakeTool(toolId, "Active User Install", current: current, latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			ToolCatalog.DeploymentTask userTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			try
			{
				await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				catalog.AutoUpdate = true;

				ApplyAndFlush(catalog, MakeTool(toolId, "Active User Install", current: current, latest: deployment));

				Assert.Same(userTask, GetDeploymentTask(catalog, toolId));
				Assert.False(userTask.IsAutomaticUpdate);
			}
			finally
			{
				releaseExtract.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
		}

		[Fact]
		public async Task AutomaticRefreshDoesNotSupersedeAnActiveUserRemoval()
		{
			ToolId toolId = new ToolId("active-user-removal-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000067"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000068"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MsiCommandRunner runner = async (_, startInfo, _) =>
			{
				Assert.Equal("/x", startInfo.ArgumentList[0]);
				runnerStarted.TrySetResult();
				await releaseRunner.Task;
				return new MsiProcessResult(true, true, false, 1603, null);
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode,
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0");
			ApplyAndFlush(catalog, MakeTool(toolId, "Active User Removal", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			ToolCatalog.DeploymentTask userTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			try
			{
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				catalog.AutoUpdate = true;

				ApplyAndFlush(catalog, MakeTool(toolId, "Active User Removal", latest: deployment));

				Assert.Same(userTask, GetDeploymentTask(catalog, toolId));
				Assert.False(userTask.IsAutomaticUpdate);
			}
			finally
			{
				releaseRunner.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
		}

		[Fact]
		public async Task AutomaticRefreshDoesNotDuplicateAnActiveTarget()
		{
			ToolId toolId = new ToolId("automatic-refresh-deduplication-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000069"));
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			CurrentToolDeploymentInfo current = MakeCurrent();
			ApplyAndFlush(catalog, MakeTool(toolId, "Automatic Refresh Deduplication", current: current, latest: deployment));

			ToolCatalog.DeploymentTask automaticTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			try
			{
				await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				ApplyAndFlush(catalog, MakeTool(toolId, "Automatic Refresh Deduplication", current: current, latest: deployment));

				Assert.Same(automaticTask, GetDeploymentTask(catalog, toolId));
				Assert.True(automaticTask.IsAutomaticUpdate);
			}
			finally
			{
				releaseExtract.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
		}

		[Fact]
		public async Task AutomaticRefreshSupersedesAnOlderAutomaticTarget()
		{
			ToolId toolId = new ToolId("automatic-refresh-supersession-tool");
			ToolDeploymentId firstDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000070"));
			ToolDeploymentId secondDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000071"));
			TaskCompletionSource firstExtractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondExtractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment firstDeployment = new MarketplaceToolDeployment(firstDeploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					firstExtractStarted.TrySetResult();
					await releaseFirstExtract.Task.WaitAsync(cancellationToken);
				},
			};
			MarketplaceToolDeployment secondDeployment = new MarketplaceToolDeployment(secondDeploymentId, "3.0")
			{
				ExtractAsync = (directory, _) =>
				{
					secondExtractStarted.TrySetResult();
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					return Task.CompletedTask;
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			CurrentToolDeploymentInfo current = MakeCurrent();
			ApplyAndFlush(catalog, MakeTool(toolId, "Automatic Refresh Supersession", current: current, latest: firstDeployment));

			ToolCatalog.DeploymentTask firstTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			try
			{
				await firstExtractStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				ApplyAndFlush(catalog, MakeTool(toolId, "Automatic Refresh Supersession", current: current, latest: secondDeployment));

				ToolCatalog.DeploymentTask secondTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
				Assert.NotSame(firstTask, secondTask);
				Assert.True(firstTask.IsAutomaticUpdate);
				Assert.True(secondTask.IsAutomaticUpdate);
				await secondExtractStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await WaitForDeploymentTaskAsync(secondTask);
			}
			finally
			{
				releaseFirstExtract.TrySetResult();
				item.Cancel();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
		}

		[Fact]
		public async Task AutomaticManifestMsiUpdateCanIgnoreLegacyMarketplaceMsiMetadata()
		{
			ToolId toolId = new ToolId("manifest-msi-auto-update-with-legacy-metadata-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000072"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000073"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			bool targetProductIsRegistered = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				targetProductIsRegistered = true;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode || (productCode == ManifestProductCode && targetProductIsRegistered),
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = true;

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Auto Update With Legacy Metadata", latest: deployment, msiProductId: LegacyMsiProductCode));

			ToolCatalog.DeploymentTask automaticTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			await WaitForDeploymentTaskAsync(automaticTask);
			catalog.UpdateMainThread();

			Assert.True(automaticTask.IsAutomaticUpdate);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(Assert.Single(((IToolCatalog)catalog).Items).Current);
			Assert.Equal(deploymentId, current.Id);
		}

		[Fact]
		public async Task PersistedManualManifestMsiPolicySuppressesAutomaticUpdate()
		{
			ToolId toolId = new ToolId("manual-manifest-msi-auto-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000074"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000075"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: false));

			int extractionCount = 0;
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Manual manifest MSI policy must suppress automatic installer execution.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Manual manifest MSI policy must suppress automatic package inspection.");
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode,
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = true;

			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = (_, _) =>
				{
					extractionCount++;
					return Task.CompletedTask;
				},
			};
			ApplyAndFlush(catalog, MakeTool(toolId, "Manual Manifest MSI Auto Update", latest: deployment, msiProductId: LegacyMsiProductCode));

			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, extractionCount);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(Assert.Single(((IToolCatalog)catalog).Items).Current);
			Assert.Equal(previousDeploymentId, current.Id);
		}

		[Fact]
		public async Task InvalidManifestMsiProductCodeClearsCurrentAndManifestState()
		{
			ToolId toolId = new ToolId("invalid-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000015"));
			WriteState(
				new PersistedToolState(
					toolId,
					deploymentId,
					CurrentMsiProductCode: "not-a-product-code",
					CurrentMsiManualInstall: true,
					CurrentMsiRequiresElevation: true,
					IsPinned: true));

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement jsonItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.False(jsonItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(jsonItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(jsonItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Fact]
		public async Task MissingManifestMsiLifecyclePolicyClearsCurrentAndManifestState()
		{
			ToolId toolId = new ToolId("missing-manifest-msi-policy-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000016"));
			WriteState(new PersistedToolState(toolId, deploymentId, CurrentMsiProductCode: "ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF"));

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiPolicyWithoutProductCodePreservesOrdinaryCurrentState()
		{
			ToolId toolId = new ToolId("ordinary-policy-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000017"));
			DirectoryReference toolDir = WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: true));
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), "{ \"manualInstall\": false, \"requiresElevation\": false }");

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			Assert.False(item.Current.Config.ManualInstall);
			Assert.False(item.Current.Config.RequiresElevation);
		}

		[Fact]
		public async Task ManifestMsiStateRoundTripWritesIdentityAndPoliciesOnlyForCurrentDeployment()
		{
			ToolId currentToolId = new ToolId("round-trip-manifest-msi-tool");
			ToolId orphanToolId = new ToolId("orphan-manifest-msi-tool");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000018"));
			ToolDeploymentId orphanDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000019"));
			WriteState(
				new PersistedToolState(
					currentToolId,
					currentDeploymentId,
					CurrentMsiProductCode: "ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF",
					CurrentMsiManualInstall: false,
					CurrentMsiRequiresElevation: true),
				new PersistedToolState(
					orphanToolId,
					orphanDeploymentId,
					CurrentMsiProductCode: "11111111-2222-4333-8444-555555555555",
					CurrentMsiManualInstall: true,
					CurrentMsiRequiresElevation: false,
					IsPinned: true,
					IncludeCurrent: false));

			await using ToolCatalog catalog = CreateCatalog();
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Dictionary<string, JsonElement> items = document.RootElement.GetProperty("items")
				.EnumerateArray()
				.ToDictionary(item => item.GetProperty("id").GetString()!, StringComparer.Ordinal);

			JsonElement currentItem = items[currentToolId.ToString()];
			Assert.Equal("ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF", currentItem.GetProperty("currentMsiProductCode").GetString());
			Assert.False(currentItem.GetProperty("currentMsiManualInstall").GetBoolean());
			Assert.True(currentItem.GetProperty("currentMsiRequiresElevation").GetBoolean());

			JsonElement orphanItem = items[orphanToolId.ToString()];
			Assert.False(orphanItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(orphanItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(orphanItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Fact]
		public async Task CatalogStateWritesAreSerialized()
		{
			int activeWrites = 0;
			int maximumActiveWrites = 0;
			int writeCount = 0;
			TaskCompletionSource firstWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				int currentWrites = Interlocked.Increment(ref activeWrites);
				InterlockedMax(ref maximumActiveWrites, currentWrites);
				int currentWrite = Interlocked.Increment(ref writeCount);
				if (currentWrite == 1)
				{
					firstWriteEntered.TrySetResult();
					await releaseFirstWrite.Task;
				}
				else
				{
					secondWriteEntered.TrySetResult();
				}
				Interlocked.Decrement(ref activeWrites);
			}

			ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			try
			{
				Task firstSave = SaveStateAsync(catalog);
				await firstWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task secondSave = SaveStateAsync(catalog);
				await Task.Yield();
				Assert.False(secondWriteEntered.Task.IsCompleted);

				releaseFirstWrite.TrySetResult();
				await secondWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await Task.WhenAll(firstSave, secondSave);
				Assert.Equal(1, maximumActiveWrites);
			}
			finally
			{
				releaseFirstWrite.TrySetResult();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task TerminalManifestMsiPersistenceCannotBeOverwrittenByAnOlderSnapshot()
		{
			ToolId toolId = new ToolId("terminal-manifest-msi-state-ordering-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000077"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000078"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			int writeCount = 0;
			TaskCompletionSource firstWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				int currentWrite = Interlocked.Increment(ref writeCount);
				if (currentWrite == 1)
				{
					firstWriteEntered.TrySetResult();
					await releaseFirstWrite.Task.WaitAsync(cancellationToken);
				}
				else if (currentWrite == 2)
				{
					secondWriteEntered.TrySetResult();
				}

				FileReference.WriteAllBytes(file, data);
			}

			bool targetProductIsRegistered = false;
			TaskCompletionSource runnerCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MsiCommandRunner runner = (_, _, _) =>
			{
				targetProductIsRegistered = true;
				runnerCompleted.TrySetResult();
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode || (productCode == ManifestProductCode && targetProductIsRegistered),
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: ControlledStateWriter);

			try
			{
				catalog.SetPinned(toolId, true);
				await firstWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));

				MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
				ApplyAndFlush(catalog, MakeTool(toolId, "Terminal Manifest MSI State Ordering", latest: deployment));

				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				object deploymentTask = GetDeploymentTask(catalog, toolId);
				await runnerCompleted.Task.WaitAsync(TimeSpan.FromSeconds(5));

				releaseFirstWrite.TrySetResult();
				await secondWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await WaitForDeploymentTaskAsync(deploymentTask);

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
				Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			}
			finally
			{
				releaseFirstWrite.TrySetResult();
			}
		}

		[Fact]
		public async Task DisposeWaitsForInFlightStateWriteBeforeReleasingStateWriterGate()
		{
			TaskCompletionSource writeEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				writeEntered.TrySetResult();
				await releaseWrite.Task;
			}

			ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			try
			{
				Task saveTask = SaveStateAsync(catalog);
				await writeEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task disposeTask = catalog.DisposeAsync().AsTask();
				await Task.Yield();
				Assert.False(disposeTask.IsCompleted);

				releaseWrite.TrySetResult();
				await disposeTask;
				await saveTask;
			}
			finally
			{
				releaseWrite.TrySetResult();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task DisposeWaitsForFireAndForgetStateWriteAndPersistsFinalState()
		{
			int writeCount = 0;
			TaskCompletionSource firstWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				int currentWrite = Interlocked.Increment(ref writeCount);
				if (currentWrite == 1)
				{
					firstWriteEntered.TrySetResult();
					await releaseFirstWrite.Task;
				}

				FileReference.WriteAllBytes(file, data);
			}

			ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			try
			{
				catalog.AutoUpdate = false;
				await firstWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));

				Task disposeTask = catalog.DisposeAsync().AsTask();
				await Task.Yield();
				Assert.False(disposeTask.IsCompleted);

				releaseFirstWrite.TrySetResult();
				await disposeTask;

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.False(document.RootElement.GetProperty("autoUpdate").GetBoolean());
			}
			finally
			{
				releaseFirstWrite.TrySetResult();
				await catalog.DisposeAsync();
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DeploymentTaskPublishesStateBeforeSynchronousExecutorRunsWork(bool isAutomaticUpdate)
		{
			ToolDeploymentInfo deployment = new ToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000020")),
				"1.0");
			TaskCompletionSource executorEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool workStarted = false;

			// Invoke the delegate during construction so the start gate must protect the task's published state.
			Task RunSynchronously(Func<Task> task)
			{
				executorEntered.TrySetResult();
				Task result = task();
				Assert.False(workStarted);
				return result;
			}

			ToolCatalog.DeploymentTask deploymentTask = new ToolCatalog.DeploymentTask(
				deployment,
				_ =>
				{
					workStarted = true;
					return Task.CompletedTask;
				},
				null,
				isAutomaticUpdate,
				RunSynchronously);

			Assert.True(executorEntered.Task.IsCompleted);
			await deploymentTask.WaitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
			Assert.True(workStarted);
			Assert.Equal(isAutomaticUpdate, deploymentTask.IsAutomaticUpdate);
			Assert.True(deploymentTask.IsCompleted);
			Assert.Null(GetDeploymentTaskCancellationSource(deploymentTask));
		}

		[Fact]
		public async Task ImmediateDeploymentCompletionPublishesTaskBeforeExecutionAndAllowsReplacement()
		{
			ToolId toolId = new ToolId("immediate-deployment-tool");
			MarketplaceToolDeployment firstDeployment = MakeMarketplaceDeployment("000000000000000000000020", "1.0");
			MarketplaceToolDeployment secondDeployment = MakeMarketplaceDeployment("000000000000000000000021", "2.0");
			ToolCatalog catalog = CreateCatalog();
			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Immediate Deployment Tool", latest: firstDeployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();

				object firstTask = GetDeploymentTask(catalog, toolId);
				await WaitForDeploymentTaskAsync(firstTask);
				Assert.True(GetDeploymentTaskIsCompleted(firstTask));
				Assert.Null(GetDeploymentTaskCancellationSource(firstTask));

				ApplyAndFlush(catalog, MakeTool(toolId, "Immediate Deployment Tool", latest: secondDeployment));
				item.Install();
				object secondTask = GetDeploymentTask(catalog, toolId);
				Assert.NotSame(firstTask, secondTask);
				await WaitForDeploymentTaskAsync(secondTask);
				Assert.True(GetDeploymentTaskIsCompleted(secondTask));
				Assert.Null(GetDeploymentTaskCancellationSource(secondTask));

				ToolDeploymentId cancellationDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000022"));
				MarketplaceToolDeployment cancellationDeployment = new MarketplaceToolDeployment(cancellationDeploymentId, "3.0")
				{
					ExtractAsync = (_, cancellationToken) => Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken),
				};
				TaskCompletionSource pendingReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				Action onItemChanged = () =>
				{
					if (item.Pending?.Deployment?.Id == cancellationDeploymentId)
					{
						pendingReady.TrySetResult();
					}
				};
				item.OnItemChanged += onItemChanged;
				try
				{
					ApplyAndFlush(catalog, MakeTool(toolId, "Immediate Deployment Tool", latest: cancellationDeployment));
					item.Install();
					await pendingReady.Task.WaitAsync(TimeSpan.FromSeconds(5));
					item.Cancel();

					object cancellationTask = GetDeploymentTask(catalog, toolId);
					await WaitForDeploymentTaskAsync(cancellationTask);
					Assert.True(GetDeploymentTaskIsCompleted(cancellationTask));
					Assert.Null(GetDeploymentTaskCancellationSource(cancellationTask));
				}
				finally
				{
					item.OnItemChanged -= onItemChanged;
				}
			}
			finally
			{
				await catalog.DisposeAsync();
			}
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

		[Fact]
		public async Task MsiRunnerTreatsOutputReadSetupFailureAsStartedTerminalProcess()
		{
			await using ToolCatalog catalog = CreateCatalog();
			string dotnetHostPath = Environment.GetEnvironmentVariable("DOTNET_HOST_PATH") ?? "dotnet";
			ProcessStartInfo startInfo = new ProcessStartInfo
			{
				FileName = dotnetHostPath,
				UseShellExecute = false,
				RedirectStandardOutput = false,
				RedirectStandardError = false,
				CreateNoWindow = true,
			};
			startInfo.ArgumentList.Add("--version");

			MsiProcessResult result = await InvokeMsiCommandRunnerAsync(catalog, startInfo);

			Assert.True(result.ProcessStarted);
			Assert.True(result.TerminalExitObserved);
			Assert.Equal(0, result.ExitCode);
		}

		[Fact]
		public async Task RootManifestMsiUsesDeclaredNestedPackageAndIgnoresIncoming()
		{
			ToolId toolId = new ToolId("root-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000030"));
			FileReference? declaredPackage = null;
			List<string> packageReads = new List<string>();
			string? runnerPath = null;
			List<string>? runnerArguments = null;
			bool registered = false;

			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				runnerPath = startInfo.FileName;
				runnerArguments = startInfo.ArgumentList.ToList();
				registered = true;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				packageReads.Add(packageFile.FullName);
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && registered,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				declaredPackage = WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode);
				File.WriteAllBytes(Path.Combine(directory.FullName, "decoy.msi"), Array.Empty<byte>());
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json.incoming"), "{ \"installer\": { \"type\": \"msi\" } }");
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Root Manifest MSI", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			FileReference expectedPackage = declaredPackage ?? throw new InvalidOperationException("The test deployment did not write its declared MSI package.");
			Assert.Equal(new[] { expectedPackage.FullName }, packageReads);
			Assert.Equal(TestSystemMsiExecPath, runnerPath);
			Assert.Equal(new[] { "/I", expectedPackage.FullName, "/norestart" }, runnerArguments);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task ManifestMsiTransitionRequiresSeparateRemoval(bool targetIsManifestMsi)
		{
			ToolId toolId = new ToolId($"manifest-msi-transition-{targetIsManifestMsi}");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000046"));
			ToolDeploymentId targetDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000047"));
			if (targetIsManifestMsi)
			{
				DirectoryReference previousToolDirectory = WriteInstalledState(toolId, previousDeploymentId, LegacyMsiProductCode);
				DirectoryReference.CreateDirectory(previousToolDirectory);
				FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");
			}
			else
			{
				DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
					toolId,
					previousDeploymentId,
					CurrentMsiProductCode: PreviousManifestProductCode,
					CurrentMsiManualInstall: false,
					CurrentMsiRequiresElevation: false));
				DirectoryReference.CreateDirectory(previousToolDirectory);
				FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");
			}

			int runnerCalls = 0;
			int packageReads = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				packageReads++;
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(targetDeploymentId.Id.ToString(), "2.0", directory =>
			{
				if (targetIsManifestMsi)
				{
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode);
				}
				else
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				}
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Transition", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, runnerCalls);
			Assert.Equal(0, packageReads);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task IncomingManifestMsiCannotActivateOrFallBackToMarketplaceMsi(bool invalidIncomingManifest)
		{
			ToolId toolId = new ToolId("incoming-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000031"));
			int runnerCalls = 0;
			int packageReads = 0;

			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				packageReads++;
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
				if (invalidIncomingManifest)
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json.incoming"), "{ \"installer\": { \"type\": \"msi\" } }");
				}
				else
				{
					WriteManifestMsi(directory, "Toolbox.json.incoming", "nested/incoming.msi", ManifestProductCode);
				}
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Incoming Manifest MSI", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, runnerCalls);
			Assert.Equal(0, packageReads);
			Assert.Null(item.Current);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.True(pending.ShowLogLink);
		}

		[Fact]
		public async Task ManifestMsiPackageMismatchDoesNotStartRunner()
		{
			ToolId toolId = new ToolId("manifest-msi-mismatch-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000032"));
			int runnerCalls = 0;
			int packageReads = 0;

			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				packageReads++;
				productCode = PreviousManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Mismatch", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, packageReads);
			Assert.Equal(0, runnerCalls);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiOffWindowsDoesNotReadPackageOrStartRunner()
		{
			ToolId toolId = new ToolId("manifest-msi-off-windows-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000033"));
			int runnerCalls = 0;
			int packageReads = 0;

			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				packageReads++;
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => false,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Off Windows", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, packageReads);
			Assert.Equal(0, runnerCalls);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiUpdateUsesInstallAndPersistsCurrentLifecycleState()
		{
			ToolId toolId = new ToolId("manifest-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000034"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000035"));
			DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{ \"uninstallCommand\": { \"fileName\": \"missing-uninstaller.exe\" } }");

			List<string>? runnerArguments = null;
			bool registered = false;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				runnerArguments = startInfo.ArgumentList.ToList();
				registered = true;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && registered,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, manualInstall: true, requiresElevation: true));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Update", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.NotNull(runnerArguments);
			Assert.Equal("/I", runnerArguments[0]);
			Assert.Equal("/norestart", runnerArguments[2]);
			Assert.DoesNotContain("/x", runnerArguments);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.True(current.Config.ManualInstall);
			Assert.True(current.Config.RequiresElevation);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			Assert.True(savedItem.GetProperty("currentMsiManualInstall").GetBoolean());
			Assert.True(savedItem.GetProperty("currentMsiRequiresElevation").GetBoolean());
		}

		[Fact]
		public async Task SuccessfulManifestMsiUpdateRequestsCleanupAfterStateSave()
		{
			ToolId toolId = new ToolId("manifest-msi-update-cleanup-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000048"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000049"));
			DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource stateWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseStateWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int cleanupCalls = 0;
			bool targetRegistered = false;
			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				stateWriteEntered.TrySetResult();
				await releaseStateWrite.Task;
				FileReference.WriteAllBytes(file, data);
			}
			MsiCommandRunner runner = (_, _, _) =>
			{
				targetRegistered = true;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode || (productCode == ManifestProductCode && targetRegistered),
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls),
				ControlledStateWriter);

			try
			{
				MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
				ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Update Cleanup", latest: deployment));

				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				await stateWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal(0, cleanupCalls);

				releaseStateWrite.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

				Assert.Equal(1, cleanupCalls);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(deploymentId, current.Id);
			}
			finally
			{
				releaseStateWrite.TrySetResult();
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task FailedManifestMsiUpdateRetainsCurrentOnlyWhenPersistedProductRemainsRegistered(bool previousProductIsRegistered)
		{
			ToolId toolId = new ToolId("failed-manifest-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000036"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000037"));
			DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 1, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && previousProductIsRegistered,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Failed Manifest MSI Update", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, runnerCalls);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			if (previousProductIsRegistered)
			{
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(previousDeploymentId, current.Id);
				Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
				Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			}
			else
			{
				Assert.Null(item.Current);
				Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
				Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			}
		}

		[Fact]
		public async Task UnobservedManifestMsiUpdateRetainsPriorIdentityUntilTerminalOutcomeIsKnown()
		{
			ToolId toolId = new ToolId("unobserved-manifest-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000079"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000080"));
			DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int registrationQueries = 0;
			bool previousProductIsRegistered = true;
			MsiCommandRunner runner = (_, _, _) =>
				Task.FromResult(new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed")));
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries++;
					return productCode == PreviousManifestProductCode && previousProductIsRegistered;
				},
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Unobserved Manifest MSI Update", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int queriesBeforeInstall = registrationQueries;
			previousProductIsRegistered = false;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(queriesBeforeInstall, registrationQueries);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
		}

		[Fact]
		public async Task UnobservedManifestMsiUpdateAfterCancellationPreservesTerminalFailure()
		{
			ToolId toolId = new ToolId("cancelled-unobserved-manifest-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000082"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000083"));
			DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool stateWriterCalled = false;
			bool stateWriterCanBeCancelled = true;
			MsiCommandRunner runner = async (_, _, _) =>
			{
				runnerStarted.TrySetResult();
				await releaseRunner.Task;
				return new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed"));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				stateWriterCalled = true;
				stateWriterCanBeCancelled = cancellationToken.CanBeCanceled;
				cancellationToken.ThrowIfCancellationRequested();
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode,
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: stateWriter);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelled Unobserved Manifest MSI Update", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			object deploymentTask;
			try
			{
				item.Install();
				deploymentTask = GetDeploymentTask(catalog, toolId);
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(GetDeploymentTaskCancellationSource(deploymentTask));
				cancellationSource.Cancel();
			}
			finally
			{
				releaseRunner.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();

			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Contains("terminal result", pending.Message, StringComparison.OrdinalIgnoreCase);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			Assert.True(stateWriterCalled);
			Assert.False(stateWriterCanBeCancelled);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
		}

		[Fact]
		public async Task UnobservedLegacyMsiRemovalDuringUpdateAfterCancellationPreservesTerminalFailure()
		{
			ToolId toolId = new ToolId("cancelled-unobserved-legacy-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000084"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000085"));
			DirectoryReference previousToolDirectory = WriteInstalledState(toolId, previousDeploymentId, LegacyMsiProductCode);
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool stateWriterCalled = false;
			bool stateWriterCanBeCancelled = true;
			MsiCommandRunner runner = async (_, _, _) =>
			{
				runnerStarted.TrySetResult();
				await releaseRunner.Task;
				return new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed"));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				stateWriterCalled = true;
				stateWriterCanBeCancelled = cancellationToken.CanBeCanceled;
				cancellationToken.ThrowIfCancellationRequested();
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == LegacyMsiProductCode,
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: stateWriter);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}"));
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelled Unobserved Legacy MSI Update", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			object deploymentTask;
			try
			{
				item.Install();
				deploymentTask = GetDeploymentTask(catalog, toolId);
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(GetDeploymentTaskCancellationSource(deploymentTask));
				cancellationSource.Cancel();
			}
			finally
			{
				releaseRunner.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();

			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Contains("terminal result", pending.Message, StringComparison.OrdinalIgnoreCase);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			Assert.True(stateWriterCalled);
			Assert.False(stateWriterCanBeCancelled);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(LegacyMsiProductCode, savedItem.GetProperty("msiProductId").GetString());
		}

		[Fact]
		public async Task LegacyMsiRemovalThenPreStartInstallFailureAfterCancellationPreservesConcreteFailure()
		{
			ToolId toolId = new ToolId("cancelled-legacy-msi-pre-start-install-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000086"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000087"));
			DirectoryReference previousToolDirectory = WriteInstalledState(toolId, previousDeploymentId, LegacyMsiProductCode);
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int runnerCalls = 0;
			bool installed = true;
			bool stateWriterCalled = false;
			bool stateWriterCanBeCancelled = true;
			MsiCommandRunner runner = async (_, startInfo, _) =>
			{
				int call = Interlocked.Increment(ref runnerCalls);
				if (call == 1)
				{
					Assert.Equal("/x", startInfo.ArgumentList[0]);
					installed = false;
					return new MsiProcessResult(true, true, false, 0, null);
				}

				Assert.Equal(2, call);
				Assert.Equal("/I", startInfo.ArgumentList[0]);
				runnerStarted.TrySetResult();
				await releaseRunner.Task;
				return new MsiProcessResult(false, false, false, null, new InvalidOperationException("Installer could not start."));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				stateWriterCalled = true;
				stateWriterCanBeCancelled = cancellationToken.CanBeCanceled;
				cancellationToken.ThrowIfCancellationRequested();
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == LegacyMsiProductCode && installed,
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: stateWriter);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelled Legacy MSI Pre-Start Install", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			object deploymentTask;
			try
			{
				item.Install();
				deploymentTask = GetDeploymentTask(catalog, toolId);
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(GetDeploymentTaskCancellationSource(deploymentTask));
				cancellationSource.Cancel();
			}
			finally
			{
				releaseRunner.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();

			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Contains("could not start", pending.Message, StringComparison.OrdinalIgnoreCase);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			Assert.Equal(2, runnerCalls);
			Assert.True(stateWriterCalled);
			Assert.False(stateWriterCanBeCancelled);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(LegacyMsiProductCode, savedItem.GetProperty("msiProductId").GetString());
		}

		[Fact]
		public async Task MarketplaceCannotAdoptManifestMsiWithoutPersistedIdentity()
		{
			ToolId toolId = new ToolId("external-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000081"));
			ToolConfig config = new ToolConfig
			{
				Installer = new ToolInstallerConfig
				{
					Type = "msi",
					Path = "tool.msi",
					ProductCode = ManifestProductCode,
				},
			};
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentId, "1.0", DirectoryReference.Combine(_tempRoot, "external-manifest-msi"), config);

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "External Manifest MSI", current: current));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task ManifestMsiStartFailureReconcilesPreviousStateFromRegistration(bool previousProductIsRegistered)
		{
			ToolId toolId = new ToolId("manifest-msi-start-failure-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000050"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000051"));
			DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(false, false, false, null, new InvalidOperationException("start failed")));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && previousProductIsRegistered,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Start Failure", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, runnerCalls);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			if (previousProductIsRegistered)
			{
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(previousDeploymentId, current.Id);
				Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			}
			else
			{
				Assert.Null(item.Current);
				Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
				Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			}
		}

		[Fact]
		public async Task ManifestMsiUacDismissalDoesNotReconcilePreviousState()
		{
			ToolId toolId = new ToolId("manifest-msi-uac-dismissal-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000052"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000053"));
			DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int registrationQueries = 0;
			bool previousProductIsRegistered = true;
			MsiCommandRunner runner = (_, _, _) => Task.FromResult(new MsiProcessResult(false, false, true, null, new System.ComponentModel.Win32Exception(1223)));
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries++;
					return productCode == PreviousManifestProductCode && previousProductIsRegistered;
				},
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI UAC Dismissal", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int queriesBeforeInstall = registrationQueries;
			previousProductIsRegistered = false;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(queriesBeforeInstall, registrationQueries);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
		}

		[Fact]
		public async Task ManifestMsiRemovalUsesPersistedIdentityAndElevationAfterCacheLoss()
		{
			ToolId toolId = new ToolId("manifest-msi-cacheless-removal-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000038"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: true));

			List<string>? runnerArguments = null;
			bool? runnerElevated = null;
			bool registered = true;
			int cleanupCalls = 0;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				runnerArguments = startInfo.ArgumentList.ToList();
				runnerElevated = startInfo.UseShellExecute && startInfo.Verb == "runas";
				registered = false;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && registered,
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(new[] { "/x", $"{{{PreviousManifestProductCode}}}", "/norestart" }, runnerArguments);
			Assert.True(runnerElevated);
			Assert.Null(item.Current);
			Assert.Equal(1, cleanupCalls);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Fact]
		public async Task ManifestMsiRemovalWhenAlreadyUnregisteredClearsStateWithoutStartingProcess()
		{
			ToolId toolId = new ToolId("manifest-msi-already-absent-removal-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000044"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			int runnerCalls = 0;
			int cleanupCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => false,
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, runnerCalls);
			Assert.Equal(1, cleanupCalls);
			Assert.Null(item.Current);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
		}

		[Fact]
		public async Task ManifestMsiNonzeroRemovalWithAbsentRegistrationClearsPersistedStateWithoutCleanup()
		{
			ToolId toolId = new ToolId("manifest-msi-nonzero-absent-removal-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000045"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: true));

			int cleanupCalls = 0;
			bool registered = true;
			MsiCommandRunner runner = (_, _, _) =>
			{
				registered = false;
				return Task.FromResult(new MsiProcessResult(true, true, false, 1603, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && registered,
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(item.Current);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Equal(0, cleanupCalls);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Theory]
		[InlineData("uac-cancelled")]
		[InlineData("start-failed")]
		[InlineData("terminal-unobserved")]
		[InlineData("registration-remains")]
		public async Task ManifestMsiFailedRemovalRetainsStateAndSkipsCleanup(string outcome)
		{
			ToolId toolId = new ToolId($"manifest-msi-removal-{outcome}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000039"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			int cleanupCalls = 0;
			MsiProcessResult runnerResult = outcome switch
			{
				"uac-cancelled" => new MsiProcessResult(false, false, true, null, new System.ComponentModel.Win32Exception(1223)),
				"start-failed" => new MsiProcessResult(false, false, false, null, new InvalidOperationException("start failed")),
				"terminal-unobserved" => new MsiProcessResult(true, false, false, null, new InvalidOperationException("wait failed")),
				"registration-remains" => new MsiProcessResult(true, true, false, 0, null),
				_ => throw new InvalidOperationException($"Unknown test outcome {outcome}"),
			};
			MsiCommandRunner runner = (_, _, _) => Task.FromResult(runnerResult);
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode,
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.NotNull(item.Current);
			Assert.Equal(0, cleanupCalls);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task ManifestMsiObservedCancellationReconcilesRegistration(bool productRemainsRegistered)
		{
			ToolId toolId = new ToolId($"manifest-msi-cancelled-removal-{productRemainsRegistered}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000054"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			int cleanupCalls = 0;
			bool registered = true;
			MsiCommandRunner runner = (_, _, _) =>
			{
				registered = productRemainsRegistered;
				return Task.FromResult(new MsiProcessResult(true, true, true, 1602, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && registered,
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, cleanupCalls);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			if (productRemainsRegistered)
			{
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(deploymentId, current.Id);
				Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			}
			else
			{
				Assert.Null(item.Current);
				PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
				Assert.True(pending.Failed);
				Assert.Contains("cancel", pending.Message!, StringComparison.OrdinalIgnoreCase);
				Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
				Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
				Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
				Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
			}
		}

		[Fact]
		public async Task ManifestMsiPersistsSuccessfulTerminalResultAfterDeploymentCancellation()
		{
			ToolId toolId = new ToolId("manifest-msi-post-start-cancellation-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000040"));
			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool registered = false;
			MsiCommandRunner runner = async (_, _, _) =>
			{
				runnerStarted.TrySetResult();
				await releaseRunner.Task;
				registered = true;
				return new MsiProcessResult(true, true, false, 0, null);
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && registered,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Post-Start Cancellation", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			try
			{
				item.Install();
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				item.Cancel();
			}
			finally
			{
				releaseRunner.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.NotNull(item.Current);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
		}

		[Fact]
		public async Task UnobservedManifestMsiTerminalExitPoisonsLaterLegacyMsiStart()
		{
			ToolId toolId = new ToolId("manifest-msi-terminal-poison-tool");
			ToolDeploymentId manifestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000041"));
			ToolDeploymentId legacyDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000042"));
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed")));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => false,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment manifestDeployment = MakeMarketplaceDeployment(manifestDeploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Terminal Poison", latest: manifestDeployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			MarketplaceToolDeployment legacyDeployment = MakeMarketplaceDeployment(legacyDeploymentId.Id.ToString(), "3.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Terminal Poison", latest: legacyDeployment, msiProductId: LegacyMsiProductCode));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, runnerCalls);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task PoisonedMsiGatePreventsManifestRemovalRegistrationQuery()
		{
			ToolId toolId = new ToolId("poisoned-manifest-msi-removal-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000055"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000056"));
			DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int runnerCalls = 0;
			int registrationQueries = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				runnerCalls++;
				return Task.FromResult(new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed")));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries++;
					return productCode == PreviousManifestProductCode;
				},
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Poisoned Manifest MSI Removal", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			registrationQueries = 0;
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, runnerCalls);
			Assert.Equal(0, registrationQueries);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
		}

		[Fact]
		public async Task ManifestMsiRemovalRechecksWorkerDependentsAfterWaitingForMsiGate()
		{
			ToolId providerId = new ToolId("manifest-msi-dependent-provider");
			ToolId blockerId = new ToolId("manifest-msi-gate-blocker");
			ToolId dependentId = new ToolId("manifest-msi-new-dependent");
			ToolDeploymentId providerDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000057"));
			ToolDeploymentId blockerDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000058"));
			DirectoryReference providerToolDirectory = WriteState(new PersistedToolState(
				providerId,
				providerDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference.CreateDirectory(providerToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(providerToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource firstMsiStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstMsi = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int blockerRunnerCalls = 0;
			int providerRemovalRunnerCalls = 0;
			int providerRegistrationQueries = 0;
			bool blockerRegistered = false;
			MsiCommandRunner runner = async (toolName, _, _) =>
			{
				if (toolName == blockerId.ToString())
				{
					Interlocked.Increment(ref blockerRunnerCalls);
					firstMsiStarted.TrySetResult();
					await releaseFirstMsi.Task;
					blockerRegistered = true;
					return new MsiProcessResult(true, true, false, 0, null);
				}
				if (toolName == providerId.ToString())
				{
					Interlocked.Increment(ref providerRemovalRunnerCalls);
					return new MsiProcessResult(true, true, false, 0, null);
				}
				throw new InvalidOperationException($"Unexpected MSI runner invocation for {toolName}.");
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			SinglePostSynchronizationContext synchronizationContext = new SinglePostSynchronizationContext();
			SynchronizationContext? previousSynchronizationContext = SynchronizationContext.Current;
			ToolCatalog catalog;
			try
			{
				SynchronizationContext.SetSynchronizationContext(synchronizationContext);
				catalog = CreateCatalogWithMsiSeams(
					runner,
					packageReader,
					productCode =>
					{
						if (productCode == PreviousManifestProductCode)
						{
							Interlocked.Increment(ref providerRegistrationQueries);
							return true;
						}
						return productCode == ManifestProductCode && blockerRegistered;
					},
					() => true,
					() => TestSystemMsiExecPath);
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousSynchronizationContext);
			}

			await using (catalog)
			{
				MarketplaceToolDeployment blockerDeployment = MakeMarketplaceDeployment(blockerDeploymentId.Id.ToString(), "2.0", directory =>
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
				catalog.SetMarketplaceTools(new[]
				{
					MakeTool(providerId, "Provider"),
					MakeTool(blockerId, "Gate Blocker", latest: blockerDeployment),
				});
				catalog.UpdateMainThread();

				IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(item => item.Id == providerId);
				IToolCatalogItem blocker = ((IToolCatalog)catalog).Items.Single(item => item.Id == blockerId);
				Assert.Empty(provider.RequiredByNames);
				providerRegistrationQueries = 0;

				object providerRemovalTask;
				object blockerInstallTask;
				try
				{
					blocker.Install();
					await firstMsiStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
					synchronizationContext.Reset();
					// This pending state is published only after the provider has registered its blocking MSI-gate wait.
					TaskCompletionSource providerWaitingForMsi = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
					Action onProviderChanged = () =>
					{
						if (provider.Pending is PendingToolDeploymentInfo pending
							&& !pending.Failed
							&& pending.Message == "Waiting to run installer...")
						{
							providerWaitingForMsi.TrySetResult();
						}
					};
					provider.OnItemChanged += onProviderChanged;
					try
					{
						provider.Uninstall();
						providerRemovalTask = GetDeploymentTask(catalog, providerId);
						blockerInstallTask = GetDeploymentTask(catalog, blockerId);
						await synchronizationContext.RunPostAsync();
						await providerWaitingForMsi.Task.WaitAsync(TimeSpan.FromSeconds(5));
						PendingToolDeploymentInfo waiting = Assert.IsType<PendingToolDeploymentInfo>(provider.Pending);
						Assert.False(waiting.Failed);
						Assert.Equal("Waiting to run installer...", waiting.Message);

						catalog.SetMarketplaceTools(new[]
						{
							MakeTool(providerId, "Provider"),
							MakeTool(blockerId, "Gate Blocker", latest: blockerDeployment),
							MakeTool(dependentId, "New Dependent", current: MakeCurrent(), deps: new[] { providerId }),
						});
						Assert.Empty(provider.RequiredByNames);
					}
					finally
					{
						provider.OnItemChanged -= onProviderChanged;
					}
				}
				finally
				{
					releaseFirstMsi.TrySetResult();
				}
				await WaitForDeploymentTaskAsync(blockerInstallTask);
				await WaitForDeploymentTaskAsync(providerRemovalTask);
				catalog.UpdateMainThread();

				Assert.Equal(1, blockerRunnerCalls);
				Assert.Equal(0, providerRemovalRunnerCalls);
				Assert.Equal(0, providerRegistrationQueries);
				Assert.Null(provider.Pending);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(provider.Current);
				Assert.Equal(providerDeploymentId, current.Id);

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedProvider = document.RootElement.GetProperty("items").EnumerateArray().Single(savedItem => savedItem.GetProperty("id").GetString() == providerId.ToString());
				Assert.NotEqual(JsonValueKind.Null, savedProvider.GetProperty("current").ValueKind);
				Assert.Equal(PreviousManifestProductCode, savedProvider.GetProperty("currentMsiProductCode").GetString());
			}
		}

		[Fact]
		public async Task LegacyMsiUsesSystemRunnerWithExistingInstallAndRemovalArguments()
		{
			ToolId toolId = new ToolId("legacy-msi-system-runner-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000043"));
			List<(string FileName, List<string> Arguments)> invocations = new List<(string FileName, List<string> Arguments)>();
			bool installed = false;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				invocations.Add((startInfo.FileName, startInfo.ArgumentList.ToList()));
				installed = invocations.Count == 1;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
				throw new InvalidOperationException("Legacy marketplace MSI installation must not inspect a manifest package identity.");

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == LegacyMsiProductCode && installed,
				() => true,
				() => TestSystemMsiExecPath);

			FileReference? legacyPackage = null;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				string packagePath = Path.Combine(directory.FullName, "legacy.msi");
				File.WriteAllBytes(packagePath, Array.Empty<byte>());
				legacyPackage = new FileReference(packagePath);
				Directory.CreateDirectory(Path.Combine(directory.FullName, "nested"));
				File.WriteAllBytes(Path.Combine(directory.FullName, "nested", "ignored.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Legacy MSI System Runner", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			FileReference expectedPackage = legacyPackage ?? throw new InvalidOperationException("The test deployment did not write its root MSI package.");
			Assert.Equal(2, invocations.Count);
			Assert.Equal(TestSystemMsiExecPath, invocations[0].FileName);
			Assert.Equal(new[] { "/I", expectedPackage.FullName }, invocations[0].Arguments);
			Assert.Equal(TestSystemMsiExecPath, invocations[1].FileName);
			Assert.Equal(new[] { "/x", $"{{{LegacyMsiProductCode}}}" }, invocations[1].Arguments);
		}

		[Fact]
		public async Task SetMarketplaceToolsReportsDeclaredWindowsFileVersionWithoutChangingCurrentDeployment()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows file-version metadata.");
			string versionFile = typeof(ToolCatalogTests).Assembly.Location;
			string expectedVersion = FileVersionInfo.GetVersionInfo(versionFile).FileVersion
				?? throw new InvalidOperationException("The test assembly must expose a file version.");
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = versionFile,
				},
			};
			CurrentToolDeploymentInfo current = MakeCurrent("toolbox-deployment", config);
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000002"));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(
				new ToolId("externally-updated-tool"),
				"Externally Updated Tool",
				current: current,
				latest: MakeMarketplaceDeployment(latestDeploymentId.Id.ToString(), expectedVersion)));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(expectedVersion, item.ObservedVersion);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Equal("toolbox-deployment", item.Current?.Version);
		}

		[Fact]
		public async Task MatchingObservedVersionSkipsAutomaticMarketplaceUpdate()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows file-version metadata.");
			string versionFile = typeof(ToolCatalogTests).Assembly.Location;
			string expectedVersion = FileVersionInfo.GetVersionInfo(versionFile).FileVersion
				?? throw new InvalidOperationException("The test assembly must expose a file version.");
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = versionFile,
				},
			};
			ToolId toolId = new ToolId("externally-updated-tool");
			CurrentToolDeploymentInfo current = MakeCurrent("toolbox-deployment", config);
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000002", expectedVersion);

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Externally Updated Tool", current: current, latest: latest));

			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
		}

		static MarketplaceTool MakeTool(
			ToolId id,
			string name,
			CurrentToolDeploymentInfo? current = null,
			IReadOnlyList<ToolId>? deps = null,
			MarketplaceToolDeployment? latest = null,
			ToolSourceInfo? source = null,
			string? msiProductId = null)
		{
			return new MarketplaceTool(
				id,
				name,
				$"{name} desc",
				MsiProductId: msiProductId,
				LatestDeployment: latest,
				Source: source,
				CurrentDeployment: current,
				DependencyIds: deps);
		}

		static MarketplaceToolDeployment MakeMarketplaceDeployment(string id = "000000000000000000000002", string version = "1.0", Action<DirectoryInfo>? extract = null)
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(id)), version)
			{
				ExtractAsync = (directory, _) =>
				{
					extract?.Invoke(directory);
					return Task.CompletedTask;
				},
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
		public async Task UpdateCommandRunsWithoutUninstallingCurrentTool()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to exercise a Windows external installer update.");

			ToolId toolId = new ToolId("in-place-update-command-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000076"));
			ToolConfig currentConfig = new ToolConfig
			{
				UninstallCommand = new ToolCommand
				{
					FileName = "cmd.exe",
					Arguments = new List<string> { "/c", "echo removed > uninstalled.txt" },
				},
			};
			CurrentToolDeploymentInfo currentBeforeUpdate = MakeCurrent(config: currentConfig);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
					{
					  "installCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "echo installed > install-ran.txt"]
					  },
					  "updateCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "echo updated > updated.txt"]
					  }
					}
					"""));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "In-Place Update Command", current: currentBeforeUpdate, latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.False(File.Exists(Path.Combine(currentBeforeUpdate.Dir.FullName, "uninstalled.txt")), "In-place updates must not invoke the current uninstall command.");
			CurrentToolDeploymentInfo currentAfterUpdate = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, currentAfterUpdate.Id);
			Assert.False(File.Exists(Path.Combine(currentAfterUpdate.Dir.FullName, "install-ran.txt")), "In-place updates must not invoke the incoming install command.");
			Assert.True(File.Exists(Path.Combine(currentAfterUpdate.Dir.FullName, "updated.txt")), "In-place updates must run the incoming update command.");
		}

		[Fact]
		public async Task FailedUpdateCommandRetainsCurrentTool()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to exercise a Windows external installer update.");

			ToolId toolId = new ToolId("failed-in-place-update-command-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000077"));
			ToolConfig currentConfig = new ToolConfig
			{
				UninstallCommand = new ToolCommand
				{
					FileName = "cmd.exe",
					Arguments = new List<string> { "/c", "echo removed > uninstalled.txt" },
				},
			};
			CurrentToolDeploymentInfo currentBeforeUpdate = MakeCurrent(config: currentConfig);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
					{
					  "updateCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "exit 7"]
					  }
					}
					"""));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Failed In-Place Update Command", current: currentBeforeUpdate, latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.False(File.Exists(Path.Combine(currentBeforeUpdate.Dir.FullName, "uninstalled.txt")), "A failed in-place update must not invoke the current uninstall command.");
			CurrentToolDeploymentInfo currentAfterUpdate = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(currentBeforeUpdate.Id, currentAfterUpdate.Id);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Contains("update failed (7)", pending.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public async Task CancellingStartedUpdateCommandWaitsForTerminalResult()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to exercise a Windows external installer update.");

			ToolId toolId = new ToolId("cancelling-in-place-update-command-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000078"));
			CurrentToolDeploymentInfo currentBeforeUpdate = MakeCurrent();
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
					{
					  "updateCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "echo started > started.txt & timeout /t 1 /nobreak > nul & echo updated > updated.txt"]
					  }
					}
					"""));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelling In-Place Update Command", current: currentBeforeUpdate, latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			string deploymentDirectory = Path.Combine(_toolsDir.FullName, toolId.ToString(), deploymentId.ToString());
			string startedFile = Path.Combine(deploymentDirectory, "started.txt");
			for (int idx = 0; idx < 50 && !File.Exists(startedFile); idx++)
			{
				await Task.Delay(100);
			}
			Assert.True(File.Exists(startedFile), "The update command did not start in time.");

			catalog.UpdateMainThread();
			item.Cancel();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			CurrentToolDeploymentInfo currentAfterUpdate = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, currentAfterUpdate.Id);
			Assert.True(File.Exists(Path.Combine(deploymentDirectory, "updated.txt")), "A started update command must complete before Toolbox reports its result.");
			Assert.Null(item.Pending);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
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
		public async Task AuthoritativePruneRetainsAnInFlightFreshInstallUntilCompletion()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("in-flight-fresh-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000076"));
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
					throw new InvalidOperationException("The test install ends after the authoritative prune race.");
				},
			};

			await using (catalog)
			{
				catalog.AutoUpdate = false;
				catalog.SetMarketplaceTools(
					new[] { MakeTool(toolId, "In-Flight Fresh Install", latest: deployment, source: hordeSource) },
					new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
				catalog.UpdateMainThread();

				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				object deploymentTask = GetDeploymentTask(catalog, toolId);
				try
				{
					await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
					catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
					catalog.UpdateMainThread();

					IToolCatalogItem retainedItem = Assert.Single(((IToolCatalog)catalog).Items);
					Assert.Equal(toolId, retainedItem.Id);
					Assert.Null(retainedItem.Latest);
					Assert.NotNull(retainedItem.Pending);
					Assert.Equal(hordeSource, retainedItem.Source);
				}
				finally
				{
					releaseExtract.TrySetResult();
					await WaitForDeploymentTaskAsync(deploymentTask);
				}

				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
				catalog.UpdateMainThread();

				Assert.Empty(((IToolCatalog)catalog).Items);
			}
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

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task QueueUninstallUsesWorkerDependencyTruthWhenMainThreadSnapshotIsStale(bool workerHasDependent)
		{
			ToolId providerId = new ToolId("queue-worker-truth-provider");
			ToolId consumerId = new ToolId("queue-worker-truth-consumer");
			bool mainThreadHasDependent = !workerHasDependent;
			SynchronizationContext? previousSynchronizationContext = SynchronizationContext.Current;
			ToolCatalog catalog;
			try
			{
				SynchronizationContext.SetSynchronizationContext(new SuppressingSynchronizationContext());
				catalog = CreateCatalog(() => { });
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousSynchronizationContext);
			}

			await using (catalog)
			{
				catalog.SetMarketplaceTools(new[]
				{
					MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: mainThreadHasDependent ? new[] { providerId } : null),
					MakeTool(providerId, "Provider", current: MakeCurrent()),
				});
				catalog.UpdateMainThread();

				IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(item => item.Id == providerId);
				Assert.Equal(mainThreadHasDependent, provider.RequiredByNames.Count > 0);

				catalog.SetMarketplaceTools(new[]
				{
					MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: workerHasDependent ? new[] { providerId } : null),
					MakeTool(providerId, "Provider", current: MakeCurrent()),
				});
				Assert.Equal(mainThreadHasDependent, provider.RequiredByNames.Count > 0);

				provider.Uninstall();
				object? deploymentTask = GetDeploymentTaskOrNull(catalog, providerId);
				if (workerHasDependent)
				{
					Assert.Null(deploymentTask);
					Assert.NotNull(provider.Current);
				}
				else
				{
					object queuedDeploymentTask = deploymentTask ?? throw new InvalidOperationException("The current worker state permits removal, so the uninstall task must be queued.");
					await WaitForDeploymentTaskAsync(queuedDeploymentTask);
					catalog.UpdateMainThread();
					Assert.Null(provider.Current);
				}
			}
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
