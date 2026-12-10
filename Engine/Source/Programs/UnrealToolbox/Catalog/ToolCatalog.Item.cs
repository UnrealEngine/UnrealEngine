// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		record class ItemState(string Name, string Description, string? MsiProductId, CurrentToolDeploymentInfo? Current, PendingToolDeploymentInfo? Pending, MarketplaceToolDeployment? LatestMarketplace = null, ToolSourceInfo? MarketplaceSource = null, bool IsPinned = false, int PinOrder = 0, IReadOnlyList<string>? DependencyNames = null, IReadOnlyList<ToolId>? DependencyIds = null, byte[]? MarketplaceIcon = null, string? CurrentMsiProductCode = null, bool CurrentMsiManualInstall = false, bool CurrentMsiRequiresElevation = false, string? ObservedVersion = null, string? ManagedToolsRoot = null, string? LifecycleError = null, string? CurrentMsiUpgradeCode = null, MsiInstallContext? CurrentMsiInstallContext = null, string? CurrentMsiUserSid = null, MsiLifecycleIntent? MsiLifecycleIntent = null, bool MsiLifecycleBlocked = false, bool IsManifestMsi = false, bool HasValidManifestMsiPolicy = false, PendingStateSave? SaveRecovery = null, bool IsSaving = false, bool CurrentMsiRequiresToolbox = false, ToolOwnedIntegration? ToolOwnedIntegration = null, bool LifecycleTransitionBlocked = false, ExternalToolObservation? ExternalObservation = null, bool ToolOwnedSourceAvailable = false, System.Text.Json.JsonElement? InvalidToolOwnedState = null, bool SourceIdentityUnverified = false, string? CurrentMsiPackageSha256 = null)
		{
			public ExternalToolOperation? ExternalOperation { get; init; }
			public bool ExternalProcessRunning { get; init; }
			public bool PostInstallPending { get; init; }
			public bool? AutoUpdateOverride { get; init; }
			public RuntimeObservation? RuntimeObservation { get; init; }
			// Transient source diagnostics never enter persisted installation state.
			public string? MarketplaceRefreshError { get; init; }
			// Not persisted. See RememberRefusal.
			public ToolDeploymentId? McpRefusedDeploymentId { get; init; }
			public ToolDeploymentId? RefusedDeploymentId { get; init; }
			// Not persisted. See UpdateMarketplaceDeploymentAsync.
			public ToolDeploymentId? FailedDeploymentId { get; init; }
			// Not persisted. See RememberRejectedRetainedMsiPackage.
			public MsiLifecycleIntent? RejectedRetainedMsiIntent { get; init; }
			// Not persisted. The reason SetMsiLifecycleBlocked last gave, so discarding an interrupted installation can keep a block set for something else.
			public string? MsiLifecycleBlockReason { get; init; }
		}

		[DebuggerDisplay("{Id}")]
		class Item : IToolProfileCatalogItem
		{
			public ToolId Id { get; }

			readonly ToolCatalog _catalog;
			readonly object _recheckLockObject = new object();
			Task _recheckTask = Task.CompletedTask;
			public Task<ExternalToolObservation>? _externalObservationReadTask;
			public ToolOwnedIntegration? _externalObservationReadIntegration;
			public long _externalObservationGeneration;
			public Task<bool>? _externalOperationTask;
			public Task? _automaticHostUpdateTask;
			public CancellationTokenSource? _externalOperationCancellation;
			public ExternalHostInstallPlan? _hostInstallPlan;

			// Keep a separate copy of the state on the main thread; we will update it explicitly. This prevents tearing of updates on UI threads.
			public ItemState _mainThreadState;
			public ToolDeploymentInfo? _mainThreadLatest;
			public ToolSourceInfo? _mainThreadSource;
			public bool _mainThreadIsPinned;
			public int _mainThreadPinOrder;
			public IReadOnlyList<string> _mainThreadDependencyNames = Array.Empty<string>();
			public IReadOnlyList<string> _mainThreadRequiredByNames = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> _mainThreadToolExtensions = Array.Empty<ToolExtensionInfo>();

			// Public properties only expose main thread data
			string IToolCatalogItem.Name => _mainThreadState.Name;
			string IToolCatalogItem.Description => _mainThreadState.Description;
			ToolDeploymentInfo? IToolCatalogItem.Latest => _mainThreadLatest;
			bool IToolCatalogItem.IsLatestCached => _mainThreadState.LatestMarketplace?.IsCached == true;
			string? IToolCatalogItem.MarketplaceRefreshError => _mainThreadState.MarketplaceRefreshError;
			bool IToolCatalogItem.IsInstallReady => !_mainThreadState.LifecycleTransitionBlocked
				&& (_mainThreadState.ToolOwnedIntegration is ToolOwnedIntegration integration ? _catalog.CreateToolOwnedInfo(_mainThreadState, integration).CanInstall
					: _mainThreadState.PostInstallPending || CanResumeRetainedMsi(_mainThreadState, _mainThreadState.MsiLifecycleIntent?.DeploymentId)
						|| (_mainThreadState.LatestMarketplace?.IsCached == false && String.IsNullOrWhiteSpace(_mainThreadState.MarketplaceRefreshError)));
			bool IsInstallHandoffPending => CanResumeInstallHandoff(_mainThreadState, _mainThreadState.MsiLifecycleIntent?.DeploymentId);
			bool IToolCatalogItem.IsInstallHandoffPending => IsInstallHandoffPending;
			bool IToolCatalogItem.IsOwnedMsiRetryPending => false;
			CurrentToolDeploymentInfo? IToolCatalogItem.Current => _mainThreadState.Current;
			bool IToolCatalogItem.SupportsManagedRootSelection => _mainThreadState.ToolOwnedIntegration == null && _mainThreadState.InvalidToolOwnedState == null
				&& _mainThreadState.MarketplaceSource != null
				&& _mainThreadState.MarketplaceSource.Kind != ToolSourceKind.UnrealGameSync
				&& !Id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase);
			string? IToolCatalogItem.ManagedToolsRoot => _mainThreadState.ManagedToolsRoot;
			bool IToolCatalogItem.SupportsAutoUpdateOverride => _catalog.SupportsUpdatePreference(Id, _mainThreadState);
			bool? IToolCatalogItem.AutoUpdateOverride => _mainThreadState.AutoUpdateOverride;
			string? IToolCatalogItem.AutoUpdatePolicyReason => _catalog.GetAutoUpdatePolicyReason(Id, _mainThreadState);
			string? IToolCatalogItem.LifecycleError => _mainThreadState.LifecycleError;
			bool IToolCatalogItem.CanForgetInstallation => _mainThreadRequiredByNames.Count == 0 && _catalog.CanForgetInstallation(Id, _mainThreadState);
			bool IToolCatalogItem.CanRetrySaving => CanRetrySaving(_mainThreadState);
			bool IToolCatalogItem.CanRecheckLocation => CanRecheckLocation(Id, _mainThreadState);
			string? IToolCatalogItem.ObservedVersion => _mainThreadState.ToolOwnedIntegration != null ? _mainThreadState.ExternalObservation?.Version : _mainThreadState.ObservedVersion;
			ToolRuntimeStatus? IToolCatalogItem.RuntimeStatus => GetRuntimeStatus(_mainThreadState);
			ToolOwnedToolInfo? IToolCatalogItem.ToolOwned => _mainThreadState.ToolOwnedIntegration is ToolOwnedIntegration integration
				? _catalog.CreateToolOwnedInfo(_mainThreadState, integration)
				: null;

			public Task RefreshStatusAsync(CancellationToken cancellationToken)
				=> _catalog.RefreshExternalStatusAsync(this, cancellationToken);

			public Task<ExternalHostInstallPlan?> PrepareHostInstallAsync(CancellationToken cancellationToken)
				=> _catalog.PrepareHostInstallAsync(this, cancellationToken);

			public Task<ExternalHostInstallPlan?> PrepareHostUpdateAsync(CancellationToken cancellationToken)
				=> _catalog.PrepareHostInstallAsync(this, cancellationToken, isUpdate: true);

			public Task<ExternalHostInstallPlan?> PrepareHostInstallAsync(string routeId, CancellationToken cancellationToken)
				=> _catalog.PrepareHostInstallAsync(this, cancellationToken, routeId);

			public Task<bool> RequestHostInstallAsync(ExternalHostInstallPlan plan, Guid? confirmedPreviousOperation = null, CancellationToken cancellationToken = default)
				=> _catalog.RequestHostInstallAsync(this, plan, confirmedPreviousOperation, cancellationToken);

			public Task<bool> DismissOwnerFailureAsync(Guid operationId, CancellationToken cancellationToken = default)
				=> _catalog.DismissExternalFailureAsync(this, operationId, cancellationToken);

			public Task<bool> RequestOwnerOperationAsync(ExternalToolOperationKind kind, string expectedRevision, Guid? confirmedPreviousOperation = null, bool confirmedRemoval = false, string? expectedSnapshotKey = null, CancellationToken cancellationToken = default)
				=> _catalog.RequestExternalOperationAsync(this, kind, expectedRevision, confirmedPreviousOperation, confirmedRemoval, expectedSnapshotKey, cancellationToken: CancellationToken.None).WaitAsync(cancellationToken);

			public Task<bool> RequestOwnerSetupFromMcpAsync(string expectedRevision, Guid? confirmedPreviousOperation, string? expectedSnapshotKey, CancellationToken cancellationToken = default)
				=> _catalog.RequestExternalOperationAsync(this, ExternalToolOperationKind.Install, expectedRevision, confirmedPreviousOperation, false, expectedSnapshotKey, requestedByMcp: true, cancellationToken: CancellationToken.None).WaitAsync(cancellationToken);
			PendingToolDeploymentInfo? IToolCatalogItem.Pending => _mainThreadState.Pending;
			ToolSourceInfo? IToolCatalogItem.Source => _mainThreadSource;
			bool IToolCatalogItem.SourceIdentityUnverified => _mainThreadState.SourceIdentityUnverified;
			byte[]? IToolCatalogItem.MarketplaceIcon => _mainThreadState.MarketplaceIcon;
			IReadOnlyList<string> IToolCatalogItem.DependencyNames => _mainThreadDependencyNames;
			IReadOnlyList<string> IToolCatalogItem.RequiredByNames => _mainThreadRequiredByNames;
			IReadOnlyList<ToolExtensionInfo> IToolCatalogItem.ToolExtensions => _mainThreadToolExtensions;
			bool IToolCatalogItem.IsPinned => _mainThreadIsPinned;
			int IToolCatalogItem.PinOrder => _mainThreadPinOrder;

			public ItemState _state;
			public DeploymentTask? _deploymentTask;
			public event Action? OnItemChanged;

			public Item(ToolCatalog catalog, ToolId id, ItemState state)
			{
				_catalog = catalog;
				Id = id;
				_state = state;

				_mainThreadState = null!;
				UpdateMainThreadState();
			}

			public void UpdateMainThreadState()
			{
				_mainThreadState = _state;
				if (CanResumeRetainedMsi(_state, _state.MsiLifecycleIntent?.DeploymentId) && _state.MsiLifecycleIntent is MsiLifecycleIntent intent)
				{
					_mainThreadLatest = new ToolDeploymentInfo(intent.DeploymentId, intent.MarketplaceVersion);
				}
				else if (_state.LatestMarketplace != null)
				{
					_mainThreadLatest = new ToolDeploymentInfo(_state.LatestMarketplace.Id, _state.LatestMarketplace.Version);
				}
				else
				{
					_mainThreadLatest = null;
				}
				_mainThreadSource = _state.MarketplaceSource;
				_mainThreadIsPinned = _state.IsPinned;
				_mainThreadPinOrder = _state.PinOrder;
				_mainThreadDependencyNames = _state.DependencyNames ?? Array.Empty<string>();
				_mainThreadToolExtensions = CreateToolExtensionInfos(Id, _state.Name, _state.Current);
			}

			static IReadOnlyList<ToolExtensionInfo> CreateToolExtensionInfos(ToolId toolId, string toolName, CurrentToolDeploymentInfo? current)
			{
				if (current is not { Dir: not null })
				{
					return Array.Empty<ToolExtensionInfo>();
				}

				List<ToolExtensionConfig>? configs = current.Config.ToolExtensions;
				if (configs == null || configs.Count == 0)
				{
					return Array.Empty<ToolExtensionInfo>();
				}

				List<ToolExtensionInfo> extensions = new List<ToolExtensionInfo>();
				foreach (ToolExtensionConfig config in configs)
				{
					string host = config.Host ?? String.Empty;
					string kind = config.Kind ?? String.Empty;
					string id = config.Id ?? String.Empty;
					string displayName = !String.IsNullOrWhiteSpace(config.DisplayName)
						? config.DisplayName!
						: (!String.IsNullOrWhiteSpace(id) ? id : "Unnamed extension");
					string policy = !String.IsNullOrWhiteSpace(config.Policy) ? config.Policy : "optional";
					string management = !String.IsNullOrWhiteSpace(config.Management) ? config.Management : "informational";

					extensions.Add(new ToolExtensionInfo
					{
						ToolId = toolId,
						ToolName = toolName,
						ToolDir = current.Dir,
						Host = host,
						Kind = kind,
						Id = id,
						DisplayName = displayName,
						Description = config.Description,
						Icon = config.Icon,
						Policy = policy,
						Management = management,
						Version = config.Version,
						Profile = config.Profile,
						Parameters = CreateToolExtensionParameters(config.Parameters),
						SourcePath = config.SourcePath,
						SetupUrl = config.SetupUrl,
						SupportUrl = config.SupportUrl,
					});
				}

				return extensions;
			}

			static Dictionary<string, string> CreateToolExtensionParameters(Dictionary<string, string>? parameters)
			{
				Dictionary<string, string> result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
				if (parameters == null)
				{
					return result;
				}

				foreach (KeyValuePair<string, string> pair in parameters)
				{
					result[pair.Key] = pair.Value;
				}
				return result;
			}

			public void NotifyChanged()
			{
				Delegate[] handlers = OnItemChanged?.GetInvocationList() ?? Array.Empty<Delegate>();
				foreach (Delegate handler in handlers)
				{
					try
					{
						((Action)handler)();
					}
					catch (Exception ex)
					{
						_catalog._logger.LogWarning(ex, "Tool {ToolId} change notification failed: {Message}", Id, ex.Message);
					}
				}
			}

			public void Cancel()
			{
				if (_mainThreadState.ToolOwnedIntegration != null)
				{
					_catalog.DetachExternalOperation(this);
					return;
				}
				_catalog.CancelDeployment(this, _mainThreadState.Pending?.Deployment);
			}

			public void Install()
			{
				if (_mainThreadState.ToolOwnedIntegration is ToolOwnedIntegration integration)
				{
					_ = _catalog.RequestExternalOperationAsync(this, ExternalToolOperationKind.Install, integration.Revision, null, false, integration.ProfileIdentity.SnapshotKey);
					return;
				}
				_catalog.QueueMarketplaceDeployment(this, null);
			}

			Task IToolCatalogItem.InstallAsync(ManagedToolInstallRequest request)
			{
				TaskCompletionSource queueCompletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				_catalog.QueueMarketplaceDeployment(this, request, queueCompletion);
				return queueCompletion.Task;
			}

			public Task ForgetInstallationAsync(CurrentToolDeploymentInfo expectedDeployment)
				=> _catalog.ForgetInstallationAsync(this, expectedDeployment);

			bool IToolCatalogItem.CanDiscardInterruptedInstallation => CanDiscardInterruptedInstallation(_mainThreadState);

			bool IToolCatalogItem.IsInterruptedInstallationPackageChanged
				=> _mainThreadState.MsiLifecycleIntent != null && _mainThreadState.RejectedRetainedMsiIntent == _mainThreadState.MsiLifecycleIntent;

			bool IToolCatalogItem.CanRemoveWithoutUninstallCommand => CanRemoveWithoutUninstallCommand(Id, _mainThreadState) && _mainThreadRequiredByNames.Count == 0;

			string? IToolCatalogItem.RefusedUninstallArgument
				=> _mainThreadState.Current is CurrentToolDeploymentInfo current && IsUninstallCommandRefusedByName(current, out string? disallowedArgument) ? disallowedArgument : null;

			public Task RemoveWithoutUninstallCommandAsync(CurrentToolDeploymentInfo expectedDeployment)
				=> _catalog.RemoveWithoutUninstallCommandAsync(this, expectedDeployment);

			public Task DiscardInterruptedInstallationAsync()
				=> _catalog.DiscardInterruptedInstallationAsync(this);

			public Task RetrySavingAsync()
				=> _catalog.RetrySavingAsync(this);

			bool IToolCatalogItem.SupportsFolderOwnershipRecovery => CanInspectFolderOwnership(Id, _mainThreadState);

			public Task<ToolFolderOwnershipResult> CheckFolderOwnershipAsync(bool adopt = false, CancellationToken cancellationToken = default)
				=> _catalog.CheckFolderOwnershipAsync(this, adopt, cancellationToken);

			public Task RecheckLocationAsync()
			{
				lock (_recheckLockObject)
				{
					if (_recheckTask.IsCompleted)
					{
						_recheckTask = Task.Run(() => _catalog.RecheckLocation(this));
					}
					return _recheckTask;
				}
			}

			bool IToolCatalogItem.CanRepair => !_mainThreadState.LifecycleTransitionBlocked && _catalog._isWindows() && CanRepairMsi(_mainThreadState);

			public void Repair() => _catalog.QueueMsiRepair(this);

			public void Uninstall()
				=> _catalog.QueueUninstall(this);

			bool IToolCatalogItem.RunsWindowsInstallerOrElevates => RunsWindowsInstallerOrElevates(_mainThreadState, _catalog._isWindows());

			void IToolCatalogItem.InstallFromMcp()
			{
				// Owner setup does not use the managed deployment path, and through MCP it only opens the owner's setup page.
				if (_mainThreadState.ToolOwnedIntegration is ToolOwnedIntegration integration)
				{
					_ = _catalog.RequestExternalOperationAsync(this, ExternalToolOperationKind.Install, integration.Revision, null, false, integration.ProfileIdentity.SnapshotKey, requestedByMcp: true);
					return;
				}
				_catalog.QueueMarketplaceDeployment(this, null, requestedByMcp: true);
			}

			void IToolCatalogItem.UninstallFromMcp()
				=> _catalog.QueueUninstall(this, requestedByMcp: true);

			ToolRemovalSnapshot? IToolCatalogItem.RemovalSnapshot => CreateRemovalSnapshot(Id, _mainThreadState);

			public Task UninstallAsync(ToolRemovalSnapshot expected, CancellationToken cancellationToken = default)
			{
				try
				{
					cancellationToken.ThrowIfCancellationRequested();
					return _catalog.QueueUninstall(this, expected)
						? Task.CompletedTask
						: Task.FromException(new InvalidOperationException("The installation changed or cannot be removed. Review its current status and try again."));
				}
				catch (Exception exception)
				{
					return Task.FromException(exception);
				}
			}

			bool IToolCatalogItem.TryGetOperationDeployment(out CurrentToolDeploymentInfo? deployment)
				=> _catalog.TryGetOperationDeployment(this, out deployment);

			public void Run()
				=> _catalog.RunTool(this);

			public Task<ToolCloseResult> CloseAsync(Func<ToolCloseReason, CancellationToken, Task<bool>> confirmForceClose, CancellationToken cancellationToken = default)
				=> _catalog.CloseToolAsync(this, confirmForceClose, cancellationToken);

			public void OpenDirectory()
				=> _catalog.OpenToolDirectory(this);

			public bool RunProfile(ToolLaunchProfileId profileId)
				=> _catalog.RunToolProfile(this, profileId);

			public bool RunProfile(ToolLaunchProfileId profileId, out string? error)
				=> _catalog.RunToolProfile(this, profileId, false, null, out error);

			public bool RunProfileFromMcp(ToolLaunchProfileId profileId, out string? error)
				=> _catalog.RunToolProfile(this, profileId, false, null, out error, requestedByMcp: true);

			public TerminalLaunchResult RunProfileInTerminal(ToolLaunchProfileId profileId, string? workingDirectory)
			{
				bool accepted = _catalog.RunToolProfile(this, profileId, true, workingDirectory, out string? error);
				return new TerminalLaunchResult(accepted, error);
			}

			public IReadOnlyList<ToolLaunchProfile> GetProfiles()
				=> _catalog.GetToolProfiles(this);

			public ToolLaunchContext? GetLaunchContext()
				=> GetToolLaunchContext(Id, _mainThreadState);

			public bool TryGetLaunchContext(out ToolLaunchContext? context, out string? error)
				=> _catalog.TryGetToolLaunchContext(this, out context, out error);

			public bool RunPopupCommand(ToolLaunchContext expectedContext, ToolCommand command, out string? error)
				=> _catalog.RunToolPopupCommand(this, expectedContext, command, out error);

			public bool CanRun => _catalog.GetDirectRunProfile(this) != null;

			public bool HasSavedProfileSelection => _catalog._launchSettingsService.GetSelectedProfile(Id) != null;

			public ToolLaunchProfile? SelectedProfile => _catalog.GetDirectRunProfile(this);

			public void SelectProfile(ToolLaunchProfileId profileId)
				=> _catalog.SelectToolProfile(this, profileId);
		}
	}
}
