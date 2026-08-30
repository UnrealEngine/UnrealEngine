// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Net;
using System.Net.NetworkInformation;
using System.Runtime.ExceptionServices;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	internal delegate Task CatalogStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken);
	internal delegate Task<MsiProcessResult> MsiCommandRunner(string toolName, ProcessStartInfo startInfo, CancellationToken cancellationToken);
	internal delegate bool MsiPackageProductCodeReader(FileReference packageFile, out string productCode);
	internal delegate bool MsiPackageIdentityReader(FileReference packageFile, out MsiPackageIdentityInfo? identity);
	internal delegate bool MsiProductRegistrationQuery(string productCode);
	internal delegate bool MsiWindowsPredicate();
	internal delegate string MsiExecutablePathResolver();
	internal delegate int? ToolProcessIdProbe(string directory);

	partial class ToolCatalog : IToolCatalog, IWorkspaceProfileLoading, IAsyncDisposable
	{
		sealed class MsiLifecycleIntentWriteException : Exception
		{
			public MsiLifecycleIntentWriteException(Exception innerException)
				: base("The MSI lifecycle intent could not be persisted.", innerException)
			{
			}
		}
		sealed class ToolProcessRunningException : Exception
		{
			public ToolProcessRunningException(int processId)
				: base($"A tool process with PID {processId} is still running.")
			{
			}
		}

		sealed record class ToolOperationResult(bool Success, ToolboxTelemetryErrorKind ErrorKind, int? ExitCode, ToolboxTelemetryInstallKind InstallKind, bool RequiresElevation, bool InstallerProcessStarted = false, MsiLifecycleIntent? DurableMsiLifecycleIntent = null, ToolboxTelemetryFailureStage? FailureStage = null);
		sealed class ToolOperationContext
		{
			public ToolboxTelemetryInstallKind InstallKind { get; set; } = ToolboxTelemetryInstallKind.Unknown;
			public bool RequiresElevation { get; set; }
			public int? ExitCode { get; set; }
			public bool InstallerProcessStarted { get; set; }
			public ToolOperationResult? PrimaryFailure { get; set; }

			public ToolOperationResult GetFailure(ToolboxTelemetryErrorKind errorKind, ToolboxTelemetryFailureStage failureStage)
				=> PrimaryFailure ?? new ToolOperationResult(false, errorKind, ExitCode, InstallKind, RequiresElevation, InstallerProcessStarted, FailureStage: failureStage);
		}
		sealed record class ToolUninstallResult(bool Success, bool MsiProcessStarted = false, MsiLifecycleIntent? DurableMsiLifecycleIntent = null, ToolboxTelemetryErrorKind ErrorKind = ToolboxTelemetryErrorKind.Unknown, int? ExitCode = null);
		sealed record class MarketplacePollResult(IReadOnlyList<MarketplaceTool> Tools, bool Success, ToolboxTelemetryErrorKind ErrorKind, ToolSourceInfo? Source, ToolSourceKind? SourceKind, bool IsAuthoritative, ToolCatalogRefreshResult RefreshResult);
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
		readonly IProcessRunner _processRunner;
		readonly object _workerThreadLockObject = new object();
		readonly AsyncEvent _updateEvent;
		readonly BackgroundTask _updateTask;
		readonly AsyncEvent _cleanupEvent;
		readonly BackgroundTask _cleanupTask;
		readonly SemaphoreSlim _msiSemaphore;
#pragma warning disable CA2213 // Fire-and-forget state writes may outlive shutdown
		readonly SemaphoreSlim _stateWriteSemaphore;
#pragma warning restore CA2213
		readonly CatalogStateWriter _stateWriter;
		readonly MsiCommandRunner _msiCommandRunner;
		readonly MsiPackageIdentityReader _msiPackageIdentityReader;
		readonly MsiProductRegistrationQuery? _msiProductRegistrationQuery;
		readonly MsiProductResolver _msiProductResolver;
		readonly MsiProductVersionReader _msiProductVersionReader;
		readonly MsiWindowsPredicate _isWindows;
		readonly MsiExecutablePathResolver _msiExecutablePath;
		readonly WindowsInstalledVersion.PeFileVersionReader? _peFileVersionReader;
		readonly ManagedToolRootProbe _managedToolRootProbe;
		readonly ManagedToolPathProbe _managedToolPathProbe;
		readonly ManagedToolWritableProbe _managedToolWritableProbe;
		readonly ToolProcessIdProbe _toolProcessIdProbe;
		readonly JsonConfig<GeneralSettings>? _generalSettings;
		readonly CancellationTokenSource _projectContextRefreshCancellationSource = new CancellationTokenSource();
		readonly object _lifecycleLockObject = new object();
		readonly List<TaskCompletionSource<ToolCatalogRefreshResult>> _refreshRequests = new List<TaskCompletionSource<ToolCatalogRefreshResult>>();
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
		readonly HashSet<ToolId> _unavailableToolIds = new HashSet<ToolId>();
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
		int _msiTerminalExitPoisoned;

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

		public ProjectContextSnapshot WorkspaceSnapshot
		{
			get
			{
				lock (_workerThreadLockObject)
				{
					return _projectContextSnapshot;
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
					_ = SaveStateInBackgroundAsync();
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
			_ = SaveStateInBackgroundAsync();
		}

		/// <inheritdoc/>
		public void RequestUpdate()
		{
			_updateEvent.Pulse();
		}

		/// <inheritdoc/>
		public async Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			TaskCompletionSource<ToolCatalogRefreshResult> completion = new TaskCompletionSource<ToolCatalogRefreshResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			lock (_lifecycleLockObject)
			{
				if (_stopTask != null)
				{
					throw new OperationCanceledException("The tool catalog is stopping.", cancellationToken);
				}
				_refreshRequests.Add(completion);
				_updateEvent.Pulse();
			}

			try
			{
				return await completion.Task.WaitAsync(cancellationToken);
			}
			finally
			{
				lock (_lifecycleLockObject)
				{
					_refreshRequests.Remove(completion);
				}
			}
		}

		public ToolCatalog(IEnumerable<IToolMarketplace> marketplaces, ILogger<ToolCatalog> logger, IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, IToolLaunchSettingsService launchSettingsService, JsonConfig<GeneralSettings> generalSettings, IProcessRunner processRunner, IProjectContextService? projectContextService = null, IWorkspaceProfileGenerator? profileGenerator = null)
			: this(marketplaces, logger, telemetry, telemetryEventBuilder, launchSettingsService, projectContextService, profileGenerator, GetConfigFile(), GetToolsDir(), generalSettings: generalSettings, processRunner: processRunner)
		{
		}

		internal ToolCatalog(IEnumerable<IToolMarketplace> marketplaces, ILogger<ToolCatalog> logger, IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, IToolLaunchSettingsService launchSettingsService, IProjectContextService? projectContextService, IWorkspaceProfileGenerator? profileGenerator, FileReference configFile, DirectoryReference toolsDir, Action? requestCleanup = null, CatalogStateWriter? stateWriter = null, MsiCommandRunner? msiCommandRunner = null, MsiPackageProductCodeReader? msiPackageProductCodeReader = null, MsiProductRegistrationQuery? msiProductRegistrationQuery = null, MsiWindowsPredicate? isWindows = null, MsiExecutablePathResolver? msiExecutablePath = null, ManagedToolRootProbe? managedToolRootProbe = null, ManagedToolPathProbe? managedToolPathProbe = null, JsonConfig<GeneralSettings>? generalSettings = null, ManagedToolWritableProbe? managedToolWritableProbe = null, WindowsInstalledVersion.PeFileVersionReader? peFileVersionReader = null, MsiPackageIdentityReader? msiPackageIdentityReader = null, MsiProductResolver? msiProductResolver = null, MsiProductVersionReader? msiProductVersionReader = null, ToolProcessIdProbe? toolProcessIdProbe = null, IProcessRunner? processRunner = null)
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
			_processRunner = processRunner ?? new ProcessRunner();
			_updateEvent = new AsyncEvent();
			_updateTask = new BackgroundTask(UpdateAsync);
			_cleanupEvent = new AsyncEvent();
			_cleanupTask = new BackgroundTask(CleanupAsync);
			_requestCleanup = requestCleanup ?? _cleanupEvent.Set;
			_stateWriter = stateWriter ?? ((file, data, cancellationToken) => FileTransaction.WriteAllBytesAsync(file, data, cancellationToken));
			_msiCommandRunner = msiCommandRunner ?? RunMsiCommandAsync;
			if (msiPackageIdentityReader != null)
			{
				_msiPackageIdentityReader = msiPackageIdentityReader;
			}
			else if (msiPackageProductCodeReader != null)
			{
				_msiPackageIdentityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
				{
					if (msiPackageProductCodeReader(packageFile, out string productCode))
					{
						identity = new MsiPackageIdentityInfo(productCode, null, String.Empty);
						return true;
					}
					identity = null;
					return false;
				};
			}
			else
			{
				_msiPackageIdentityReader = MsiPackageIdentity.TryReadIdentity;
			}
			_msiProductRegistrationQuery = msiProductRegistrationQuery;
			_msiProductResolver = msiProductResolver ?? ResolveMsiProduct;
			_msiProductVersionReader = msiProductVersionReader ?? MsiProductRegistration.ReadVersion;
			_isWindows = isWindows ?? OperatingSystem.IsWindows;
			_msiExecutablePath = msiExecutablePath ?? MsiInvocation.GetMsiExecPath;
			_peFileVersionReader = peFileVersionReader;
			_managedToolRootProbe = managedToolRootProbe ?? ManagedToolStorage.ProbeRoot;
			_managedToolPathProbe = managedToolPathProbe ?? ManagedToolStorage.ProbePath;
			_managedToolWritableProbe = managedToolWritableProbe ?? ProbeManagedToolWritable;
			_toolProcessIdProbe = toolProcessIdProbe ?? FindToolProcessId;
			_generalSettings = generalSettings;
			_mainThreadSynchronizationContext = SynchronizationContext.Current;
			_msiSemaphore = new SemaphoreSlim(1);
			_stateWriteSemaphore = new SemaphoreSlim(1);

			Dictionary<ToolId, Item> loadedItems = LoadState();
			CleanupOrphanedStagingDirectories(loadedItems.Values.Select(item => item._state.ManagedToolsRoot));
			bool prunedDisabledMarketplaceTools = false;
			HashSet<ToolSourceInfo> disabledSources = _marketplaces
				.Where(marketplace => !marketplace.IsConfigured)
				.OfType<IToolMarketplaceSource>()
				.Select(marketplace => marketplace.Source)
				.ToHashSet();
			if (disabledSources.Count > 0)
			{
				prunedDisabledMarketplaceTools = PruneMissingMarketplaceTools(loadedItems, new HashSet<ToolId>(), disabledSources, null);
			}
			if (!_marketplaces.Any(marketplace => marketplace is UnrealGameSyncMarketplace))
			{
				HashSet<ToolSourceKind> disabledSourceKinds = new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync };
				prunedDisabledMarketplaceTools |= PruneMissingMarketplaceTools(loadedItems, new HashSet<ToolId>(), null, disabledSourceKinds);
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

		static bool ProbeManagedToolWritable(string root, out string? error)
			=> ManagedToolStorage.TryValidateSelectedRoot(root, null, out string _, out error);

		static int? FindToolProcessId(string directory)
		{
			string normalizedDirectory;
			try
			{
				normalizedDirectory = Path.GetFullPath(directory);
				if (!Path.EndsInDirectorySeparator(normalizedDirectory))
				{
					normalizedDirectory += Path.DirectorySeparatorChar;
				}
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is PathTooLongException)
			{
				return null;
			}

			foreach (Process process in Process.GetProcesses())
			{
				try
				{
					string? executablePath = process.MainModule?.FileName;
					if (executablePath != null
						&& Path.GetFullPath(executablePath).StartsWith(normalizedDirectory, StringComparison.OrdinalIgnoreCase))
					{
						return process.Id;
					}
				}
				catch (Exception ex) when (ex is ArgumentException || ex is InvalidOperationException || ex is NotSupportedException || ex is PathTooLongException || ex is System.ComponentModel.Win32Exception)
				{
				}
				finally
				{
					process.Dispose();
				}
			}
			return null;
		}

		void ThrowIfToolProcessRunning(DirectoryReference? directory)
		{
			int? processId = directory == null || !_isWindows() ? null : _toolProcessIdProbe(directory.FullName);
			if (processId != null)
			{
				throw new ToolProcessRunningException(processId.Value);
			}
		}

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
				Delegate[] handlers = OnItemsChanged?.GetInvocationList() ?? Array.Empty<Delegate>();
				foreach (Delegate handler in handlers)
				{
					try
					{
						((Action)handler)();
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Catalog items notification failed: {Message}", ex.Message);
					}
				}
			}
			foreach (Item updatedItem in updatedItems)
			{
				updatedItem.NotifyChanged();
			}
		}

		void UpdateMainThreadItemsState()
		{
			_mainThreadItems = _items;
			bool hasUnrealGameSyncMarketplace = _marketplaces.Any(marketplace => marketplace is UnrealGameSyncMarketplace);
			_mainThreadItemList = _items.Values
				.Where(item => !IsUnavailableAndUninstalled(item)
					&& (!hasUnrealGameSyncMarketplace
						|| item._state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
						|| item._state.Current != null)
					&& (hasUnrealGameSyncMarketplace
						|| item._state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
						|| !_unavailableToolIds.Contains(item.Id)))
				.OrderBy(item => item._state.Name)
				.ToArray();
		}

		bool IsUnavailableAndUninstalled(Item item)
			=> _unavailableToolIds.Contains(item.Id) && item._state.Current == null && item._state.Pending == null && item._state.LatestMarketplace == null && item._state.ManagedToolsRoot == null && item._state.MsiLifecycleIntent == null;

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
					foreach (TaskCompletionSource<ToolCatalogRefreshResult> completion in _refreshRequests)
					{
						completion.TrySetCanceled(CancellationToken.None);
					}
					_refreshRequests.Clear();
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
			await _updateTask.StopAsync(CancellationToken.None);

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
				try
				{
					await SaveStateAsync(CancellationToken.None);
				}
				catch (Exception ex) when (ex is System.IO.IOException || ex is UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to save catalog state during shutdown to {ConfigFile}", _configFile);
				}
				finally
				{
					_msiSemaphore.Dispose();
					_projectContextRefreshCancellationSource.Dispose();
				}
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

		ToolConfig LoadToolConfig(DirectoryReference toolDir, string? marketplaceVersion = null)
		{
			FileReference configFile = FileReference.Combine(toolDir, "Toolbox.json");
			if (!FileReference.Exists(configFile))
			{
				return new ToolConfig();
			}

			try
			{
				byte[] data = FileReference.ReadAllBytes(configFile);
				ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(data, ToolManifestJson.DeserializerOptions)
					?? throw new InvalidDataException("Toolbox.json must contain a JSON object.");
				ToolManifestValidationResult validationResult = ToolManifestValidator.Validate(config, toolDir, marketplaceVersion);
				ToolManifestValidationIssue? firstError = validationResult.Issues.FirstOrDefault(issue => issue.Severity == ToolManifestValidationSeverity.Error);
				if (firstError != null)
				{
					throw new InvalidDataException($"Toolbox.json is invalid: {firstError.Path}: {firstError.Message}");
				}
				MsiInstallerManifest.LoadIfPresent(configFile, toolDir);
				return config;
			}
			catch (JsonException ex)
			{
				_logger.LogError(ex, "Error reading {File}: {Message}", configFile, ex.Message);
				throw new InvalidDataException("Toolbox.json is malformed.", ex);
			}
			catch (InvalidDataException ex)
			{
				_logger.LogError(ex, "Error reading {File}: {Message}", configFile, ex.Message);
				throw;
			}
		}

		Dictionary<ToolId, Item> LoadState()
		{
			Dictionary<ToolId, Item> items = new Dictionary<ToolId, Item>();

			byte[]? data;
			try
			{
				data = FileTransaction.ReadAllBytes(_configFile);
			}
			catch (Exception ex)
			{
				throw new InvalidDataException($"Unable to load tool catalog state file {_configFile}.", ex);
			}
			if (data == null)
			{
				if (FileReference.Exists(_configFile))
				{
					throw new InvalidDataException($"Unable to read tool catalog state file {_configFile}.");
				}
				return items;
			}

			JsonState? state;
			try
			{
				state = JsonSerializer.Deserialize<JsonState>(data, s_jsonSerializerOptions);
			}
			catch (Exception ex)
			{
				throw new InvalidDataException($"Unable to load tool catalog state file {_configFile}.", ex);
			}
			if (state == null || state.Items == null)
			{
				throw new InvalidDataException($"Unable to deserialize tool catalog state file {_configFile}.");
			}

			HashSet<ToolId> recoveredMsiInstallToolIds = new HashSet<ToolId>();
			if (ReconcileMsiLifecycleIntents(state, recoveredMsiInstallToolIds))
			{
				SaveState(state);
			}

			_autoUpdate = state.AutoUpdate;
			bool manifestMsiPolicyHydrated = false;
			foreach (JsonItemState? jsonItem in state.Items)
			{
				if (jsonItem == null)
				{
					throw new InvalidDataException($"Tool catalog state file {_configFile} contains a null item.");
				}
				ItemState itemState = LoadItemState(jsonItem, recoveredMsiInstallToolIds.Contains(jsonItem.Id), out bool itemManifestMsiPolicyHydrated);
				manifestMsiPolicyHydrated |= itemManifestMsiPolicyHydrated;
				Item item = new Item(this, jsonItem.Id, itemState);
				try
				{
					items.Add(jsonItem.Id, item);
				}
				catch (ArgumentException ex)
				{
					throw new InvalidDataException($"Tool catalog state file {_configFile} contains a duplicate tool id {jsonItem.Id}.", ex);
				}
			}
			if (manifestMsiPolicyHydrated)
			{
				SaveState(state);
			}

			return items;
		}

		bool ReconcileMsiLifecycleIntents(JsonState state, ISet<ToolId> recoveredMsiInstallToolIds)
		{
			bool changed = false;
			foreach (JsonItemState? jsonItem in state.Items)
			{
				if (jsonItem == null)
				{
					continue;
				}
				if (jsonItem.SourceKind == ToolSourceKind.UnrealGameSync)
				{
					changed |= ClearUnrealGameSyncMsiState(jsonItem);
					continue;
				}
				MsiLifecycleIntent? intent = jsonItem.MsiLifecycleIntent;
				if (intent == null)
				{
					continue;
				}
				if (!IsValidMsiLifecycleIntent(intent))
				{
					continue;
				}

				MsiProductResolution resolution = ResolveMsiProductSafely(intent.ExpectedProductCode, intent.DeclaredUpgradeCode, intent.IntendedInstallContext, intent.IntendedUserSid);
				if (intent.Operation == MsiLifecycleOperation.Uninstall
					&& resolution.Status == MsiProductResolutionStatus.NotInstalled)
				{
					ClearRecoveredMsiUninstallState(jsonItem);
					changed = true;
					continue;
				}
				if (resolution.Status != MsiProductResolutionStatus.Installed || resolution.Instance == null)
				{
					continue;
				}

				MsiProductInstance instance = resolution.Instance;
				if ((intent.Operation == MsiLifecycleOperation.Install || intent.Operation == MsiLifecycleOperation.Update)
					&& String.Equals(instance.ProductCode, intent.ExpectedProductCode, StringComparison.Ordinal))
				{
					bool isLegacyMsiLifecycleIntent = IsLegacyMsiLifecycleIntent(jsonItem, intent);
					SetRecoveredMsiInstallState(jsonItem, intent, instance, !isLegacyMsiLifecycleIntent);
					if (!isLegacyMsiLifecycleIntent)
					{
						jsonItem.CurrentMsiManualInstall = null;
						jsonItem.CurrentMsiRequiresElevation = null;
						recoveredMsiInstallToolIds.Add(jsonItem.Id);
					}
					changed = true;
				}
			}
			return changed;
		}

		static bool ClearUnrealGameSyncMsiState(JsonItemState jsonItem)
		{
			bool changed = jsonItem.MsiProductId != null
				|| jsonItem.CurrentMsiProductCode != null
				|| jsonItem.CurrentMsiIsManifest != null
				|| jsonItem.CurrentMsiUpgradeCode != null
				|| jsonItem.CurrentMsiInstallContext != null
				|| jsonItem.CurrentMsiUserSid != null
				|| jsonItem.CurrentMsiManualInstall != null
				|| jsonItem.CurrentMsiRequiresElevation != null
				|| jsonItem.MsiLifecycleIntent != null;
			jsonItem.MsiProductId = null;
			jsonItem.CurrentMsiProductCode = null;
			jsonItem.CurrentMsiIsManifest = null;
			jsonItem.CurrentMsiUpgradeCode = null;
			jsonItem.CurrentMsiInstallContext = null;
			jsonItem.CurrentMsiUserSid = null;
			jsonItem.CurrentMsiManualInstall = null;
			jsonItem.CurrentMsiRequiresElevation = null;
			jsonItem.MsiLifecycleIntent = null;
			return changed;
		}

		static bool IsLegacyMsiLifecycleIntent(JsonItemState jsonItem, MsiLifecycleIntent intent)
			=> !String.IsNullOrEmpty(jsonItem.MsiProductId)
				&& !jsonItem.CurrentMsiManualInstall.HasValue
				&& !jsonItem.CurrentMsiRequiresElevation.HasValue
				&& String.Equals(jsonItem.MsiProductId, intent.ExpectedProductCode, StringComparison.Ordinal);

		static void SetRecoveredMsiInstallState(JsonItemState jsonItem, MsiLifecycleIntent intent, MsiProductInstance instance, bool isManifestMsi)
		{
			jsonItem.Current = new JsonDeploymentState { Id = intent.DeploymentId, Version = intent.MarketplaceVersion };
			jsonItem.CurrentMsiProductCode = instance.ProductCode;
			jsonItem.CurrentMsiIsManifest = isManifestMsi;
			jsonItem.CurrentMsiUpgradeCode = intent.DeclaredUpgradeCode;
			jsonItem.CurrentMsiInstallContext = instance.Context;
			jsonItem.CurrentMsiUserSid = instance.UserSid;
			jsonItem.ManagedToolsRoot = intent.ManagedStagingRoot;
			jsonItem.MsiLifecycleIntent = null;
		}

		static void ClearRecoveredMsiUninstallState(JsonItemState jsonItem)
		{
			jsonItem.Current = null;
			jsonItem.CurrentMsiProductCode = null;
			jsonItem.CurrentMsiIsManifest = null;
			jsonItem.CurrentMsiUpgradeCode = null;
			jsonItem.CurrentMsiInstallContext = null;
			jsonItem.CurrentMsiUserSid = null;
			jsonItem.CurrentMsiManualInstall = null;
			jsonItem.CurrentMsiRequiresElevation = null;
			jsonItem.MsiLifecycleIntent = null;
		}

		ItemState LoadItemState(JsonItemState jsonItem, bool requiresManifestMsiPolicyHydration, out bool manifestMsiPolicyHydrated)
		{
			manifestMsiPolicyHydrated = false;
			ToolSourceInfo source = (jsonItem.SourceKind != null)
				? new ToolSourceInfo(jsonItem.SourceKind.Value, jsonItem.SourceDetail ?? String.Empty)
				: new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			string? managedToolsRoot = source.Kind == ToolSourceKind.UnrealGameSync ? null : jsonItem.ManagedToolsRoot;
			CurrentToolDeploymentInfo? current = null;
			string? lifecycleError = null;
			string? currentMsiProductCode = null;
			string? currentMsiUpgradeCode = null;
			MsiInstallContext? currentMsiInstallContext = null;
			string? currentMsiUserSid = null;
			bool currentMsiManualInstall = false;
			bool currentMsiRequiresElevation = false;
			MsiLifecycleIntent? msiLifecycleIntent = source.Kind == ToolSourceKind.UnrealGameSync ? null : jsonItem.MsiLifecycleIntent;
			bool hasInvalidMsiLifecycleIntent = msiLifecycleIntent != null && !IsValidMsiLifecycleIntent(msiLifecycleIntent);
			bool msiLifecycleBlocked = msiLifecycleIntent != null;
			bool hasPersistedManifestMsiPolicy = jsonItem.CurrentMsiManualInstall.HasValue
				&& jsonItem.CurrentMsiRequiresElevation.HasValue;
			bool isLegacyMsi = jsonItem.CurrentMsiIsManifest.HasValue
				? !jsonItem.CurrentMsiIsManifest.Value
				: !hasPersistedManifestMsiPolicy && !String.IsNullOrEmpty(jsonItem.MsiProductId);
			bool isManifestMsi = jsonItem.CurrentMsiIsManifest.HasValue
				? jsonItem.CurrentMsiIsManifest.Value
				: requiresManifestMsiPolicyHydration
					|| hasPersistedManifestMsiPolicy
					|| (!isLegacyMsi && jsonItem.CurrentMsiProductCode != null);
			requiresManifestMsiPolicyHydration |= jsonItem.CurrentMsiIsManifest == true
				&& jsonItem.CurrentMsiProductCode != null
				&& !hasPersistedManifestMsiPolicy;
			bool hasValidManifestMsiState = false;

			if (isManifestMsi && jsonItem.CurrentMsiProductCode == null)
			{
				_logger.LogWarning("Ignoring manifest MSI lifecycle policy for tool {ToolId} because ProductCode is absent", jsonItem.Id);
			}
			else if (isManifestMsi && jsonItem.CurrentMsiProductCode != null)
			{
				if (!MsiProductCode.TryNormalize(jsonItem.CurrentMsiProductCode, out string normalizedProductCode))
				{
					_logger.LogWarning("Ignoring manifest MSI state for tool {ToolId} deployment {DeploymentId} because ProductCode is invalid", jsonItem.Id, jsonItem.Current?.Id);
				}
				else if ((!jsonItem.CurrentMsiManualInstall.HasValue || !jsonItem.CurrentMsiRequiresElevation.HasValue) && !requiresManifestMsiPolicyHydration)
				{
					_logger.LogWarning("Ignoring manifest MSI state for tool {ToolId} deployment {DeploymentId} because lifecycle policy is incomplete", jsonItem.Id, jsonItem.Current?.Id);
				}
				else
				{
					currentMsiProductCode = normalizedProductCode;
					currentMsiUpgradeCode = jsonItem.CurrentMsiUpgradeCode;
					currentMsiInstallContext = jsonItem.CurrentMsiInstallContext;
					currentMsiUserSid = jsonItem.CurrentMsiUserSid;
					if (jsonItem.CurrentMsiManualInstall.HasValue && jsonItem.CurrentMsiRequiresElevation.HasValue)
					{
						hasValidManifestMsiState = !requiresManifestMsiPolicyHydration;
						currentMsiManualInstall = jsonItem.CurrentMsiManualInstall.Value;
						currentMsiRequiresElevation = jsonItem.CurrentMsiRequiresElevation.Value;
					}
				}
			}
			else if (isLegacyMsi && jsonItem.CurrentMsiProductCode != null)
			{
				if (!MsiProductCode.TryNormalize(jsonItem.CurrentMsiProductCode, out string normalizedProductCode))
				{
					_logger.LogWarning("Ignoring legacy MSI registration state for tool {ToolId} deployment {DeploymentId} because ProductCode is invalid", jsonItem.Id, jsonItem.Current?.Id);
				}
				else
				{
					currentMsiProductCode = normalizedProductCode;
					currentMsiInstallContext = jsonItem.CurrentMsiInstallContext;
					currentMsiUserSid = jsonItem.CurrentMsiUserSid;
				}
			}

			if (jsonItem.Current != null)
			{
				bool invalidManifestMsiState = isManifestMsi
					&& jsonItem.CurrentMsiProductCode != null
					&& !hasValidManifestMsiState
					&& !requiresManifestMsiPolicyHydration;
				bool hasExternalMsiState = isLegacyMsi || hasValidManifestMsiState;
				if (source.Kind == ToolSourceKind.UnrealGameSync)
				{
					DirectoryReference toolDir = GetToolDir(jsonItem.Id, jsonItem.Current.Id);
					if (invalidManifestMsiState)
					{
						currentMsiProductCode = null;
						currentMsiUpgradeCode = null;
						currentMsiInstallContext = null;
						currentMsiUserSid = null;
						currentMsiManualInstall = false;
						currentMsiRequiresElevation = false;
					}
					else if (String.IsNullOrEmpty(jsonItem.MsiProductId) && !DirectoryReference.Exists(toolDir))
					{
						if (Guid.TryParse(jsonItem.Current.Version, out Guid toolGuid))
						{
							ToolConfig toolConfig = new ToolConfig();
							toolConfig.Hidden = true;
							toolConfig.UninstallCommand = UnrealGameSyncMarketplace.CreateUninstallCommand(toolGuid, UnrealGameSyncInterop.DefaultUgsExe);
							current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, toolConfig);
						}
						else
						{
							_logger.LogWarning("Ignoring installed state for tool {ToolId} deployment {DeploymentId} because directory {ToolDir} does not exist", jsonItem.Id, jsonItem.Current.Id, toolDir);
						}
					}
					else
					{
						try
						{
							ToolConfig toolConfig = LoadToolConfig(toolDir, jsonItem.Current.Version);
							if (Guid.TryParse(jsonItem.Current.Version, out Guid toolGuid))
							{
								toolConfig.UninstallCommand = UnrealGameSyncMarketplace.CreateUninstallCommand(toolGuid, UnrealGameSyncInterop.DefaultUgsExe);
							}
							if (requiresManifestMsiPolicyHydration)
							{
								MsiInstallerDeclaration? installer = LoadManifestMsiInstaller(toolDir);
								if (installer == null || !String.Equals(installer.ProductCode, currentMsiProductCode, StringComparison.Ordinal))
								{
									throw new InvalidDataException($"Tool {jsonItem.Id} recovered an MSI product without a matching manifest installer declaration.");
								}
								currentMsiManualInstall = installer.Config.ManualInstall;
								currentMsiRequiresElevation = installer.Config.RequiresElevation;
								hasValidManifestMsiState = true;
								jsonItem.CurrentMsiManualInstall = currentMsiManualInstall;
								jsonItem.CurrentMsiRequiresElevation = currentMsiRequiresElevation;
								jsonItem.CurrentMsiIsManifest = true;
								manifestMsiPolicyHydrated = true;
							}
							if (hasValidManifestMsiState)
							{
								toolConfig.ManualInstall = currentMsiManualInstall;
								toolConfig.RequiresElevation = currentMsiRequiresElevation;
							}
							current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, toolDir, toolConfig);
						}
						catch (Exception ex)
						{
							_logger.LogWarning(ex, "Ignoring invalid tool manifest for {ToolId} deployment {DeploymentId}", jsonItem.Id, jsonItem.Current.Id);
							lifecycleError = ex.Message;
							current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
						}
					}
				}
				else
				{
					managedToolsRoot ??= _toolsDir.FullName;
					ManagedToolRootStatus rootStatus = _managedToolRootProbe(managedToolsRoot);
					if (rootStatus.Availability != ManagedToolRootAvailability.Available || rootStatus.NormalizedRoot == null)
					{
						lifecycleError = rootStatus.Error ?? rootStatus.Availability switch
						{
							ManagedToolRootAvailability.Missing => "The managed tools folder is missing.",
							ManagedToolRootAvailability.Inaccessible => "The managed tools folder cannot be reached.",
							_ => "The managed tools folder path is invalid.",
						};
						current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
					}
					else
					{
						DirectoryReference toolDir = ManagedToolStorage.GetDeploymentDirectory(rootStatus.NormalizedRoot, jsonItem.Id, jsonItem.Current.Id);
						bool ownsToolDirectory = ManagedToolStorage.TryValidateOwnedToolDirectory(rootStatus.NormalizedRoot, jsonItem.Id, out string? ownershipError);
						if (!ownsToolDirectory)
						{
							ownsToolDirectory = ManagedToolStorage.TryAdoptLegacyToolDirectory(rootStatus.NormalizedRoot, jsonItem.Id, jsonItem.Current.Id, out ownershipError);
						}
						if (!ownsToolDirectory)
						{
							lifecycleError = ownershipError ?? "The managed tool folder is not owned by Unreal Toolbox.";
							current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
						}
						else
						{
							ManagedToolRootAvailability deploymentAvailability = _managedToolPathProbe(toolDir.FullName);
							if (ManagedToolStorage.IsReparsePoint(toolDir.FullName))
							{
								lifecycleError = "The managed tool deployment is a link.";
								current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
							}
							else if (deploymentAvailability == ManagedToolRootAvailability.Missing)
							{
								if (hasExternalMsiState)
								{
									ToolConfig toolConfig = new ToolConfig
									{
										ManualInstall = currentMsiManualInstall,
										RequiresElevation = currentMsiRequiresElevation,
									};
									current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, toolConfig);
								}
								else
								{
									_logger.LogWarning("Ignoring installed state for tool {ToolId} deployment {DeploymentId} because directory {ToolDir} does not exist", jsonItem.Id, jsonItem.Current.Id, toolDir);
								}
							}
							else if (deploymentAvailability != ManagedToolRootAvailability.Available)
							{
								lifecycleError = deploymentAvailability == ManagedToolRootAvailability.Inaccessible
									? "The managed tool deployment cannot be reached."
									: "The managed tool deployment path is invalid.";
								current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
							}
							else if (invalidManifestMsiState)
							{
								currentMsiProductCode = null;
								currentMsiUpgradeCode = null;
								currentMsiInstallContext = null;
								currentMsiUserSid = null;
								currentMsiManualInstall = false;
								currentMsiRequiresElevation = false;
							}
							else
							{
							try
							{
								ToolConfig toolConfig = LoadToolConfig(toolDir, jsonItem.Current.Version);
								if (requiresManifestMsiPolicyHydration)
								{
									MsiInstallerDeclaration? installer = LoadManifestMsiInstaller(toolDir);
									if (installer == null || !String.Equals(installer.ProductCode, currentMsiProductCode, StringComparison.Ordinal))
									{
										throw new InvalidDataException($"Tool {jsonItem.Id} recovered an MSI product without a matching manifest installer declaration.");
									}
									currentMsiManualInstall = installer.Config.ManualInstall;
									currentMsiRequiresElevation = installer.Config.RequiresElevation;
									hasValidManifestMsiState = true;
									jsonItem.CurrentMsiManualInstall = currentMsiManualInstall;
									jsonItem.CurrentMsiRequiresElevation = currentMsiRequiresElevation;
									jsonItem.CurrentMsiIsManifest = true;
									manifestMsiPolicyHydrated = true;
								}
								if (hasValidManifestMsiState)
									{
										toolConfig.ManualInstall = currentMsiManualInstall;
										toolConfig.RequiresElevation = currentMsiRequiresElevation;
									}
									current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, toolDir, toolConfig);
								}
								catch (Exception ex)
								{
									_logger.LogWarning(ex, "Ignoring invalid tool manifest for {ToolId} deployment {DeploymentId}", jsonItem.Id, jsonItem.Current.Id);
									lifecycleError = ex.Message;
									current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
								}
							}
						}
					}
				}
			}
			else if (isManifestMsi)
			{
				_logger.LogWarning("Ignoring manifest MSI state for tool {ToolId} because no current deployment was persisted", jsonItem.Id);
				currentMsiProductCode = null;
				currentMsiManualInstall = false;
				currentMsiRequiresElevation = false;
			}

			MarketplaceToolDeployment? latestMarketplace = jsonItem.LatestMarketplace?.ToCachedMarketplaceDeployment();
			if (hasInvalidMsiLifecycleIntent)
			{
				lifecycleError ??= "MSI lifecycle intent is invalid.";
			}
			else if (msiLifecycleIntent != null)
			{
				lifecycleError ??= "MSI lifecycle recovery is required.";
			}
			return new ItemState(jsonItem.Name, jsonItem.Description, jsonItem.MsiProductId, current, null, latestMarketplace, source, jsonItem.IsPinned, jsonItem.PinOrder, jsonItem.DependencyNames, jsonItem.DependencyIds, CurrentMsiProductCode: currentMsiProductCode, CurrentMsiManualInstall: currentMsiManualInstall, CurrentMsiRequiresElevation: currentMsiRequiresElevation, ManagedToolsRoot: managedToolsRoot, LifecycleError: lifecycleError, CurrentMsiUpgradeCode: currentMsiUpgradeCode, CurrentMsiInstallContext: currentMsiInstallContext, CurrentMsiUserSid: currentMsiUserSid, MsiLifecycleIntent: msiLifecycleIntent, MsiLifecycleBlocked: msiLifecycleBlocked, IsManifestMsi: isManifestMsi, HasValidManifestMsiPolicy: hasValidManifestMsiState);
		}

		static bool IsValidMsiLifecycleIntent(MsiLifecycleIntent intent)
		{
			if (!intent.HasOperation
				|| !intent.HasDeploymentId
				|| intent.DeploymentId.Id.Equals(default(BinaryId))
				|| intent.Operation != MsiLifecycleOperation.Install
				&& intent.Operation != MsiLifecycleOperation.Update
				&& intent.Operation != MsiLifecycleOperation.Uninstall)
			{
				return false;
			}
			if (String.IsNullOrWhiteSpace(intent.ManagedStagingRoot)
				|| !ManagedToolStorage.TryNormalizeRoot(intent.ManagedStagingRoot, out string _, out string? _)
				|| String.IsNullOrWhiteSpace(intent.MarketplaceVersion)
				|| !MsiProductCode.TryNormalize(intent.ExpectedProductCode, out string _)
				|| ((intent.Operation == MsiLifecycleOperation.Update || intent.Operation == MsiLifecycleOperation.Uninstall) && !MsiProductCode.TryNormalize(intent.PreviousProductCode, out string _))
				|| (intent.PreviousProductCode != null && !MsiProductCode.TryNormalize(intent.PreviousProductCode, out string _))
				|| (intent.DeclaredUpgradeCode != null && !MsiProductCode.TryNormalize(intent.DeclaredUpgradeCode, out string _)))
			{
				return false;
			}

			if (!intent.IntendedInstallContext.HasValue)
			{
				return intent.IntendedUserSid == null
					&& (intent.Operation == MsiLifecycleOperation.Install || intent.Operation == MsiLifecycleOperation.Update);
			}

			return intent.IntendedInstallContext.Value switch
			{
				MsiInstallContext.Machine => intent.IntendedUserSid == null,
				MsiInstallContext.UserManaged or MsiInstallContext.UserUnmanaged => !String.IsNullOrWhiteSpace(intent.IntendedUserSid),
				_ => false,
			};
		}

		async Task SaveStateAsync(CancellationToken cancellationToken)
		{
			await _stateWriteSemaphore.WaitAsync(cancellationToken);
			try
			{
				await SaveStateContentsAsync(cancellationToken);
			}
			finally
			{
				_stateWriteSemaphore.Release();
			}
		}

		async Task SaveStateInBackgroundAsync()
		{
			try
			{
				await SaveStateAsync(CancellationToken.None);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to save catalog state in the background to {ConfigFile}", _configFile);
			}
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
					if (!IsUnavailableAndUninstalled(item)
						&& (item._state.Current != null || item._state.IsPinned || item._state.MarketplaceSource != null || item._state.LatestMarketplace != null || item._state.ManagedToolsRoot != null || item._state.MsiLifecycleIntent != null)
						&& !item.Id.ToString().StartsWith("local-", StringComparison.Ordinal))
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

		async Task SaveStateContentsAsync(CancellationToken cancellationToken)
		{
			byte[] data = GetStateData();

			DirectoryReference.CreateDirectory(_configFile.Directory);
			await _stateWriter(_configFile, data, cancellationToken);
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
			ToolLaunchProfileSelection? selection = _launchSettingsService.GetSelectedProfile(item.Id);
			return selection != null ? selection.Resolve(profiles) : profiles.Count == 1 ? profiles[0] : null;
		}

		void SelectToolProfile(Item item, ToolLaunchProfileId profileId)
		{
			ToolLaunchProfile? profile = GetToolProfiles(item).SingleOrDefault(candidate => candidate.Id == profileId);
			if (profile == null)
			{
				throw new InvalidOperationException("This launch profile is no longer available. Choose a current profile.");
			}

			_launchSettingsService.SetSelectedProfile(item.Id, ToolLaunchProfileSelection.FromProfile(profile));
			item.NotifyChanged();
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
			if (!TryGetOperationDeployment(item, out CurrentToolDeploymentInfo? current) || current is not { Dir: not null, Config.RunCommand: not null })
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
			if (current == null || current.Dir == null || !String.IsNullOrWhiteSpace(item._mainThreadState.LifecycleError) || current.Config.RunCommand == null)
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
					if (current?.Dir != null && current.Config.RunCommand?.WorkspaceTool == true)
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
			if (current.Dir == null)
			{
				return false;
			}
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
			if (!TryGetOperationDeployment(item, out CurrentToolDeploymentInfo? current) || current is not { Dir: not null })
			{
				return;
			}

			try
			{
				_processRunner.Start(new ShellOpenLaunch(current.Dir.FullName));
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to open tool directory for {ToolId}: {Message}", item.Id, ex.Message);
			}
		}

		void SaveState(JsonState state)
		{
			byte[] data = JsonSerializer.SerializeToUtf8Bytes(state, s_jsonSerializerOptions);

			DirectoryReference.CreateDirectory(_configFile.Directory);
			using (FileTransactionStream stream = FileTransaction.OpenWrite(_configFile))
			{
				stream.Write(data);
				stream.CompleteTransaction();
			}
		}

		bool TryGetOperationDeployment(Item item, out CurrentToolDeploymentInfo? deployment)
		{
			ItemState state;
			lock (_workerThreadLockObject)
			{
				state = item._state;
			}

			if (state.Pending is { Failed: false })
			{
				deployment = null;
				return false;
			}
			if (IsMsiLifecycleBlocked(state))
			{
				deployment = null;
				return false;
			}

			deployment = state.Current;
			if (deployment?.Dir == null)
			{
				deployment = null;
				return false;
			}

			string? error = null;
			if (state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
			{
				ManagedToolRootStatus rootStatus = _managedToolRootProbe(_toolsDir.FullName);
				if (rootStatus.Availability != ManagedToolRootAvailability.Available || rootStatus.NormalizedRoot == null
					|| !ManagedToolStorage.IsSamePath(GetToolDir(item.Id, deployment.Id).FullName, deployment.Dir.FullName)
					|| !ManagedToolStorage.TryValidateDeploymentDirectory(_toolsDir.FullName, item.Id, deployment.Id, out error)
					|| _managedToolPathProbe(deployment.Dir.FullName) != ManagedToolRootAvailability.Available
					|| ManagedToolStorage.IsReparsePoint(deployment.Dir.FullName))
				{
					SetLifecycleError(item, rootStatus.Error ?? error ?? "The UnrealGameSync tool deployment is unavailable.");
					deployment = null;
					return false;
				}
				ClearLifecycleError(item, state.LifecycleError);
				return true;
			}

			bool usesManagedRoot = state.MarketplaceSource != null || state.ManagedToolsRoot != null;
			if (!usesManagedRoot)
			{
				if (_managedToolPathProbe(deployment.Dir.FullName) != ManagedToolRootAvailability.Available || ManagedToolStorage.IsReparsePoint(deployment.Dir.FullName))
				{
					SetLifecycleError(item, "The tool deployment is unavailable.");
					deployment = null;
					return false;
				}
				ClearLifecycleError(item, state.LifecycleError);
				return true;
			}

			if (!ManagedToolStorage.TryNormalizeRoot(state.ManagedToolsRoot, out string managedRoot, out error))
			{
				SetLifecycleError(item, "No managed tools folder is stored for this tool.");
				deployment = null;
				return false;
			}
			ManagedToolRootStatus managedRootStatus = _managedToolRootProbe(managedRoot);
			if (managedRootStatus.Availability != ManagedToolRootAvailability.Available
				|| managedRootStatus.NormalizedRoot == null
				|| !ManagedToolStorage.TryValidateOwnedToolDirectory(managedRoot, item.Id, out error)
				|| !ManagedToolStorage.IsSamePath(ManagedToolStorage.GetDeploymentDirectory(managedRoot, item.Id, deployment.Id).FullName, deployment.Dir.FullName)
				|| !ManagedToolStorage.TryValidateDeploymentDirectory(managedRoot, item.Id, deployment.Id, out error)
				|| _managedToolPathProbe(deployment.Dir.FullName) != ManagedToolRootAvailability.Available
				|| ManagedToolStorage.IsReparsePoint(deployment.Dir.FullName))
			{
				SetLifecycleError(item, managedRootStatus.Error ?? error ?? "The managed tool deployment is unavailable.");
				deployment = null;
				return false;
			}
			ClearLifecycleError(item, state.LifecycleError);
			return true;
		}

		void QueueUninstall(Item item)
		{
			if (!TryBeginMsiLifecycleOperation(item))
			{
				return;
			}
			bool usesCustomManagedRoot = false;
			if (UsesManagedRoot(item))
			{
				if (!TryGetPersistedManagedRoot(item, requireWritable: true, out string? managedToolsRoot, out string? error))
				{
					SetLifecycleError(item, error ?? "The managed tools folder is unavailable.");
					return;
				}
				usesCustomManagedRoot = !ManagedToolStorage.IsSamePath(managedToolsRoot!, _toolsDir.FullName);
			}

			lock (_workerThreadLockObject)
			{
				IReadOnlyList<string> dependentNames = GetCurrentDependentNames(item.Id);
				if (dependentNames.Count > 0)
				{
					_logger.LogWarning("Cannot uninstall '{ToolName}': required by {Dependents}", item.Id, String.Join(", ", dependentNames));
					return;
				}

				DeploymentTask? lastDeploymentTask = item._deploymentTask;
				if (item._state.Current != null)
				{
					ToolDeploymentInfo deploymentInfo = item._state.Current;
					item._deploymentTask = new DeploymentTask(deploymentInfo, ctx => UninstallDeploymentAsync(item, deploymentInfo, usesCustomManagedRoot, ctx), lastDeploymentTask, usesCustomManagedRoot);
				}
			}
		}

		IReadOnlyList<string> GetCurrentDependentNames(ToolId toolId)
		{
			lock (_workerThreadLockObject)
			{
				return _items.Values
					.Where(item => item._state.Current != null && item._state.DependencyIds?.Contains(toolId) == true)
					.Select(item => item._state.Name)
					.ToArray();
			}
		}

		void UpdateMarketplaceDeployment(Item item, MarketplaceToolDeployment deployment, bool isAutomaticUpdate = false)
		{
			lock (_workerThreadLockObject)
			{
				if ((!isAutomaticUpdate && ShouldIgnoreManualDeployment(item)) || !TryBeginMsiLifecycleOperation(item))
				{
					return;
				}
			}
			if (deployment.IsCached)
			{
				_updateEvent.Pulse();
				return;
			}
			if (item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
			{
				QueueUnrealGameSyncDeployment(item, deployment, isAutomaticUpdate);
				return;
			}
			string? managedToolsRoot = null;
			if (UsesManagedRoot(item) && !TryGetPersistedManagedRoot(item, requireWritable: true, out managedToolsRoot, out string? error))
			{
				SetLifecycleError(item, error ?? "The managed tools folder is unavailable.");
				return;
			}
			bool usesCustomManagedRoot = !ManagedToolStorage.IsSamePath(managedToolsRoot ?? _toolsDir.FullName, _toolsDir.FullName);

			lock (_workerThreadLockObject)
			{
				DeploymentTask? lastDeploymentTask = item._deploymentTask;
				if (!isAutomaticUpdate && ShouldIgnoreManualDeployment(item))
				{
					return;
				}
				if (isAutomaticUpdate
					&& lastDeploymentTask != null
					&& !lastDeploymentTask.IsCompleted
					&& (!lastDeploymentTask.IsAutomaticUpdate || lastDeploymentTask.Deployment.Id == deployment.Id))
				{
					return;
				}

				ToolDeploymentInfo deploymentInfo = new ToolDeploymentInfo(deployment.Id, deployment.Version);
				item._deploymentTask = new DeploymentTask(deploymentInfo, ctx => UpdateMarketplaceDeploymentAsync(item, deployment, deploymentInfo, managedToolsRoot, usesCustomManagedRoot, ctx), lastDeploymentTask, usesCustomManagedRoot, isAutomaticUpdate);
				UpdateStateAndNotify(item, state => state with
				{
					Pending = new PendingToolDeploymentInfo(false, $"Preparing {deployment.Version}", deploymentInfo),
					LifecycleError = null,
				});
			}
		}

		// Caller holds the worker lock so queued work is visible before another request is admitted.
		static bool ShouldIgnoreManualDeployment(Item item)
		{
			DeploymentTask? task = item._deploymentTask;
			// A terminal failure is retryable even while its task finishes persisting the result.
			return task != null && !task.IsCompleted && item._state.Pending?.Failed != true;
		}

		void QueueMarketplaceDeployment(Item item, ManagedToolInstallRequest? request, TaskCompletionSource? queueCompletion = null)
		{
			try
			{
				ItemState state;
				lock (_workerThreadLockObject)
				{
					if (ShouldIgnoreManualDeployment(item))
					{
						queueCompletion?.TrySetResult();
						return;
					}
					state = item._state;
					if (IsMsiLifecycleBlocked(state))
					{
						SetMsiLifecycleBlocked(item, state.LifecycleError ?? "MSI lifecycle recovery is required.");
						queueCompletion?.TrySetResult();
						return;
					}
				}
				MarketplaceToolDeployment? deployment = state.LatestMarketplace;
				if (deployment == null)
				{
					queueCompletion?.TrySetResult();
					return;
				}
				if (state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
				{
					if (request == null)
					{
						QueueUnrealGameSyncDeployment(item, deployment, isAutomaticUpdate: false);
					}
					else
					{
						SetLifecycleError(item, "This tool does not support managed install locations.");
					}
					queueCompletion?.TrySetResult();
					return;
				}
				if (item.Id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
				{
					SetLifecycleError(item, "This tool does not support managed install locations.");
					queueCompletion?.TrySetResult();
					return;
				}
				if (state.Current != null || (request == null && state.MarketplaceSource == null))
				{
					UpdateMarketplaceDeployment(item, deployment);
					queueCompletion?.TrySetResult();
					return;
				}
				if (deployment.IsCached)
				{
					_updateEvent.Pulse();
					queueCompletion?.TrySetResult();
					return;
				}

				string selectedRoot = request?.ManagedToolsRoot ?? state.ManagedToolsRoot ?? GetDefaultManagedToolsRoot();
				if (!TryValidateNewManagedRoot(selectedRoot, item.Id, out string normalizedRoot, out string? error))
				{
					SetLifecycleError(item, error ?? "The managed tools folder is unavailable.");
					queueCompletion?.TrySetResult();
					return;
				}
				bool usesCustomManagedRoot = !ManagedToolStorage.IsSamePath(normalizedRoot, _toolsDir.FullName);
				ToolDeploymentInfo deploymentInfo = new ToolDeploymentInfo(deployment.Id, deployment.Version);
				lock (_workerThreadLockObject)
				{
					if (ShouldIgnoreManualDeployment(item))
					{
						queueCompletion?.TrySetResult();
						return;
					}
					ItemState previousState = item._state;
					DeploymentTask? lastDeploymentTask = item._deploymentTask;
					item._deploymentTask = new DeploymentTask(
						deploymentInfo,
						ctx => PersistManagedRootAndUpdateMarketplaceDeploymentAsync(item, deployment, deploymentInfo, normalizedRoot, previousState, usesCustomManagedRoot, queueCompletion, ctx),
						lastDeploymentTask,
						usesCustomManagedRoot);
					UpdateStateAndNotify(item, currentState => currentState with
					{
						ManagedToolsRoot = normalizedRoot,
						Pending = new PendingToolDeploymentInfo(false, $"Preparing {deployment.Version}", deploymentInfo),
						LifecycleError = null,
					});
				}
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Unable to queue managed install for {ToolId}", item.Id);
				SetLifecycleError(item, "The managed install could not be queued.");
				queueCompletion?.TrySetException(ex);
			}
		}

		async Task PersistManagedRootAndUpdateMarketplaceDeploymentAsync(
			Item item,
			MarketplaceToolDeployment deployment,
			ToolDeploymentInfo deploymentInfo,
			string normalizedRoot,
			ItemState previousState,
			bool usesCustomManagedRoot,
			TaskCompletionSource? queueCompletion,
			CancellationToken cancellationToken)
		{
			try
			{
				await SaveStateAsync(CancellationToken.None);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to persist managed tools folder for {ToolId}", item.Id);
				UpdateStateAndNotify(item, currentState => String.Equals(currentState.ManagedToolsRoot, normalizedRoot, StringComparison.Ordinal)
					&& currentState.Pending?.Deployment == deploymentInfo
						? currentState with
						{
							ManagedToolsRoot = previousState.ManagedToolsRoot,
							Pending = previousState.Pending,
							LifecycleError = "The managed tools folder could not be saved.",
						}
						: currentState);
				queueCompletion?.TrySetResult();
				return;
			}

			queueCompletion?.TrySetResult();
			await UpdateMarketplaceDeploymentAsync(item, deployment, deploymentInfo, normalizedRoot, usesCustomManagedRoot, cancellationToken);
		}

		string GetDefaultManagedToolsRoot()
		{
			string? configuredRoot = _generalSettings?.Current.ManagedToolsRoot;
			return String.IsNullOrWhiteSpace(configuredRoot) ? _toolsDir.FullName : configuredRoot;
		}

		bool TryValidateNewManagedRoot(string selectedRoot, ToolId toolId, out string normalizedRoot, out string? error)
		{
			if (!ManagedToolStorage.TryNormalizeRoot(selectedRoot, out normalizedRoot, out error))
			{
				return false;
			}

			ManagedToolRootStatus status = _managedToolRootProbe(normalizedRoot);
			if (status.Availability == ManagedToolRootAvailability.Invalid || status.Availability == ManagedToolRootAvailability.Inaccessible)
			{
				error = status.Error ?? "The managed tools folder is unavailable.";
				return false;
			}

			return ManagedToolStorage.TryValidateSelectedRoot(normalizedRoot, toolId, _managedToolWritableProbe, out normalizedRoot, out error);
		}

		bool TryGetPersistedManagedRoot(Item item, bool requireWritable, out string? managedToolsRoot, out string? error)
		{
			managedToolsRoot = null;
			ItemState state = item._state;
			if (!ManagedToolStorage.TryNormalizeRoot(state.ManagedToolsRoot, out string normalizedRoot, out error))
			{
				error = "No managed tools folder is stored for this tool.";
				return false;
			}
			if (_managedToolRootProbe(normalizedRoot).Availability != ManagedToolRootAvailability.Available)
			{
				error ??= "The managed tools folder is unavailable.";
				return false;
			}
			if (requireWritable && !_managedToolWritableProbe(normalizedRoot, out error))
			{
				error ??= "The managed tools folder is not writable.";
				return false;
			}
			if (!ManagedToolStorage.TryValidateOwnedToolDirectory(normalizedRoot, item.Id, out error))
			{
				return false;
			}
			CurrentToolDeploymentInfo? current = state.Current;
			if (current?.Dir == null
				|| !ManagedToolStorage.IsSamePath(ManagedToolStorage.GetDeploymentDirectory(normalizedRoot, item.Id, current.Id).FullName, current.Dir.FullName)
				|| _managedToolPathProbe(current.Dir.FullName) != ManagedToolRootAvailability.Available
				|| ManagedToolStorage.IsReparsePoint(current.Dir.FullName))
			{
				error = "The managed tool deployment is unavailable.";
				return false;
			}
			managedToolsRoot = normalizedRoot;
			ClearLifecycleError(item, state.LifecycleError);
			return true;
		}

		static bool UsesManagedRoot(Item item)
			=> item._state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
				&& (item._state.MarketplaceSource != null || item._state.ManagedToolsRoot != null);

		void SetLifecycleError(Item item, string error)
			=> UpdateStateAndNotify(item, state => state with { LifecycleError = error });

		void ClearLifecycleError(Item item, string? expectedError)
		{
			if (!String.IsNullOrWhiteSpace(expectedError))
			{
				UpdateStateAndNotify(item, state => String.Equals(state.LifecycleError, expectedError, StringComparison.Ordinal)
					? state with { LifecycleError = null }
					: state);
			}
		}

		static bool IsMsiLifecycleBlocked(ItemState state)
			=> state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
				&& (state.MsiLifecycleBlocked
					|| state.MsiLifecycleIntent != null
					|| (state.IsManifestMsi && state.CurrentMsiProductCode != null && !state.HasValidManifestMsiPolicy));

		bool TryBeginMsiLifecycleOperation(Item item)
		{
			if (!IsMsiLifecycleBlocked(item._state))
			{
				return true;
			}

			SetMsiLifecycleBlocked(item, item._state.LifecycleError ?? "MSI lifecycle recovery is required.");
			return false;
		}

		void SetMsiLifecycleBlocked(Item item, string error)
			=> UpdateStateAndNotify(item, state => state with { LifecycleError = error, ObservedVersion = null, MsiLifecycleBlocked = true });

		void QueueUnrealGameSyncDeployment(Item item, MarketplaceToolDeployment deployment, bool isAutomaticUpdate)
		{
			if (deployment.IsCached)
			{
				_updateEvent.Pulse();
				return;
			}
			bool usesCustomManagedRoot = false;
			lock (_workerThreadLockObject)
			{
				DeploymentTask? lastDeploymentTask = item._deploymentTask;
				if (!isAutomaticUpdate && ShouldIgnoreManualDeployment(item))
				{
					return;
				}
				if (isAutomaticUpdate
					&& lastDeploymentTask != null
					&& !lastDeploymentTask.IsCompleted
					&& (!lastDeploymentTask.IsAutomaticUpdate || lastDeploymentTask.Deployment.Id == deployment.Id))
				{
					return;
				}

				ToolDeploymentInfo deploymentInfo = new ToolDeploymentInfo(deployment.Id, deployment.Version);
				item._deploymentTask = new DeploymentTask(deploymentInfo, ctx => UpdateUnrealGameSyncDeploymentAsync(item, deployment, deploymentInfo, usesCustomManagedRoot, ctx), lastDeploymentTask, usesCustomManagedRoot, isAutomaticUpdate);
				UpdateStateAndNotify(item, state => state with
				{
					Pending = new PendingToolDeploymentInfo(false, $"Preparing {deployment.Version}", deploymentInfo),
					LifecycleError = null,
				});
			}
		}

		async Task UpdateUnrealGameSyncDeploymentAsync(Item item, MarketplaceToolDeployment deployment, ToolDeploymentInfo deploymentInfo, bool usesCustomManagedRoot, CancellationToken cancellationToken)
		{
			ItemState stateBeforeUpdate = GetItemStateSnapshot(item);
			bool isUpdate = stateBeforeUpdate.Current != null;
			Stopwatch stopwatch = Stopwatch.StartNew();
			ToolboxTelemetryFailureStage failureStage = ToolboxTelemetryFailureStage.Preparation;
			try
			{
				ThrowIfToolProcessRunning(stateBeforeUpdate.Current?.Dir);
				CurrentToolDeploymentInfo current;
				// Legacy synthetic folders do not change ownership of an existing UGS installation.
				if (stateBeforeUpdate.Current is { } externalCurrent)
				{
					UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, $"Updating to {deployment.Version}", deploymentInfo), LifecycleError = null });
					failureStage = ToolboxTelemetryFailureStage.DeploymentApplication;
					await deployment.ExtractAsync(new DirectoryInfo(AppContext.BaseDirectory), cancellationToken);
					current = new CurrentToolDeploymentInfo(deploymentInfo.Id, deploymentInfo.Version, null, externalCurrent.Config);
				}
				else
				{
					DirectoryReference toolDir = GetToolDir(item.Id, deploymentInfo.Id);
					if (!ManagedToolStorage.TryValidateDeploymentDirectory(_toolsDir.FullName, item.Id, deploymentInfo.Id, out string? deploymentPathError))
					{
						string error = deploymentPathError ?? "The UnrealGameSync tool deployment path is unsafe.";
						UpdateStateAndNotify(item, state => state with
						{
							Pending = new PendingToolDeploymentInfo(true, error, deploymentInfo),
							LifecycleError = error,
						});
						return;
					}
					ThrowIfToolProcessRunning(toolDir);
					UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, $"Updating to {deployment.Version}", deploymentInfo), LifecycleError = null });
					DirectoryReference.CreateDirectory(toolDir);
					failureStage = ToolboxTelemetryFailureStage.DeploymentApplication;
					await deployment.ExtractAsync(toolDir.ToDirectoryInfo(), cancellationToken);
					ToolConfig toolConfig = LoadToolConfig(toolDir, deployment.Version);
					current = new CurrentToolDeploymentInfo(deploymentInfo.Id, deploymentInfo.Version, toolDir, toolConfig);
				}
				UpdateStateAndNotify(item, state => state with { Pending = null, Current = current, ObservedVersion = null, LifecycleError = null });
				try
				{
					await SaveStateAsync(CancellationToken.None);
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to persist UnrealGameSync deployment state for {ToolId}", item.Id);
					RestoreAfterCommitFailure(item, stateBeforeUpdate, deploymentInfo);
					RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), new ToolOperationResult(false, ClassifyErrorKind(ex), null, ToolboxTelemetryInstallKind.DownloadOnly, RequiresElevation: false, FailureStage: ToolboxTelemetryFailureStage.StatePersistence), usesCustomManagedRoot);
					return;
				}
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, null, ToolboxTelemetryInstallKind.DownloadOnly, RequiresElevation: false), usesCustomManagedRoot);
			}
			catch (OperationCanceledException)
			{
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, "Cancelled.", deploymentInfo) });
				await SaveTerminalStateAsync(item, deploymentInfo, ToolboxTelemetryErrorKind.Cancelled, failureStage, isUpdate, stopwatch, usesCustomManagedRoot, requestCleanup: false);
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Error updating UnrealGameSync deployment: {Message}", ex.Message);
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, GetDeploymentFailureMessage(item._state.Name, ex), deploymentInfo, ShowLogLink: true) });
				await SaveTerminalStateAsync(item, deploymentInfo, ClassifyErrorKind(ex), failureStage, isUpdate, stopwatch, usesCustomManagedRoot, requestCleanup: false);
			}
		}

		async Task SaveTerminalStateAsync(Item item, ToolDeploymentInfo deploymentInfo, ToolboxTelemetryErrorKind errorKind, ToolboxTelemetryFailureStage failureStage, bool isUpdate, Stopwatch stopwatch, bool usesCustomManagedRoot, bool requestCleanup = true)
		{
			ToolboxTelemetryFailureStage terminalStage = ToolboxTelemetryFailureStage.StatePersistence;
			try
			{
				await SaveStateAsync(CancellationToken.None);
				if (requestCleanup)
				{
					terminalStage = ToolboxTelemetryFailureStage.CleanupRequest;
					_requestCleanup();
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to complete terminal deployment state at {FailureStage} for {ToolId}", terminalStage, item.Id);
			}
			RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), new ToolOperationResult(false, errorKind, null, ToolboxTelemetryInstallKind.Unknown, RequiresElevation: false, FailureStage: failureStage), usesCustomManagedRoot);
		}

		async Task UpdateMarketplaceDeploymentAsync(Item item, MarketplaceToolDeployment deployment, ToolDeploymentInfo deploymentInfo, string? managedToolsRoot, bool usesCustomManagedRoot, CancellationToken cancellationToken)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			ItemState previousState = GetItemStateSnapshot(item);
			CurrentToolDeploymentInfo? currentBeforeUpdate = previousState.Current;
			bool isUpdate = currentBeforeUpdate != null;
			ToolOperationContext operationContext = new ToolOperationContext();
			ToolboxTelemetryFailureStage failureStage = ToolboxTelemetryFailureStage.Preparation;
			DirectoryReference? promotionDirectory = null;
			bool isManifestMsiReplacement = currentBeforeUpdate != null
				&& currentBeforeUpdate.Id != deploymentInfo.Id
				&& previousState.IsManifestMsi;
			try
			{
				if (managedToolsRoot != null && !ManagedToolStorage.TryClaimToolDirectory(managedToolsRoot, item.Id, out string? ownershipError))
				{
					string error = ownershipError ?? "The managed tool folder cannot be claimed.";
					UpdateStateAndNotify(item, state => state with
					{
						Pending = new PendingToolDeploymentInfo(true, error, deploymentInfo),
						LifecycleError = error,
					});
					return;
				}

				DirectoryReference toolDir = managedToolsRoot == null
					? GetToolDir(item.Id, deploymentInfo.Id)
					: ManagedToolStorage.GetDeploymentDirectory(managedToolsRoot, item.Id, deploymentInfo.Id);
				string deploymentRoot = managedToolsRoot ?? _toolsDir.FullName;
				if (!ManagedToolStorage.TryValidateDeploymentDirectory(deploymentRoot, item.Id, deploymentInfo.Id, out string? deploymentPathError))
				{
					string error = deploymentPathError ?? "The managed tool deployment path is unsafe.";
					UpdateStateAndNotify(item, state => state with
					{
						Pending = new PendingToolDeploymentInfo(true, error, deploymentInfo),
						LifecycleError = error,
					});
					return;
				}
				ThrowIfToolProcessRunning(currentBeforeUpdate?.Dir);
				ThrowIfToolProcessRunning(toolDir);

				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, $"Updating to {deployment.Version}", deploymentInfo) });
				DirectoryReference toolRootDir = DirectoryReference.Combine(new DirectoryReference(deploymentRoot), item.Id.ToString());
				DirectoryReference stagingDir = DirectoryReference.Combine(toolRootDir, $".{deploymentInfo.Id}.staging-{Guid.NewGuid():N}");
				DirectoryReference.CreateDirectory(stagingDir);
				try
				{
					failureStage = ToolboxTelemetryFailureStage.PayloadAcquisition;
					await deployment.ExtractAsync(stagingDir.ToDirectoryInfo(), cancellationToken);
					cancellationToken.ThrowIfCancellationRequested();
					failureStage = ToolboxTelemetryFailureStage.DeploymentApplication;
					if (DirectoryReference.Exists(toolDir))
					{
						DirectoryInfo existingDirectory = toolDir.ToDirectoryInfo();
						string deadDirectory = $"{toolDir.FullName}.{Guid.NewGuid():N}.dead";
						if (!TryRenameDir(existingDirectory, deadDirectory))
						{
							throw new IOException($"Unable to retire failed deployment directory '{toolDir.FullName}'.");
						}
						_requestCleanup();
					}
					promotionDirectory = toolRootDir;
					for (int retry = 0; ; retry++)
					{
						cancellationToken.ThrowIfCancellationRequested();
						try
						{
							Directory.Move(stagingDir.FullName, toolDir.FullName);
							break;
						}
						catch (Exception ex) when (OperatingSystem.IsWindows()
							&& ex is IOException or UnauthorizedAccessException
							&& (ex.HResult & 0xffff) is 5 or 32 or 33
							&& retry < 4)
						{
							if (retry == 0)
							{
								UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, "Retrying file access...", deploymentInfo) });
							}
							_logger.LogWarning(ex, "Retrying staging promotion for {ToolId} after a Windows file access error (retry {Retry} of 4)", item.Id, retry + 1);
							await Task.Delay(TimeSpan.FromMilliseconds(500), cancellationToken);
						}
					}
					promotionDirectory = null;
				}
				finally
				{
					if (DirectoryReference.Exists(stagingDir))
					{
						ForceDeleteDir(stagingDir.ToDirectoryInfo());
					}
				}

				ToolOperationResult operationResult = await InstallAsync(item, toolDir, deploymentInfo, operationContext, cancellationToken);
				operationResult = operationResult with { FailureStage = operationResult.Success ? null : ToolboxTelemetryFailureStage.DeploymentApplication };
				try
				{
					failureStage = ToolboxTelemetryFailureStage.StatePersistence;
					await SaveStateAsync(CancellationToken.None);
					failureStage = ToolboxTelemetryFailureStage.CleanupRequest;
					_requestCleanup();
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to complete deployment state at {FailureStage} for {ToolId}", failureStage, item.Id);
					RestoreAfterCommitFailure(item, previousState, deploymentInfo, operationResult.DurableMsiLifecycleIntent);
					ToolOperationResult failureResult = operationResult.Success
						? operationResult with { Success = false, ErrorKind = ClassifyErrorKind(ex), FailureStage = failureStage }
						: operationResult;
					RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), failureResult, usesCustomManagedRoot);
					return;
				}
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), operationResult, usesCustomManagedRoot);

				if (operationResult.Success && item._state.Current?.Config.RunCommand?.WorkspaceTool == true)
				{
					StartProjectContextPreparation(startRefresh: false);
				}
			}
			catch (OperationCanceledException)
			{
				_logger.LogInformation("Marketplace deployment cancelled");
				ToolOperationResult failureResult = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, failureStage);
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, $"Cancelled.", deploymentInfo) });
				try
				{
					failureStage = ToolboxTelemetryFailureStage.StatePersistence;
					await SaveStateAsync(CancellationToken.None);
					failureStage = ToolboxTelemetryFailureStage.CleanupRequest;
					_requestCleanup();
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to complete cancelled deployment at {FailureStage} for {ToolId}", failureStage, item.Id);
					RestoreAfterCommitFailure(item, previousState, deploymentInfo);
				}
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), failureResult, usesCustomManagedRoot);
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Error updating marketplace deployment: {Message}", ex.Message);
				ToolOperationResult failureResult = operationContext.GetFailure(ClassifyErrorKind(ex), ex is MsiLifecycleIntentWriteException ? ToolboxTelemetryFailureStage.StatePersistence : failureStage);
				string failureMessage = GetDeploymentFailureMessage(item._state.Name, ex);
				if (promotionDirectory != null)
				{
					failureMessage = $"Couldn't finish preparing {item._state.Name}. {failureMessage}\nTool folder: {promotionDirectory.FullName}";
				}
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, failureMessage, deploymentInfo, ShowLogLink: true) });
				bool requestCleanup = ex is not MsiLifecycleIntentWriteException;
				try
				{
					failureStage = ToolboxTelemetryFailureStage.StatePersistence;
					await SaveStateAsync(CancellationToken.None);
					if (requestCleanup)
					{
						failureStage = ToolboxTelemetryFailureStage.CleanupRequest;
						_requestCleanup();
					}
				}
				catch (Exception saveException)
				{
					_logger.LogWarning(saveException, "Unable to complete failed deployment at {FailureStage} for {ToolId}", failureStage, item.Id);
					RestoreAfterCommitFailure(item, previousState, deploymentInfo);
				}
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), failureResult, usesCustomManagedRoot);
			}
			finally
			{
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			}
		}

		async Task UninstallDeploymentAsync(Item item, ToolDeploymentInfo deploymentInfo, bool usesCustomManagedRoot, CancellationToken cancellationToken)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			ItemState previousState = GetItemStateSnapshot(item);
			CurrentToolDeploymentInfo? current = previousState.Current;
			bool isMsi = previousState.IsManifestMsi || (_isWindows() && IsLegacyMsi(previousState));
			ToolboxTelemetryInstallKind installKind = current == null ? ToolboxTelemetryInstallKind.Unknown : GetInstallKind(item, current.Config, isMsi, isInPlaceUpdate: false, isUninstall: true);
			bool requiresElevation = previousState.CurrentMsiRequiresElevation || current?.Config.RequiresElevation == true;
			ToolOperationContext operationContext = new ToolOperationContext { InstallKind = installKind, RequiresElevation = requiresElevation };
			ToolboxTelemetryFailureStage failureStage = ToolboxTelemetryFailureStage.DeploymentApplication;
			ToolOperationResult? operationResult = null;
			try
			{
				ToolUninstallResult uninstallResult = await UninstallWithResultAsync(item, operationContext, cancellationToken);
				if (uninstallResult.Success)
				{
					try
					{
						failureStage = ToolboxTelemetryFailureStage.StatePersistence;
						await SaveStateAsync(CancellationToken.None);
						failureStage = ToolboxTelemetryFailureStage.CleanupRequest;
						_requestCleanup();
						operationResult = new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, uninstallResult.ExitCode, installKind, requiresElevation, uninstallResult.MsiProcessStarted);
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Unable to complete uninstall at {FailureStage} for {ToolId}", failureStage, item.Id);
						RestoreAfterCommitFailure(item, previousState, deploymentInfo, uninstallResult.DurableMsiLifecycleIntent);
						operationResult = new ToolOperationResult(false, ClassifyErrorKind(ex), uninstallResult.ExitCode, installKind, requiresElevation, uninstallResult.MsiProcessStarted, FailureStage: failureStage);
					}
				}
				else
				{
					ToolboxTelemetryErrorKind errorKind = uninstallResult.ErrorKind == ToolboxTelemetryErrorKind.Unknown
						? (isMsi ? ToolboxTelemetryErrorKind.MsiFailed : ToolboxTelemetryErrorKind.ProcessFailed)
						: uninstallResult.ErrorKind;
					operationResult = new ToolOperationResult(false, errorKind, uninstallResult.ExitCode, installKind, requiresElevation, uninstallResult.MsiProcessStarted, FailureStage: ToolboxTelemetryFailureStage.DeploymentApplication);
				}
			}
			catch (OperationCanceledException)
			{
				_logger.LogInformation("Deployment cancelled");
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, $"Cancelled.", deploymentInfo) });
				operationResult = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, failureStage);
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Error updating deployment: {Message}", ex.Message);
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, GetDeploymentFailureMessage(item._state.Name, ex), deploymentInfo, ShowLogLink: true) });
				operationResult = operationContext.GetFailure(ClassifyErrorKind(ex), ex is MsiLifecycleIntentWriteException ? ToolboxTelemetryFailureStage.StatePersistence : failureStage);
			}
			finally
			{
				if (operationResult != null)
				{
					RecordToolOperation(item, deploymentInfo, isUpdate: false, GetElapsedMilliseconds(stopwatch), operationResult, usesCustomManagedRoot, ToolboxTelemetryEventNames.ToolUninstallCompleted);
					_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
				}
			}
		}

		void RestoreAfterCommitFailure(Item item, ItemState previousState, ToolDeploymentInfo deploymentInfo, MsiLifecycleIntent? durableMsiLifecycleIntent = null)
		{
			PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "The deployment state could not be saved.", deploymentInfo);
			UpdateStateAndNotify(item, state =>
			{
				if (state.MsiLifecycleIntent != null && !ReferenceEquals(state.MsiLifecycleIntent, durableMsiLifecycleIntent))
				{
					return state;
				}
				if (!Equals(state.LatestMarketplace, previousState.LatestMarketplace)
					|| !Equals(state.MarketplaceSource, previousState.MarketplaceSource))
				{
					return state with { Pending = pending, LifecycleError = "The deployment state could not be saved." };
				}
				MsiLifecycleIntent? msiLifecycleIntent = state.MsiLifecycleIntent ?? durableMsiLifecycleIntent;
				return previousState with { Pending = pending, LifecycleError = "The deployment state could not be saved.", MsiLifecycleIntent = msiLifecycleIntent };
			});
		}

		async Task<ToolOperationResult> InstallAsync(Item item, DirectoryReference toolDir, ToolDeploymentInfo deploymentInfo, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			ItemState stateBeforeInstall = GetItemStateSnapshot(item);
			ToolConfig toolConfig = LoadToolConfig(toolDir, deploymentInfo.Version);
			MsiInstallerDeclaration? manifestInstaller = LoadManifestMsiInstaller(toolDir);
			if (manifestInstaller != null)
			{
				manifestInstaller = manifestInstaller with { Config = toolConfig };
			}
			ToolCommand? updateCommand = toolConfig.UpdateCommand;
			string? legacyMsiProductId = stateBeforeInstall.MsiProductId;
			bool isLegacyMsi = _isWindows() && !String.IsNullOrEmpty(legacyMsiProductId);
			bool isInPlaceUpdate = stateBeforeInstall.Current != null
				&& stateBeforeInstall.Current.Id != deploymentInfo.Id
				&& stateBeforeInstall.CurrentMsiProductCode == null
				&& String.IsNullOrEmpty(legacyMsiProductId)
				&& manifestInstaller == null
				&& updateCommand != null;
			ToolboxTelemetryInstallKind installKind = GetInstallKind(item, toolConfig, manifestInstaller != null || isLegacyMsi, isInPlaceUpdate);
			operationContext.InstallKind = installKind;
			operationContext.RequiresElevation = toolConfig.RequiresElevation;
			bool hasCurrentManifestMsi = stateBeforeInstall.Current != null && stateBeforeInstall.IsManifestMsi;
			if (stateBeforeInstall.Current != null && hasCurrentManifestMsi != (manifestInstaller != null))
			{
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Remove the current version before changing the installer type.", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, null, installKind, toolConfig.RequiresElevation);
			}
			if (manifestInstaller != null)
			{
				return await InstallManifestMsiAsync(item, toolDir, deploymentInfo, manifestInstaller, installKind, operationContext, cancellationToken);
			}

			int? exitCode = null;
			bool installerProcessStarted = false;
			FileReference? legacyMsiFile = null;
			MsiProductInstance? installedLegacyInstance = null;

			if (!isInPlaceUpdate
				&& toolConfig.InstallCommand == null
				&& isLegacyMsi)
			{
				string expectedProductCode = legacyMsiProductId ?? throw new InvalidOperationException("Legacy MSI ProductCode was not captured before installation.");
				legacyMsiFile = DirectoryReference.EnumerateFiles(toolDir, "*.msi").FirstOrDefault();
				if (legacyMsiFile == null)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "MSI file not found", deploymentInfo);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.MissingFile, null, installKind, toolConfig.RequiresElevation);
				}
				if (!_msiPackageIdentityReader(legacyMsiFile, out MsiPackageIdentityInfo? packageIdentity)
					|| packageIdentity == null
					|| !String.Equals(packageIdentity.ProductCode, expectedProductCode, StringComparison.Ordinal))
				{
					throw new InvalidDataException($"MSI package '{legacyMsiFile.FullName}' does not match declared ProductCode '{expectedProductCode}'.");
				}
			}

			if (isInPlaceUpdate && updateCommand != null)
			{
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "Running update actions...", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });

				cancellationToken.ThrowIfCancellationRequested();
				exitCode = await RunCommandAsync(item.Id.ToString(), updateCommand, toolDir.FullName,
					toolConfig.RequiresElevation, toolConfig.Hidden, CancellationToken.None);
				operationContext.ExitCode = exitCode;
				installerProcessStarted = true;
				if (exitCode != 0)
				{
					pending = new PendingToolDeploymentInfo(true, $"Update failed ({exitCode}).", deploymentInfo, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
			}
			else
			{
				ToolUninstallResult uninstallResult = await UninstallInternalAsync(item, operationContext, cancellationToken);
				if (!uninstallResult.Success)
				{
					ToolboxTelemetryErrorKind errorKind = uninstallResult.ErrorKind == ToolboxTelemetryErrorKind.Unknown
						? (isLegacyMsi ? ToolboxTelemetryErrorKind.MsiFailed : ToolboxTelemetryErrorKind.ProcessFailed)
						: uninstallResult.ErrorKind;
					return new ToolOperationResult(false, errorKind, uninstallResult.ExitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: uninstallResult.MsiProcessStarted);
				}
				installerProcessStarted |= uninstallResult.MsiProcessStarted;
				operationContext.ExitCode = null;
			}

			if (!isInPlaceUpdate && toolConfig.InstallCommand != null)
			{
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "Running install actions...", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });

				exitCode = await RunCommandAsync(item.Id.ToString(), toolConfig.InstallCommand, toolDir.FullName, 
					toolConfig.RequiresElevation, toolConfig.Hidden, cancellationToken);
				operationContext.ExitCode = exitCode;
				if (exitCode != 0)
				{
					pending = new PendingToolDeploymentInfo(true, $"Installation failed ({exitCode})", deploymentInfo, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
			}
			else if (isLegacyMsi)
			{
				string expectedProductCode = legacyMsiProductId ?? throw new InvalidOperationException("Legacy MSI ProductCode was not captured before installation.");
				FileReference msiFile = legacyMsiFile ?? throw new InvalidOperationException("Legacy MSI package validation did not run before installation.");
				await PersistMsiInstallIntentAsync(item, deploymentInfo, expectedProductCode, null);

				PendingToolDeploymentInfo waiting = new PendingToolDeploymentInfo(false, "Waiting to install...", deploymentInfo);
				PendingToolDeploymentInfo running = new PendingToolDeploymentInfo(false, "Running installer...", deploymentInfo);
				ProcessStartInfo startInfo = CreateMsiProcessStartInfo(toolDir.FullName, new[] { "/I", msiFile.FullName, "/norestart" }, toolConfig.RequiresElevation, toolConfig.Hidden);
				MsiProcessResult result = await RunMsiCommandWithSemaphoreAsync(item, waiting, running, startInfo, operationContext, cancellationToken);
				exitCode = result.ExitCode;
				installerProcessStarted |= result.ProcessStarted;
				if (!result.ProcessStarted)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, result.Cancelled ? "Installation cancelled." : "Installer could not start.", deploymentInfo, ShowLogLink: result.Failure != null);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
				if (!result.TerminalExitObserved || result.Failure != null)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installer failed before its terminal result could be used.", deploymentInfo, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
				if (result.Cancelled)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installation cancelled.", deploymentInfo);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.Cancelled, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
				MsiProductResolution installedProduct = ResolveMsiProductSafely(expectedProductCode, null, stateBeforeInstall.CurrentMsiInstallContext, stateBeforeInstall.CurrentMsiUserSid);
				if (exitCode != 0 || installedProduct.Status != MsiProductResolutionStatus.Installed || installedProduct.Instance == null)
				{
					if (installedProduct.Status == MsiProductResolutionStatus.Ambiguous
						|| installedProduct.Status == MsiProductResolutionStatus.Advertised
						|| installedProduct.Status == MsiProductResolutionStatus.QueryFailed)
					{
						SetMsiLifecycleBlocked(item, "The MSI registration could not be confirmed.");
					}
					UpdateStateAndNotify(item, state => state with { Pending = null });
					return new ToolOperationResult(false, GetMsiFailureKind(exitCode), exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
				installedLegacyInstance = installedProduct.Instance;
			}

			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentInfo.Id, deploymentInfo.Version, toolDir, toolConfig);
			MsiLifecycleIntent? durableMsiLifecycleIntent = item._state.MsiLifecycleIntent;
			UpdateStateAndNotify(item, state => state with
			{
				Pending = null,
				Current = current,
				CurrentMsiProductCode = installedLegacyInstance?.ProductCode,
				CurrentMsiUpgradeCode = null,
				CurrentMsiInstallContext = installedLegacyInstance?.Context,
				CurrentMsiUserSid = installedLegacyInstance?.UserSid,
				CurrentMsiManualInstall = false,
				CurrentMsiRequiresElevation = false,
				ObservedVersion = null,
				MsiLifecycleIntent = null,
				MsiLifecycleBlocked = false,
				LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
				IsManifestMsi = false,
			});
			return new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted, DurableMsiLifecycleIntent: durableMsiLifecycleIntent);
		}

		static MsiInstallerDeclaration? LoadManifestMsiInstaller(DirectoryReference toolDir)
		{
			FileReference rootManifest = FileReference.Combine(toolDir, "Toolbox.json");
			if (FileReference.Exists(rootManifest))
			{
				return MsiInstallerManifest.LoadIfPresent(rootManifest, toolDir);
			}

			FileReference incomingManifest = FileReference.Combine(toolDir, "Toolbox.json.incoming");
			MsiInstallerDeclaration? incomingInstaller = MsiInstallerManifest.LoadIfPresent(incomingManifest, toolDir);
			if (incomingInstaller != null)
			{
				throw new InvalidDataException($"MSI installer declaration in incoming manifest '{incomingManifest.FullName}' cannot be activated before the root manifest is present.");
			}

			return null;
		}

		async Task<ToolOperationResult> InstallManifestMsiAsync(Item item, DirectoryReference toolDir, ToolDeploymentInfo deploymentInfo, MsiInstallerDeclaration declaration, ToolboxTelemetryInstallKind installKind, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			if (!_isWindows())
			{
				throw new PlatformNotSupportedException("MSI installer declarations require Windows.");
			}

			if (!_msiPackageIdentityReader(declaration.PackageFile, out MsiPackageIdentityInfo? packageIdentity)
				|| packageIdentity == null
				|| !String.Equals(packageIdentity.ProductCode, declaration.ProductCode, StringComparison.Ordinal)
				|| (declaration.UpgradeCode != null && !String.Equals(packageIdentity.UpgradeCode, declaration.UpgradeCode, StringComparison.Ordinal)))
			{
				throw new InvalidDataException($"MSI package '{declaration.PackageFile.FullName}' does not match declared ProductCode '{declaration.ProductCode}'.");
			}
			if (declaration.Config.InstalledVersion?.WindowsMsiProductVersion == true
				&& (!MsiProductVersion.IsValid(packageIdentity.ProductVersion)
					|| !String.Equals(packageIdentity.ProductVersion, deploymentInfo.Version, StringComparison.Ordinal)))
			{
				throw new InvalidDataException($"MSI package '{declaration.PackageFile.FullName}' ProductVersion does not match marketplace version '{deploymentInfo.Version}'.");
			}
			await PersistMsiInstallIntentAsync(item, deploymentInfo, declaration.ProductCode, declaration.UpgradeCode);
			PendingToolDeploymentInfo waiting = new PendingToolDeploymentInfo(false, "Waiting to install...", deploymentInfo);
			PendingToolDeploymentInfo running = new PendingToolDeploymentInfo(false, "Running installer...", deploymentInfo);
			ProcessStartInfo startInfo = CreateMsiProcessStartInfo(toolDir.FullName, new[] { "/I", declaration.PackageFile.FullName, "/norestart" }, declaration.Config.RequiresElevation, declaration.Config.Hidden);
			MsiProcessResult result = await RunMsiCommandWithSemaphoreAsync(item, waiting, running, startInfo, operationContext, cancellationToken);

			if (!result.ProcessStarted)
			{
				if (!result.Cancelled)
				{
					ReconcileFailedManifestMsiUpdate(item);
				}
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, result.Cancelled ? "Installation cancelled." : "Installer could not start.", deploymentInfo, ShowLogLink: result.Failure != null);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, result.ExitCode, installKind, declaration.Config.RequiresElevation);
			}
			if (!result.TerminalExitObserved || result.Failure != null)
			{
				if (result.TerminalExitObserved)
				{
					ReconcileFailedManifestMsiUpdate(item);
				}
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installer failed before its terminal result could be used.", deploymentInfo, ShowLogLink: true);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, result.ExitCode, installKind, declaration.Config.RequiresElevation, InstallerProcessStarted: result.ProcessStarted);
			}
			if (result.Cancelled)
			{
				ReconcileFailedManifestMsiUpdate(item);
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installation cancelled.", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, ToolboxTelemetryErrorKind.Cancelled, result.ExitCode, installKind, declaration.Config.RequiresElevation, InstallerProcessStarted: result.ProcessStarted);
			}
			MsiProductResolution installedProduct = ResolveMsiProductSafely(declaration.ProductCode, declaration.UpgradeCode, null, null);
			if (result.ExitCode != 0
				|| installedProduct.Status != MsiProductResolutionStatus.Installed
				|| installedProduct.Instance == null
				|| !String.Equals(installedProduct.Instance.ProductCode, declaration.ProductCode, StringComparison.Ordinal))
			{
				ReconcileFailedManifestMsiUpdate(item);
				if (installedProduct.Status == MsiProductResolutionStatus.Ambiguous
					|| installedProduct.Status == MsiProductResolutionStatus.Advertised
					|| installedProduct.Status == MsiProductResolutionStatus.QueryFailed)
				{
					SetMsiLifecycleBlocked(item, "The MSI registration could not be confirmed.");
				}
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Installation failed ({result.ExitCode}).", deploymentInfo, ShowLogLink: true);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, GetMsiFailureKind(result.ExitCode), result.ExitCode, installKind, declaration.Config.RequiresElevation, InstallerProcessStarted: result.ProcessStarted);
			}

			MsiProductInstance installedInstance = installedProduct.Instance;
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentInfo.Id, deploymentInfo.Version, toolDir, declaration.Config);
			MsiLifecycleIntent? durableMsiLifecycleIntent = item._state.MsiLifecycleIntent;
			UpdateStateAndNotify(item, state => state with
			{
				Pending = null,
				Current = current,
				CurrentMsiProductCode = installedInstance.ProductCode,
				CurrentMsiUpgradeCode = declaration.UpgradeCode,
				CurrentMsiInstallContext = installedInstance.Context,
				CurrentMsiUserSid = installedInstance.UserSid,
				CurrentMsiManualInstall = declaration.Config.ManualInstall,
				CurrentMsiRequiresElevation = declaration.Config.RequiresElevation,
				ObservedVersion = null,
				MsiLifecycleIntent = null,
				MsiLifecycleBlocked = false,
				LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
				IsManifestMsi = true,
				HasValidManifestMsiPolicy = true,
			});
			return new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, result.ExitCode, installKind, declaration.Config.RequiresElevation, InstallerProcessStarted: result.ProcessStarted, DurableMsiLifecycleIntent: durableMsiLifecycleIntent);
		}

		async Task PersistMsiInstallIntentAsync(Item item, ToolDeploymentInfo deploymentInfo, string expectedProductCode, string? upgradeCode)
		{
			ItemState state = GetItemStateSnapshot(item);
			MsiLifecycleOperation operation = state.Current == null ? MsiLifecycleOperation.Install : MsiLifecycleOperation.Update;
			string? previousProductCode = operation == MsiLifecycleOperation.Update
				? state.CurrentMsiProductCode ?? state.MsiProductId
				: null;
			MsiInstallContext? intendedInstallContext = operation == MsiLifecycleOperation.Update
				? state.CurrentMsiInstallContext
				: null;
			string? intendedUserSid = operation == MsiLifecycleOperation.Update
				? state.CurrentMsiUserSid
				: null;
			MsiLifecycleIntent intent = new MsiLifecycleIntent(
				operation,
				state.ManagedToolsRoot ?? _toolsDir.FullName,
				deploymentInfo.Id,
				deploymentInfo.Version,
				expectedProductCode,
				previousProductCode,
				upgradeCode,
				intendedInstallContext,
				intendedUserSid);
			await PersistMsiLifecycleIntentAsync(item, intent);
		}

		async Task PersistMsiUninstallIntentAsync(Item item, CurrentToolDeploymentInfo current, string expectedProductCode, string? upgradeCode)
		{
			ItemState state = GetItemStateSnapshot(item);
			MsiLifecycleIntent intent = new MsiLifecycleIntent(
				MsiLifecycleOperation.Uninstall,
				state.ManagedToolsRoot ?? _toolsDir.FullName,
				current.Id,
				current.Version,
				expectedProductCode,
				state.CurrentMsiProductCode ?? expectedProductCode,
				upgradeCode,
				state.CurrentMsiInstallContext,
				state.CurrentMsiUserSid);
			await PersistMsiLifecycleIntentAsync(item, intent);
		}

		async Task PersistMsiLifecycleIntentAsync(Item item, MsiLifecycleIntent intent)
		{
			ItemState stateBeforeIntent = UpdateStateAndNotify(item, state => state with { MsiLifecycleIntent = intent });
			try
			{
				await SaveStateAsync(CancellationToken.None);
			}
			catch (Exception ex)
			{
				UpdateStateAndNotify(item, state => ReferenceEquals(state.MsiLifecycleIntent, intent)
					? state with { MsiLifecycleIntent = stateBeforeIntent.MsiLifecycleIntent }
					: state);
				throw new MsiLifecycleIntentWriteException(ex);
			}
		}

		async Task ClearUnstartedMsiLifecycleIntentAsync(Item item)
		{
			MsiLifecycleIntent? intent = GetItemStateSnapshot(item).MsiLifecycleIntent;
			if (intent == null)
			{
				return;
			}

			UpdateStateAndNotify(item, state => ReferenceEquals(state.MsiLifecycleIntent, intent)
				? state with { MsiLifecycleIntent = null }
				: state);
			try
			{
				await SaveStateAsync(CancellationToken.None);
			}
			catch (Exception ex)
			{
				UpdateStateAndNotify(item, state => state.MsiLifecycleIntent == null
					? state with { MsiLifecycleIntent = intent }
					: state);
				throw new MsiLifecycleIntentWriteException(ex);
			}
		}

		void ReconcileFailedManifestMsiUpdate(Item item)
		{
			if (item._state.IsManifestMsi && _isWindows())
			{
				ResolveAndReconcileManifestMsiRegistration(item);
			}
		}

		void RecordToolOperation(Item item, ToolDeploymentInfo deploymentInfo, bool isUpdate, long durationMs, ToolOperationResult result, bool usesCustomManagedRoot, string? eventName = null)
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
				["usesCustomManagedRoot"] = usesCustomManagedRoot,
			};

			if (!result.Success && result.FailureStage.HasValue)
			{
				properties["failureStage"] = result.FailureStage.Value;
			}

			eventName ??= isUpdate ? ToolboxTelemetryEventNames.ToolUpdateCompleted : ToolboxTelemetryEventNames.ToolInstallCompleted;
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

		static ToolboxTelemetryInstallKind GetInstallKind(Item item, ToolConfig toolConfig, bool isMsi, bool isInPlaceUpdate, bool isUninstall = false)
		{
			if (item.Id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
			{
				return ToolboxTelemetryInstallKind.Local;
			}
			bool usesCommand = isUninstall ? toolConfig.UninstallCommand != null : toolConfig.InstallCommand != null || isInPlaceUpdate;
			if (usesCommand)
			{
				return ToolboxTelemetryInstallKind.Command;
			}
			if (isMsi)
			{
				return ToolboxTelemetryInstallKind.Msi;
			}

			return ToolboxTelemetryInstallKind.DownloadOnly;
		}

		static ToolboxTelemetryErrorKind GetMsiFailureKind(int? exitCode)
		{
			return exitCode == 1618 ? ToolboxTelemetryErrorKind.MsiBusy : ToolboxTelemetryErrorKind.MsiFailed;
		}

		MsiProductResolution ResolveMsiProduct(string productCode, string? upgradeCode, MsiInstallContext? context, string? userSid)
		{
			if (_msiProductRegistrationQuery != null)
			{
				if (!_msiProductRegistrationQuery(productCode) || !MsiProductCode.TryNormalize(productCode, out string normalizedProductCode))
				{
					return new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
				}
				MsiInstallContext resolvedContext = context ?? MsiInstallContext.Machine;
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(normalizedProductCode, resolvedContext, resolvedContext == MsiInstallContext.Machine ? null : userSid));
			}
			return MsiProductRegistration.Resolve(productCode, upgradeCode, context, userSid);
		}

		MsiProductResolution ResolveMsiProductSafely(string productCode, string? upgradeCode, MsiInstallContext? context, string? userSid)
		{
			try
			{
				return _msiProductResolver(productCode, upgradeCode, context, userSid);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to resolve MSI registration for ProductCode {ProductCode}", productCode);
				return new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null);
			}
		}

		void ReconcileManifestMsiRegistration(Item item)
		{
			string? productCode = item._state.CurrentMsiProductCode;
			if (!_isWindows()
				|| productCode == null
				|| Volatile.Read(ref _msiTerminalExitPoisoned) != 0
				|| (item._deploymentTask != null && !item._deploymentTask.IsCompleted))
			{
				return;
			}

			ResolveAndReconcileManifestMsiRegistration(item);
		}

		MsiProductResolution ResolveAndReconcileManifestMsiRegistration(Item item)
		{
			MsiProductResolution resolution = ResolveManifestMsiRegistration(item);
			ReconcileManifestMsiResolution(item, resolution, clearWhenNotInstalled: true);
			return resolution;
		}

		MsiProductResolution ResolveManifestMsiRegistration(Item item)
		{
			string productCode = item._state.CurrentMsiProductCode ?? throw new InvalidOperationException("Manifest MSI registration reconciliation requires a ProductCode.");
			return ResolveMsiProductSafely(productCode, item._state.CurrentMsiUpgradeCode, item._state.CurrentMsiInstallContext, item._state.CurrentMsiUserSid);
		}

		void ReconcileManifestMsiResolution(Item item, MsiProductResolution resolution, bool clearWhenNotInstalled)
		{
			if (resolution.Status == MsiProductResolutionStatus.NotInstalled)
			{
				if (clearWhenNotInstalled)
				{
					ClearManifestMsiState(item);
				}
			}
			else if (resolution.Status == MsiProductResolutionStatus.Installed && resolution.Instance != null)
			{
				MsiProductInstance instance = resolution.Instance;
				UpdateStateAndNotify(item, state =>
				{
					bool msiLifecycleBlocked = state.MsiLifecycleIntent != null;
					return state with
					{
						CurrentMsiProductCode = instance.ProductCode,
						CurrentMsiInstallContext = instance.Context,
						CurrentMsiUserSid = instance.UserSid,
						MsiLifecycleBlocked = msiLifecycleBlocked,
						LifecycleError = msiLifecycleBlocked ? state.LifecycleError : (state.MsiLifecycleBlocked ? null : state.LifecycleError),
					};
				});
			}
			else
			{
				SetMsiLifecycleBlocked(item, "The MSI registration could not be confirmed.");
			}
		}

		static bool IsLegacyMsi(ItemState state)
			=> !state.IsManifestMsi && !String.IsNullOrEmpty(state.MsiProductId);

		MsiProductResolution ResolveLegacyMsiRegistration(Item item)
		{
			if (!_isWindows())
			{
				return new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			}

			string productCode = item._state.MsiProductId ?? throw new InvalidOperationException("Legacy MSI registration requires a ProductCode.");
			return ResolveMsiProductSafely(productCode, null, item._state.CurrentMsiInstallContext, item._state.CurrentMsiUserSid);
		}

		void ReconcileLegacyMsiResolution(Item item, MsiProductResolution resolution, bool clearWhenNotInstalled)
		{
			if (resolution.Status == MsiProductResolutionStatus.NotInstalled)
			{
				if (clearWhenNotInstalled)
				{
					ClearLegacyMsiState(item);
				}
			}
			else if (resolution.Status == MsiProductResolutionStatus.Installed && resolution.Instance != null)
			{
				MsiProductInstance instance = resolution.Instance;
				UpdateStateAndNotify(item, state =>
				{
					bool msiLifecycleBlocked = state.MsiLifecycleIntent != null;
					return state with
					{
						CurrentMsiProductCode = instance.ProductCode,
						CurrentMsiUpgradeCode = null,
						CurrentMsiInstallContext = instance.Context,
						CurrentMsiUserSid = instance.UserSid,
						CurrentMsiManualInstall = false,
						CurrentMsiRequiresElevation = false,
						MsiLifecycleBlocked = msiLifecycleBlocked,
						LifecycleError = msiLifecycleBlocked ? state.LifecycleError : (state.MsiLifecycleBlocked ? null : state.LifecycleError),
						IsManifestMsi = false,
					};
				});
			}
			else
			{
				SetMsiLifecycleBlocked(item, "The MSI registration could not be confirmed.");
			}
		}

		async Task<ToolUninstallResult> UninstallWithResultAsync(Item item, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			ToolUninstallResult result = await UninstallInternalAsync(item, operationContext, cancellationToken);
			if (!result.Success)
			{
				return result;
			}

			MsiLifecycleIntent? durableMsiLifecycleIntent = item._state.MsiLifecycleIntent ?? result.DurableMsiLifecycleIntent;
			UpdateStateAndNotify(item, state => state with
			{
				Pending = null,
				Current = null,
				CurrentMsiProductCode = null,
				CurrentMsiUpgradeCode = null,
				CurrentMsiInstallContext = null,
				CurrentMsiUserSid = null,
				CurrentMsiManualInstall = false,
				CurrentMsiRequiresElevation = false,
				ObservedVersion = null,
				MsiLifecycleIntent = null,
				MsiLifecycleBlocked = false,
				LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
				IsManifestMsi = false,
				HasValidManifestMsiPolicy = false,
			});
			return result with { DurableMsiLifecycleIntent = durableMsiLifecycleIntent };
		}

		async Task<ToolUninstallResult> UninstallInternalAsync(Item item, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			CurrentToolDeploymentInfo? current = item._state.Current;
			bool msiProcessStarted = false;
			int? exitCode = null;
			if (current != null)
			{
				ThrowIfToolProcessRunning(current.Dir);
				if (item._state.IsManifestMsi)
				{
					return await UninstallManifestMsiAsync(item, current, operationContext, cancellationToken);
				}
				if (current.Config.UninstallCommand != null && (current.Dir != null || item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync))
				{
					PendingToolDeploymentInfo? pending = new PendingToolDeploymentInfo(false, $"Removing {current.Version}", null);
					UpdateStateAndNotify(item, state => state with { Pending = pending });

					exitCode = await RunCommandAsync(item.Id.ToString(), current.Config.UninstallCommand, current.Dir?.FullName ?? AppContext.BaseDirectory,
						current.Config.RequiresElevation, current.Config.Hidden, cancellationToken);
					operationContext.ExitCode = exitCode;
					if (exitCode != 0)
					{
						pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({exitCode}).", current);
						UpdateStateAndNotify(item, state => state with { Pending = pending, Current = current });
						return new ToolUninstallResult(false, ErrorKind: ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: exitCode);
					}
					UpdateStateAndNotify(item, state => state with { Current = null, ObservedVersion = null });
				}
				else if (_isWindows() && IsLegacyMsi(item._state))
				{
					MsiProductResolution preUninstallResolution = ResolveLegacyMsiRegistration(item);
					ReconcileLegacyMsiResolution(item, preUninstallResolution, clearWhenNotInstalled: false);
					if (preUninstallResolution.Status == MsiProductResolutionStatus.NotInstalled)
					{
						return new ToolUninstallResult(true, MsiProcessStarted: msiProcessStarted);
					}
					if (preUninstallResolution.Status != MsiProductResolutionStatus.Installed || preUninstallResolution.Instance == null)
					{
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.MsiFailed);
					}

					string productCode = preUninstallResolution.Instance.ProductCode;
					PendingToolDeploymentInfo waiting = new PendingToolDeploymentInfo(false, "Waiting to run installer...", current);
					PendingToolDeploymentInfo running = new PendingToolDeploymentInfo(false, "Running installer...", current);
					await PersistMsiUninstallIntentAsync(item, current, productCode, null);
					ProcessStartInfo startInfo = CreateMsiProcessStartInfo(Directory.GetCurrentDirectory(), new[] { "/x", $"{{{productCode}}}", "/norestart" }, current.Config.RequiresElevation, current.Config.Hidden);
					MsiProcessResult result = await RunMsiCommandWithSemaphoreAsync(item, waiting, running, startInfo, operationContext, cancellationToken);
					msiProcessStarted = result.ProcessStarted;
					exitCode = result.ExitCode;
					if (!result.ProcessStarted)
					{
						if (result.Cancelled)
						{
							UpdateStateAndNotify(item, state => state with { Pending = null });
						}
						else
						{
							PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall failed before the installer started.", current, ShowLogLink: result.Failure != null);
							UpdateStateAndNotify(item, state => state with { Pending = pending });
						}
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: exitCode);
					}
					if (!result.TerminalExitObserved || result.Failure != null)
					{
						PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall failed before its terminal result could be used.", current, ShowLogLink: true);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: exitCode);
					}
					MsiProductResolution postUninstallResolution = ResolveLegacyMsiRegistration(item);
					ReconcileLegacyMsiResolution(item, postUninstallResolution, clearWhenNotInstalled: false);
					if (postUninstallResolution.Status != MsiProductResolutionStatus.NotInstalled
						&& (postUninstallResolution.Status != MsiProductResolutionStatus.Installed || postUninstallResolution.Instance == null))
					{
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.MsiFailed, ExitCode: exitCode);
					}
					bool productIsRegistered = postUninstallResolution.Status == MsiProductResolutionStatus.Installed && postUninstallResolution.Instance != null;
					if (result.Cancelled)
					{
						PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall cancelled.", current);
						if (productIsRegistered)
						{
							UpdateStateAndNotify(item, state => state with { Pending = pending });
							return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.Cancelled, ExitCode: exitCode);
						}

						ClearLegacyMsiState(item);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						operationContext.PrimaryFailure = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, ToolboxTelemetryFailureStage.DeploymentApplication);
						await SaveStateAsync(CancellationToken.None);
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.Cancelled, ExitCode: exitCode);
					}
					if (result.ExitCode != 0 || productIsRegistered)
					{
						PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({result.ExitCode}).", current);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: GetMsiFailureKind(result.ExitCode), ExitCode: exitCode);
					}
				}
			}
			return new ToolUninstallResult(true, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.None, ExitCode: exitCode);
		}

		async Task<ToolUninstallResult> UninstallManifestMsiAsync(Item item, CurrentToolDeploymentInfo current, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			if (!_isWindows())
			{
				throw new PlatformNotSupportedException("MSI installer declarations require Windows.");
			}

			string productCode = item._state.CurrentMsiProductCode ?? throw new InvalidOperationException("Manifest MSI removal requires a persisted ProductCode.");
			PendingToolDeploymentInfo waiting = new PendingToolDeploymentInfo(false, "Waiting to run installer...", current);
			PendingToolDeploymentInfo running = new PendingToolDeploymentInfo(false, "Running installer...", current);
			if (!await _msiSemaphore.WaitAsync(0, cancellationToken))
			{
				Task waitForMsi = _msiSemaphore.WaitAsync(cancellationToken);
				UpdateStateAndNotify(item, state => state with { Pending = waiting });
				await waitForMsi;
			}

			try
			{
				ThrowIfMsiTerminalExitPoisoned();
				IReadOnlyList<string> dependentNames = GetCurrentDependentNames(item.Id);
				if (dependentNames.Count > 0)
				{
					_logger.LogWarning("Cannot uninstall '{ToolName}': required by {Dependents}", item.Id, String.Join(", ", dependentNames));
					UpdateStateAndNotify(item, state => state with { Pending = null });
					return new ToolUninstallResult(false, ErrorKind: ToolboxTelemetryErrorKind.DependencyBlocked);
				}
				MsiProductResolution preUninstallResolution = ResolveManifestMsiRegistration(item);
				ReconcileManifestMsiResolution(item, preUninstallResolution, clearWhenNotInstalled: false);
				if (preUninstallResolution.Status == MsiProductResolutionStatus.NotInstalled)
				{
					return new ToolUninstallResult(true, ErrorKind: ToolboxTelemetryErrorKind.None);
				}
				if (preUninstallResolution.Status != MsiProductResolutionStatus.Installed || preUninstallResolution.Instance == null)
				{
					return new ToolUninstallResult(false, ErrorKind: ToolboxTelemetryErrorKind.MsiFailed);
				}

				productCode = preUninstallResolution.Instance.ProductCode;
				ProcessStartInfo startInfo = CreateMsiProcessStartInfo(Directory.GetCurrentDirectory(), new[] { "/x", $"{{{productCode}}}", "/norestart" }, item._state.CurrentMsiRequiresElevation, current.Config.Hidden);
				await PersistMsiUninstallIntentAsync(item, current, productCode, item._state.CurrentMsiUpgradeCode);
				MsiProcessResult result = await RunMsiCommandWithSemaphoreHeldAsync(item, running, startInfo, operationContext, cancellationToken);
				if (!result.ProcessStarted)
				{
					if (result.Cancelled)
					{
						UpdateStateAndNotify(item, state => state with { Pending = null });
					}
					else
					{
						PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall failed before the installer started.", current, ShowLogLink: result.Failure != null);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
					}
					return new ToolUninstallResult(false, ErrorKind: result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: result.ExitCode);
				}
				if (!result.TerminalExitObserved || result.Failure != null)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall failed before its terminal result could be used.", current, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: result.ExitCode);
				}

				MsiProductResolution postUninstallResolution = ResolveManifestMsiRegistration(item);
				ReconcileManifestMsiResolution(item, postUninstallResolution, clearWhenNotInstalled: false);
				if (postUninstallResolution.Status != MsiProductResolutionStatus.NotInstalled
					&& (postUninstallResolution.Status != MsiProductResolutionStatus.Installed || postUninstallResolution.Instance == null))
				{
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.MsiFailed, ExitCode: result.ExitCode);
				}
				bool productIsRegistered = postUninstallResolution.Status == MsiProductResolutionStatus.Installed && postUninstallResolution.Instance != null;
				if (result.Cancelled)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall cancelled.", current);
					if (productIsRegistered)
					{
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.Cancelled, ExitCode: result.ExitCode);
					}

					ClearManifestMsiState(item);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					operationContext.PrimaryFailure = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, ToolboxTelemetryFailureStage.DeploymentApplication);
					await SaveStateAsync(CancellationToken.None);
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.Cancelled, ExitCode: result.ExitCode);
				}
				if (productIsRegistered)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({result.ExitCode}).", current);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: GetMsiFailureKind(result.ExitCode), ExitCode: result.ExitCode);
				}
				if (result.ExitCode != 0)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({result.ExitCode}).", current);
					ClearManifestMsiState(item);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					operationContext.PrimaryFailure = operationContext.GetFailure(GetMsiFailureKind(result.ExitCode), ToolboxTelemetryFailureStage.DeploymentApplication);
					await SaveStateAsync(CancellationToken.None);
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: GetMsiFailureKind(result.ExitCode), ExitCode: result.ExitCode);
				}

				return new ToolUninstallResult(true, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.None, ExitCode: result.ExitCode);
			}
			finally
			{
				_msiSemaphore.Release();
			}
		}

		void ClearManifestMsiState(Item item)
		{
			UpdateStateAndNotify(item, state => state with
			{
				Current = null,
				CurrentMsiProductCode = null,
				CurrentMsiUpgradeCode = null,
				CurrentMsiInstallContext = null,
				CurrentMsiUserSid = null,
				CurrentMsiManualInstall = false,
				CurrentMsiRequiresElevation = false,
				ObservedVersion = null,
				MsiLifecycleIntent = null,
				MsiLifecycleBlocked = false,
				LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
				IsManifestMsi = false,
			});
		}

		void ClearLegacyMsiState(Item item)
		{
			UpdateStateAndNotify(item, state => state with
			{
				Current = null,
				CurrentMsiProductCode = null,
				CurrentMsiUpgradeCode = null,
				CurrentMsiInstallContext = null,
				CurrentMsiUserSid = null,
				CurrentMsiManualInstall = false,
				CurrentMsiRequiresElevation = false,
				ObservedVersion = null,
				MsiLifecycleIntent = null,
				MsiLifecycleBlocked = false,
				LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
				IsManifestMsi = false,
			});
		}

		ProcessStartInfo CreateMsiProcessStartInfo(string workingDirectory, IReadOnlyList<string> arguments, bool elevateProcess, bool hidden)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo
			{
				FileName = _msiExecutablePath(),
				WorkingDirectory = workingDirectory,
				CreateNoWindow = true,
			};
			foreach (string argument in arguments)
			{
				startInfo.ArgumentList.Add(argument);
			}

			if (hidden)
			{
				startInfo.WindowStyle = ProcessWindowStyle.Hidden;
			}

			if (elevateProcess)
			{
				startInfo.UseShellExecute = true;
				startInfo.Verb = "runas";
			}
			else
			{
				startInfo.UseShellExecute = false;
				startInfo.RedirectStandardOutput = true;
				startInfo.RedirectStandardError = true;
			}

			return startInfo;
		}

		async Task<MsiProcessResult> RunMsiCommandWithSemaphoreAsync(Item item, PendingToolDeploymentInfo waiting, PendingToolDeploymentInfo running, ProcessStartInfo startInfo, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			bool semaphoreHeld = false;
			try
			{
				if (!await _msiSemaphore.WaitAsync(0, cancellationToken))
				{
					UpdateStateAndNotify(item, state => state with { Pending = waiting });
					await _msiSemaphore.WaitAsync(cancellationToken);
				}
				semaphoreHeld = true;

				try
				{
					ThrowIfMsiTerminalExitPoisoned();
				}
				catch (Exception ex)
				{
					operationContext.PrimaryFailure = operationContext.GetFailure(ClassifyErrorKind(ex), ToolboxTelemetryFailureStage.DeploymentApplication);
					await ClearUnstartedMsiLifecycleIntentAsync(item);
					throw;
				}
				return await RunMsiCommandWithSemaphoreHeldAsync(item, running, startInfo, operationContext, cancellationToken);
			}
			catch (OperationCanceledException) when (!semaphoreHeld)
			{
				operationContext.PrimaryFailure = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, ToolboxTelemetryFailureStage.DeploymentApplication);
				await ClearUnstartedMsiLifecycleIntentAsync(item);
				throw;
			}
			finally
			{
				if (semaphoreHeld)
				{
					_msiSemaphore.Release();
				}
			}
		}

		void ThrowIfMsiTerminalExitPoisoned()
		{
			if (Volatile.Read(ref _msiTerminalExitPoisoned) != 0)
			{
				throw new InvalidOperationException("A previous MSI process started but its terminal exit could not be observed. Restart Toolbox before starting another MSI operation.");
			}
		}

		async Task<MsiProcessResult> RunMsiCommandWithSemaphoreHeldAsync(Item item, PendingToolDeploymentInfo running, ProcessStartInfo startInfo, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			UpdateStateAndNotify(item, state => state with { Pending = running });
			MsiProcessResult result = await _msiCommandRunner(item.Id.ToString(), startInfo, cancellationToken);
			operationContext.ExitCode = result.ExitCode;
			operationContext.InstallerProcessStarted |= result.ProcessStarted;
			if (!result.ProcessStarted)
			{
				operationContext.PrimaryFailure = operationContext.GetFailure(result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, ToolboxTelemetryFailureStage.DeploymentApplication);
				await ClearUnstartedMsiLifecycleIntentAsync(item);
			}
			if (result.ProcessStarted && !result.TerminalExitObserved)
			{
				Volatile.Write(ref _msiTerminalExitPoisoned, 1);
			}
			return result;
		}

		async Task<MsiProcessResult> RunMsiCommandAsync(string toolName, ProcessStartInfo startInfo, CancellationToken cancellationToken)
		{
			List<string> arguments = startInfo.ArgumentList.ToList();
			_logger.LogInformation("{ToolName}> Running {FileName} {Arguments}", toolName, CommandLineArguments.Quote(startInfo.FileName), CommandLineArguments.Join(arguments));

			using Process process = new Process();
			process.StartInfo = startInfo;
			DataReceivedEventHandler? onDataReceived = null;
			if (!startInfo.UseShellExecute)
			{
				onDataReceived = (sender, args) =>
				{
					if (args.Data != null)
					{
						_logger.LogInformation("{ToolName}> {Line}", toolName, args.Data);
					}
				};
				process.OutputDataReceived += onDataReceived;
				process.ErrorDataReceived += onDataReceived;
			}
			else
			{
				_logger.LogInformation("MSI install runs as an elevated process. To read process output, check the installer's own logging mechanism.");
			}

			try
			{
				bool StartProcess()
					=> process.Start();

				async Task WaitForExitAsync()
				{
					if (!startInfo.UseShellExecute)
					{
						process.BeginOutputReadLine();
						process.BeginErrorReadLine();
					}
					await process.WaitForExitAsync(CancellationToken.None);
				}

				MsiProcessResult result = await MsiInvocation.RunProcessAsync(cancellationToken, StartProcess, WaitForExitAsync, process.WaitForExit, () => process.ExitCode);
				if (result.ExitCode != null)
				{
					_logger.LogInformation("{ToolName}> Exit code {ExitCode}", toolName, result.ExitCode);
				}
				return result;
			}
			finally
			{
				if (onDataReceived != null)
				{
					process.OutputDataReceived -= onDataReceived;
					process.ErrorDataReceived -= onDataReceived;
				}
			}
		}

		async Task<int> RunCommandAsync(string toolName, ToolCommand command, string workingDir, bool elevateProcess, bool hidden, CancellationToken cancellationToken)
		{
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			properties.Add("ToolDir", workingDir);

			List<string> argumentList = command.Arguments?.ConvertAll(x => StringUtils.ExpandProperties(x, properties)) ?? new List<string>();
			string arguments = CommandLineArguments.Join(argumentList);

			string effectiveWorkingDir = workingDir;
			if (!String.IsNullOrEmpty(command.WorkingDirectory))
			{
				string expandedWorkingDir = StringUtils.ExpandProperties(command.WorkingDirectory, properties);
				effectiveWorkingDir = ToolCommand.ResolveWorkingDirectory(workingDir, expandedWorkingDir);
			}

			string expandedFileName = StringUtils.ExpandProperties(command.FileName, properties);
			string fileName = ToolCommand.ResolveExecutablePath(workingDir, effectiveWorkingDir, expandedFileName);
			DirectoryReference workingDirRef = new DirectoryReference(effectiveWorkingDir);
			
			_logger.LogInformation("{ToolName}> Running {FileName} {Arguments}", toolName, CommandLineArguments.Quote(fileName), arguments);

			IAwaitableLaunchBlock launch;
			if (elevateProcess)
			{
				// Elevation goes through ShellExecute (runas), which cannot redirect output so this branch captures nothing.
				_logger.LogInformation("{ToolName}> Tool install runs as an elevated process. To read process output, check the installer's own logging mechanism.", toolName);
				launch = new ElevatedLaunch(fileName, argumentList, workingDirRef, hidden ? ProcessWindowStyle.Hidden : ProcessWindowStyle.Normal);
			}
			else
			{
				launch = new CapturedLaunch(fileName, argumentList, workingDirRef)
				{
					Output = new MergedOutputBlock(line => _logger.LogInformation("{ToolName}> {Line}", toolName, line)),
					WindowStyle = hidden ? ProcessWindowStyle.Hidden : ProcessWindowStyle.Normal,
				};
			}

			await using IAwaitableProcessHandle handle = _processRunner.Start(launch);
			int exitCode = await handle.WaitForExitAsync(cancellationToken);
			_logger.LogInformation("{ToolName}> Exit code {ExitCode}", toolName, exitCode);

			return exitCode;
		}

		ItemState GetItemStateSnapshot(Item item)
		{
			lock (_workerThreadLockObject)
			{
				return item._state;
			}
		}

		ItemState UpdateStateAndNotify(Item item, Func<ItemState, ItemState> update)
		{
			ItemState prevState;
			ItemState newState;
			lock (_workerThreadLockObject)
			{
				bool wasUnavailableAndUninstalled = IsUnavailableAndUninstalled(item);
				prevState = item._state;
				item._state = update(item._state);
				newState = item._state;
				if (wasUnavailableAndUninstalled != IsUnavailableAndUninstalled(item))
				{
					_items = new Dictionary<ToolId, Item>(_items);
				}

				string prevMessage = GetItemStateMessage(prevState);
				string nextMessage = GetItemStateMessage(newState);
				if (!String.Equals(prevMessage, nextMessage, StringComparison.Ordinal))
				{
					_logger.LogInformation("{ToolName}> {State}", item.Id, nextMessage);
				}
			}
			PostMainThreadUpdate();
			return prevState;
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

		internal bool CleanupOnce()
		{
			List<(ToolId Id, ItemState State)> items;
			lock (_workerThreadLockObject)
			{
				items = _items.Values.Select(item => (item.Id, item._state)).ToList();
			}

			bool result = true;
			foreach ((ToolId _, ItemState state) in items)
			{
				if (IsMsiLifecycleBlocked(state))
				{
					result = false;
					continue;
				}
			}

			HashSet<string> roots = new HashSet<string>(ProjectContextPath.Comparer) { _toolsDir.FullName };
			string? configuredRoot = _generalSettings?.Current.ManagedToolsRoot;
			if (!String.IsNullOrWhiteSpace(configuredRoot) && ManagedToolStorage.TryNormalizeRoot(configuredRoot, out string normalizedGlobalRoot, out string? _))
			{
				roots.Add(normalizedGlobalRoot);
			}
			foreach ((ToolId _, ItemState state) in items)
			{
				if (state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
					&& !String.IsNullOrWhiteSpace(state.ManagedToolsRoot)
					&& ManagedToolStorage.TryNormalizeRoot(state.ManagedToolsRoot, out string normalizedRoot, out string? _))
				{
					roots.Add(normalizedRoot);
				}
			}

			foreach (string root in roots)
			{
				ManagedToolRootStatus rootStatus = _managedToolRootProbe(root);
				if (rootStatus.Availability == ManagedToolRootAvailability.Inaccessible)
				{
					result = false;
					continue;
				}
				if (rootStatus.Availability != ManagedToolRootAvailability.Available || rootStatus.NormalizedRoot == null)
				{
					continue;
				}

				foreach ((ToolId id, ItemState state) in items)
				{
					if (IsMsiLifecycleBlocked(state))
					{
						result = false;
						continue;
					}
					if (state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
					{
						// Leave UGS installations and legacy synthetic folders untouched.
						continue;
					}
					string retainedRoot = String.IsNullOrWhiteSpace(state.ManagedToolsRoot) ? _toolsDir.FullName : state.ManagedToolsRoot;
					if (ManagedToolStorage.TryNormalizeRoot(retainedRoot, out string normalizedRetainedRoot, out string? _)
						&& ManagedToolStorage.IsSamePath(normalizedRetainedRoot, rootStatus.NormalizedRoot))
					{
						result &= CleanupKnownToolDirectory(rootStatus.NormalizedRoot, id, requireMarker: true);
					}
				}
			}
			return result;
		}

		bool CleanupKnownToolDirectory(string root, ToolId toolId, bool requireMarker)
		{
			string toolPath = ManagedToolStorage.GetToolDirectory(root, toolId).FullName;
			if (_managedToolPathProbe(toolPath) == ManagedToolRootAvailability.Missing)
			{
				return true;
			}
			if (_managedToolPathProbe(toolPath) != ManagedToolRootAvailability.Available || ManagedToolStorage.IsReparsePoint(toolPath))
			{
				return false;
			}
			if (requireMarker && !ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _))
			{
				return true;
			}

			List<DirectoryInfo> deletedDirectories = new List<DirectoryInfo>();
			try
			{
				List<DirectoryInfo> deploymentDirectories = new DirectoryInfo(toolPath).EnumerateDirectories().ToList();
				foreach (DirectoryInfo deploymentDirectory in deploymentDirectories.Where(directory => directory.Name.EndsWith(".dead", StringComparison.OrdinalIgnoreCase)))
				{
					if (!requireMarker && !ManagedToolStorage.IsCanonicalDeploymentDirectoryName(deploymentDirectory.Name))
					{
						continue;
					}
					if (!ManagedToolStorage.TryValidateDirectoryTree(deploymentDirectory.FullName, out string? _))
					{
						return false;
					}
					if (!ForceDeleteDir(deploymentDirectory))
					{
						return false;
					}
				}
				lock (_workerThreadLockObject)
				{
					if (!_items.TryGetValue(toolId, out Item? item))
					{
						return true;
					}
					ItemState liveState = item._state;
					string retainedRoot = String.IsNullOrWhiteSpace(liveState.ManagedToolsRoot) ? _toolsDir.FullName : liveState.ManagedToolsRoot;
					if (!ManagedToolStorage.TryNormalizeRoot(retainedRoot, out string normalizedRetainedRoot, out string? _)
						|| !ManagedToolStorage.IsSamePath(normalizedRetainedRoot, root))
					{
						return true;
					}

					foreach (DirectoryInfo deploymentDirectory in deploymentDirectories.Where(directory => !directory.Name.EndsWith(".dead", StringComparison.OrdinalIgnoreCase)))
					{
						if (!requireMarker && !ManagedToolStorage.IsCanonicalDeploymentDirectoryName(deploymentDirectory.Name))
						{
							continue;
						}
						if (!ManagedToolStorage.TryValidateDirectoryTree(deploymentDirectory.FullName, out string? _))
						{
							return false;
						}
						bool isCurrent = liveState.Current != null && String.Equals(deploymentDirectory.Name, liveState.Current.Id.ToString(), StringComparison.Ordinal);
						bool isActivePending = liveState.Pending is { Failed: false, Deployment: not null }
							&& (String.Equals(deploymentDirectory.Name, liveState.Pending.Deployment.Id.ToString(), StringComparison.Ordinal)
								|| deploymentDirectory.Name.StartsWith($".{liveState.Pending.Deployment.Id}.staging-", StringComparison.Ordinal));
						bool isActiveMsiIntent = liveState.MsiLifecycleIntent is MsiLifecycleIntent intent
							&& ManagedToolStorage.TryNormalizeRoot(intent.ManagedStagingRoot, out string normalizedIntentRoot, out string? _)
							&& ManagedToolStorage.IsSamePath(normalizedIntentRoot, root)
							&& String.Equals(deploymentDirectory.Name, intent.DeploymentId.ToString(), StringComparison.Ordinal);
						if (isCurrent || isActivePending || isActiveMsiIntent)
						{
							continue;
						}
						string deadPath = deploymentDirectory.FullName + ".dead";
						if (!TryRenameDir(deploymentDirectory, deadPath))
						{
							return false;
						}
						deletedDirectories.Add(new DirectoryInfo(deadPath));
					}
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Unable to enumerate managed tool directory {ToolDirectory}", toolPath);
				return false;
			}

			bool result = true;
			foreach (DirectoryInfo directory in deletedDirectories)
			{
				result &= ForceDeleteDir(directory);
			}
			bool removeEmptyToolDirectory = false;
			if (result && requireMarker)
			{
				lock (_workerThreadLockObject)
				{
					if (!_items.TryGetValue(toolId, out Item? item))
					{
						return true;
					}
					ItemState liveState = item._state;
					string retainedRoot = String.IsNullOrWhiteSpace(liveState.ManagedToolsRoot) ? _toolsDir.FullName : liveState.ManagedToolsRoot;
					if (liveState.Current != null
						|| liveState.Pending is { Failed: false }
						|| !ManagedToolStorage.TryNormalizeRoot(retainedRoot, out string normalizedRetainedRoot, out string? _)
						|| !ManagedToolStorage.IsSamePath(normalizedRetainedRoot, root)
						|| !ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _))
					{
						return result;
					}

					try
					{
						removeEmptyToolDirectory = IsMarkerOnlyOwnedToolDirectory(root, toolId, toolPath);
					}
					catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
					{
						_logger.LogWarning(ex, "Unable to remove empty managed tool directory {ToolDirectory}", toolPath);
						return false;
					}
				}
			}
			if (removeEmptyToolDirectory)
			{
				try
				{
					if (IsMarkerOnlyOwnedToolDirectory(root, toolId, toolPath))
					{
						File.Delete(Path.Combine(toolPath, ManagedToolStorage.MarkerFileName));
						result &= TryDeleteDir(new DirectoryInfo(toolPath));
					}
				}
				catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to remove empty managed tool directory {ToolDirectory}", toolPath);
					return false;
				}
			}
			return result;
		}

		static bool IsMarkerOnlyOwnedToolDirectory(string root, ToolId toolId, string toolPath)
		{
			if (!ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _))
			{
				return false;
			}
			FileSystemInfo[] entries = new DirectoryInfo(toolPath).EnumerateFileSystemInfos().ToArray();
			return entries.Length == 1 && String.Equals(entries[0].Name, ManagedToolStorage.MarkerFileName, StringComparison.Ordinal);
		}

		void CleanupOrphanedStagingDirectories(IEnumerable<string?> managedRoots)
		{
			HashSet<string> roots = new HashSet<string>(ProjectContextPath.Comparer) { _toolsDir.FullName };
			string? configuredRoot = _generalSettings?.Current.ManagedToolsRoot;
			if (!String.IsNullOrWhiteSpace(configuredRoot) && ManagedToolStorage.TryNormalizeRoot(configuredRoot, out string normalizedConfiguredRoot, out string? _))
			{
				roots.Add(normalizedConfiguredRoot);
			}
			foreach (string? managedRoot in managedRoots)
			{
				if (!String.IsNullOrWhiteSpace(managedRoot) && ManagedToolStorage.TryNormalizeRoot(managedRoot, out string normalizedManagedRoot, out string? _))
				{
					roots.Add(normalizedManagedRoot);
				}
			}

			foreach (string root in roots)
			{
				DirectoryInfo toolsDirectory = new DirectoryInfo(root);
				if (!toolsDirectory.Exists || !ManagedToolStorage.TryValidateDirectoryTree(root, out string? _))
				{
					continue;
				}

				try
				{
					foreach (DirectoryInfo toolDirectory in toolsDirectory.EnumerateDirectories())
					{
						if (ManagedToolStorage.IsReparsePoint(toolDirectory.FullName))
						{
							continue;
						}
						if (!ManagedToolStorage.IsSamePath(root, _toolsDir.FullName))
						{
							ToolId toolId;
							try
							{
								toolId = new ToolId(toolDirectory.Name);
							}
							catch (ArgumentException)
							{
								continue;
							}
							if (!ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _))
							{
								continue;
							}
						}
						foreach (DirectoryInfo stagingDirectory in toolDirectory.EnumerateDirectories())
						{
							if (!ManagedToolStorage.TryValidateDirectoryTree(stagingDirectory.FullName, out string? _))
							{
								continue;
							}
							string name = stagingDirectory.Name;
							int marker = name.IndexOf(".staging-", StringComparison.Ordinal);
							if (name.StartsWith(".", StringComparison.Ordinal)
								&& marker > 1
								&& marker == 25
								&& BinaryId.TryParse(name[1..marker], out _)
								&& Guid.TryParseExact(name[(marker + 9)..], "N", out _))
							{
								string deadDirectory = $"{stagingDirectory.FullName}.{Guid.NewGuid():N}.dead";
								if (TryRenameDir(stagingDirectory, deadDirectory))
								{
									ForceDeleteDir(new DirectoryInfo(deadDirectory));
								}
							}
						}
					}
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to enumerate orphaned staging directories: {Message}", ex.Message);
				}
			}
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
				Task updateTask;
				TaskCompletionSource<ToolCatalogRefreshResult>[] refreshRequests;
				lock (_lifecycleLockObject)
				{
					updateTask = _updateEvent.Task;
					refreshRequests = _refreshRequests.ToArray();
				}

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
						(ToolCatalogRefreshSummary refreshSummary, ToolCatalogRefreshResult result) = await PollForUpdatesOnceAsync(cancellationSource.Token);
						_initialRefreshCompletion.TrySetResult(refreshSummary);
						CompleteRefreshRequests(updateTask, refreshRequests, result, cancellationToken);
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
						CompleteRefreshRequests(updateTask, refreshRequests, ToolCatalogRefreshResult.Failed, cancellationToken);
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

		void CompleteRefreshRequests(Task updateTask, IReadOnlyList<TaskCompletionSource<ToolCatalogRefreshResult>> requests, ToolCatalogRefreshResult result, CancellationToken cancellationToken)
		{
			lock (_lifecycleLockObject)
			{
				// A new request may supersede a poll before its cancellation continuation executes.
				if (updateTask.IsCompleted || cancellationToken.IsCancellationRequested || _stopTask != null)
				{
					return;
				}
				foreach (TaskCompletionSource<ToolCatalogRefreshResult> completion in requests)
				{
					completion.TrySetResult(result);
				}
			}
		}

		async Task<(ToolCatalogRefreshSummary Summary, ToolCatalogRefreshResult Result)> PollForUpdatesOnceAsync(CancellationToken cancellationToken)
		{
			List<MarketplaceTool> marketplaceTools = new List<MarketplaceTool>();
			HashSet<ToolSourceInfo> prunableSources = new HashSet<ToolSourceInfo>();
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
					if (pollResult.Source != null && pollResult.IsAuthoritative)
					{
						prunableSources.Add(pollResult.Source);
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

			SetMarketplaceTools(marketplaceTools, prunableSources, prunableSourceKinds);
			InjectLocalTools();
			bool initialRefreshCompleted = _initialRefreshCompletion.Task.IsCompleted;
			if (!initialRefreshCompleted && HasInstalledWorkspaceTool() && !HasWorkspaceProfileSnapshotForInstalledWorkspaceTools())
			{
				ReplayWorkspaceProfilesFromCachedSnapshot(cancellationToken);
			}
			await SaveStateAsync(cancellationToken);
			ToolCatalogRefreshSummary refreshSummary = ToolCatalogRefreshSummary.Create(_marketplaces.Count, successCount, failureCount, marketplaceTools.Count, firstErrorKind);
			_initialRefreshCompletion.TrySetResult(refreshSummary);
			ToolCatalogRefreshResult result = pollResults.Any(poll => poll.RefreshResult == ToolCatalogRefreshResult.AuthenticationRequired)
				? ToolCatalogRefreshResult.AuthenticationRequired
				: pollResults.Any(poll => poll.RefreshResult != ToolCatalogRefreshResult.Success)
					? ToolCatalogRefreshResult.Failed
					: _marketplaces.Any(marketplace => marketplace.IsConfigured) ? ToolCatalogRefreshResult.Success : ToolCatalogRefreshResult.Unavailable;
			return (refreshSummary, result);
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

		public Task RefreshWorkspaceProfilesAsync(CancellationToken cancellationToken)
			=> RefreshProjectContextsAsync(cancellationToken);

		async Task RefreshProjectContextsCoreAsync(bool showProfileLoading, CancellationToken cancellationToken)
		{
			bool trackProfileLoading;
			lock (_workerThreadLockObject)
			{
				trackProfileLoading = showProfileLoading || !_workspaceProfiles.Values.Any(profiles => profiles.Count > 0);
			}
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

				ProjectContextSnapshot cachedSnapshot = await _projectContextService.GetSnapshotAsync(cancellationToken);
				if (!String.Equals(cachedSnapshot.ConfigurationKey, WorkspaceSnapshot.ConfigurationKey, StringComparison.Ordinal))
				{
					ApplyProjectContextSnapshot(cachedSnapshot, "Loaded", cancellationToken, generation);
				}
				ProjectContextSnapshot snapshot = await _projectContextService.RefreshAsync(cancellationToken);
				ApplyProjectContextSnapshot(snapshot, "Discovered", cancellationToken, generation, preserveCachedProfilesOnIncomplete: true);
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
					MarkWorkspaceProfilesStale(generation, exposeRefreshStatus: true);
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
				NotifyWorkspaceProfileLoadingChanged();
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
			ToolSourceInfo? source = (marketplace as IToolMarketplaceSource)?.Source;
			ToolSourceKind? sourceKind = source == null ? GetToolSourceKind(marketplace) : null;
			Stopwatch stopwatch = Stopwatch.StartNew();
			if (!marketplace.IsConfigured)
			{
				RecordCatalogRefresh(marketplace, success: true, GetElapsedMilliseconds(stopwatch), 0, ToolboxTelemetryErrorKind.None, isAuthoritative: true);
				return new MarketplacePollResult(Array.Empty<MarketplaceTool>(), true, ToolboxTelemetryErrorKind.None, source, sourceKind, true, ToolCatalogRefreshResult.Success);
			}

			try
			{
				IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(cancellationToken);
				bool isAuthoritative = IsAuthoritativeResult(marketplace);
				ToolCatalogRefreshResult refreshResult = marketplace is IToolMarketplaceRefreshState refreshState
					? refreshState.LastRefreshResult : ToolCatalogRefreshResult.Success;
				RecordCatalogRefresh(marketplace, success: true, GetElapsedMilliseconds(stopwatch), tools.Count, ToolboxTelemetryErrorKind.None, isAuthoritative, tools);

				return new MarketplacePollResult(tools, true, ToolboxTelemetryErrorKind.None, source, sourceKind, isAuthoritative, refreshResult);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				ToolboxTelemetryErrorKind errorKind = ClassifyErrorKind(ex);
				_logger.LogWarning(ex, "Error polling marketplace: {Message}", ex.Message);
				RecordCatalogRefresh(marketplace, success: false, GetElapsedMilliseconds(stopwatch), 0, errorKind, isAuthoritative: false);
				ToolCatalogRefreshResult refreshResult = errorKind == ToolboxTelemetryErrorKind.Auth
					? ToolCatalogRefreshResult.AuthenticationRequired : ToolCatalogRefreshResult.Failed;
				return new MarketplacePollResult(Array.Empty<MarketplaceTool>(), false, errorKind, source, sourceKind, false, refreshResult);
			}
		}

		static bool IsAuthoritativeResult(IToolMarketplace marketplace)
			=> marketplace is IToolMarketplaceRefreshState refreshState ? refreshState.LastRefreshWasAuthoritative : true;

		void RecordCatalogRefresh(IToolMarketplace marketplace, bool success, long durationMs, int returnedToolCount, ToolboxTelemetryErrorKind errorKind, bool isAuthoritative, IReadOnlyList<MarketplaceTool>? tools = null)
		{
			ToolboxTelemetrySourceKind sourceKind = GetSourceKind(marketplace);
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["sourceKind"] = sourceKind,
				["sourceConfigured"] = marketplace.IsConfigured,
				["isAuthoritative"] = isAuthoritative,
				["success"] = success,
				["durationMs"] = durationMs,
				["returnedToolCount"] = returnedToolCount,
				["errorKind"] = errorKind,
			};
			if (sourceKind == ToolboxTelemetrySourceKind.UnrealGameSync && isAuthoritative && tools != null)
			{
				properties["installedToolCount"] = tools.Count(tool => tool.CurrentDeployment != null);
			}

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
			if (marketplace is IToolMarketplaceSource marketplaceSource)
			{
				return GetSourceKind(marketplaceSource.Source);
			}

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
				ToolSourceKind.External when String.Equals(source.Detail, "Roost", StringComparison.OrdinalIgnoreCase) => ToolboxTelemetrySourceKind.Roost,
				ToolSourceKind.External => ToolboxTelemetrySourceKind.External,
				_ => ToolboxTelemetrySourceKind.Unknown,
			};
		}

		internal static string GetDeploymentFailureMessage(string toolName, Exception exception)
		{
			for (Exception? current = exception; current != null; current = current.InnerException)
			{
				if (current is ToolProcessRunningException)
				{
					return $"A {toolName} process is still running. Close it and retry.";
				}
				if (current is UnauthorizedAccessException || (current is IOException && (current.HResult & 0xffff) == 5))
				{
					return $"Access to a tool file or folder was denied. Close {toolName} and apps using its files, then retry. If it persists, ask IT to check folder permissions or security software. Choose Show Log for details.";
				}
				if (current is IOException)
				{
					switch (current.HResult & 0xffff)
					{
						case 32:
						case 33:
							return $"Another process is using a required file or folder. Close {toolName} and apps using its files, then retry. If it persists, choose Show Log and ask IT to identify the process.";
						case 39:
						case 112:
							return "The disk is full. Free space on the affected drive, then retry. Choose Show Log to identify the path.";
						case 2:
						case 3:
							return "A required file or folder is missing or unavailable. Check the path in Show Log and make sure its drive or network location is available, then retry. If the file is still missing, share the log with support.";
					}
				}
			}

			return "The operation failed. Choose Show Log for details before retrying. If it keeps failing, share the log with support.";
		}

		internal static ToolboxTelemetryErrorKind ClassifyErrorKind(Exception ex)
		{
			if (ex is TimeoutException || ex is TaskCanceledException)
			{
				return ToolboxTelemetryErrorKind.Timeout;
			}
			if (ex is HttpRequestException httpException)
			{
				if (httpException.StatusCode is HttpStatusCode.Unauthorized or HttpStatusCode.Forbidden)
				{
					return ToolboxTelemetryErrorKind.Auth;
				}

				return ToolboxTelemetryErrorKind.Network;
			}
			if (ex is System.Security.Authentication.InvalidCredentialException)
			{
				return ToolboxTelemetryErrorKind.Auth;
			}
			if (ex is UnauthorizedAccessException)
			{
				return ToolboxTelemetryErrorKind.Permission;
			}
			if (ex is PlatformNotSupportedException)
			{
				return ToolboxTelemetryErrorKind.UnsupportedPlatform;
			}
			if (ex is FileNotFoundException or DirectoryNotFoundException)
			{
				return ToolboxTelemetryErrorKind.MissingFile;
			}
			if (ex is InvalidDataException or JsonException)
			{
				return ToolboxTelemetryErrorKind.InvalidManifest;
			}
			if (ex is IOException)
			{
				return ToolboxTelemetryErrorKind.Io;
			}
			if (ex is System.ComponentModel.Win32Exception win32Exception)
			{
				return win32Exception.NativeErrorCode switch
				{
					5 => ToolboxTelemetryErrorKind.Permission,
					740 => ToolboxTelemetryErrorKind.ElevationRequired,
					1618 => ToolboxTelemetryErrorKind.MsiBusy,
					_ => ToolboxTelemetryErrorKind.ProcessFailed,
				};
			}
			if (ex is ToolProcessRunningException)
			{
				return ToolboxTelemetryErrorKind.ProcessFailed;
			}
			if (ex is MsiLifecycleIntentWriteException && ex.InnerException != null)
			{
				return ClassifyErrorKind(ex.InnerException);
			}

			return ToolboxTelemetryErrorKind.Unknown;
		}

		internal void InjectLocalTools(IReadOnlyList<DirectoryReference>? localToolDirs = null)
		{
			localToolDirs ??= Program.LocalToolDirs;
			if (localToolDirs.Count == 0)
			{
				return;
			}

			lock (_workerThreadLockObject)
			{
				Dictionary<ToolId, Item> newItems = new Dictionary<ToolId, Item>(_items);
				foreach (DirectoryReference dir in localToolDirs)
				{
					ToolConfig config;
					try
					{
						config = LoadToolConfig(dir);
					}
					catch (InvalidDataException)
					{
						continue;
					}
					string name = dir.GetDirectoryName();
					if (!StringId.TryParse($"local-{name.ToUpperInvariant()}", out StringId stringId))
					{
						continue;
					}
					ToolId toolId = new ToolId(stringId);
					ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
					CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentId, "local", dir, config);
					ItemState state = new ItemState(name, $"Local tool ({dir.FullName})", null, current, null);

					if (newItems.TryGetValue(toolId, out Item? existing))
					{
						existing._state = state with { IsPinned = existing._state.IsPinned, PinOrder = existing._state.PinOrder };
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
			=> SetMarketplaceTools(marketplaceTools, null, prunableSourceKinds);

		internal void SetMarketplaceTools(IReadOnlyList<MarketplaceTool> marketplaceTools, IReadOnlySet<ToolSourceInfo> prunableSources)
			=> SetMarketplaceTools(marketplaceTools, prunableSources, null);

		void SetMarketplaceTools(IReadOnlyList<MarketplaceTool> marketplaceTools, IReadOnlySet<ToolSourceInfo>? prunableSources, IReadOnlySet<ToolSourceKind>? prunableSourceKinds)
		{
			lock (_workerThreadLockObject)
			{
				List<MarketplaceTool> selectedTools = new List<MarketplaceTool>();
				HashSet<ToolId> ambiguousToolIds = new HashSet<ToolId>();
				foreach (IGrouping<ToolId, MarketplaceTool> group in marketplaceTools.GroupBy(tool => tool.Id))
				{
					if (group.Count() == 1)
					{
						selectedTools.Add(group.First());
						continue;
					}

					List<MarketplaceTool> ownerCandidates;
					if (_items.TryGetValue(group.Key, out Item? existingItem)
						&& existingItem._state.Current != null
						&& existingItem._state.MarketplaceSource != null)
					{
						ownerCandidates = group.Where(tool => Equals(tool.Source, existingItem._state.MarketplaceSource)).ToList();
					}
					else
					{
						ownerCandidates = group.Where(tool => tool.CurrentDeployment != null && tool.CurrentDeployment.Config.Installer == null).ToList();
					}

					if (ownerCandidates.Count == 1)
					{
						selectedTools.Add(ownerCandidates[0]);
					}
					else
					{
						ambiguousToolIds.Add(group.Key);
					}
				}

				Dictionary<ToolId, string> toolIdToName = selectedTools.ToDictionary(tool => tool.Id, tool => tool.Name);
				Dictionary<ToolId, Item> newItems = new Dictionary<ToolId, Item>(_items);
				foreach (ToolId duplicateToolId in ambiguousToolIds)
				{
					_logger.LogWarning("Ignoring marketplace tool {ToolId} because more than one source returned that ID", duplicateToolId);
					_unavailableToolIds.Add(duplicateToolId);
					if (newItems.TryGetValue(duplicateToolId, out Item? duplicateItem))
					{
						duplicateItem._state = duplicateItem._state with { LatestMarketplace = null };
					}
				}

				HashSet<ToolId> marketplaceToolIds = selectedTools.Select(tool => tool.Id).ToHashSet();
				// Ambiguous installed tools are unavailable, but not absent from discovery.
				marketplaceToolIds.UnionWith(ambiguousToolIds);
				foreach (MarketplaceTool tool in selectedTools)
				{
					MarketplaceToolDeployment? latestDeployment = tool.LatestDeployment;
					_unavailableToolIds.Remove(tool.Id);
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
						// Old installed IDs also name their directories. Preserve them only
						// when the same live source proves this is the identical artifact.
						if (latestDeployment is { IsCached: false, MatchesLegacyId: not null }
							&& item._state.Current is { } installed
							&& tool.Source != null && Equals(tool.Source, item._state.MarketplaceSource)
							&& latestDeployment.Id != installed.Id
							&& String.Equals(latestDeployment.Version, installed.Version, StringComparison.Ordinal)
							&& latestDeployment.MatchesLegacyId(installed.Id))
						{
							latestDeployment = latestDeployment with { Id = installed.Id };
						}

						bool isUnrealGameSync = tool.Source?.Kind == ToolSourceKind.UnrealGameSync;
						string? msiProductId = isUnrealGameSync ? null : tool.MsiProductId;
						if (msiProductId == null && !item._state.IsManifestMsi && item._state.CurrentMsiProductCode != null)
						{
							msiProductId = item._state.MsiProductId;
						}
						string? managedToolsRoot = isUnrealGameSync ? null : item._state.ManagedToolsRoot;
						if (tool.Source != null && !isUnrealGameSync && managedToolsRoot == null && item._state.Current is { Dir: not null } current
							&& ManagedToolStorage.IsSamePath(GetToolDir(tool.Id, current.Id).FullName, current.Dir.FullName))
						{
							managedToolsRoot = _toolsDir.FullName;
						}
						item._state = item._state with
						{
							Name = tool.Name,
							Description = tool.Description,
							MsiProductId = msiProductId,
							LatestMarketplace = latestDeployment,
							MarketplaceSource = tool.Source,
							DependencyNames = depNames,
							DependencyIds = depIds,
							MarketplaceIcon = tool.IconData,
							ManagedToolsRoot = managedToolsRoot,
							CurrentMsiProductCode = isUnrealGameSync ? null : item._state.CurrentMsiProductCode,
							CurrentMsiUpgradeCode = isUnrealGameSync ? null : item._state.CurrentMsiUpgradeCode,
							CurrentMsiInstallContext = isUnrealGameSync ? null : item._state.CurrentMsiInstallContext,
							CurrentMsiUserSid = isUnrealGameSync ? null : item._state.CurrentMsiUserSid,
							CurrentMsiManualInstall = isUnrealGameSync ? false : item._state.CurrentMsiManualInstall,
							CurrentMsiRequiresElevation = isUnrealGameSync ? false : item._state.CurrentMsiRequiresElevation,
							ObservedVersion = isUnrealGameSync ? null : item._state.ObservedVersion,
							MsiLifecycleIntent = isUnrealGameSync ? null : item._state.MsiLifecycleIntent,
							MsiLifecycleBlocked = isUnrealGameSync ? false : item._state.MsiLifecycleBlocked,
							LifecycleError = isUnrealGameSync ? null : item._state.LifecycleError,
							IsManifestMsi = isUnrealGameSync ? false : item._state.IsManifestMsi,
						};
					}
					else
					{
						item = new Item(this, tool.Id, new ItemState(tool.Name, tool.Description, tool.MsiProductId, null, null, latestDeployment, tool.Source, DependencyNames: depNames, DependencyIds: depIds, MarketplaceIcon: tool.IconData));
						newItems[item.Id] = item;
					}

					// If the marketplace reports the tool is already installed externally and
					// the catalog doesn't have a current deployment, adopt the external state.
					if (item._state.Current == null && tool.CurrentDeployment != null && tool.CurrentDeployment.Config.Installer == null)
					{
						item._state = item._state with { Current = tool.CurrentDeployment };
					}

					if (item._state.IsManifestMsi
						&& item._state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync)
					{
						ReconcileManifestMsiRegistration(item);
					}
					else if (_isWindows() && item._state.Current != null && IsLegacyMsi(item._state))
					{
						MsiProductResolution resolution = ResolveLegacyMsiRegistration(item);
						ReconcileLegacyMsiResolution(item, resolution, clearWhenNotInstalled: true);
					}

					if (!IsMsiLifecycleBlocked(item._state))
					{
						item._state = item._state with { ObservedVersion = GetObservedVersion(item) };
					}
				}

				PruneMissingMarketplaceTools(newItems, marketplaceToolIds, prunableSources, prunableSourceKinds, pruneInstalledUgs: true);

				_items = newItems;

				if (_autoUpdate)
				{
					foreach (Item item in _items.Values)
					{
						if (item._state.Current != null && !IsMsiLifecycleBlocked(item._state))
						{
							bool canAutomaticallyUpdate = item._state.IsManifestMsi
								? _isWindows() && !item._state.CurrentMsiManualInstall
								: !item._state.Current.Config.ManualInstall && String.IsNullOrEmpty(item._state.MsiProductId);
							if (canAutomaticallyUpdate
								&& item._state.LatestMarketplace != null
								&& !item._state.LatestMarketplace.IsCached
								&& item._state.LatestMarketplace.Id != item._state.Current.Id
								&& !HasObservedLatestVersion(item._state))
							{
								UpdateMarketplaceDeployment(item, item._state.LatestMarketplace, isAutomaticUpdate: true);
							}
						}
					}
				}
			}
			PostMainThreadUpdate();
		}

		static bool HasObservedLatestVersion(ItemState state)
			=> state.ObservedVersion != null
				&& state.LatestMarketplace != null
				&& String.Equals(state.ObservedVersion, state.LatestMarketplace.Version, StringComparison.Ordinal);

		string? GetObservedVersion(Item item)
		{
			if (IsMsiLifecycleBlocked(item._state))
			{
				return null;
			}
			if (!_isWindows())
			{
				return null;
			}
			if (item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
			{
				return null;
			}

			CurrentToolDeploymentInfo? current = item._state.Current;
			if (current == null)
			{
				return null;
			}

			ToolInstalledVersionConfig? installedVersion = current.Config.InstalledVersion;
			void LogObservationFailure(Exception exception)
			{
				_logger.LogWarning(exception, "Unable to observe installed version for tool {ToolId}", item.Id);
			}
			return installedVersion switch
			{
				{ WindowsFileVersionPath: not null } => _peFileVersionReader == null
					? WindowsInstalledVersion.ReadPeFileVersion(current.Dir, installedVersion.WindowsFileVersionPath, LogObservationFailure)
					: WindowsInstalledVersion.ReadPeFileVersion(true, current.Dir, installedVersion.WindowsFileVersionPath, _peFileVersionReader, LogObservationFailure),
				{ WindowsArpDisplayVersion: not null } => WindowsInstalledVersion.ReadArpDisplayVersion(installedVersion.WindowsArpDisplayVersion, LogObservationFailure),
				{ WindowsMsiProductVersion: true } when item._state.CurrentMsiProductCode != null && item._state.CurrentMsiInstallContext.HasValue
					=> WindowsInstalledVersion.ReadMsiProductVersion(true, new MsiProductInstance(item._state.CurrentMsiProductCode, item._state.CurrentMsiInstallContext.Value, item._state.CurrentMsiUserSid), _msiProductVersionReader, LogObservationFailure),
				_ => null,
			};
		}

		bool PruneMissingMarketplaceTools(Dictionary<ToolId, Item> items, IReadOnlySet<ToolId> marketplaceToolIds, IReadOnlySet<ToolSourceInfo>? prunableSources, IReadOnlySet<ToolSourceKind>? prunableSourceKinds, bool pruneInstalledUgs = false)
		{
			if ((prunableSources == null || prunableSources.Count == 0)
				&& (prunableSourceKinds == null || prunableSourceKinds.Count == 0))
			{
				return false;
			}

			bool changed = false;
			foreach ((ToolId id, Item item) in items.ToArray())
			{
				ToolSourceInfo? source = item._state.MarketplaceSource;
				bool sourceIsPrunable = source != null
					&& ((prunableSources?.Contains(source) ?? false)
						|| (prunableSourceKinds?.Contains(source.Kind) ?? false));
				if (sourceIsPrunable && !marketplaceToolIds.Contains(id))
				{
					bool availabilityChanged = _unavailableToolIds.Add(id);
					// Only authoritative discovery may discard UGS-owned installed state. Disabling the source retains it.
					if ((item._state.Current == null || (pruneInstalledUgs && source?.Kind == ToolSourceKind.UnrealGameSync))
						&& item._state.ManagedToolsRoot == null
						&& item._state.MsiLifecycleIntent == null
						&& !item._state.MsiLifecycleBlocked
						&& (item._deploymentTask == null || item._deploymentTask.IsCompleted))
					{
						items.Remove(id);
						_unavailableToolIds.Remove(id);
						changed = true;
					}
					else if (item._state.LatestMarketplace != null)
					{
						item._state = item._state with { LatestMarketplace = null };
						changed = true;
					}
					else if (availabilityChanged)
					{
						changed = true;
					}
				}
			}
			return changed;
		}

		#endregion
	}
}
