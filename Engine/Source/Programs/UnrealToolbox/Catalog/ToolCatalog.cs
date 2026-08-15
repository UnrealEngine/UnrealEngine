// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Net.NetworkInformation;
using System.Runtime.ExceptionServices;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog : IToolCatalog, IWorkspaceProfileLoading, IAsyncDisposable
	{
		sealed record class ToolOperationResult(bool Success, ToolboxTelemetryErrorKind ErrorKind, int? ExitCode, ToolboxTelemetryInstallKind InstallKind, bool RequiresElevation);
		sealed record class MarketplacePollResult(IReadOnlyList<MarketplaceTool> Tools, bool Success, ToolboxTelemetryErrorKind ErrorKind, ToolSourceKind? SourceKind, bool IsAuthoritative);
		sealed record class WorkspaceProfileSnapshotResult(
			IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> Profiles,
			IReadOnlyDictionary<ToolId, ToolDeploymentId> DeploymentIds,
			bool RequiresAuthoritativeRefresh);
		readonly List<IToolMarketplace> _marketplaces;
		readonly ILogger _logger;
		readonly IToolboxTelemetry _telemetry;
		readonly ToolboxTelemetryEventBuilder _telemetryEventBuilder;
		readonly IToolLaunchSettingsService _launchSettingsService;
		readonly IProjectContextService? _projectContextService;
		readonly IWorkspaceProfileGenerator? _profileGenerator;
		readonly FileReference _configFile;
		readonly DirectoryReference _toolsDir;
		readonly Action _requestCleanup;
		readonly object _workerThreadLockObject = new object();
		readonly AsyncEvent _updateEvent;
		readonly BackgroundTask _updateTask;
		readonly AsyncEvent _cleanupEvent;
		readonly BackgroundTask _cleanupTask;
		readonly SemaphoreSlim _msiSemaphore;
		readonly CancellationTokenSource _projectContextRefreshCancellationSource = new CancellationTokenSource();
		readonly object _lifecycleLockObject = new object();
		readonly object _disposeLockObject = new object();
		readonly TaskCompletionSource<ToolCatalogRefreshSummary> _initialRefreshCompletion = new TaskCompletionSource<ToolCatalogRefreshSummary>(TaskCreationOptions.RunContinuationsAsynchronously);

		ProjectContextSnapshot _projectContextSnapshot = ProjectContextSnapshot.Empty;
		ProjectContextSnapshot _mainThreadProjectContextSnapshot = ProjectContextSnapshot.Empty;
		IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> _workspaceProfiles = new Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>>();
		IReadOnlyDictionary<ToolId, ToolDeploymentId> _workspaceProfileDeploymentIds = new Dictionary<ToolId, ToolDeploymentId>();
		IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> _mainThreadWorkspaceProfiles;
		readonly Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> _mainThreadProfileCache = new Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>>();

		readonly SynchronizationContext? _mainThreadSynchronizationContext;

		IReadOnlyDictionary<ToolId, Item> _mainThreadItems;
		IReadOnlyList<IToolCatalogItem> _mainThreadItemList;
		IReadOnlyList<IToolCatalogItem> IToolCatalog.Items => _mainThreadItemList;

		IReadOnlyDictionary<ToolId, Item> _items;
		Task? _projectContextInitializationTask;
		Task? _projectContextPreparationTask;
		Task? _projectContextRefreshTask;
		Task? _stopTask;
		Task? _disposeTask;
		bool _projectContextRefreshStopping;
		bool _projectContextPreparationRefreshRequested;
		long _projectContextRefreshGeneration;
		int _workspaceProfileRefreshCount;
		DateTimeOffset? _workspaceProfileLoadingStartedAt;
		bool _hasStaleWorkspaceProfiles;
		bool _projectContextSnapshotRequiresRefresh = true;

		bool _autoUpdate = true;

		public event Action? OnItemsChanged;
		public event Action? OnWorkspaceProfileLoadingChanged;
		public Task<ToolCatalogRefreshSummary> InitialRefreshTask => _initialRefreshCompletion.Task;
		public Task InitialRefreshCompletedTask => _initialRefreshCompletion.Task;

		public bool IsLoadingWorkspaceProfiles
		{
			get
			{
				lock (_workerThreadLockObject)
				{
					return _workspaceProfileRefreshCount > 0;
				}
			}
		}

		public bool HasStaleWorkspaceProfiles
		{
			get
			{
				lock (_workerThreadLockObject)
				{
					return _hasStaleWorkspaceProfiles;
				}
			}
		}

		public DateTimeOffset? WorkspaceProfileLoadingStartedAt
		{
			get
			{
				lock (_workerThreadLockObject)
				{
					return _workspaceProfileLoadingStartedAt;
				}
			}
		}

		static readonly JsonSerializerOptions s_jsonSerializerOptions = new JsonSerializerOptions { AllowTrailingCommas = true, PropertyNameCaseInsensitive = true, PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };

		public bool AutoUpdate
		{
			get => _autoUpdate;
			set
			{
				if (_autoUpdate != value)
				{
					_autoUpdate = value;
					_ = SaveStateAsync(CancellationToken.None);
				}
			}
		}
		
		/// <inheritdoc/>
		public void SetPinned(ToolId id, bool pinned)
		{
			lock (_workerThreadLockObject)
			{
				if (_items.TryGetValue(id, out Item? item))
				{
					if (pinned)
					{
						int maxPinOrder = 0;
						foreach (Item other in _items.Values)
						{
							if (other._state.IsPinned && other._state.PinOrder > maxPinOrder)
							{
								maxPinOrder = other._state.PinOrder;
							}
						}
						item._state = item._state with { IsPinned = true, PinOrder = maxPinOrder + 1 };
					}
					else
					{
						item._state = item._state with { IsPinned = false, PinOrder = 0 };
					}
				}
			}
			PostMainThreadUpdate();
			_ = SaveStateAsync(CancellationToken.None);
		}

		/// <inheritdoc/>
		public void RequestUpdate()
		{
			_updateEvent.Pulse();
		}

		public ToolCatalog(IEnumerable<IToolMarketplace> marketplaces, ILogger<ToolCatalog> logger, IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, IToolLaunchSettingsService launchSettingsService, IProjectContextService? projectContextService = null, IWorkspaceProfileGenerator? profileGenerator = null)
			: this(marketplaces, logger, telemetry, telemetryEventBuilder, launchSettingsService, projectContextService, profileGenerator, GetConfigFile(), GetToolsDir())
		{
		}

		internal ToolCatalog(IEnumerable<IToolMarketplace> marketplaces, ILogger<ToolCatalog> logger, IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, IToolLaunchSettingsService launchSettingsService, IProjectContextService? projectContextService, IWorkspaceProfileGenerator? profileGenerator, FileReference configFile, DirectoryReference toolsDir, Action? requestCleanup = null)
		{
			_marketplaces = marketplaces.ToList();
			_logger = logger;
			_telemetry = telemetry;
			_telemetryEventBuilder = telemetryEventBuilder;
			_launchSettingsService = launchSettingsService;
			_projectContextService = projectContextService;
			_profileGenerator = profileGenerator;
			_configFile = configFile;
			_toolsDir = toolsDir;
			_updateEvent = new AsyncEvent();
			_updateTask = new BackgroundTask(UpdateAsync);
			_cleanupEvent = new AsyncEvent();
			_cleanupTask = new BackgroundTask(CleanupAsync);
			_requestCleanup = requestCleanup ?? _cleanupEvent.Set;
			_mainThreadSynchronizationContext = SynchronizationContext.Current;
			_msiSemaphore = new SemaphoreSlim(1);

			Dictionary<ToolId, Item> loadedItems = LoadState();
			bool prunedDisabledMarketplaceTools = false;
			if (!_marketplaces.Any(marketplace => marketplace is UnrealGameSyncMarketplace))
			{
				HashSet<ToolSourceKind> disabledSourceKinds = new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync };
				prunedDisabledMarketplaceTools = PruneMissingMarketplaceTools(loadedItems, new HashSet<ToolId>(), disabledSourceKinds);
			}
			_items = loadedItems;
			if (prunedDisabledMarketplaceTools)
			{
				try
				{
					SaveState();
				}
				catch (Exception ex) when (ex is System.IO.IOException || ex is UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to persist pruned disabled marketplace tools to {ConfigFile}", _configFile);
				}
			}
			_mainThreadItems = null!;
			_mainThreadItemList = null!;
			_mainThreadWorkspaceProfiles = _workspaceProfiles;

			UpdateMainThread();
		}
		
		public static DirectoryReference GetToolsDir() => DirectoryReference.Combine(Program.DataDir, "Tools");
		public static FileReference GetConfigFile() => FileReference.Combine(Program.DataDir, "Tools.json");

		void PostMainThreadUpdate()
		{
			if (_mainThreadSynchronizationContext == null)
			{
				UpdateMainThread();
			}
			else
			{
				_mainThreadSynchronizationContext.Post(_ => UpdateMainThread(), null);
			}
		}

		// internal so tests can flush the main-thread state synchronously after
		// SetMarketplaceTools, bypassing PostMainThreadUpdate's SynchronizationContext-aware
		// dispatch (which async-posts under xUnit's test runner sync context).
		internal void UpdateMainThread()
		{
			bool updatedCollection = false;
			List<Item> updatedItems = new List<Item>();

			lock (_workerThreadLockObject)
			{
				bool projectContextsChanged = !ReferenceEquals(_mainThreadProjectContextSnapshot, _projectContextSnapshot);
				bool workspaceProfilesChanged = !ReferenceEquals(_mainThreadWorkspaceProfiles, _workspaceProfiles);
				if (projectContextsChanged || workspaceProfilesChanged)
				{
					_mainThreadProjectContextSnapshot = _projectContextSnapshot;
					_mainThreadWorkspaceProfiles = _workspaceProfiles;
					_mainThreadProfileCache.Clear();
				}

				if (_items != _mainThreadItems)
				{
					_mainThreadProfileCache.Clear();
					UpdateMainThreadItemsState();
					updatedCollection = true;
				}

				foreach (Item item in _items.Values)
				{
					if (item._state != item._mainThreadState)
					{
						item.UpdateMainThreadState();
						_mainThreadProfileCache.Remove(item.Id);
						updatedItems.Add(item);
					}
				}

				if (projectContextsChanged || workspaceProfilesChanged)
				{
					foreach (Item item in _items.Values)
					{
						if (item._mainThreadState.Current?.Config.RunCommand?.WorkspaceTool == true && !updatedItems.Contains(item))
						{
							updatedItems.Add(item);
						}
					}
				}

				// Compute reverse dependency mapping: for each tool, which installed tools depend on it
				Dictionary<ToolId, List<string>> requiredByMap = new Dictionary<ToolId, List<string>>();
				foreach (Item item in _items.Values)
				{
					if (item._state.Current != null && item._state.DependencyIds != null)
					{
						foreach (ToolId depId in item._state.DependencyIds)
						{
							if (!requiredByMap.TryGetValue(depId, out List<string>? list))
							{
								list = new List<string>();
								requiredByMap[depId] = list;
							}
							list.Add(item._state.Name);
						}
					}
				}

				foreach (Item item in _items.Values)
				{
					IReadOnlyList<string> newRequiredBy = requiredByMap.TryGetValue(item.Id, out List<string>? names) ? names : Array.Empty<string>();
					if (!newRequiredBy.SequenceEqual(item._mainThreadRequiredByNames))
					{
						item._mainThreadRequiredByNames = newRequiredBy;
						if (!updatedItems.Contains(item))
						{
							updatedItems.Add(item);
						}
					}
				}
			}

			if (updatedCollection || updatedItems.Count > 0)
			{
				OnItemsChanged?.Invoke();
			}
			foreach (Item updatedItem in updatedItems)
			{
				updatedItem.NotifyChanged();
			}
		}

		void UpdateMainThreadItemsState()
		{
			_mainThreadItems = _items;
			_mainThreadItemList = _items.Values.OrderBy(x => x._mainThreadState.Name).ToArray();
		}

		public void Start()
		{
			InjectLocalTools();
			if (_projectContextService != null)
			{
				_ = GetOrStartProjectContextInitialization();
			}

			_updateTask.Start();
			_cleanupTask.Start();

			foreach (IToolMarketplace marketplace in _marketplaces)
			{
				marketplace.OnStateChanged += OnMarketplaceChange;
			}

			NetworkChange.NetworkAvailabilityChanged += OnNetworkAvailabilityChanged;
		}

		public Task StopAsync(CancellationToken cancellationToken)
		{
			Task stopTask;
			lock (_lifecycleLockObject)
			{
				if (_stopTask == null)
				{
					lock (_workerThreadLockObject)
					{
						_projectContextRefreshStopping = true;
					}
					_stopTask = StopCoreAsync();
				}
				stopTask = _stopTask;
			}
			return stopTask.WaitAsync(cancellationToken);
		}

		async Task StopCoreAsync()
		{
			NetworkChange.NetworkAvailabilityChanged -= OnNetworkAvailabilityChanged;

			foreach (IToolMarketplace marketplace in _marketplaces)
			{
				marketplace.OnStateChanged -= OnMarketplaceChange;
			}

			foreach (Item item in _items.Values)
			{
				DeploymentTask? deploymentTask = item._deploymentTask;
				if (deploymentTask != null)
				{
					deploymentTask.Cancel();
					await deploymentTask.WaitAsync(CancellationToken.None);
				}
			}

			try
			{
				await _projectContextRefreshCancellationSource.CancelAsync();
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "A project context refresh cancellation callback failed during shutdown.");
			}
			await _updateTask.StopAsync(CancellationToken.None);
			await _cleanupTask.StopAsync(CancellationToken.None);

			Exception? projectContextStopException = null;
			try
			{
				if (_projectContextService != null)
				{
					await _projectContextService.StopAsync(CancellationToken.None);
				}
			}
			catch (Exception ex)
			{
				projectContextStopException = ex;
			}

			Task? projectContextInitializationTask;
			Task? projectContextPreparationTask;
			Task? projectContextRefreshTask;
			lock (_workerThreadLockObject)
			{
				projectContextInitializationTask = _projectContextInitializationTask;
				projectContextPreparationTask = _projectContextPreparationTask;
				projectContextRefreshTask = _projectContextRefreshTask;
			}
			if (projectContextPreparationTask != null)
			{
				try
				{
					await projectContextPreparationTask;
				}
				catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
				{
				}
				catch (OperationCanceledException)
				{
					throw;
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Background project context preparation stopped with an exception: {Message}", ex.Message);
				}
			}
			if (projectContextInitializationTask != null)
			{
				try
				{
					await projectContextInitializationTask;
				}
				catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
				{
				}
				catch (OperationCanceledException)
				{
					throw;
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Startup project context initialization stopped with an exception: {Message}", ex.Message);
				}
			}
			if (projectContextRefreshTask != null)
			{
				try
				{
					await projectContextRefreshTask;
				}
				catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
				{
				}
				catch (OperationCanceledException)
				{
					throw;
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Background project context refresh stopped with an exception: {Message}", ex.Message);
				}
			}
			if (projectContextStopException != null)
			{
				ExceptionDispatchInfo.Capture(projectContextStopException).Throw();
			}
		}

		public ValueTask DisposeAsync()
		{
			Task disposeTask;
			lock (_disposeLockObject)
			{
				_disposeTask ??= DisposeCoreAsync();
				disposeTask = _disposeTask;
			}
			return new ValueTask(disposeTask);
		}

		async Task DisposeCoreAsync()
		{
			try
			{
				await StopAsync(CancellationToken.None);
			}
			finally
			{
				await _updateTask.DisposeAsync();
				await _cleanupTask.DisposeAsync();
				_msiSemaphore.Dispose();
				_projectContextRefreshCancellationSource.Dispose();
			}
		}

		void OnMarketplaceChange()
		{
			_updateEvent.Pulse();
		}

		void OnNetworkAvailabilityChanged(object? sender, NetworkAvailabilityEventArgs e)
		{
			if (e.IsAvailable)
			{
				_updateEvent.Pulse();
			}
		}

		DirectoryReference GetToolDir(ToolId toolId, ToolDeploymentId deploymentId)
		{
			return DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString());
		}

		ToolConfig LoadToolConfig(DirectoryReference toolDir)
		{
			FileReference configFile = FileReference.Combine(toolDir, "Toolbox.json");
			if (FileReference.Exists(configFile))
			{
				JsonSerializerOptions jsonSerializerOptions = new JsonSerializerOptions();
				jsonSerializerOptions.PropertyNameCaseInsensitive = true;
				jsonSerializerOptions.AllowTrailingCommas = true;
				jsonSerializerOptions.ReadCommentHandling = JsonCommentHandling.Skip;

				try
				{
					byte[] data = FileReference.ReadAllBytes(configFile);
					return JsonSerializer.Deserialize<ToolConfig>(data, jsonSerializerOptions) ?? new ToolConfig();
				}
				catch (Exception ex)
				{
					_logger.LogError(ex, "Error reading {File}: {Message}", configFile, ex.Message);
				}
			}
			return new ToolConfig();
		}

		Dictionary<ToolId, Item> LoadState()
		{
			Dictionary<ToolId, Item> items = new Dictionary<ToolId, Item>();

			byte[]? data = FileTransaction.ReadAllBytes(_configFile);
			if (data != null)
			{
				JsonState? state = JsonSerializer.Deserialize<JsonState>(data, s_jsonSerializerOptions);
				if (state != null)
				{
					_autoUpdate = state.AutoUpdate;
					foreach (JsonItemState jsonItem in state.Items)
					{
						CurrentToolDeploymentInfo? current = null;
						if (jsonItem.Current != null)
						{
							DirectoryReference toolDir = GetToolDir(jsonItem.Id, jsonItem.Current.Id);
							if (String.IsNullOrEmpty(jsonItem.MsiProductId) && !DirectoryReference.Exists(toolDir))
							{
								_logger.LogWarning("Ignoring installed state for tool {ToolId} deployment {DeploymentId} because directory {ToolDir} does not exist", jsonItem.Id, jsonItem.Current.Id, toolDir);
							}
							else
							{
								ToolConfig toolConfig = LoadToolConfig(toolDir);
								current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, toolDir, toolConfig);
							}
						}

						MarketplaceToolDeployment? latestMarketplace = jsonItem.LatestMarketplace?.ToCachedMarketplaceDeployment();
						ToolSourceInfo source = (jsonItem.SourceKind != null) ? new ToolSourceInfo(jsonItem.SourceKind.Value, jsonItem.SourceDetail ?? String.Empty) : new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
						ItemState itemState = new ItemState(jsonItem.Name, jsonItem.Description, jsonItem.MsiProductId, current, null, latestMarketplace, source, jsonItem.IsPinned, jsonItem.PinOrder, jsonItem.DependencyNames, jsonItem.DependencyIds);
						items.Add(jsonItem.Id, new Item(this, jsonItem.Id, itemState));
					}
				}
			}

			return items;
		}

		byte[] GetStateData()
		{
			JsonState state;
			lock (_workerThreadLockObject)
			{
				state = new JsonState();
				state.AutoUpdate = _autoUpdate;
				foreach (Item item in _items.Values)
				{
					if ((item._state.Current != null || item._state.IsPinned || item._state.MarketplaceSource != null || item._state.LatestMarketplace != null) && !item.Id.ToString().StartsWith("local-", StringComparison.Ordinal))
					{
						state.Items.Add(new JsonItemState(item.Id, item._state));
					}
				}
			}

			return JsonSerializer.SerializeToUtf8Bytes(state, s_jsonSerializerOptions);
		}

		void SaveState()
		{
			byte[] data = GetStateData();

			DirectoryReference.CreateDirectory(_configFile.Directory);
			using (FileTransactionStream stream = FileTransaction.OpenWrite(_configFile))
			{
				stream.Write(data);
				stream.CompleteTransaction();
			}
		}

		async Task SaveStateAsync(CancellationToken cancellationToken)
		{
			byte[] data = GetStateData();

			DirectoryReference.CreateDirectory(_configFile.Directory);
			await FileTransaction.WriteAllBytesAsync(_configFile, data, cancellationToken);
		}

		void CancelDeployment(Item item, ToolDeploymentInfo? deployment)
		{
			if (deployment != null)
			{
				lock (_workerThreadLockObject)
				{
					if (item._deploymentTask != null && item._deploymentTask.Deployment == deployment)
					{
						item._deploymentTask.Cancel();
					}
				}
			}
		}

		void RunTool(Item item)
		{
			ToolLaunchProfile? profile = GetDirectRunProfile(item);
			if (profile != null)
			{
				RunToolProfile(item, profile.Id);
			}
		}

		ToolLaunchProfile? GetDirectRunProfile(Item item)
		{
			IReadOnlyList<ToolLaunchProfile> profiles = GetToolProfiles(item);
			return profiles.Count == 1 ? profiles[0] : null;
		}

		bool RunToolProfile(Item item, ToolLaunchProfileId profileId)
		{
			PendingToolDeploymentInfo? pending = item._mainThreadState.Pending;
			if (pending != null && !pending.Failed)
			{
				_logger.LogInformation("Ignoring launch for {ToolId} while an install or uninstall operation is in progress", item.Id);
				return false;
			}

			Stopwatch stopwatch = Stopwatch.StartNew();
			CurrentToolDeploymentInfo? current = item._mainThreadState.Current;
			if (current?.Config.RunCommand == null)
			{
				RecordToolLaunch(item, current, success: false, GetElapsedMilliseconds(stopwatch), ToolboxTelemetryErrorKind.MissingFile);
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
				return false;
			}

			ToolLaunchProfile? profile = GetToolProfiles(item).FirstOrDefault(x => x.Id == profileId);
			if (profile == null)
			{
				RecordToolLaunch(item, current, success: false, GetElapsedMilliseconds(stopwatch), ToolboxTelemetryErrorKind.MissingFile);
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
				return false;
			}

			try
			{
				profile.Command.Launch(current.Dir.FullName, _launchSettingsService.GetAdditionalArguments(item.Id));
				RecordToolLaunch(item, current, success: true, GetElapsedMilliseconds(stopwatch), ToolboxTelemetryErrorKind.None);
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to launch tool {ToolId} profile: {Message}", item.Id, ex.Message);
				RecordToolLaunch(item, current, success: false, GetElapsedMilliseconds(stopwatch), ToolboxTelemetryErrorKind.ProcessFailed);
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
				return false;
			}
		}

		IReadOnlyList<ToolLaunchProfile> GetToolProfiles(Item item)
		{
			if (_mainThreadProfileCache.TryGetValue(item.Id, out IReadOnlyList<ToolLaunchProfile>? cachedProfiles))
			{
				return cachedProfiles;
			}

			CurrentToolDeploymentInfo? current = item._mainThreadState.Current;
			if (current?.Config.RunCommand == null)
			{
				return Array.Empty<ToolLaunchProfile>();
			}

			IReadOnlyList<ToolLaunchProfile> profiles;
			if (current.Config.RunCommand.WorkspaceTool)
			{
				profiles = _mainThreadWorkspaceProfiles.TryGetValue(item.Id, out IReadOnlyList<ToolLaunchProfile>? workspaceProfiles)
					&& workspaceProfiles.All(profile => profile.Id.DeploymentId == current.Id)
					? workspaceProfiles
					: Array.Empty<ToolLaunchProfile>();
			}
			else
			{
				profiles = CreateToolDefinedProfiles(current);
			}

			_mainThreadProfileCache[item.Id] = profiles;
			return profiles;
		}

		WorkspaceProfileSnapshotResult CreateWorkspaceProfileSnapshot(ProjectContextSnapshot snapshot, CancellationToken cancellationToken)
		{
			Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> profiles = new Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>>();
			Dictionary<ToolId, ToolDeploymentId> deploymentIds = new Dictionary<ToolId, ToolDeploymentId>();
			if (_profileGenerator == null || snapshot.Contexts.Count == 0)
			{
				return new WorkspaceProfileSnapshotResult(profiles, deploymentIds, RequiresAuthoritativeRefresh: false);
			}

			bool requiresAuthoritativeRefresh = false;
			List<ProjectContext> locallyValidContexts = new List<ProjectContext>(snapshot.Contexts.Count);
			Dictionary<ProjectContextId, ProjectContext> contextsById = new Dictionary<ProjectContextId, ProjectContext>();
			foreach (ProjectContext context in snapshot.Contexts)
			{
				if (context.Availability == ProjectContextAvailability.Available && !File.Exists(context.ProjectFile))
				{
					requiresAuthoritativeRefresh = true;
					continue;
				}
				locallyValidContexts.Add(context);
				contextsById[context.Id] = context;
			}

			List<(ToolId Id, CurrentToolDeploymentInfo Current)> workspaceTools = new List<(ToolId, CurrentToolDeploymentInfo)>();
			lock (_workerThreadLockObject)
			{
				foreach (Item item in _items.Values)
				{
					CurrentToolDeploymentInfo? current = item._state.Current;
					if (current?.Config.RunCommand?.WorkspaceTool == true)
					{
						workspaceTools.Add((item.Id, current));
					}
				}
			}

			foreach ((ToolId id, CurrentToolDeploymentInfo current) in workspaceTools)
			{
				cancellationToken.ThrowIfCancellationRequested();
				deploymentIds[id] = current.Id;
				List<ProjectContext> applicableContexts = new List<ProjectContext>(locallyValidContexts.Count);
				foreach (ProjectContext context in locallyValidContexts)
				{
					if (!WorkspaceProfileGenerator.HasResolvableContextProperties(current.Config.RunCommand!, context, out bool templateRequiresAuthoritativeRefresh))
					{
						requiresAuthoritativeRefresh |= templateRequiresAuthoritativeRefresh;
						continue;
					}
					if (!ReferencedContextPathsExist(current.Config.RunCommand!, context))
					{
						requiresAuthoritativeRefresh = true;
						continue;
					}
					applicableContexts.Add(context);
				}

				List<ToolLaunchProfile> locallyValidProfiles = new List<ToolLaunchProfile>();
				foreach (ToolLaunchProfile profile in GenerateWorkspaceProfiles(current, applicableContexts))
				{
					ProjectContextId? contextId = profile.Id.ProjectContextId;
					if (contextId == null || !contextsById.ContainsKey(contextId))
					{
						continue;
					}

					if (IsLocallyLaunchableWorkspaceProfile(current, profile.Command, out bool profileRequiresAuthoritativeRefresh))
					{
						locallyValidProfiles.Add(profile);
					}
					requiresAuthoritativeRefresh |= profileRequiresAuthoritativeRefresh;
				}
				profiles[id] = locallyValidProfiles;
			}
			return new WorkspaceProfileSnapshotResult(profiles, deploymentIds, requiresAuthoritativeRefresh);
		}

		static bool IsLocallyLaunchableWorkspaceProfile(CurrentToolDeploymentInfo current, ToolCommand command, out bool requiresAuthoritativeRefresh)
		{
			requiresAuthoritativeRefresh = false;
			ToolCommand template = current.Config.RunCommand!;

			if (String.IsNullOrEmpty(command.FileName))
			{
				return false;
			}

			string effectiveWorkingDirectory;
			try
			{
				effectiveWorkingDirectory = ToolCommand.ResolveWorkingDirectory(current.Dir.FullName, command.WorkingDirectory);
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is IOException)
			{
				return false;
			}

			if (!Directory.Exists(effectiveWorkingDirectory))
			{
				requiresAuthoritativeRefresh = ContainsProjectContextProperty(template.WorkingDirectory);
				return false;
			}

			string resolvedExecutable;
			try
			{
				resolvedExecutable = ToolCommand.ResolveExecutablePath(current.Dir.FullName, effectiveWorkingDirectory, command.FileName);
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is IOException)
			{
				return false;
			}
			if (Path.IsPathFullyQualified(resolvedExecutable))
			{
				return File.Exists(resolvedExecutable);
			}
			return !Path.IsPathRooted(resolvedExecutable)
				&& resolvedExecutable.IndexOf(Path.DirectorySeparatorChar, StringComparison.Ordinal) < 0
				&& resolvedExecutable.IndexOf(Path.AltDirectorySeparatorChar, StringComparison.Ordinal) < 0;
		}

		static bool ReferencedContextPathsExist(ToolCommand template, ProjectContext context)
		{
			return ReferencedFileExists(template, context, "ProjectFile")
				&& ReferencedDirectoryExists(template, context, "WorkspaceRoot")
				&& ReferencedDirectoryExists(template, context, "ProjectDir")
				&& ReferencedDirectoryExists(template, context, "BranchDir");
		}

		static bool ReferencedFileExists(ToolCommand template, ProjectContext context, string propertyName)
		{
			return !ReferencesProjectContextProperty(template, propertyName)
				|| (TryGetUniqueContextProperty(context, propertyName, out string? value) && File.Exists(value));
		}

		static bool ReferencedDirectoryExists(ToolCommand template, ProjectContext context, string propertyName)
		{
			return !ReferencesProjectContextProperty(template, propertyName)
				|| (TryGetUniqueContextProperty(context, propertyName, out string? value) && Directory.Exists(value));
		}

		static bool TryGetUniqueContextProperty(ProjectContext context, string propertyName, out string? value)
		{
			value = null;
			foreach ((string key, string propertyValue) in context.Properties)
			{
				if (!String.Equals(key, propertyName, StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}
				if (value != null)
				{
					return false;
				}
				value = propertyValue;
			}
			return value != null;
		}

		static bool ReferencesProjectContextProperty(ToolCommand template, string propertyName)
		{
			string marker = "$(" + propertyName + ")";
			return (template.Name?.Contains(marker, StringComparison.OrdinalIgnoreCase) ?? false)
				|| (template.WorkingDirectory?.Contains(marker, StringComparison.OrdinalIgnoreCase) ?? false)
				|| (template.Arguments?.Any(argument => argument?.Contains(marker, StringComparison.OrdinalIgnoreCase) == true) ?? false);
		}

		static bool ContainsProjectContextProperty(string? value)
			=> value?.Contains("$(", StringComparison.Ordinal) == true;

		static bool WorkspaceProfileSnapshotsEqual(
			IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> left,
			IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> right)
		{
			if (left.Count != right.Count)
			{
				return false;
			}

			foreach ((ToolId toolId, IReadOnlyList<ToolLaunchProfile> leftProfiles) in left)
			{
				if (!right.TryGetValue(toolId, out IReadOnlyList<ToolLaunchProfile>? rightProfiles)
					|| leftProfiles.Count != rightProfiles.Count)
				{
					return false;
				}

				for (int index = 0; index < leftProfiles.Count; index++)
				{
					if (!WorkspaceProfilesEqual(leftProfiles[index], rightProfiles[index]))
					{
						return false;
					}
				}
			}
			return true;
		}

		static bool WorkspaceProfilesEqual(ToolLaunchProfile left, ToolLaunchProfile right)
		{
			ProjectContextId? leftContextId = left.Id.ProjectContextId;
			ProjectContextId? rightContextId = right.Id.ProjectContextId;
			bool contextIdsEqual = leftContextId == rightContextId;
			return left.Id.DeploymentId == right.Id.DeploymentId
				&& left.Id.ToolDefinedIndex == right.Id.ToolDefinedIndex
				&& contextIdsEqual
				&& String.Equals(left.Name, right.Name, StringComparison.Ordinal)
				&& String.Equals(left.Command.Name, right.Command.Name, StringComparison.Ordinal)
				&& String.Equals(left.Command.FileName, right.Command.FileName, StringComparison.Ordinal)
				&& String.Equals(left.Command.WorkingDirectory, right.Command.WorkingDirectory, StringComparison.Ordinal)
				&& ArgumentsEqual(left.Command.Arguments, right.Command.Arguments);
		}

		static bool ArgumentsEqual(IReadOnlyList<string>? left, IReadOnlyList<string>? right)
			=> left == null ? right == null : right != null && left.SequenceEqual(right, StringComparer.Ordinal);

		IReadOnlyList<ToolLaunchProfile> GenerateWorkspaceProfiles(CurrentToolDeploymentInfo current, IReadOnlyList<ProjectContext> contexts)
		{
			return _profileGenerator!.GenerateProfiles(current.Config.RunCommand!, contexts)
				.Select(profile => new ToolLaunchProfile
				{
					Id = new ToolLaunchProfileId
					{
						DeploymentId = current.Id,
						ProjectContextId = profile.ContextId
					},
					Name = profile.Command.Name ?? "Profile",
					Command = profile.Command
				})
				.ToList();
		}

		static IReadOnlyList<ToolLaunchProfile> CreateToolDefinedProfiles(CurrentToolDeploymentInfo current)
		{
			IReadOnlyList<ToolCommand> commands = current.Config.RunCommand!.GetProfiles();
			List<ToolLaunchProfile> profiles = new List<ToolLaunchProfile>(commands.Count);
			for (int index = 0; index < commands.Count; index++)
			{
				ToolCommand command = commands[index];
				profiles.Add(new ToolLaunchProfile
				{
					Id = new ToolLaunchProfileId
					{
						DeploymentId = current.Id,
						ToolDefinedIndex = index
					},
					Name = command.Name ?? $"Profile {index + 1}",
					Command = command
				});
			}
			return profiles;
		}

		void OpenToolDirectory(Item item)
		{
			CurrentToolDeploymentInfo? current = item._mainThreadState.Current;
			if (current == null)
			{
				return;
			}

			try
			{
				Process.Start(new ProcessStartInfo(current.Dir.FullName) { UseShellExecute = true });
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to open tool directory for {ToolId}: {Message}", item.Id, ex.Message);
			}
		}

		void QueueUninstall(Item item)
		{
			lock (_workerThreadLockObject)
			{
				if (item._mainThreadRequiredByNames.Count > 0)
				{
					_logger.LogWarning("Cannot uninstall '{ToolName}': required by {Dependents}", item.Id, String.Join(", ", item._mainThreadRequiredByNames));
					return;
				}

				DeploymentTask? lastDeploymentTask = item._deploymentTask;
				if (item._state.Current != null)
				{
					ToolDeploymentInfo deploymentInfo = item._state.Current;
					item._deploymentTask = new DeploymentTask(deploymentInfo, ctx => UninstallDeploymentAsync(item, deploymentInfo, ctx), lastDeploymentTask);
				}
			}
		}

		void UpdateMarketplaceDeployment(Item item, MarketplaceToolDeployment deployment)
		{
			if (deployment.IsCached)
			{
				_updateEvent.Pulse();
				return;
			}

			lock (_workerThreadLockObject)
			{
				DeploymentTask? lastDeploymentTask = item._deploymentTask;
				ToolDeploymentInfo deploymentInfo = new ToolDeploymentInfo(deployment.Id, deployment.Version);
				item._deploymentTask = new DeploymentTask(deploymentInfo, ctx => UpdateMarketplaceDeploymentAsync(item, deployment, deploymentInfo, ctx), lastDeploymentTask);
			}
		}

		async Task UpdateMarketplaceDeploymentAsync(Item item, MarketplaceToolDeployment deployment, ToolDeploymentInfo deploymentInfo, CancellationToken cancellationToken)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			bool isUpdate = item._state.Current != null;
			try
			{
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, $"Updating to {deployment.Version}", deploymentInfo) });

				DirectoryReference toolDir = GetToolDir(item.Id, deploymentInfo.Id);
				DirectoryReference.CreateDirectory(toolDir);
				await deployment.ExtractAsync(toolDir.ToDirectoryInfo(), cancellationToken);

				ToolOperationResult operationResult = await InstallAsync(item, toolDir, deploymentInfo, cancellationToken);
				await SaveStateAsync(cancellationToken);
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), operationResult);

				if (operationResult.Success && item._state.Current?.Config.RunCommand?.WorkspaceTool == true)
				{
					StartProjectContextPreparation(startRefresh: false);
				}
			}
			catch (OperationCanceledException)
			{
				_logger.LogInformation("Marketplace deployment cancelled");
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, $"Cancelled.", deploymentInfo) });
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), new ToolOperationResult(false, ToolboxTelemetryErrorKind.Cancelled, null, ToolboxTelemetryInstallKind.Unknown, RequiresElevation: false));
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Error updating marketplace deployment: {Message}", ex.Message);
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, $"Error updating. View Log for info.", deploymentInfo, ShowLogLink: true) });
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), new ToolOperationResult(false, ClassifyErrorKind(ex), null, ToolboxTelemetryInstallKind.Unknown, RequiresElevation: false));
			}
			finally
			{
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			}
		}

		async Task UninstallDeploymentAsync(Item item, ToolDeploymentInfo deploymentInfo, CancellationToken cancellationToken)
		{
			try
			{
				await UninstallAsync(item, cancellationToken);
				await SaveStateAsync(cancellationToken);
				_requestCleanup();
			}
			catch (OperationCanceledException)
			{
				_logger.LogInformation("Deployment cancelled");
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, $"Cancelled.", deploymentInfo) });
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Error updating deployment: {Message}", ex.Message);
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, $"Error updating. View Log for info.", deploymentInfo, ShowLogLink: true) });
			}
		}

		async Task<ToolOperationResult> InstallAsync(Item item, DirectoryReference toolDir, ToolDeploymentInfo deploymentInfo, CancellationToken cancellationToken)
		{
			ToolConfig toolConfig = LoadToolConfig(toolDir);
			ToolboxTelemetryInstallKind installKind = GetInstallKind(item, toolConfig);
			int? exitCode = null;

			if (!await UninstallInternalAsync(item, cancellationToken))
			{
				return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, null, installKind, toolConfig.RequiresElevation);
			}

			if (toolConfig.InstallCommand != null)
			{
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "Running install actions...", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });

				exitCode = await RunCommandAsync(item.Id.ToString(), toolConfig.InstallCommand, toolDir.FullName, 
					toolConfig.RequiresElevation, toolConfig.Hidden, cancellationToken);
				if (exitCode != 0)
				{
					pending = new PendingToolDeploymentInfo(true, $"Installation failed ({exitCode})", deploymentInfo, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation);
				}
			}
			else if (OperatingSystem.IsWindows() && !String.IsNullOrEmpty(item._state.MsiProductId))
			{
				// Wait to run the installer
				if (!await _msiSemaphore.WaitAsync(0, cancellationToken))
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "Waiting to install...", deploymentInfo);
					UpdateStateAndNotify(item, state => state with { Pending = pending });

					await _msiSemaphore.WaitAsync(cancellationToken);
				}

				// Keep the lock until the install has finished
				try
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "Running installer...", deploymentInfo);
					UpdateStateAndNotify(item, state => state with { Pending = pending });

					FileReference? msiFile = DirectoryReference.EnumerateFiles(toolDir, "*.msi").FirstOrDefault();
					if (msiFile == null)
					{
						pending = new PendingToolDeploymentInfo(true, $"MSI file not found", deploymentInfo);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						return new ToolOperationResult(false, ToolboxTelemetryErrorKind.MissingFile, null, installKind, toolConfig.RequiresElevation);
					}

					ToolCommand installCommand = new ToolCommand { FileName = "msiexec.exe" };
					installCommand.Arguments = new List<string> { "/I", msiFile.FullName };

					exitCode = await RunCommandAsync(item.Id.ToString(), installCommand, toolDir.FullName, 
						toolConfig.RequiresElevation, toolConfig.Hidden, cancellationToken);
					if (exitCode != 0 || !IsMsiInstalled(item._state.MsiProductId))
					{
						UpdateStateAndNotify(item, state => state with { Pending = null });
						return new ToolOperationResult(false, ToolboxTelemetryErrorKind.MsiFailed, exitCode, installKind, toolConfig.RequiresElevation);
					}
				}
				finally
				{
					_msiSemaphore.Release();
				}
			}

			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentInfo.Id, deploymentInfo.Version, toolDir, toolConfig);
			UpdateStateAndNotify(item, state => state with { Pending = null, Current = current });
			return new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, exitCode, installKind, toolConfig.RequiresElevation);
		}

		void RecordToolOperation(Item item, ToolDeploymentInfo deploymentInfo, bool isUpdate, long durationMs, ToolOperationResult result)
		{
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["toolId"] = item.Id.ToString(),
				["deploymentId"] = deploymentInfo.Id.ToString(),
				["sourceKind"] = GetSourceKind(item._state.MarketplaceSource),
				["installKind"] = result.InstallKind,
				["success"] = result.Success,
				["durationMs"] = durationMs,
				["errorKind"] = result.ErrorKind,
				["exitCode"] = result.ExitCode,
				["requiresElevation"] = result.RequiresElevation,
			};

			string eventName = isUpdate ? ToolboxTelemetryEventNames.ToolUpdateCompleted : ToolboxTelemetryEventNames.ToolInstallCompleted;
			_telemetry.Record(_telemetryEventBuilder.Create(eventName, properties));
		}

		void RecordToolLaunch(Item item, CurrentToolDeploymentInfo? deploymentInfo, bool success, long durationMs, ToolboxTelemetryErrorKind errorKind)
		{
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["toolId"] = item.Id.ToString(),
				["deploymentId"] = deploymentInfo?.Id.ToString(),
				["sourceKind"] = GetSourceKind(item._mainThreadSource),
				["success"] = success,
				["durationMs"] = durationMs,
				["errorKind"] = errorKind,
				["launchKind"] = deploymentInfo?.Config.RunCommand != null ? ToolboxTelemetryLaunchKind.Command : ToolboxTelemetryLaunchKind.Manual,
			};

			_telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.ToolLaunchHandoffCompleted, properties));
		}

		static ToolboxTelemetryInstallKind GetInstallKind(Item item, ToolConfig toolConfig)
		{
			if (item.Id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
			{
				return ToolboxTelemetryInstallKind.Local;
			}
			if (toolConfig.InstallCommand != null)
			{
				return ToolboxTelemetryInstallKind.Command;
			}
			if (OperatingSystem.IsWindows() && !String.IsNullOrEmpty(item._state.MsiProductId))
			{
				return ToolboxTelemetryInstallKind.Msi;
			}

			return ToolboxTelemetryInstallKind.DownloadOnly;
		}

		static bool IsMsiInstalled(string msiProductId)
		{
			if (!OperatingSystem.IsWindows())
			{
				return false;
			}

			string? value =
				(Registry.GetValue($"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{{{msiProductId}}}", "UninstallString", null) as string) ??
				(Registry.GetValue($"HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{{{msiProductId}}}", "UninstallString", null) as string);

			return !String.IsNullOrEmpty(value);
		}

		async Task<bool> UninstallAsync(Item item, CancellationToken cancellationToken)
		{
			if (!await UninstallInternalAsync(item, cancellationToken))
			{
				return false;
			}

			UpdateStateAndNotify(item, state => state with { Pending = null, Current = null });
			return true;
		}

		async Task<bool> UninstallInternalAsync(Item item, CancellationToken cancellationToken)
		{
			CurrentToolDeploymentInfo? current = item._state.Current;
			if (current != null)
			{
				if (current.Config.UninstallCommand != null)
				{
					PendingToolDeploymentInfo? pending = new PendingToolDeploymentInfo(false, $"Removing {current.Version}", null);
					UpdateStateAndNotify(item, state => state with { Pending = pending, Current = null });

					int exitCode = await RunCommandAsync(item.Id.ToString(), current.Config.UninstallCommand, current.Dir.FullName,
						current.Config.RequiresElevation, current.Config.Hidden, cancellationToken);
					if (exitCode != 0)
					{
						pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({exitCode}).", current);
						UpdateStateAndNotify(item, state => state with { Pending = pending, Current = current });
						return false;
					}
				}
				else if (OperatingSystem.IsWindows() && !String.IsNullOrEmpty(item._state.MsiProductId) && IsMsiInstalled(item._state.MsiProductId))
				{
					PendingToolDeploymentInfo pending;

					// Wait to run the installer
					if (!await _msiSemaphore.WaitAsync(0, cancellationToken))
					{
						pending = new PendingToolDeploymentInfo(false, "Waiting to run installer...", current);
						UpdateStateAndNotify(item, state => state with { Pending = pending });

						await _msiSemaphore.WaitAsync(cancellationToken);
					}

					// Run the installer
					try
					{
						pending = new PendingToolDeploymentInfo(false, $"Running installer...", current);
						UpdateStateAndNotify(item, state => state with { Pending = pending });

						ToolCommand uninstallCommand = new ToolCommand { FileName = "msiexec.exe" };
						uninstallCommand.Arguments = new List<string> { "/x", $"{{{item._state.MsiProductId}}}" };

						int exitCode = await RunCommandAsync(item.Id.ToString(), uninstallCommand, Directory.GetCurrentDirectory(), 
							current.Config.RequiresElevation, current.Config.Hidden, cancellationToken);
						if (exitCode == 1602)
						{
							// User cancelled (https://learn.microsoft.com/en-us/windows/win32/msi/error-codes)
							UpdateStateAndNotify(item, state => state with { Pending = null });
							return false;
						}
						else if (exitCode != 0 || IsMsiInstalled(item._state.MsiProductId))
						{
							pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({exitCode}).", current);
							UpdateStateAndNotify(item, state => state with { Pending = pending });
							return false;
						}
					}
					finally
					{
						_msiSemaphore.Release();
					}
				}
			}
			return true;
		}

		async Task<int> RunCommandAsync(string toolName, ToolCommand command, string workingDir, bool elevateProcess, bool hidden, CancellationToken cancellationToken)
		{
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			properties.Add("ToolDir", workingDir);

			string arguments = String.Empty;
			if (command.Arguments != null)
			{
				List<string> argumentList = command.Arguments.ConvertAll(x => StringUtils.ExpandProperties(x, properties));
				arguments = CommandLineArguments.Join(argumentList);
			}
			
			string effectiveWorkingDir = workingDir;
			if (!String.IsNullOrEmpty(command.WorkingDirectory))
			{
				string expandedWorkingDir = StringUtils.ExpandProperties(command.WorkingDirectory, properties);
				effectiveWorkingDir = ToolCommand.ResolveWorkingDirectory(workingDir, expandedWorkingDir);
			}

			string expandedFileName = StringUtils.ExpandProperties(command.FileName, properties);
			string fileName = ToolCommand.ResolveExecutablePath(workingDir, effectiveWorkingDir, expandedFileName);
			
			_logger.LogInformation("{ToolName}> Running {FileName} {Arguments}", toolName, CommandLineArguments.Quote(fileName), arguments);
			
			using Process process = new Process();
			process.StartInfo = new ProcessStartInfo
			{
				FileName = fileName,
				Arguments = arguments,
				WorkingDirectory = effectiveWorkingDir,
				CreateNoWindow = true
			};
			
			if (hidden)
			{
				process.StartInfo.WindowStyle = ProcessWindowStyle.Hidden;
			}
			
			if (elevateProcess)
			{
				// When elevating the process, IO cannot be redirected in this process
				process.StartInfo.UseShellExecute = true;
				process.StartInfo.Verb = "runas"; // "runas" triggers the UAC prompt
				_logger.LogInformation("Tool install runs as an elevated process. To read process output, check installer's own logging mechanism.");
			}
			else
			{
				process.StartInfo.RedirectStandardOutput = true;
				process.StartInfo.RedirectStandardError = true;
				process.StartInfo.UseShellExecute = false;
				
				DataReceivedEventHandler onDataReceived = (sender, args) =>
				{
					if (args.Data != null)
					{
						_logger.LogInformation("{ToolName}> {Line}", toolName, args.Data);
					}
				};
				
				process.OutputDataReceived += onDataReceived;
				process.ErrorDataReceived += onDataReceived;
			}
			
			process.Start();
			if (!elevateProcess)
			{
				process.BeginOutputReadLine();
				process.BeginErrorReadLine();
			}
			
			await process.WaitForExitAsync(cancellationToken);
			int exitCode = process.ExitCode;
			_logger.LogInformation("{ToolName}> Exit code {ExitCode}", toolName, exitCode);
			
			return exitCode;
		}

		void UpdateStateAndNotify(Item item, Func<ItemState, ItemState> update)
		{
			ItemState prevState;
			ItemState newState;
			lock (_workerThreadLockObject)
			{
				prevState = item._state;
				item._state = update(item._state);
				newState = item._state;

				string prevMessage = GetItemStateMessage(prevState);
				string nextMessage = GetItemStateMessage(newState);
				if (!String.Equals(prevMessage, nextMessage, StringComparison.Ordinal))
				{
					_logger.LogInformation("{ToolName}> {State}", item.Id, nextMessage);
				}
			}
			PostMainThreadUpdate();
		}

		static string GetItemStateMessage(ItemState state)
		{
			List<string> messages = new List<string>();

			if (state.Current != null)
			{
				messages.Add($"Current: {state.Current.Version} ({state.Current.Id})");
			}

			if (state.Pending != null)
			{
				if (state.Pending.Failed)
				{
					messages.Add($"Pending: {state.Pending.Message} (Failed)");
				}
				else if (state.Pending.Deployment != null)
				{
					messages.Add($"Pending: {state.Pending.Message} ({state.Pending.Deployment.Id}@{state.Pending.Deployment.Version})");
				}
			}

			if (messages.Count == 0)
			{
				messages.Add("Not installed");
			}

			return String.Join(", ", messages);
		}

		#region Cleanup

		async Task CleanupAsync(CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				Task cleanupTask = _cleanupEvent.Task;

				bool success = false;
				try
				{
					success = CleanupOnce();
				}
				catch (OperationCanceledException)
				{
					break;
				}
				catch (Exception ex)
				{
					_logger.LogError(ex, "Exception while running cleanup over installed tools: {Message}", ex.Message);
				}

				Task waitTask = cleanupTask.WaitAsync(cancellationToken);
				if (!success)
				{
					waitTask = Task.WhenAny(waitTask, Task.Delay(TimeSpan.FromMinutes(1.0), cancellationToken));
				}

				await waitTask;
			}
		}

		bool CleanupOnce()
		{
			bool result = true;

			List<DirectoryInfo> deleteToolDirs = new List<DirectoryInfo>();
			List<DirectoryInfo> deleteDeploymentDirs = new List<DirectoryInfo>();

			DirectoryInfo baseDirInfo = _toolsDir.ToDirectoryInfo();
			if (baseDirInfo.Exists)
			{
				foreach (DirectoryInfo toolDir in baseDirInfo.EnumerateDirectories())
				{
					if (!toolDir.Name.StartsWith('.'))
					{
						DirectoryInfo[] deploymentDirs = toolDir.GetDirectories();

						ToolId? toolId;
						try
						{
							toolId = new ToolId(toolDir.Name);
						}
						catch
						{
							toolId = null;
						}

						lock (_workerThreadLockObject)
						{
							ItemState? itemState = null;
							if (toolId != null && _items.TryGetValue(toolId.Value, out Item? item))
							{
								itemState = item._state;
							}

							bool deleteToolDir = true;
							for (int idx = 0; idx < deploymentDirs.Length; idx++)
							{
								DirectoryInfo deploymentDir = deploymentDirs[idx];
								if (!deploymentDir.Name.StartsWith('.'))
								{
									if (!BinaryId.TryParse(deploymentDir.Name, out BinaryId deploymentId))
									{
										deleteDeploymentDirs.Add(deploymentDir);
									}
									else if (itemState != null && itemState.Current != null && itemState.Current.Id.Id == deploymentId)
									{
										deleteToolDir = false;
									}
									else if (itemState != null && itemState.Pending?.Deployment != null && itemState.Pending.Deployment.Id.Id == deploymentId)
									{
										deleteToolDir = false;
									}
									else if (TryRenameDir(deploymentDir, deploymentDir.FullName + ".dead"))
									{
										deleteDeploymentDirs.Add(deploymentDir);
									}
									else
									{
										result = deleteToolDir = false;
									}
								}
							}

							if (deleteToolDir)
							{
								deleteToolDirs.Add(toolDir);
							}
						}
					}
				}
			}

			// Try to delete all the deployment directories
			foreach (DirectoryInfo deleteDeploymentDir in deleteDeploymentDirs)
			{
				result &= ForceDeleteDir(deleteDeploymentDir);
			}

			// Try to delete all the tool directories if they're empty
			foreach (DirectoryInfo deleteToolDir in deleteToolDirs)
			{
				result &= TryDeleteDir(deleteToolDir);
			}

			return result;
		}

		bool TryRenameDir(DirectoryInfo dirInfo, string newName)
		{
			try
			{
				dirInfo.MoveTo(newName);
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to rename directory {DirName}: {Message}", dirInfo.FullName, ex.Message);
				return false;
			}
		}

		bool ForceDeleteDir(DirectoryInfo dirInfo)
		{
			try
			{
				FileUtils.ForceDeleteDirectory(dirInfo);
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to delete directory {DirName}: {Message}", dirInfo.FullName, ex.Message);
				return false;
			}
		}

		bool TryDeleteDir(DirectoryInfo dirInfo)
		{
			try
			{
				dirInfo.Delete(false);
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to delete directory {DirName}: {Message}", dirInfo.FullName, ex.Message);
				return false;
			}
		}

		#endregion

		#region Updates

		async Task UpdateAsync(CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				Task updateTask = _updateEvent.Task;

				using (CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken))
				{
					bool complete = false;
					_ = updateTask.ContinueWith(_ =>
					{
						lock (cancellationSource)
						{
							if (!complete)
							{
								cancellationSource.Cancel();
							}
						}
					}, TaskScheduler.Default);

					try
					{
						ToolCatalogRefreshSummary refreshSummary = await PollForUpdatesOnceAsync(cancellationSource.Token);
						_initialRefreshCompletion.TrySetResult(refreshSummary);
					}
					catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
					{
						_initialRefreshCompletion.TrySetResult(ToolCatalogRefreshSummary.Skipped);
					}
					catch (OperationCanceledException)
					{
						// A non-shutdown cancellation can interrupt a refresh before it returns a summary.
						// The initial refresh gate must still reach a terminal state for callers waiting on startup readiness.
						_initialRefreshCompletion.TrySetResult(ToolCatalogRefreshSummary.Skipped);
					}
					catch (Exception ex)
					{
						_logger.LogError(ex, "Exception while checking for tool updates: {Message}", ex.Message);
						_initialRefreshCompletion.TrySetResult(ToolCatalogRefreshSummary.Failed(ToolboxTelemetryErrorKind.Unknown));
					}
					finally
					{
						lock (cancellationSource)
						{
							complete = true;
						}
					}
				}

				await Task.WhenAny(updateTask, Task.Delay(TimeSpan.FromMinutes(5.0), cancellationToken));
			}
		}

		async Task<ToolCatalogRefreshSummary> PollForUpdatesOnceAsync(CancellationToken cancellationToken)
		{
			List<MarketplaceTool> marketplaceTools = new List<MarketplaceTool>();
			HashSet<ToolSourceKind> prunableSourceKinds = new HashSet<ToolSourceKind>();
			int successCount = 0;
			int failureCount = 0;
			ToolboxTelemetryErrorKind firstErrorKind = ToolboxTelemetryErrorKind.None;
			Task<MarketplacePollResult>[] pollTasks = _marketplaces.Select(marketplace => PollMarketplaceAsync(marketplace, cancellationToken)).ToArray();
			MarketplacePollResult[] pollResults = await Task.WhenAll(pollTasks);

			foreach (MarketplacePollResult pollResult in pollResults)
			{
				marketplaceTools.AddRange(pollResult.Tools);
				if (pollResult.Success)
				{
					successCount++;
					if (pollResult.SourceKind.HasValue && pollResult.IsAuthoritative)
					{
						prunableSourceKinds.Add(pollResult.SourceKind.Value);
					}
				}
				else
				{
					failureCount++;
					if (firstErrorKind == ToolboxTelemetryErrorKind.None)
					{
						firstErrorKind = pollResult.ErrorKind;
					}
				}
			}

			SetMarketplaceTools(marketplaceTools, prunableSourceKinds);
			InjectLocalTools();
			bool initialRefreshCompleted = _initialRefreshCompletion.Task.IsCompleted;
			if (!initialRefreshCompleted && HasInstalledWorkspaceTool() && !HasWorkspaceProfileSnapshotForInstalledWorkspaceTools())
			{
				ReplayWorkspaceProfilesFromCachedSnapshot(cancellationToken);
			}
			await SaveStateAsync(cancellationToken);
			ToolCatalogRefreshSummary refreshSummary = ToolCatalogRefreshSummary.Create(_marketplaces.Count, successCount, failureCount, marketplaceTools.Count, firstErrorKind);
			_initialRefreshCompletion.TrySetResult(refreshSummary);
			return refreshSummary;
		}

		Task GetOrStartProjectContextInitialization()
		{
			lock (_workerThreadLockObject)
			{
				if (_projectContextRefreshStopping)
				{
					return Task.CompletedTask;
				}

				if (_projectContextInitializationTask == null)
				{
					TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
					_projectContextInitializationTask = completion.Task;
					_ = Task.Run(() => RunProjectContextInitializationAsync(completion));
				}
				return _projectContextInitializationTask;
			}
		}

		void StartProjectContextPreparation(bool startRefresh)
		{
			lock (_workerThreadLockObject)
			{
				if (_projectContextRefreshStopping || _projectContextRefreshCancellationSource.IsCancellationRequested)
				{
					return;
				}
				if (_projectContextPreparationTask != null && !_projectContextPreparationTask.IsCompleted)
				{
					if (startRefresh)
					{
						_projectContextPreparationRefreshRequested = true;
					}
					return;
				}

				_projectContextPreparationRefreshRequested = false;
				StartProjectContextPreparationLocked(startRefresh);
			}
		}

		void StartProjectContextPreparationLocked(bool startRefresh)
		{
			Task preparationTask = Task.Run(() => PrepareProjectContextsAsync(startRefresh));
			_projectContextPreparationTask = preparationTask;
			_ = preparationTask.ContinueWith(
				_ => StartPendingProjectContextPreparation(),
				CancellationToken.None,
				TaskContinuationOptions.ExecuteSynchronously,
				TaskScheduler.Default);
		}

		void StartPendingProjectContextPreparation()
		{
			lock (_workerThreadLockObject)
			{
				if (!_projectContextPreparationRefreshRequested
					|| _projectContextRefreshStopping
					|| _projectContextRefreshCancellationSource.IsCancellationRequested
					|| (_projectContextPreparationTask != null && !_projectContextPreparationTask.IsCompleted))
				{
					return;
				}

				_projectContextPreparationRefreshRequested = false;
				StartProjectContextPreparationLocked(startRefresh: true);
			}
		}

		async Task PrepareProjectContextsAsync(bool startRefresh)
		{
			try
			{
				bool refreshRequested = startRefresh;
				do
				{
					await GetOrStartProjectContextInitialization();
					bool applySnapshot = refreshRequested || !HasWorkspaceProfileSnapshotForInstalledWorkspaceTools();
					if (applySnapshot)
					{
						await InitializeProjectContextsAsync(refreshRequested, _projectContextRefreshCancellationSource.Token);
					}

					Task? refreshTask;
					lock (_workerThreadLockObject)
					{
						refreshTask = _projectContextRefreshTask;
					}
					if (refreshTask != null)
					{
						await refreshTask;
					}

					lock (_workerThreadLockObject)
					{
						refreshRequested = _projectContextPreparationRefreshRequested;
						_projectContextPreparationRefreshRequested = false;
					}
				}
				while (refreshRequested);
			}
			catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
			{
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Background project context initialization after workspace tool deployment failed: {Message}", ex.Message);
			}
		}

		async Task RunProjectContextInitializationAsync(TaskCompletionSource completion)
		{
			try
			{
				await InitializeProjectContextsAsync(startRefresh: true, _projectContextRefreshCancellationSource.Token);
				completion.TrySetResult();
			}
			catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
			{
				completion.TrySetCanceled(_projectContextRefreshCancellationSource.Token);
			}
			catch (Exception ex)
			{
				completion.TrySetException(ex);
			}
		}

		async Task InitializeProjectContextsAsync(bool startRefresh, CancellationToken cancellationToken)
		{
			if (_projectContextService == null)
			{
				return;
			}

			try
			{
				long generation;
				ProjectContextSnapshot expectedSnapshot;
				lock (_workerThreadLockObject)
				{
					generation = _projectContextRefreshGeneration;
					expectedSnapshot = _projectContextSnapshot;
				}

				ProjectContextSnapshot snapshot = await _projectContextService.GetSnapshotAsync(cancellationToken);
				bool profileRequiresAuthoritativeRefresh = ApplyProjectContextSnapshot(snapshot, "Loaded", cancellationToken, generation, expectedSnapshot, exposeRefreshStatus: false);
				if (startRefresh)
				{
					StartProjectContextRefresh(cancellationToken);
				}
				else if (profileRequiresAuthoritativeRefresh)
				{
					StartProjectContextRefreshIfNeeded(cancellationToken);
				}
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to load project contexts: {Message}", ex.Message);
			}
		}

		void StartProjectContextRefreshIfNeeded(CancellationToken cancellationToken)
		{
			bool requiresRefresh;
			lock (_workerThreadLockObject)
			{
				requiresRefresh = _projectContextSnapshotRequiresRefresh;
			}
			if (requiresRefresh)
			{
				StartProjectContextRefresh(cancellationToken);
			}
		}

		void StartProjectContextRefresh(CancellationToken cancellationToken)
		{
			lock (_workerThreadLockObject)
			{
				if (_projectContextRefreshStopping
					|| cancellationToken.IsCancellationRequested
					|| _projectContextRefreshCancellationSource.IsCancellationRequested
					|| _projectContextRefreshTask != null)
				{
					return;
				}

				TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				_projectContextRefreshTask = completion.Task;
				_ = RunProjectContextRefreshAsync(completion);
			}
		}

		async Task RunProjectContextRefreshAsync(TaskCompletionSource completion)
		{
			try
			{
				await RefreshProjectContextsCoreAsync(showProfileLoading: false, cancellationToken: _projectContextRefreshCancellationSource.Token);
				completion.TrySetResult();
			}
			catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
			{
				completion.TrySetCanceled(_projectContextRefreshCancellationSource.Token);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Background project context refresh failed: {Message}", ex.Message);
				completion.TrySetException(ex);
			}
			finally
			{
				lock (_workerThreadLockObject)
				{
					if (ReferenceEquals(_projectContextRefreshTask, completion.Task))
					{
						_projectContextRefreshTask = null;
					}
				}
			}
		}

		bool HasInstalledWorkspaceTool()
		{
			lock (_workerThreadLockObject)
			{
				return _items.Values.Any(item => item._state.Current?.Config.RunCommand?.WorkspaceTool == true);
			}
		}

		bool HasWorkspaceProfileSnapshotForInstalledWorkspaceTools()
		{
			lock (_workerThreadLockObject)
			{
				foreach (Item item in _items.Values)
				{
					CurrentToolDeploymentInfo? current = item._state.Current;
					if (current?.Config.RunCommand?.WorkspaceTool != true)
					{
						continue;
					}

					if (!_workspaceProfileDeploymentIds.TryGetValue(item.Id, out ToolDeploymentId deploymentId)
						|| deploymentId != current.Id)
					{
						return false;
					}
				}

				return true;
			}
		}

		void ReplayWorkspaceProfilesFromCachedSnapshot(CancellationToken cancellationToken)
		{
			long generation;
			ProjectContextSnapshot cachedSnapshot;
			lock (_workerThreadLockObject)
			{
				generation = _projectContextRefreshGeneration;
				cachedSnapshot = _projectContextSnapshot;
			}

			ApplyProjectContextSnapshot(cachedSnapshot, "Replayed", cancellationToken, generation, cachedSnapshot, exposeRefreshStatus: false);
		}

		internal async Task RefreshProjectContextsAsync(CancellationToken cancellationToken)
		{
			await RefreshProjectContextsCoreAsync(showProfileLoading: true, cancellationToken: cancellationToken);
		}

		async Task RefreshProjectContextsCoreAsync(bool showProfileLoading, CancellationToken cancellationToken)
		{
			bool trackProfileLoading = showProfileLoading && HasInstalledWorkspaceTool();
			long generation = 0;
			try
			{
				if (trackProfileLoading)
				{
					BeginWorkspaceProfileRefresh();
				}

				lock (_workerThreadLockObject)
				{
					generation = ++_projectContextRefreshGeneration;
				}

				if (_projectContextService == null)
				{
					return;
				}

				ProjectContextSnapshot snapshot = await _projectContextService.RefreshAsync(cancellationToken);
				ApplyProjectContextSnapshot(snapshot, "Discovered", cancellationToken, generation, preserveCachedProfilesOnIncomplete: true, exposeRefreshStatus: showProfileLoading);
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to refresh project contexts: {Message}", ex.Message);
				if (generation != 0)
				{
					MarkWorkspaceProfilesStale(generation, showProfileLoading);
				}
			}
			finally
			{
				if (trackProfileLoading)
				{
					EndWorkspaceProfileRefresh();
				}
			}
		}

		void MarkWorkspaceProfilesStale(long generation, bool exposeRefreshStatus)
		{
			lock (_workerThreadLockObject)
			{
				if (exposeRefreshStatus && generation == _projectContextRefreshGeneration)
				{
					_hasStaleWorkspaceProfiles = true;
				}
			}
		}

		void BeginWorkspaceProfileRefresh()
		{
			bool notify;
			lock (_workerThreadLockObject)
			{
				notify = _workspaceProfileRefreshCount == 0;
				_workspaceProfileRefreshCount++;
				if (notify)
				{
					_workspaceProfileLoadingStartedAt = DateTimeOffset.UtcNow;
				}
			}

			if (notify)
			{
				NotifyWorkspaceProfileLoadingChanged();
			}
		}

		void EndWorkspaceProfileRefresh()
		{
			bool notify;
			lock (_workerThreadLockObject)
			{
				if (_workspaceProfileRefreshCount == 0)
				{
					return;
				}
				_workspaceProfileRefreshCount--;
				notify = _workspaceProfileRefreshCount == 0;
				if (notify)
				{
					_workspaceProfileLoadingStartedAt = null;
				}
			}

			if (notify)
			{
				NotifyWorkspaceProfileLoadingChanged();
			}
		}

		void NotifyWorkspaceProfileLoadingChanged()
		{
			Delegate[] handlers = OnWorkspaceProfileLoadingChanged?.GetInvocationList() ?? Array.Empty<Delegate>();
			foreach (Delegate handler in handlers)
			{
				try
				{
					((Action)handler)();
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Workspace profile loading notification failed: {Message}", ex.Message);
				}
			}
		}

		bool ApplyProjectContextSnapshot(ProjectContextSnapshot snapshot, string operation, CancellationToken cancellationToken, long? generation = null, ProjectContextSnapshot? expectedSnapshot = null, bool preserveCachedProfilesOnIncomplete = false, bool exposeRefreshStatus = true)
		{
			ProjectContextSnapshot cachedSnapshot;
			bool hasCachedContexts;
			lock (_workerThreadLockObject)
			{
				if (generation.HasValue && generation.Value != _projectContextRefreshGeneration)
				{
					return false;
				}
				if (expectedSnapshot != null && !ReferenceEquals(_projectContextSnapshot, expectedSnapshot))
				{
					return false;
				}
				cachedSnapshot = _projectContextSnapshot;
				hasCachedContexts = cachedSnapshot.Contexts.Count > 0;
			}

			ProjectContextSnapshot appliedSnapshot = snapshot;
			if (preserveCachedProfilesOnIncomplete && !snapshot.IsComplete && hasCachedContexts)
			{
				appliedSnapshot = MergeIncompleteProjectContextSnapshot(cachedSnapshot, snapshot);
			}
			WorkspaceProfileSnapshotResult profileResult = CreateWorkspaceProfileSnapshot(appliedSnapshot, cancellationToken);
			bool requiresAuthoritativeRefresh = RequiresAuthoritativeProjectContextRefresh(snapshot) || profileResult.RequiresAuthoritativeRefresh;
			bool notify;
			lock (_workerThreadLockObject)
			{
				if (generation.HasValue && generation.Value != _projectContextRefreshGeneration)
				{
					return false;
				}
				if (expectedSnapshot != null && !ReferenceEquals(_projectContextSnapshot, expectedSnapshot))
				{
					return false;
				}
				bool profilesChanged = !WorkspaceProfileSnapshotsEqual(_workspaceProfiles, profileResult.Profiles);
				bool hasStaleWorkspaceProfiles = exposeRefreshStatus
					&& !snapshot.IsComplete
					&& profileResult.Profiles.Values.Any(profiles => profiles.Count > 0);
				notify = !ReferenceEquals(_projectContextSnapshot, appliedSnapshot)
					|| profilesChanged
					|| _hasStaleWorkspaceProfiles != hasStaleWorkspaceProfiles;
				_projectContextSnapshot = appliedSnapshot;
				if (profilesChanged)
				{
					_workspaceProfiles = profileResult.Profiles;
				}
				_workspaceProfileDeploymentIds = profileResult.DeploymentIds;
				_hasStaleWorkspaceProfiles = hasStaleWorkspaceProfiles;
				_projectContextSnapshotRequiresRefresh = requiresAuthoritativeRefresh;
			}
			_logger.LogInformation("{Operation} {ContextCount} project contexts", operation, appliedSnapshot.Contexts.Count);
			if (notify)
			{
				PostMainThreadUpdate();
			}
			return requiresAuthoritativeRefresh;
		}

		static bool RequiresAuthoritativeProjectContextRefresh(ProjectContextSnapshot snapshot)
		{
			return !snapshot.IsComplete
				|| !snapshot.LastAuthoritativeRefreshTime.HasValue
				|| !ProjectContextCache.IsFresh(snapshot.LastAuthoritativeRefreshTime.Value);
		}

		static ProjectContextSnapshot MergeIncompleteProjectContextSnapshot(ProjectContextSnapshot cachedSnapshot, ProjectContextSnapshot refreshedSnapshot)
		{
			return ProjectContextSnapshot.MergeIncomplete(cachedSnapshot, refreshedSnapshot);
		}

		async Task<MarketplacePollResult> PollMarketplaceAsync(IToolMarketplace marketplace, CancellationToken cancellationToken)
		{
			ToolSourceKind? sourceKind = GetToolSourceKind(marketplace);
			Stopwatch stopwatch = Stopwatch.StartNew();
			if (!marketplace.IsConfigured)
			{
				RecordCatalogRefresh(marketplace, success: true, GetElapsedMilliseconds(stopwatch), 0, ToolboxTelemetryErrorKind.None);
				return new MarketplacePollResult(Array.Empty<MarketplaceTool>(), true, ToolboxTelemetryErrorKind.None, sourceKind, true);
			}

			try
			{
				IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(cancellationToken);
				RecordCatalogRefresh(marketplace, success: true, GetElapsedMilliseconds(stopwatch), tools.Count, ToolboxTelemetryErrorKind.None);

				return new MarketplacePollResult(tools, true, ToolboxTelemetryErrorKind.None, sourceKind, IsAuthoritativeResult(marketplace));
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				ToolboxTelemetryErrorKind errorKind = ClassifyErrorKind(ex);
				_logger.LogWarning(ex, "Error polling marketplace: {Message}", ex.Message);
				RecordCatalogRefresh(marketplace, success: false, GetElapsedMilliseconds(stopwatch), 0, errorKind);
				return new MarketplacePollResult(Array.Empty<MarketplaceTool>(), false, errorKind, sourceKind, false);
			}
		}

		static bool IsAuthoritativeResult(IToolMarketplace marketplace)
			=> marketplace is IToolMarketplaceRefreshState refreshState ? refreshState.LastRefreshWasAuthoritative : true;

		void RecordCatalogRefresh(IToolMarketplace marketplace, bool success, long durationMs, int returnedToolCount, ToolboxTelemetryErrorKind errorKind)
		{
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["sourceKind"] = GetSourceKind(marketplace),
				["sourceConfigured"] = marketplace.IsConfigured,
				["success"] = success,
				["durationMs"] = durationMs,
				["returnedToolCount"] = returnedToolCount,
				["errorKind"] = errorKind,
			};

			_telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.CatalogRefreshCompleted, properties));
			if (!success)
			{
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			}
		}

		static long GetElapsedMilliseconds(Stopwatch stopwatch)
		{
			return Math.Max(0, stopwatch.ElapsedMilliseconds);
		}

		static ToolboxTelemetrySourceKind GetSourceKind(IToolMarketplace marketplace)
		{
			return marketplace switch
			{
				HordeToolMarketplace => ToolboxTelemetrySourceKind.Horde,
				GitHubToolMarketplace => ToolboxTelemetrySourceKind.GitHub,
				UnrealGameSyncMarketplace => ToolboxTelemetrySourceKind.UnrealGameSync,
				_ => ToolboxTelemetrySourceKind.Unknown,
			};
		}

		static ToolSourceKind? GetToolSourceKind(IToolMarketplace marketplace)
		{
			return marketplace switch
			{
				HordeToolMarketplace => ToolSourceKind.Horde,
				GitHubToolMarketplace => ToolSourceKind.GitHub,
				UnrealGameSyncMarketplace => ToolSourceKind.UnrealGameSync,
				_ => null,
			};
		}

		static ToolboxTelemetrySourceKind GetSourceKind(ToolSourceInfo? source)
		{
			return source?.Kind switch
			{
				ToolSourceKind.Horde => ToolboxTelemetrySourceKind.Horde,
				ToolSourceKind.GitHub => ToolboxTelemetrySourceKind.GitHub,
				ToolSourceKind.UnrealGameSync => ToolboxTelemetrySourceKind.UnrealGameSync,
				_ => ToolboxTelemetrySourceKind.Unknown,
			};
		}

		static ToolboxTelemetryErrorKind ClassifyErrorKind(Exception ex)
		{
			if (ex is TimeoutException || ex is TaskCanceledException)
			{
				return ToolboxTelemetryErrorKind.Timeout;
			}
			if (ex is HttpRequestException)
			{
				return ToolboxTelemetryErrorKind.Network;
			}
			if (ex is System.Security.Authentication.InvalidCredentialException || ex is UnauthorizedAccessException)
			{
				return ToolboxTelemetryErrorKind.Auth;
			}

			return ToolboxTelemetryErrorKind.Unknown;
		}

		void InjectLocalTools()
		{
			if (Program.LocalToolDirs.Count == 0)
			{
				return;
			}

			lock (_workerThreadLockObject)
			{
				Dictionary<ToolId, Item> newItems = new Dictionary<ToolId, Item>(_items);
				foreach (DirectoryReference dir in Program.LocalToolDirs)
				{
					ToolConfig config = LoadToolConfig(dir);
					string name = dir.GetDirectoryName();
					ToolId toolId = new ToolId($"local-{name.ToUpperInvariant()}");
					ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
					CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentId, "local", dir, config);
					ItemState state = new ItemState(name, $"Local tool ({dir.FullName})", null, current, null);

					if (newItems.TryGetValue(toolId, out Item? existing))
					{
						existing._state = state;
					}
					else
					{
						newItems[toolId] = new Item(this, toolId, state);
					}
				}
				_items = newItems;
			}
			PostMainThreadUpdate();
		}

		// internal so tests can drive the reverse-dependency mapping computed in UpdateMainThread()
		// without spinning up the background poll loop. Callers in production are still inside
		// the catalog (OnMarketplaceChange / UpdateAsync paths).
		internal void SetMarketplaceTools(IReadOnlyList<MarketplaceTool> marketplaceTools, IReadOnlySet<ToolSourceKind>? prunableSourceKinds = null)
		{
			// Build a ToolId-to-Name lookup for resolving dependency names
			Dictionary<ToolId, string> toolIdToName = new Dictionary<ToolId, string>();
			foreach (MarketplaceTool t in marketplaceTools)
			{
				toolIdToName[t.Id] = t.Name;
			}

			lock (_workerThreadLockObject)
			{
				Dictionary<ToolId, Item> newItems = new Dictionary<ToolId, Item>(_items);
				HashSet<ToolId> marketplaceToolIds = marketplaceTools.Select(tool => tool.Id).ToHashSet();
				foreach (MarketplaceTool tool in marketplaceTools)
				{
					MarketplaceToolDeployment? latestDeployment = tool.LatestDeployment;
					List<string>? depNames = null;
					if (tool.DependencyIds != null && tool.DependencyIds.Count > 0)
					{
						depNames = new List<string>();
						foreach (ToolId depId in tool.DependencyIds)
						{
							if (toolIdToName.TryGetValue(depId, out string? depName))
							{
								depNames.Add(depName);
							}
						}
					}

					IReadOnlyList<ToolId>? depIds = tool.DependencyIds;

					if (newItems.TryGetValue(tool.Id, out Item? item))
					{
						item._state = item._state with { Name = tool.Name, Description = tool.Description, MsiProductId = tool.MsiProductId, LatestMarketplace = latestDeployment, MarketplaceSource = tool.Source, DependencyNames = depNames, DependencyIds = depIds, MarketplaceIcon = tool.IconData };
					}
					else
					{
						item = new Item(this, tool.Id, new ItemState(tool.Name, tool.Description, tool.MsiProductId, null, null, latestDeployment, tool.Source, DependencyNames: depNames, DependencyIds: depIds, MarketplaceIcon: tool.IconData));
						newItems[item.Id] = item;
					}

					// If the marketplace reports the tool is already installed externally and
					// the catalog doesn't have a current deployment, adopt the external state.
					if (item._state.Current == null && tool.CurrentDeployment != null)
					{
						item._state = item._state with { Current = tool.CurrentDeployment };
					}

					if (OperatingSystem.IsWindows() && item._state.Current != null && tool.MsiProductId != null && !IsMsiInstalled(tool.MsiProductId))
					{
						item._state = item._state with { Current = null };
					}
				}

				PruneMissingMarketplaceTools(newItems, marketplaceToolIds, prunableSourceKinds);

				_items = newItems;

				if (_autoUpdate)
				{
					foreach (Item item in _items.Values)
					{
						if (item._state.Current != null && !item._state.Current.Config.ManualInstall && String.IsNullOrEmpty(item._state.MsiProductId))
						{
							if (item._state.LatestMarketplace != null && !item._state.LatestMarketplace.IsCached && item._state.LatestMarketplace.Id != item._state.Current.Id)
							{
								UpdateMarketplaceDeployment(item, item._state.LatestMarketplace);
							}
						}
					}
				}
			}
			PostMainThreadUpdate();
		}

		static bool PruneMissingMarketplaceTools(Dictionary<ToolId, Item> items, IReadOnlySet<ToolId> marketplaceToolIds, IReadOnlySet<ToolSourceKind>? prunableSourceKinds)
		{
			if (prunableSourceKinds == null || prunableSourceKinds.Count == 0)
			{
				return false;
			}

			bool changed = false;
			foreach ((ToolId id, Item item) in items.ToArray())
			{
				ToolSourceKind? sourceKind = item._state.MarketplaceSource?.Kind;
				if (sourceKind.HasValue && prunableSourceKinds.Contains(sourceKind.Value) && !marketplaceToolIds.Contains(id))
				{
					if (item._state.Current == null && !item._state.IsPinned)
					{
						items.Remove(id);
						changed = true;
					}
					else if (item._state.LatestMarketplace != null)
					{
						item._state = item._state with { LatestMarketplace = null };
						changed = true;
					}
				}
			}
			return changed;
		}

		#endregion
	}
}
