// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Net.NetworkInformation;
using System.Runtime.ExceptionServices;
using System.Text.Json;
using EpicGames.Core;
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
	// Resolves a command's executable from the tool folder, its working directory, PATH and App Paths. Reads the file system and registry.
	internal delegate string ToolExecutableResolver(string workingDir, string effectiveWorkingDir, string fileName);

	partial class ToolCatalog : IToolCatalog, IToolCatalogRefreshState, IWorkspaceProfileLoading, IAsyncDisposable
	{
		sealed class MsiLifecycleIntentWriteException : Exception
		{
			public MsiLifecycleIntentWriteException(Exception innerException)
				: base("The MSI lifecycle intent could not be persisted.", innerException)
			{
			}
		}
		// The Toolbox UI shows these messages unchanged when a recovery action finds its target changed or still needed.
		internal sealed class InstallationChangedException() : InvalidOperationException("The installation changed. Refresh and try again.");
		internal sealed class ToolRequiredByException(IReadOnlyList<string> dependentNames)
			: InvalidOperationException($"This tool is required by {String.Join(", ", dependentNames)}. Remove those tools first, then try again.");

		// The Toolbox UI shows its own close-and-retry guidance for this exception.
		internal sealed class ToolProcessRunningException : Exception
		{
			public ToolProcessRunningException(int processId)
				: base($"A tool process with PID {processId} is still running.")
			{
			}
		}
		// The message is shown to users unchanged. Keep diagnostics in the log or the inner exception.
		sealed class InstallHandoffProbeException : Exception
		{
			public InstallHandoffProbeException(string message, Exception? innerException = null)
				: base(message, innerException)
			{
			}
		}
		// The message is shown to users unchanged.
		sealed class SharedManagedRootException : Exception
		{
			public SharedManagedRootException(string message)
				: base(message)
			{
			}
		}

		// Refused marks an expected policy refusal, which telemetry reports apart from failures.
		sealed record class ToolOperationResult(bool Success, ToolboxTelemetryErrorKind ErrorKind, int? ExitCode, ToolboxTelemetryInstallKind InstallKind, bool RequiresElevation, bool InstallerProcessStarted = false, MsiLifecycleIntent? DurableMsiLifecycleIntent = null, ToolboxTelemetryFailureStage? FailureStage = null, bool Refused = false, bool UninstallCommandSkipped = false);
		sealed class ToolOperationContext
		{
			public ToolRemovalSnapshot? ExpectedRemoval { get; init; }
			// An MCP request fails before it would start a Windows installer or an elevated process.
			public bool RequestedByMcp { get; init; }
			// Set only by the Toolbox UI action that removes a tool whose own uninstall command the msiexec rule refused. See RemoveWithoutUninstallCommandAsync.
			public bool SkipsRefusedUninstallCommand { get; init; }
			public ToolboxTelemetryInstallKind InstallKind { get; set; } = ToolboxTelemetryInstallKind.Unknown;
			public bool RequiresElevation { get; set; }
			public int? ExitCode { get; set; }
			public bool InstallerProcessStarted { get; set; }
			public ToolOperationResult? PrimaryFailure { get; set; }

			public ToolOperationResult GetFailure(ToolboxTelemetryErrorKind errorKind, ToolboxTelemetryFailureStage failureStage)
				=> PrimaryFailure ?? new ToolOperationResult(false, errorKind, ExitCode, InstallKind, RequiresElevation, InstallerProcessStarted, FailureStage: failureStage);
		}
		sealed record class ToolUninstallResult(bool Success, bool MsiProcessStarted = false, MsiLifecycleIntent? DurableMsiLifecycleIntent = null, ToolboxTelemetryErrorKind ErrorKind = ToolboxTelemetryErrorKind.Unknown, int? ExitCode = null);
		sealed record class MarketplacePollResult(IReadOnlyList<MarketplaceTool> Tools, bool Success, ToolboxTelemetryErrorKind ErrorKind, ToolSourceInfo? Source, ToolSourceKind? SourceKind, bool IsAuthoritative, ToolCatalogRefreshResult RefreshResult, IReadOnlyList<ToolMarketplaceException>? ToolFailures = null);
		sealed record class WorkspaceProfileSnapshotResult(
			IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> Profiles,
			IReadOnlyDictionary<ToolId, ToolLaunchProfileId> Identities,
			bool RequiresAuthoritativeRefresh);
		readonly List<IToolMarketplace> _marketplaces;
		readonly ILogger _logger;
		readonly IToolboxTelemetry _telemetry;
		readonly ToolboxSentry _sentry;
		internal ToolboxSentry.Operation? StartupTraceParent { get; set; }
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
		// Discovery can prune and recreate Item instances while cleanup is running.
		readonly Dictionary<ToolId, TaskCompletionSource> _toolCleanupCompletions = new Dictionary<ToolId, TaskCompletionSource>();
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
		readonly Func<MsiProductInstance, string?> _msiProductPackageCodeReader;
		readonly string? _ownedMsiStateDirectory;
		readonly MsiWindowsPredicate _isWindows;
		readonly MsiExecutablePathResolver _msiExecutablePath;
		readonly WindowsInstalledVersion.PeFileVersionReader? _peFileVersionReader;
		readonly ManagedToolRootProbe _managedToolRootProbe;
		readonly ManagedToolPathProbe _managedToolPathProbe;
		readonly ManagedToolWritableProbe _managedToolWritableProbe;
		readonly ToolProcessIdProbe _toolProcessIdProbe;
		readonly ToolExecutableResolver _resolveExecutablePath;
		readonly JsonConfig<GeneralSettings>? _generalSettings;
		readonly CancellationTokenSource _projectContextRefreshCancellationSource = new CancellationTokenSource();
		readonly object _lifecycleLockObject = new object();
		readonly List<TaskCompletionSource<ToolCatalogRefreshResult>> _refreshRequests = new List<TaskCompletionSource<ToolCatalogRefreshResult>>();
		// Guarded by _lifecycleLockObject. The next refresh pass consumes it.
		bool _mcpRefreshRequested;
		// Set by the refresh loop for the pass it runs. A pass requested through MCP does not start automatic updates.
		bool _refreshPassStartsAutomaticUpdates = true;
		readonly object _disposeLockObject = new object();
		readonly TaskCompletionSource<ToolCatalogRefreshSummary> _initialRefreshCompletion = new TaskCompletionSource<ToolCatalogRefreshSummary>(TaskCreationOptions.RunContinuationsAsynchronously);

		ProjectContextSnapshot _projectContextSnapshot = ProjectContextSnapshot.Empty;
		ProjectContextSnapshot _mainThreadProjectContextSnapshot = ProjectContextSnapshot.Empty;
		IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> _workspaceProfiles = new Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>>();
		IReadOnlyDictionary<ToolId, ToolLaunchProfileId> _workspaceProfileIdentities = new Dictionary<ToolId, ToolLaunchProfileId>();
		IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> _mainThreadWorkspaceProfiles;
		readonly Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> _mainThreadProfileCache = new Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>>();

		readonly SynchronizationContext? _mainThreadSynchronizationContext;

		IReadOnlyDictionary<ToolId, Item> _mainThreadItems;
		IReadOnlyList<IToolCatalogItem> _mainThreadItemList;
		IReadOnlyList<IToolCatalogItem> IToolCatalog.Items => _mainThreadItemList;

		IReadOnlyDictionary<ToolId, Item> _items;
		readonly HashSet<ToolId> _unavailableToolIds = new HashSet<ToolId>();
		// Failure types and tools already sent to Sentry this session, for failures reported once per tool and session. Guarded by itself.
		readonly HashSet<(Type, ToolId)> _reportedOncePerSession = new HashSet<(Type, ToolId)>();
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

		readonly Func<CurrentToolDeploymentInfo, CancellationToken, Task> _verifyUgsUninstall;
		readonly bool _verifiesUgsUninstallThroughMarketplace;

		bool _autoUpdate = true;
		bool _mainThreadAutoUpdate;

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
			get
			{
				lock (_workerThreadLockObject)
				{
					return _autoUpdate;
				}
			}
			set
			{
				lock (_workerThreadLockObject)
				{
					if (_autoUpdate == value)
					{
						return;
					}
					_autoUpdate = value;
				}
				PostMainThreadUpdate();
				_ = SaveStateInBackgroundAsync();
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
		public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			=> RequestUpdateCoreAsync(requestedByMcp: false, cancellationToken);

		/// <inheritdoc/>
		public Task<ToolCatalogRefreshResult> RequestUpdateFromMcpAsync(CancellationToken cancellationToken)
			=> RequestUpdateCoreAsync(requestedByMcp: true, cancellationToken);

		// A pass requested through MCP refreshes the catalog without starting automatic updates. The next timer pass still starts them.
		void RequestRefreshPass(bool requestedByMcp)
		{
			lock (_lifecycleLockObject)
			{
				_mcpRefreshRequested |= requestedByMcp;
				_updateEvent.Pulse();
			}
		}

		async Task<ToolCatalogRefreshResult> RequestUpdateCoreAsync(bool requestedByMcp, CancellationToken cancellationToken)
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
				_mcpRefreshRequested |= requestedByMcp;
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

		public ToolCatalog(IEnumerable<IToolMarketplace> marketplaces, ILogger<ToolCatalog> logger, IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, IToolLaunchSettingsService launchSettingsService, JsonConfig<GeneralSettings> generalSettings, IProcessRunner processRunner, ToolActivityStore activity, IProjectContextService? projectContextService = null, IWorkspaceProfileGenerator? profileGenerator = null, ToolboxSentry? sentry = null, ToolProcessSnapshot? processSnapshot = null, IExternalHostInstallAdapterResolver? externalHostAdapters = null, ToolUpdatesDeploySettings? toolUpdates = null)
			: this(marketplaces, logger, telemetry, telemetryEventBuilder, launchSettingsService, projectContextService, profileGenerator, GetConfigFile(), GetToolsDir(), generalSettings: generalSettings, processRunner: processRunner, sentry: sentry, activity: activity, processSnapshot: processSnapshot, externalHostAdapters: externalHostAdapters, toolUpdates: toolUpdates, isToolboxUpdatePending: Program.IsUpdatePending)
		{
		}

		internal ToolCatalog(IEnumerable<IToolMarketplace> marketplaces, ILogger<ToolCatalog> logger, IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, IToolLaunchSettingsService launchSettingsService, IProjectContextService? projectContextService, IWorkspaceProfileGenerator? profileGenerator, FileReference configFile, DirectoryReference toolsDir, Action? requestCleanup = null, CatalogStateWriter? stateWriter = null, MsiCommandRunner? msiCommandRunner = null, MsiPackageProductCodeReader? msiPackageProductCodeReader = null, MsiProductRegistrationQuery? msiProductRegistrationQuery = null, MsiWindowsPredicate? isWindows = null, MsiExecutablePathResolver? msiExecutablePath = null, ManagedToolRootProbe? managedToolRootProbe = null, ManagedToolPathProbe? managedToolPathProbe = null, JsonConfig<GeneralSettings>? generalSettings = null, ManagedToolWritableProbe? managedToolWritableProbe = null, WindowsInstalledVersion.PeFileVersionReader? peFileVersionReader = null, MsiPackageIdentityReader? msiPackageIdentityReader = null, MsiProductResolver? msiProductResolver = null, MsiProductVersionReader? msiProductVersionReader = null, ToolProcessIdProbe? toolProcessIdProbe = null, IProcessRunner? processRunner = null, ToolboxSentry? sentry = null, Func<MsiProductInstance, string?>? msiProductPackageCodeReader = null, string? ownedMsiStateDirectory = null, Func<CurrentToolDeploymentInfo, CancellationToken, Task>? ugsUninstallVerifier = null, Func<string, FileAttributes>? externalFileAttributesReader = null, WindowsInstalledVersion.PeFileVersionReader? peProductVersionReader = null, TimeSpan? externalObservationTimeout = null, Action<string, IReadOnlyDictionary<string, ToolLauncher>?>? prepareLaunchRegistration = null, Action<string, IReadOnlyDictionary<string, ToolLauncher>?>? completeLaunchRegistration = null, Action<string>? removeLaunchRegistration = null, ToolActivityStore? activity = null, ToolProcessSnapshot? processSnapshot = null, ToolRuntimeProbe? runtimeProbe = null, ToolExecutableResolver? executablePathResolver = null, IExternalHostInstallAdapterResolver? externalHostAdapters = null, ToolUpdatesDeploySettings? toolUpdates = null, Func<bool>? isToolboxUpdatePending = null, TimeProvider? externalObservationTimeProvider = null)
		{
			_marketplaces = marketplaces.ToList();
			_logger = logger;
			_telemetry = telemetry;
			_activity = activity;
			_sentry = sentry ?? ToolboxSentry.Disabled;
			_telemetryEventBuilder = telemetryEventBuilder;
			_launchSettingsService = launchSettingsService;
			_projectContextService = projectContextService;
			_profileGenerator = profileGenerator;
			_configFile = configFile;
			_toolsDir = toolsDir;
			_prepareLaunchRegistration = prepareLaunchRegistration ?? ((id, launchers) => ManagedToolLaunchRegistration.Prepare(LaunchDataDirectory, id, launchers, _configFile.FullName, _toolsDir.FullName));
			_completeLaunchRegistration = completeLaunchRegistration ?? ((id, launchers) => ManagedToolLaunchRegistration.Complete(LaunchDataDirectory, id, launchers, _configFile.FullName, _toolsDir.FullName));
			_removeLaunchRegistration = removeLaunchRegistration ?? (id => ManagedToolLaunchRegistration.RemoveOwned(LaunchDataDirectory, id));
			_processRunner = processRunner ?? new ProcessRunner();
			_externalHostAdapters = externalHostAdapters;
			_toolUpdates = toolUpdates ?? new ToolUpdatesDeploySettings();
			_isToolboxUpdatePending = isToolboxUpdatePending ?? (() => false);
			_verifyUgsUninstall = ugsUninstallVerifier ?? VerifyUgsUninstallAsync;
			_verifiesUgsUninstallThroughMarketplace = ugsUninstallVerifier == null;
			_updateEvent = new AsyncEvent();
			_updateTask = new BackgroundTask(UpdateAsync);
			_runtimeTask = new BackgroundTask(PollRuntimeStatusesAsync);
			_processSnapshot = processSnapshot ?? new ToolProcessSnapshot();
			_runtimeProbe = runtimeProbe;
			_cleanupEvent = new AsyncEvent();
			_cleanupTask = new BackgroundTask(CleanupAsync);
			_requestCleanup = requestCleanup ?? _cleanupEvent.Set;
			_stateWriter = stateWriter ?? ((file, data, cancellationToken) => WriteStateFileAsync(file, data, _logger, cancellationToken));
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
			_msiProductPackageCodeReader = msiProductPackageCodeReader ?? MsiProductRegistration.ReadPackageCode;
			_ownedMsiStateDirectory = ownedMsiStateDirectory;
			_isWindows = isWindows ?? OperatingSystem.IsWindows;
			_msiExecutablePath = msiExecutablePath ?? MsiInvocation.GetMsiExecPath;
			_peFileVersionReader = peFileVersionReader;
			_externalFileAttributesReader = externalFileAttributesReader ?? File.GetAttributes;
			_peProductVersionReader = peProductVersionReader ?? (path => FileVersionInfo.GetVersionInfo(path).ProductVersion);
			_externalObservationTimeout = externalObservationTimeout ?? TimeSpan.FromSeconds(3);
			_externalObservationTimeProvider = externalObservationTimeProvider ?? TimeProvider.System;
			_managedToolRootProbe = managedToolRootProbe ?? ManagedToolStorage.ProbeRoot;
			_managedToolPathProbe = managedToolPathProbe ?? ManagedToolStorage.ProbePath;
			_managedToolWritableProbe = managedToolWritableProbe ?? ProbeManagedToolWritable;
			_toolProcessIdProbe = toolProcessIdProbe ?? FindToolProcessId;
			_resolveExecutablePath = executablePathResolver ?? ToolCommand.ResolveExecutablePath;
			_generalSettings = generalSettings;
			_mainThreadSynchronizationContext = SynchronizationContext.Current;
			_msiSemaphore = new SemaphoreSlim(1);
			_stateWriteSemaphore = new SemaphoreSlim(1);

			Dictionary<ToolId, Item> loadedItems = LoadState();
			CleanupOrphanedStagingDirectories(loadedItems.Values.Select(item => item._state.ManagedToolsRoot),
				loadedItems.Values.Where(item => item._state.ToolOwnedIntegration != null || item._state.InvalidToolOwnedState != null).Select(item => item.Id).ToHashSet());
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
				updatedCollection = _mainThreadAutoUpdate != _autoUpdate;
				_mainThreadAutoUpdate = _autoUpdate;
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
					IReadOnlyList<IToolCatalogItem>? previousItemList = _mainThreadItemList;
					UpdateMainThreadItemsState();
					// Every marketplace poll replaces _items, so only a change to the visible list is a collection change.
					if (previousItemList == null || !previousItemList.SequenceEqual(_mainThreadItemList))
					{
						updatedCollection = true;
					}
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
						if (GetToolLaunchContext(item.Id, item._mainThreadState)?.Config.RunCommand?.GetWorkspaceTemplate() != null && !updatedItems.Contains(item))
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
			=> _unavailableToolIds.Contains(item.Id) && item._state.Current == null && item._state.Pending == null && item._state.LatestMarketplace == null && item._state.MsiLifecycleIntent == null && item._state.ToolOwnedIntegration == null && item._state.InvalidToolOwnedState == null;

		public void Start()
		{
			InjectLocalTools();
			if (_projectContextService != null)
			{
				_ = GetOrStartProjectContextInitialization();
			}

			BeginCatalogRefresh();
			_updateTask.Start();
			_runtimeTask.Start();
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
						_externalOperationsStopping = true;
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
			await _runtimeTask.StopAsync(CancellationToken.None);
			await DrainUpdatePreferenceSavesAsync();
			await StopExternalOperationsAsync();
			NetworkChange.NetworkAvailabilityChanged -= OnNetworkAvailabilityChanged;

			foreach (IToolMarketplace marketplace in _marketplaces)
			{
				marketplace.OnStateChanged -= OnMarketplaceChange;
			}
			await _updateTask.StopAsync(CancellationToken.None);
			CompleteCancelledRefresh();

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
				await _runtimeTask.DisposeAsync();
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
					_externalOperationsShutdown.Dispose();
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

		void OpenToolDirectory(Item item)
		{
			if (!TryGetToolLaunchContext(item, out ToolLaunchContext? context, out _) || context == null)
			{
				return;
			}

			try
			{
				_processRunner.Start(new ShellOpenLaunch(context.ApplicationDirectory.FullName));
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to open tool directory for {ToolId}: {Message}", item.Id, ex.Message);
			}
		}

		void CaptureOperationFailure(Exception exception, string operation, ToolId? toolId = null)
		{
			// A missing MSI hash is refused like other policy outcomes, but it can mean a source stopped supplying hashes.
			// A tool in use fails its automatic update on every refresh until it closes, and shows how often open tools block updates.
			// Report each once per tool and session so the signal is kept without one event per retry or automatic update.
			// A report without a tool cannot be matched to earlier ones, so it is always sent.
			if (exception is MsiPackageHashUnavailableException or ToolInUseException)
			{
				bool firstReport;
				lock (_reportedOncePerSession)
				{
					firstReport = toolId == null || _reportedOncePerSession.Add((exception.GetType(), toolId.Value));
				}
				if (firstReport)
				{
					_sentry.CaptureException(exception, operation);
				}
				return;
			}
			if (exception is not OperationCanceledException && exception is not ToolProcessRunningException && !IsExpectedRefusal(exception)
				&& ClassifyErrorKind(exception) is not (ToolboxTelemetryErrorKind.Auth or ToolboxTelemetryErrorKind.Network or ToolboxTelemetryErrorKind.Timeout))
			{
				_sentry.CaptureException(exception, operation);
			}
		}

		// A refusal is an expected outcome, so its span is not marked as an error.
		static void FailSentryOperation(ToolboxSentry.Operation? operation, Exception exception)
		{
			if (IsExpectedRefusal(exception))
			{
				operation?.SetOutcome("refused", Sentry.SpanStatus.FailedPrecondition);
			}
			else
			{
				operation?.Fail(exception, capture: false);
			}
		}

		void LogDeploymentFailure(Item item, ToolDeploymentInfo deploymentInfo, Exception exception, string errorMessage)
		{
			if (exception is McpInstallerRefusedException)
			{
				_logger.LogInformation("Refused an MCP request for {ToolId} version {Version}: {Message}", item.Id, deploymentInfo.Version, exception.Message);
			}
			else if (IsExpectedRefusal(exception))
			{
				_logger.LogWarning("Refused {ToolId} version {Version}: {Message}", item.Id, deploymentInfo.Version, exception.Message);
			}
			else
			{
				_logger.LogError(exception, "{ErrorMessage}: {Message}", errorMessage, exception.Message);
			}
		}

		static void CompleteSentryToolOperation(ToolboxSentry.Operation? operation, ToolOperationResult result)
		{
			operation?.SetOutcome(result.Success ? "success" : result.Refused ? "refused" : result.ErrorKind.ToString(), result.Success ? Sentry.SpanStatus.Ok
				: result.Refused ? Sentry.SpanStatus.FailedPrecondition
				: result.ErrorKind == ToolboxTelemetryErrorKind.Cancelled ? Sentry.SpanStatus.Cancelled : Sentry.SpanStatus.InternalError);
			operation?.SetTag("install.kind", result.InstallKind.ToString());
			if (result.FailureStage != null)
			{
				operation?.SetTag("failure.stage", result.FailureStage.Value.ToString());
			}
		}

		void RecordToolLaunch(Item item, CurrentToolDeploymentInfo? deploymentInfo, bool success, long durationMs, ToolboxTelemetryErrorKind errorKind, bool refused = false)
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
			if (refused)
			{
				properties["refused"] = true;
			}

			_telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.ToolLaunchHandoffCompleted, properties));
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
	}
}
