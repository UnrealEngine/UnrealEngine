// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using System.Text.RegularExpressions;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;

namespace UnrealToolbox
{
	enum ToolItemCategory
	{
		UpdateAvailable,
		Installed,
		Available
	}

	internal delegate Task<ManagedToolInstallRequest?> ManagedToolInstallDialogDelegate(IToolCatalogItem item);
	internal delegate Task<bool> HostInstallDialogDelegate(IToolCatalogItem item, bool isUpdate);

	partial class ToolsWindowItemViewModel : ObservableObject, IDisposable
	{
		static readonly Color[] s_avatarPalette = new Color[]
		{
			Color.Parse("#0078D4"),
			Color.Parse("#107C10"),
			Color.Parse("#CA5010"),
			Color.Parse("#881798"),
			Color.Parse("#038387"),
			Color.Parse("#C239B3"),
			Color.Parse("#D13438"),
			Color.Parse("#4A6FA5"),
			Color.Parse("#8764B8"),
			Color.Parse("#00B7C3"),
			Color.Parse("#E3008C"),
			Color.Parse("#498205"),
			Color.Parse("#DA3B01"),
			Color.Parse("#0063B1"),
			Color.Parse("#B4009E"),
			Color.Parse("#E74856"),
			Color.Parse("#00CC6A"),
			Color.Parse("#F7630C"),
			Color.Parse("#2D7D9A"),
			Color.Parse("#9B0062"),
			Color.Parse("#567C73"),
			Color.Parse("#7A4F50"),
			Color.Parse("#0099BC"),
			Color.Parse("#7E735F"),
			Color.Parse("#2C5F2D"),
			Color.Parse("#BE4B48"),
			Color.Parse("#5B5EA6"),
			Color.Parse("#E07C24"),
			Color.Parse("#1B998B"),
			Color.Parse("#A23B72"),
			Color.Parse("#3C6E71"),
			Color.Parse("#C44536"),
			Color.Parse("#6B4C9A"),
			Color.Parse("#3D8B37"),
			Color.Parse("#D4526E"),
			Color.Parse("#2980B9"),
			Color.Parse("#8E44AD"),
			Color.Parse("#16A085"),
			Color.Parse("#D35400"),
			Color.Parse("#C0392B"),
			Color.Parse("#27AE60"),
			Color.Parse("#2C3E8C"),
			Color.Parse("#E67E22"),
			Color.Parse("#1ABC9C"),
			Color.Parse("#9B59B6"),
			Color.Parse("#E84393"),
			Color.Parse("#0984E3"),
			Color.Parse("#6C5CE7"),
			Color.Parse("#00B894"),
			Color.Parse("#E17055"),
			Color.Parse("#6F1E51"),
			Color.Parse("#0C7B93"),
			Color.Parse("#B53471"),
			Color.Parse("#1E6F5C"),
			Color.Parse("#A8334C"),
			Color.Parse("#3B7DD8"),
			Color.Parse("#7C3AED"),
			Color.Parse("#059669"),
			Color.Parse("#DC2626"),
			Color.Parse("#EA580C"),
			Color.Parse("#4338CA"),
			Color.Parse("#0D9488"),
			Color.Parse("#DB2777"),
			Color.Parse("#2563EB")
		};

		static readonly Color s_installedColor = Color.Parse("#33BFFF");
		static readonly Color s_successColor = Color.Parse("#107C10");
		static readonly Color s_updateColor = Color.Parse("#0078D4");
		static readonly Color s_errorColor = Color.Parse("#D13438");
		static readonly Color s_busyColor = Color.Parse("#CA5010");
		static readonly Color s_installColor = Color.Parse("#0078D4");
		static readonly Color s_runColor = Color.Parse("#038387");
		static readonly Color s_blockedColor = Color.Parse("#8A8886");
		static readonly Color s_transparentColor = Colors.Transparent;
		// Source colors match the filter-dropdown dot colors in ToolsWindowViewModel for visual consistency.
		static readonly Color s_hordeSourceColor = Color.Parse("#2DD4BF");
		static readonly Color s_ugsSourceColor = Color.Parse("#C4B5FD");
		static readonly Color s_githubSourceColor = Color.Parse("#FBBF24");
		static readonly Color s_externalSourceColor = Color.Parse("#60A5FA");

		readonly IToolCatalogItem _item;
		readonly IToolProfileCatalogItem? _profileItem;
		readonly IToolCatalog _catalog;
		readonly IWorkspaceProfileLoading? _workspaceProfileLoading;
		readonly ManagedToolInstallDialogDelegate? _showInstallDialog;
		readonly HostInstallDialogDelegate? _showHostInstallDialog;
		readonly Func<IToolCatalogItem, Task<bool>>? _showCloseDialog;
		readonly TerminalLaunchDialogDelegate? _showTerminalDialog;
		readonly ToolNoticeService? _notices;
		readonly ToolMigrationCoordinator? _migrations;
		DispatcherTimer? _profileLoadingTimer;
		DateTimeOffset _profileLoadingStartedAt;
		bool _disposed;
		string? _iconImagePath;
		byte[]? _marketplaceIcon;

		/// <summary>
		/// Gets the underlying tool catalog item.
		/// </summary>
		public IToolCatalogItem Item => _item;
		public bool AreActionsEnabled => AreActionsEnabledFor(_item);
		public string? ActionsDisabledReason => AreActionsEnabled ? null : "External listing actions are temporarily disabled.";

		public ToolsWindowItemViewModel(IToolCatalogItem item, IToolCatalog catalog, ManagedToolInstallDialogDelegate? showInstallDialog = null, ToolNoticeService? notices = null, TerminalLaunchDialogDelegate? showTerminalDialog = null, ToolMigrationCoordinator? migrations = null, HostInstallDialogDelegate? showHostInstallDialog = null, Func<IToolCatalogItem, Task<bool>>? showCloseDialog = null)
		{
			_item = item;
			_migrations = migrations;
			_profileItem = item as IToolProfileCatalogItem;
			_catalog = catalog;
			_workspaceProfileLoading = IsMetadataOnly ? null : catalog as IWorkspaceProfileLoading;
			_showInstallDialog = showInstallDialog;
			_showHostInstallDialog = showHostInstallDialog;
			_showCloseDialog = showCloseDialog;
			_showTerminalDialog = showTerminalDialog;
			_notices = notices;
			if (_notices != null)
			{
				_notices.OnNoticesChanged += UpdateNotice;
			}
			_item.OnItemChanged += UpdateFromModel;
			if (_workspaceProfileLoading != null)
			{
				_workspaceProfileLoading.OnWorkspaceProfileLoadingChanged += OnWorkspaceProfileLoadingChanged;
			}
			UpdateFromModel();
		}

		public void Dispose()
		{
			_disposed = true;
			_item.OnItemChanged -= UpdateFromModel;
			if (_notices != null)
			{
				_notices.OnNoticesChanged -= UpdateNotice;
			}
			if (_workspaceProfileLoading != null)
			{
				_workspaceProfileLoading.OnWorkspaceProfileLoadingChanged -= OnWorkspaceProfileLoadingChanged;
			}
			if (_profileLoadingTimer != null)
			{
				_profileLoadingTimer.Stop();
				_profileLoadingTimer.Tick -= OnProfileLoadingTimerTick;
				_profileLoadingTimer = null;
			}
			Bitmap? oldIconImage = IconImage;
			IconImage = null;
			ShowIcon = false;
			ShowInitialsAvatar = true;
			_iconImagePath = null;
			_marketplaceIcon = null;
			oldIconImage?.Dispose();
		}

		[ObservableProperty]
		bool _isSelected;

		[ObservableProperty]
		string _name = String.Empty;

		[ObservableProperty]
		string _description = String.Empty;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(ShowNotice), nameof(NoticeTitle))]
		ToolNotice? _notice;

		public bool ShowNotice => Notice != null;
		public string NoticeTitle => Notice?.Title ?? String.Empty;

		void UpdateNotice()
		{
			if (!_disposed)
			{
				Notice = _notices?.GetNotice(_item);
			}
		}

		[ObservableProperty]
		string _dependencyText = String.Empty;

		[ObservableProperty]
		bool _showDependencies;

		[ObservableProperty]
		string _requiredByText = String.Empty;

		[ObservableProperty]
		bool _showRequiredBy;

		[ObservableProperty]
		string _status = String.Empty;

		[ObservableProperty]
		bool _showStatusLink;

		[ObservableProperty]
		bool _showStatusText;

		[ObservableProperty]
		string _statusTooltip = String.Empty;

		[ObservableProperty]
		bool _showAdd;

		[ObservableProperty]
		bool _showUpdate;

		[ObservableProperty]
		bool _showRemove;

		[ObservableProperty]
		bool _showRepair;

		[ObservableProperty]
		bool _showForgetInstallation;

		[ObservableProperty]
		bool _showDiscardInterruptedInstallation;

		[ObservableProperty]
		bool _showRemoveWithoutUninstallCommand;

		[ObservableProperty]
		bool _showRetrySaving;

		[ObservableProperty]
		bool _showRecheckLocation;

		[ObservableProperty]
		bool _canRemove = true;

		[ObservableProperty]
		string _removeTooltip = "Remove";

		[ObservableProperty]
		bool _showRun;

		[ObservableProperty]
		bool _showPlay;

		[ObservableProperty]
		string _playTooltip = "Run";

		[ObservableProperty]
		bool _showAdditionalArguments;

		[ObservableProperty]
		bool _showRunInTerminal;

		[ObservableProperty]
		bool _showClose;

		[ObservableProperty]
		bool _showCloseButton;

		[ObservableProperty]
		bool _showOpenFolder;

		[ObservableProperty]
		bool _canInstall;

		[ObservableProperty]
		bool _showOwnerRetryInstall;

		[ObservableProperty]
		bool _showOwnerRemove;

		[ObservableProperty]
		bool _showManage;

		[ObservableProperty]
		bool _showRefreshStatus;

		[ObservableProperty]
		bool _showStopWaiting;

		[ObservableProperty]
		string _installActionTooltip = String.Empty;

		[ObservableProperty]
		string _openFolderTooltip = String.Empty;

		[ObservableProperty]
		bool _isBusy;

		// Skin changes replace UI rows, so close progress belongs to the item.
		[ObservableProperty]
		bool _isClosing;

		[ObservableProperty]
		bool _showSource;

		[ObservableProperty]
		string _sourceLabel = String.Empty;

		[ObservableProperty]
		string _sourceTooltip = String.Empty;

		[ObservableProperty]
		IBrush? _sourceBrush;

		[ObservableProperty]
		string _initials = String.Empty;

		[ObservableProperty]
		SolidColorBrush _avatarBackground = CreateBrush(s_avatarPalette[0]);

		[ObservableProperty]
		Bitmap? _iconImage;

		[ObservableProperty]
		bool _showIcon;

		[ObservableProperty]
		bool _showInitialsAvatar = true;

		[ObservableProperty]
		string _statusText = String.Empty;

		[ObservableProperty]
		SolidColorBrush _statusBrush = CreateBrush(s_transparentColor);

		[ObservableProperty]
		bool _showStatusBadge;

		[ObservableProperty]
		bool _isStatusBadgeClickable;

		[ObservableProperty]
		ToolItemCategory _category;

		[ObservableProperty]
		bool _isPinned;

		[ObservableProperty]
		bool _isNotPinned = true;

		[ObservableProperty]
		int _pinOrder;

		[ObservableProperty]
		string _pinBadgeText = "Pin";

		[ObservableProperty]
		string _versionText = String.Empty;

		[ObservableProperty]
		string _versionTooltip = String.Empty;

		[ObservableProperty]
		string _secondaryBadgeText = String.Empty;

		[ObservableProperty]
		SolidColorBrush _secondaryBadgeBrush = CreateBrush(s_transparentColor);

		[ObservableProperty]
		bool _showSecondaryBadge;

		[ObservableProperty]
		bool _showGridBadge;

		[ObservableProperty]
		string _gridTooltip = String.Empty;

		[ObservableProperty]
		bool _hasProfiles;

		[ObservableProperty]
		int _profileCount;

		[ObservableProperty]
		bool _showProfileLoading;

		[ObservableProperty]
		bool _showWorkspaceSettings;

		[ObservableProperty]
		bool _isProfileRefreshing;

		[ObservableProperty]
		string _profileLoadingText = "Loading profiles...(0.0s)";

		/// <summary>
		/// Current menu choices for tools with multiple profiles or a saved selection.
		/// </summary>
		public ObservableCollection<ProfileItemViewModel> Profiles { get; } = new();

		/// <summary>
		/// Refreshes the current choices and resolved selection before showing or using the launch menu.
		/// </summary>
		public void RefreshProfiles() => UpdateFromModel();

		/// <summary>The migration offered for this card. Only UGS-installed tools with a declared Toolbox replacement have one.</summary>
		MigrationItemViewModel? ActiveMigration => _item.Source?.Kind == ToolSourceKind.UnrealGameSync ? _migrations?.GetItem(_item.Id) : null;

		/// <summary>Re-reads migration state after the coordinator reports a change.</summary>
		public void RefreshMigration()
		{
			if (!_disposed)
			{
				UpdateFromModel();
			}
		}

		// A mapped UGS tool is only ever moved to Toolbox from here, so Migrate is its single action.
		void ApplyMigrationMode(MigrationItemViewModel migration)
		{
			ShowAdd = false;
			ShowUpdate = false;
			ShowRemove = false;
			ShowRepair = false;
			ShowForgetInstallation = false;
			ShowDiscardInterruptedInstallation = false;
			ShowRemoveWithoutUninstallCommand = false;
			ShowRetrySaving = false;
			ShowRecheckLocation = false;
			ShowRun = false;
			ShowPlay = false;
			ShowRunInTerminal = false;
			ShowAdditionalArguments = false;
			ShowOpenFolder = false;
			ShowSecondaryBadge = false;
			// Same rule as the normal card, so a failed UGS removal still offers its log
			ShowStatusLink = _item.Pending != null && _item.Pending.ShowLogLink;

			bool canStart = migration.CanMigrate && !migration.IsBusy;
			// A ready tool can still be blocked from outside, which must not look like a silent dead end.
			// Only when nothing about this tool itself stops it, since its own reason outlasts the other migration
			string? blockReason = migration.WaitingOnOthers ? _migrations?.BlockReason : null;
			// Retry alone does not say what went wrong.
			bool stopped = migration.State is MigrationItemState.Failed or MigrationItemState.RecoveryRequired;
			IsBusy = migration.IsBusy;
			Status = blockReason ?? migration.StatusDetail;
			ShowStatusText = (!canStart || stopped) && !migration.IsBusy && !String.IsNullOrWhiteSpace(Status);
			StatusText = canStart ? migration.ActionText : blockReason != null ? "Unavailable" : migration.StatusText;
			// Green only for a finished move, so a card that cannot start does not look healthy
			StatusBrush = CreateBrush(migration.State == MigrationItemState.Failed ? s_errorColor : migration.IsBusy ? s_busyColor : canStart ? s_installColor
				: migration.State is MigrationItemState.Completed or MigrationItemState.AlreadyMigrated ? s_successColor : s_blockedColor);
			ShowStatusBadge = true;
			ShowGridBadge = true;
			IsStatusBadgeClickable = canStart;
			InstallActionTooltip = canStart && !stopped ? $"Move this tool from UGS to the {migration.TargetSourceLabel} version in Toolbox" : Status;
			SourceTooltip = $"Installed by UnrealGameSync. Migrate to use the {migration.TargetSourceLabel} version in Toolbox.";
			Category = ToolItemCategory.Installed;
		}

		// Owner-managed installations use their reviewed adapter rather than managed deployment actions.
		void ApplyToolOwnedMode(ToolOwnedToolInfo owned)
		{
			ExternalToolObservation observation = owned.Observation;
			ExternalToolOperation? operation = owned.GetAttentionOperation();
			bool needsRetryConfirmation = !owned.IsBusy && operation?.Status is ExternalToolOperationStatus.Unknown or ExternalToolOperationStatus.HandoffOpened;
			bool installed = IsToolOwnedInstalled(observation);

			IsBusy = owned.IsBusy;
			ShowUpdate = owned.SupportsUpdate && observation.HasUpdate;
			ShowRepair = false;
			ShowRemove = false;
			ShowForgetInstallation = false;
			ShowDiscardInterruptedInstallation = false;
			ShowRemoveWithoutUninstallCommand = false;
			ShowRetrySaving = false;
			ShowRecheckLocation = false;
			ShowAdditionalArguments = false;

			ShowAdd = owned.CanInstall && !needsRetryConfirmation;
			CanInstall = (ShowAdd || owned.CanUpdate) && AreActionsEnabled;
			InstallActionTooltip = ShowUpdate ? "Review the update from this installation's source"
				: owned.OpensSetupPage ? $"Open setup with {owned.OwnerName}" : "Install";
			ShowOwnerRetryInstall = owned.CanInstall && needsRetryConfirmation;
			ShowOwnerRemove = owned.CanRemove;
			ShowManage = owned.ManagementUrl != null;
			ShowRefreshStatus = !owned.IsBusy;
			// Cancel a queued handoff or stop waiting while the owner process continues.
			ShowStopWaiting = operation?.Status is ExternalToolOperationStatus.Preparing or ExternalToolOperationStatus.Running;

			ShowRun = owned.CanLaunch && _profileItem?.CanRun == true;
			ShowPlay = owned.CanLaunch && (ShowRun || HasProfiles);
			ShowRunInTerminal = OperatingSystem.IsWindows() && owned.CanLaunch
				&& _profileItem?.GetProfiles().Any(profile => TerminalLaunchViewModel.SupportsTerminal(profile.Command)) == true;
			ShowOpenFolder = owned.CanLaunch && !ShowRun && !HasProfiles;
			OpenFolderTooltip = ShowOpenFolder ? "No applicable launch profile is available. Open the application folder." : String.Empty;

			string? failure = operation?.Status is ExternalToolOperationStatus.Failed or ExternalToolOperationStatus.Unknown ? operation.Message : null;
			// Log access does not depend on Pending, so it survives a restart after an uncertain handoff.
			ShowStatusLink = owned.Operation?.Status is ExternalToolOperationStatus.Failed or ExternalToolOperationStatus.Unknown || observation.Error != null;
			Status = owned.IsBusy || failure != null || operation?.Status == ExternalToolOperationStatus.HandoffOpened
				? operation?.Message ?? String.Empty
				: observation.Error ?? observation.UpdateError ?? (operation?.Status == ExternalToolOperationStatus.Deferred ? operation.Message : String.Empty);
			ShowStatusText = !owned.IsBusy && !String.IsNullOrWhiteSpace(Status);

			IsStatusBadgeClickable = false;
			if (owned.IsBusy)
			{
				StatusText = operation?.Kind switch
				{
					ExternalToolOperationKind.Remove => "Removing...",
					ExternalToolOperationKind.Update => "Updating...",
					_ => "Installing...",
				};
				StatusBrush = CreateBrush(s_busyColor);
			}
			else if (operation?.Status == ExternalToolOperationStatus.Failed)
			{
				StatusText = "Failed";
				StatusBrush = CreateBrush(s_errorColor);
			}
			else if (operation?.Status == ExternalToolOperationStatus.HandoffOpened)
			{
				StatusText = "Setup opened";
				StatusBrush = CreateBrush(s_blockedColor);
			}
			else if (operation?.Status == ExternalToolOperationStatus.Unknown)
			{
				StatusText = operation.Kind switch
				{
					ExternalToolOperationKind.Update => "Update not verified",
					ExternalToolOperationKind.Remove => "Removal not verified",
					_ => "Install not verified",
				};
				StatusBrush = CreateBrush(s_blockedColor);
			}
			else if (operation?.Status == ExternalToolOperationStatus.Deferred)
			{
				StatusText = "Update postponed";
				StatusBrush = CreateBrush(s_blockedColor);
			}
			else if (installed)
			{
				StatusText = ShowUpdate ? "Update" : "Installed";
				StatusBrush = CreateBrush(ShowUpdate ? s_updateColor : s_installedColor);
				IsStatusBadgeClickable = ShowUpdate && CanInstall;
			}
			else if (observation.Presence == ExternalToolPresence.Absent)
			{
				StatusText = ShowAdd ? owned.OpensSetupPage ? "Open setup" : "Install" : "Not installed";
				StatusBrush = CreateBrush(ShowAdd ? s_installColor : s_blockedColor);
				IsStatusBadgeClickable = ShowAdd;
			}
			else
			{
				StatusText = "Status unknown";
				StatusBrush = CreateBrush(s_blockedColor);
			}
			ShowStatusBadge = true;
			ShowGridBadge = true;

			ShowSecondaryBadge = ShowRun || ShowOpenFolder;
			SecondaryBadgeText = ShowRun ? "Run" : ShowOpenFolder ? "Open" : String.Empty;
			SecondaryBadgeBrush = CreateBrush(ShowSecondaryBadge ? s_runColor : s_transparentColor);

			Category = !owned.IsBusy && ShowUpdate ? ToolItemCategory.UpdateAvailable
				: owned.IsBusy || installed ? ToolItemCategory.Installed : ToolItemCategory.Available;
		}

		// Unknown presence keeps the last confirmed result, so a failed check does not hide a working installation.
		static bool IsToolOwnedInstalled(ExternalToolObservation observation)
			=> observation.Presence == ExternalToolPresence.Present
				|| (observation.Presence == ExternalToolPresence.Unknown && observation.LastConfirmedPresence == ExternalToolPresence.Present);

		// Tool-owned hosts share one browsing source. Installer plans name the official distribution source.
		internal static ToolSourceInfo? GetDisplaySource(IToolCatalogItem item)
		{
			if (item.ToolOwned == null)
			{
				return item.Source;
			}
			return item.ToolOwned.SourceName != null ? new ToolSourceInfo(ToolSourceKind.External, "External") : null;
		}

		internal static bool AreActionsEnabledFor(IToolCatalogItem item)
			=> item.ToolOwned is ToolOwnedToolInfo owned
				? !String.Equals(owned.SourceName, "External", StringComparison.OrdinalIgnoreCase)
				: item.Source is not { Kind: ToolSourceKind.External } source || !String.Equals(source.Detail, "External", StringComparison.OrdinalIgnoreCase);

		void ApplyOwnershipMode(ToolOwnedToolInfo? owned)
		{
			ShowOwnerRetryInstall = false;
			ShowOwnerRemove = false;
			ShowManage = false;
			ShowRefreshStatus = false;
			ShowStopWaiting = false;
			if (owned != null)
			{
				ApplyToolOwnedMode(owned);
			}
			else if (ActiveMigration is MigrationItemViewModel migration)
			{
				ApplyMigrationMode(migration);
			}
			OnPropertyChanged(nameof(AreActionsEnabled));
			OnPropertyChanged(nameof(ActionsDisabledReason));
		}

		// Owner release metadata stays separate from the version observed in the installed application.
		void UpdateVersionText(ToolOwnedToolInfo? owned)
		{
			if (owned == null)
			{
				VersionTooltip = ComputeRawVersionText();
				VersionText = ComputeVersionText();
				return;
			}
			string? version = IsToolOwnedInstalled(owned.Observation) ? owned.Observation.DisplayVersion : null;
			if (owned.Observation.UsesPackageVersion)
			{
				VersionText = version ?? "Installed version unknown";
				VersionTooltip = $"Application version: {version ?? "unknown"}.\nInstalled package version: {owned.Observation.Version ?? "unknown"}."
					+ (owned.Observation.LatestVersion is string packageVersion ? $"\nAvailable package version: {packageVersion}." : String.Empty);
				return;
			}
			if (version == null)
			{
				VersionText = IsToolOwnedInstalled(owned.Observation) ? "Installed version unknown" : String.Empty;
				VersionTooltip = VersionText;
				return;
			}
			if (ShowUpdate && owned.Observation.LatestVersion is string latest)
			{
				VersionText = $"{ShortenVersion(version)} \u2192 {ShortenVersion(latest)}";
				VersionTooltip = $"{version} \u2192 {latest}";
				return;
			}
			VersionText = ShortenVersion(version);
			VersionTooltip = owned.Observation.IsStale ? $"Last observed version {version}. Refresh status to check again." : version;
		}

		string UpdateRuntimeStatus()
		{
			ToolRuntimeStatus? runtimeStatus = _item.RuntimeStatus;
			ShowClose = runtimeStatus is ToolRuntimeStatus.Running or ToolRuntimeStatus.Unknown;
			ShowCloseButton = runtimeStatus == ToolRuntimeStatus.Running;
			ShowPlay &= !ShowCloseButton;
			if (StatusText == "Installed" && runtimeStatus == ToolRuntimeStatus.Running)
			{
				StatusText = "Running";
				StatusBrush = CreateBrush(s_successColor);
			}
			string runtimeTooltip = runtimeStatus switch
			{
				ToolRuntimeStatus.Running => "The configured application process is running. This does not confirm readiness or connectivity.",
				ToolRuntimeStatus.NotRunning => "No process matched the configured application executable during the last check.",
				ToolRuntimeStatus.Unknown => "Toolbox could not determine whether the configured application process is running.",
				_ => String.Empty,
			};
			string statusTooltip = !String.IsNullOrWhiteSpace(_item.MarketplaceRefreshError) && (_item.Pending == null || _item.Pending.Failed) && String.IsNullOrWhiteSpace(_item.LifecycleError) ? _item.MarketplaceRefreshError : StatusText;
			StatusTooltip = String.IsNullOrEmpty(runtimeTooltip) ? statusTooltip : statusTooltip + Environment.NewLine + runtimeTooltip;
			return runtimeTooltip;
		}

		// Recovery for a missing deployment or an interrupted installation. Each action asks the user to confirm first.
		void UpdateInstallationRecovery()
		{
			ShowForgetInstallation = _item.CanForgetInstallation;
			ShowDiscardInterruptedInstallation = _item.CanDiscardInterruptedInstallation;
			// Offered only where Remove itself is, so a confirmed removal cannot then fail because Remove was never available.
			ShowRemoveWithoutUninstallCommand = ShowRemove && _item.CanRemoveWithoutUninstallCommand;
		}

		void UpdateFromModel()
		{
			UpdateNotice();
			Name = PreventHyphenBreak(SplitCamelCase(_item.Name));
			Description = PreventHyphenBreak(_item.Description);

			IReadOnlyList<string> depNames = _item.DependencyNames;
			if (depNames.Count > 0)
			{
				DependencyText = "Requires: " + String.Join(", ", depNames.Select(n => SplitCamelCase(n)));
				ShowDependencies = true;
			}
			else
			{
				DependencyText = String.Empty;
				ShowDependencies = false;
			}

			CurrentToolDeploymentInfo? current = _item.Current;
			string? lifecycleError = _item.LifecycleError;
			string? marketplaceError = _item.MarketplaceRefreshError;
			bool isUnrealGameSyncTool = _item.Source?.Kind == ToolSourceKind.UnrealGameSync;
			bool hasUsableCurrent = current != null && !_item.IsInstallHandoffPending && (current.Dir != null || isUnrealGameSyncTool) && String.IsNullOrWhiteSpace(lifecycleError);
			PendingToolDeploymentInfo? pending = _item.Pending;
			if (!String.IsNullOrWhiteSpace(lifecycleError))
			{
				Status = lifecycleError;
				IsBusy = false;
			}
			else if (pending != null)
			{
				if (pending.Message != null)
				{
					Status = pending.Message;
				}
				else if (pending.Deployment == null)
				{
					Status = "Removing...";
				}
				else
				{
					Status = $"Updating to {pending.Deployment.Version}...";
				}
				IsBusy = !pending.Failed;
			}
			else
			{
				if (current != null)
				{
					Status = current.Version;
				}
				else
				{
					Status = String.Empty;
				}
				IsBusy = false;
			}

			ShowAdd = _item.Latest != null && current == null;
			ShowUpdate = hasUsableCurrent && HasMarketplaceUpdate();
			CanInstall = _item.IsInstallReady && (pending == null || pending.Failed) && (String.IsNullOrWhiteSpace(lifecycleError) || _item.IsInstallHandoffPending || IsOwnedInstallRetry);
			bool waitingForMarketplace = _item.ToolOwned == null && (ShowAdd || ShowUpdate) && !_item.IsInstallReady && String.IsNullOrWhiteSpace(lifecycleError) && String.IsNullOrWhiteSpace(marketplaceError);
			InstallActionTooltip = !String.IsNullOrWhiteSpace(lifecycleError)
				? lifecycleError
				: !String.IsNullOrWhiteSpace(marketplaceError)
				? marketplaceError
				: pending?.Failed == true && !String.IsNullOrWhiteSpace(pending.Message)
				? pending.Message
				: waitingForMarketplace
				? "Connecting to tool source"
				: (pending == null ? (ShowUpdate ? "Update" : (ShowAdd ? "Install" : String.Empty)) : String.Empty);
			if (waitingForMarketplace && pending == null)
			{
				Status = "Connecting to tool source...";
			}
			else if (!String.IsNullOrWhiteSpace(marketplaceError) && (pending == null || pending.Failed) && String.IsNullOrWhiteSpace(lifecycleError))
			{
				Status = marketplaceError;
				if (pending?.Failed == true && !String.IsNullOrWhiteSpace(pending.Message) && !String.Equals(pending.Message, marketplaceError, StringComparison.Ordinal))
				{
					Status += Environment.NewLine + pending.Message;
				}
			}
			ShowStatusLink = _item.Pending != null && _item.Pending.ShowLogLink;
			ShowStatusText = (pending?.Failed == true || !String.IsNullOrWhiteSpace(lifecycleError) || (!String.IsNullOrWhiteSpace(marketplaceError) && pending == null)) && !String.IsNullOrWhiteSpace(Status);
			ShowRepair = _item.CanRepair;
			ShowRemove = current != null && (String.IsNullOrWhiteSpace(lifecycleError) || IsOwnedRemoveRetry);
			UpdateInstallationRecovery();
			ShowRetrySaving = _item.CanRetrySaving;
			ShowRecheckLocation = _item.CanRecheckLocation;
			IReadOnlyList<string> requiredBy = _item.RequiredByNames;
			CanRemove = requiredBy.Count == 0 && !_item.IsInstallHandoffPending && (!_item.IsOwnedMsiRetryPending || IsOwnedRemoveRetry);
			RemoveTooltip = requiredBy.Count > 0
				? "Required by " + String.Join(", ", requiredBy.Select(n => SplitCamelCase(n)))
				: "Remove";
			if (requiredBy.Count > 0)
			{
				RequiredByText = "Required by: " + String.Join(", ", requiredBy.Select(n => SplitCamelCase(n)));
				ShowRequiredBy = true;
			}
			else
			{
				RequiredByText = String.Empty;
				ShowRequiredBy = false;
			}
			UpdateProfiles();
			UpdateProfileLoading();

			bool canRun = !isUnrealGameSyncTool && (pending == null || pending.Failed);
			ShowRun = hasUsableCurrent && canRun && (_profileItem?.CanRun ?? current!.Config.RunCommand != null);
			ShowPlay = hasUsableCurrent && canRun && current!.Config.RunCommand != null && (ShowRun || HasProfiles);
			ShowRunInTerminal = OperatingSystem.IsWindows() && hasUsableCurrent && canRun
				&& _profileItem?.GetProfiles().Any(profile => TerminalLaunchViewModel.SupportsTerminal(profile.Command)) == true;
			ShowAdditionalArguments = !isUnrealGameSyncTool && hasUsableCurrent && current!.Config.RunCommand != null;
			bool hasNoRunCommand = current?.Config.RunCommand == null;
			ShowOpenFolder = !isUnrealGameSyncTool && hasUsableCurrent && (hasNoRunCommand || (!ShowRun && !HasProfiles));
			OpenFolderTooltip = hasNoRunCommand
				? "No launch command is defined. Open the installed tool folder."
				: (ShowOpenFolder ? "No applicable launch profile is available. Open the installed tool folder." : String.Empty);

			UpdateSourceLabel(current);

			Initials = ComputeInitials(Name);
			UpdateIconImage(current, _item.MarketplaceIcon);
			AvatarBackground = IconImage != null
				? CreateBrush(s_transparentColor)
				: ComputeAvatarColor(Name);

			bool canRetryPending = CanRetryPendingOperation(pending, hasUsableCurrent);
			IsStatusBadgeClickable = false;
			ShowSecondaryBadge = false;
			SecondaryBadgeText = String.Empty;
			SecondaryBadgeBrush = CreateBrush(s_transparentColor);

			bool hasUpdate = ShowUpdate;

			if (!String.IsNullOrWhiteSpace(lifecycleError) && (!canRetryPending || ShowRetrySaving || ShowRecheckLocation))
			{
				StatusText = ShowRetrySaving ? "Retry saving" : ShowRecheckLocation ? "Recheck location" : lifecycleError;
				IsStatusBadgeClickable = ShowRetrySaving || ShowRecheckLocation;
				StatusBrush = CreateBrush(s_errorColor);
				ShowStatusBadge = true;
			}
			else if (!canRetryPending && !_item.IsInstallReady && !String.IsNullOrWhiteSpace(marketplaceError) && (pending == null || pending.Failed))
			{
				StatusText = "Verification failed";
				StatusBrush = CreateBrush(s_errorColor);
				ShowStatusBadge = true;
			}
			else if (pending != null)
			{
				if (pending.Failed)
				{
					StatusText = canRetryPending ? "Retry" : "Failed";
					StatusBrush = CreateBrush(s_errorColor);
					IsStatusBadgeClickable = canRetryPending;
				}
				else
				{
					StatusText = pending.Message ?? "Working...";
					StatusBrush = CreateBrush(s_busyColor);
				}
				ShowStatusBadge = true;
			}
			else if (waitingForMarketplace)
			{
				StatusText = "Connecting...";
				StatusBrush = CreateBrush(s_busyColor);
				ShowStatusBadge = true;
			}
			else if (hasUpdate)
			{
				StatusText = "Update";
				StatusBrush = CreateBrush(s_updateColor);
				ShowStatusBadge = true;
				IsStatusBadgeClickable = true;
			}
			else if (current != null)
			{
				StatusText = "Installed";
				StatusBrush = CreateBrush(s_installedColor);
				ShowStatusBadge = true;
			}
			else if (_item.Latest != null)
			{
				StatusText = "Install";
				StatusBrush = CreateBrush(s_installColor);
				ShowStatusBadge = true;
				IsStatusBadgeClickable = true;
			}
			else
			{
				StatusText = String.Empty;
				StatusBrush = CreateBrush(s_transparentColor);
				ShowStatusBadge = false;
			}

			if (ShowRun && (pending == null || pending.Failed))
			{
				SecondaryBadgeText = "Run";
				SecondaryBadgeBrush = CreateBrush(s_runColor);
				ShowSecondaryBadge = true;
			}
			else if (ShowOpenFolder && (pending == null || pending.Failed))
			{
				SecondaryBadgeText = "Open";
				SecondaryBadgeBrush = CreateBrush(s_runColor);
				ShowSecondaryBadge = true;
			}

			ShowGridBadge = ShowStatusBadge;

			if (pending != null)
			{
				Category = ToolItemCategory.Installed;
			}
			else if (hasUpdate)
			{
				Category = ToolItemCategory.UpdateAvailable;
			}
			else if (current != null)
			{
				Category = ToolItemCategory.Installed;
			}
			else
			{
				Category = ToolItemCategory.Available;
			}

			ToolOwnedToolInfo? owned = _item.ToolOwned;
			ApplyOwnershipMode(owned);
			UpdateVersionText(owned);
			string runtimeTooltip = UpdateRuntimeStatus();

			IsPinned = _item.IsPinned;
			IsNotPinned = !_item.IsPinned;
			PinOrder = _item.PinOrder;
			PinBadgeText = _item.IsPinned ? "Unpin" : "Pin";

			UpdateGridTooltip(waitingForMarketplace, !String.IsNullOrWhiteSpace(lifecycleError) ? lifecycleError : marketplaceError, runtimeTooltip);
			ApplyItemMetadata();
		}

		void UpdateSourceLabel(CurrentToolDeploymentInfo? current)
		{
			ToolSourceInfo? source = GetDisplaySource(_item);
			ShowSource = source != null;

			if (source != null)
			{
				SourceTooltip = _item.ToolOwned?.SourceName ?? source.Detail;
				if (source.Kind == ToolSourceKind.Horde)
				{
					SourceLabel = "Horde";
					SourceBrush = CreateBrush(s_hordeSourceColor);
				}
				else if (source.Kind == ToolSourceKind.UnrealGameSync)
				{
					SourceLabel = current != null ? "Managed by UGS" : "UGS";
					if (current != null)
					{
						SourceTooltip = "Installed and managed by UnrealGameSync. A separately installed Toolbox version may also appear.";
					}
					SourceBrush = CreateBrush(s_ugsSourceColor);
				}
				else if (source.Kind == ToolSourceKind.GitHub)
				{
					SourceLabel = "GitHub";
					SourceBrush = CreateBrush(s_githubSourceColor);
				}
				else
				{
					SourceLabel = source.Detail;
					SourceBrush = CreateBrush(s_externalSourceColor);
				}
			}
		}

		void UpdateGridTooltip(bool waitingForMarketplace, string? statusError, string runtimeTooltip)
		{
			// Build combined tooltip for grid tiles
			StringBuilder tipBuilder = new StringBuilder();
			tipBuilder.Append(Description);
			if (ShowDependencies)
			{
				tipBuilder.AppendLine();
				tipBuilder.Append(DependencyText);
			}
			if (ShowRequiredBy)
			{
				tipBuilder.AppendLine();
				tipBuilder.Append(RequiredByText);
			}
			if (ShowOpenFolder)
			{
				tipBuilder.AppendLine();
				tipBuilder.Append(OpenFolderTooltip);
			}
			if (waitingForMarketplace)
			{
				tipBuilder.AppendLine();
				tipBuilder.Append("Waiting for the tool source to connect before installation can start.");
			}
			if (!String.IsNullOrWhiteSpace(statusError))
			{
				tipBuilder.AppendLine();
				tipBuilder.Append(statusError);
			}
			if (!String.IsNullOrEmpty(runtimeTooltip))
			{
				tipBuilder.AppendLine();
				tipBuilder.Append(runtimeTooltip);
			}
			GridTooltip = tipBuilder.ToString();
		}

		void UpdateProfiles()
		{
			bool supportsProfiles = _item.Source?.Kind != ToolSourceKind.UnrealGameSync && _profileItem != null;
			IReadOnlyList<ToolLaunchProfile> profiles = supportsProfiles ? _profileItem!.GetProfiles() : Array.Empty<ToolLaunchProfile>();
			ToolLaunchProfile? selectedProfile = supportsProfiles ? _profileItem!.SelectedProfile : null;
			HasProfiles = profiles.Count > 1
				|| (supportsProfiles && _profileItem!.HasSavedProfileSelection && selectedProfile == null);
			ProfileCount = profiles.Count;
			PlayTooltip = HasProfiles
				? selectedProfile != null ? $"Run {selectedProfile.Name}" : "Choose a profile"
				: "Run";

			Profiles.Clear();
			if (HasProfiles)
			{
				foreach (ToolLaunchProfile profile in profiles)
				{
					Profiles.Add(new ProfileItemViewModel(_profileItem!, profile, selectedProfile?.Id == profile.Id, isEnabled: !IsBusy && AreActionsEnabled));
				}
			}
		}

		void OnWorkspaceProfileLoadingChanged()
		{
			if (Dispatcher.UIThread.CheckAccess())
			{
				UpdateProfileLoading();
			}
			else
			{
				Dispatcher.UIThread.Post(UpdateProfileLoading);
			}
		}

		void UpdateProfileLoading()
		{
			if (_disposed)
			{
				return;
			}

			bool isWorkspaceTool = _item.Source?.Kind != ToolSourceKind.UnrealGameSync
				&& _item.Current?.Config.RunCommand?.GetWorkspaceTemplate() != null;
			bool isRefreshing = isWorkspaceTool && _workspaceProfileLoading?.IsLoadingWorkspaceProfiles == true;
			bool showStale = isWorkspaceTool
				&& ProfileCount > 0
				&& _workspaceProfileLoading?.HasStaleWorkspaceProfiles == true;
			ShowWorkspaceSettings = isWorkspaceTool && ProfileCount == 0 && _item.Current != null;
			if (ShowWorkspaceSettings && !isRefreshing)
			{
				_profileLoadingTimer?.Stop();
				ShowProfileLoading = true;
				IsProfileRefreshing = false;
				ProfileLoadingText = _workspaceProfileLoading?.WorkspaceSnapshot.IsComplete == false
					? "Workspace discovery incomplete. Open Workspace Settings from the tool menu."
					: "No applicable profile. Open Workspace Settings from the tool menu.";
				return;
			}
			if (!isRefreshing && !showStale)
			{
				ShowProfileLoading = false;
				IsProfileRefreshing = false;
				_profileLoadingTimer?.Stop();
				return;
			}

			if (!isRefreshing)
			{
				ShowProfileLoading = true;
				IsProfileRefreshing = false;
				_profileLoadingTimer?.Stop();
				ProfileLoadingText = "Using cached profiles (refresh incomplete)";
				return;
			}

			DateTimeOffset startedAt = _workspaceProfileLoading!.WorkspaceProfileLoadingStartedAt ?? DateTimeOffset.UtcNow;
			if (!ShowProfileLoading || startedAt != _profileLoadingStartedAt)
			{
				_profileLoadingStartedAt = startedAt;
				_profileLoadingTimer ??= new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
				_profileLoadingTimer.Tick -= OnProfileLoadingTimerTick;
				_profileLoadingTimer.Tick += OnProfileLoadingTimerTick;
				_profileLoadingTimer.Start();
			}

			ShowProfileLoading = true;
			IsProfileRefreshing = true;
			UpdateProfileLoadingText();
		}

		void OnProfileLoadingTimerTick(object? sender, EventArgs e)
		{
			UpdateProfileLoadingText();
		}

		void UpdateProfileLoadingText()
		{
			if (_disposed)
			{
				return;
			}

			TimeSpan elapsed = DateTimeOffset.UtcNow - _profileLoadingStartedAt;
			string prefix = ProfileCount > 0 ? "Cached profiles, refreshing workspaces..." : "Loading profiles...";
			ProfileLoadingText = $"{prefix}({Math.Max(0.0, elapsed.TotalSeconds):0.0}s)";
		}

		string ComputeRawVersionText()
		{
			string? currentVersion = _item.ObservedVersion ?? _item.Current?.Version;
			string? latestVersion = _item.Latest?.Version;

			if (currentVersion != null && latestVersion != null && ShowUpdate)
			{
				return $"{currentVersion} \u2192 {latestVersion}";
			}
			if (currentVersion != null)
			{
				return currentVersion;
			}
			if (latestVersion != null)
			{
				return latestVersion;
			}
			return String.Empty;
		}

		string ComputeVersionText()
		{
			string? currentVersion = _item.ObservedVersion ?? _item.Current?.Version;
			string? latestVersion = _item.Latest?.Version;

			if (currentVersion != null && latestVersion != null && ShowUpdate)
			{
				return $"{ShortenVersion(currentVersion)} \u2192 {ShortenVersion(latestVersion)}";
			}
			if (currentVersion != null)
			{
				return ShortenVersion(currentVersion);
			}
			if (latestVersion != null)
			{
				return ShortenVersion(latestVersion);
			}
			return String.Empty;
		}

		bool HasObservedLatestVersion()
		{
			string? observedVersion = _item.ObservedVersion;
			ToolDeploymentInfo? latest = _item.Latest;
			return observedVersion != null
				&& latest != null
				&& String.Equals(observedVersion, latest.Version, StringComparison.Ordinal);
		}

		bool HasMarketplaceUpdate()
		{
			CurrentToolDeploymentInfo? current = _item.Current;
			ToolDeploymentInfo? latest = _item.Latest;
			return current != null
				&& latest != null
				&& latest.Id != current.Id
				&& !HasObservedLatestVersion();
		}

		static string ShortenVersion(string version)
		{
			// GUID pattern: 8-4-4-4-12 hex chars
			if (Regex.IsMatch(version, @"^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"))
			{
				return version.Substring(0, 8);
			}

			// CL path pattern: ++Depot+Stream-CL-12345 -> CL-12345
			Match clMatch = Regex.Match(version, @"CL-\d+");
			if (clMatch.Success)
			{
				return clMatch.Value;
			}

			return version;
		}

		void UpdateIconImage(CurrentToolDeploymentInfo? current, byte[]? marketplaceIcon)
		{
			string? iconPath = String.IsNullOrWhiteSpace(_item.LifecycleError) ? ResolveIconPath(current) : null;
			byte[]? effectiveMarketplaceIcon = current == null ? marketplaceIcon ?? GetToolOwnedExecutableIcon() : null;
			if (String.Equals(iconPath, _iconImagePath, StringComparison.OrdinalIgnoreCase) && ReferenceEquals(effectiveMarketplaceIcon, _marketplaceIcon))
			{
				ShowIcon = IconImage != null;
				ShowInitialsAvatar = IconImage == null;
				return;
			}

			_iconImagePath = iconPath;
			_marketplaceIcon = effectiveMarketplaceIcon;

			Bitmap? oldIconImage = IconImage;
			IconImage = null;
			oldIconImage?.Dispose();

			if (iconPath != null)
			{
				try
				{
					IconImage = new Bitmap(iconPath);
				}
				catch
				{
					IconImage = null;
				}
			}
			else if (effectiveMarketplaceIcon != null && effectiveMarketplaceIcon.Length > 0)
			{
				try
				{
					using MemoryStream stream = new MemoryStream(effectiveMarketplaceIcon, writable: false);
					IconImage = new Bitmap(stream);
				}
				catch
				{
					IconImage = null;
				}
			}

			ShowIcon = IconImage != null;
			ShowInitialsAvatar = IconImage == null;
		}

		// Toolbox-shipped descriptors use the installed application's registered icon or executable artwork.
		byte[]? GetToolOwnedExecutableIcon()
		{
			ExternalToolObservation? observation = _item.ToolOwned?.Observation;
			ExternalHostInstallation? selected = observation?.Installations.FirstOrDefault(installation => installation.Id == observation.SelectedInstallationId && installation.IsUsable);
			return observation?.ExecutablePath != null && IsToolOwnedInstalled(observation)
				? ToolExtensionIconResolver.GetAssociatedIconBytes(observation.ExecutablePath, selected?.ApplicationUserModelId)
				: null;
		}

		static string? ResolveIconPath(CurrentToolDeploymentInfo? current)
		{
			if (current?.Dir == null || String.IsNullOrWhiteSpace(current.Config.Icon) || Path.IsPathRooted(current.Config.Icon))
			{
				return null;
			}

			FileReference iconFile = FileReference.Combine(current.Dir, current.Config.Icon);
			if (!iconFile.IsUnderDirectory(current.Dir) || !FileReference.Exists(iconFile))
			{
				return null;
			}

			return iconFile.FullName;
		}

		static string ComputeInitials(string name)
		{
			if (String.IsNullOrWhiteSpace(name))
			{
				return "?";
			}

			string[] words = name.Split(' ', StringSplitOptions.RemoveEmptyEntries);
			if (words.Length >= 2)
			{
				return $"{Char.ToUpperInvariant(words[0][0])}{Char.ToUpperInvariant(words[1][0])}";
			}
			if (words.Length == 1 && words[0].Length >= 2)
			{
				return $"{Char.ToUpperInvariant(words[0][0])}{Char.ToUpperInvariant(words[0][1])}";
			}
			return $"{Char.ToUpperInvariant(words[0][0])}";
		}

		static string SplitCamelCase(string name)
		{
			if (String.IsNullOrEmpty(name) || name.Contains(' ', StringComparison.OrdinalIgnoreCase))
			{
				return name;
			}

			StringBuilder sb = new StringBuilder(name.Length + 4);
			sb.Append(name[0]);
			for (int idx = 1; idx < name.Length; idx++)
			{
				char c = name[idx];
				if (Char.IsUpper(c) && !Char.IsUpper(name[idx - 1]))
				{
					sb.Append(' ');
				}
				else if (Char.IsUpper(c) && idx + 1 < name.Length && !Char.IsUpper(name[idx + 1]) && Char.IsLetter(name[idx + 1]))
				{
					sb.Append(' ');
				}
				sb.Append(c);
			}
			return sb.ToString();
		}

		static string PreventHyphenBreak(string text)
		{
			return text.Replace('-', '\u2011');
		}

		static SolidColorBrush CreateBrush(Color color)
		{
			return new SolidColorBrush(color);
		}

		static SolidColorBrush ComputeAvatarColor(string name)
		{
			int hash = name.GetHashCode(StringComparison.Ordinal);
			int index = Math.Abs(hash) % s_avatarPalette.Length;
			return CreateBrush(s_avatarPalette[index]);
		}

		[SuppressMessage("Performance", "CA1822:Mark members as static", Justification = "Avalonia cannot call static methods as a binding")]
		public void ShowLog()
		{
			if (AreActionsEnabled && OperatingSystem.IsWindows() && Program.LogFile != null)
			{
				Process.Start(new ProcessStartInfo(Program.LogFile.FullName) { UseShellExecute = true });
			}
		}

		public void TogglePin()
		{
			if (!AreActionsEnabled)
			{
				return;
			}
			bool handled = false;
			TryToggleMetadataPin(ref handled);
			if (!handled)
			{
				_catalog.SetPinned(_item.Id, !_item.IsPinned);
			}
		}

		public Task RunInTerminalAsync()
		{
			if (AreActionsEnabled && _showTerminalDialog != null && _profileItem != null
				&& _item.Source?.Kind != ToolSourceKind.UnrealGameSync && HasLaunchTarget
				&& String.IsNullOrWhiteSpace(_item.LifecycleError) && (_item.Pending == null || _item.Pending.Failed))
			{
				return _showTerminalDialog(_profileItem);
			}
			return Task.CompletedTask;
		}

		public void Run()
		{
			if (!AreActionsEnabled)
			{
				return;
			}
			if (_profileItem?.SelectedProfile?.Command.LaunchHelper == "terminal")
			{
				_ = RunInTerminalAsync();
				return;
			}
			if (_item.Source?.Kind != ToolSourceKind.UnrealGameSync
				&& HasLaunchTarget
				&& String.IsNullOrWhiteSpace(_item.LifecycleError))
			{
				_item.Run();
			}
		}

		public void OpenFolder()
		{
			if (AreActionsEnabled && _item.Source?.Kind != ToolSourceKind.UnrealGameSync
				&& HasLaunchTarget
				&& String.IsNullOrWhiteSpace(_item.LifecycleError))
			{
				_item.OpenDirectory();
			}
		}

		// A tool-owned application has no managed directory. The catalog revalidates its target at click time.
		bool HasLaunchTarget => _item.Current?.Dir != null || _item.ToolOwned?.CanLaunch == true;

		/// <summary>
		/// Requests the owner action the user confirmed. Returns false if the catalog rejected it because the tool changed since confirmation.
		/// </summary>
		internal bool RequestOwnerOperation(ToolOwnedToolInfo confirmed, ExternalToolOperationKind kind)
		{
			if (!AreActionsEnabled)
			{
				return false;
			}
			ExternalToolOperation? operation = confirmed.Operation;
			Guid? confirmedPrevious = operation?.Status is ExternalToolOperationStatus.Unknown or ExternalToolOperationStatus.HandoffOpened ? operation.Id : null;
			Task<bool> request = _item.RequestOwnerOperationAsync(kind, confirmed.Revision, confirmedPrevious, kind == ExternalToolOperationKind.Remove, confirmed.SnapshotKey);
			// The catalog rejects synchronously. An admitted request runs until the owner finishes and reports progress on the card.
			return !(request.IsCompletedSuccessfully && !request.Result);
		}

		public void Manage()
		{
			if (AreActionsEnabled && _item.ToolOwned?.ManagementUrl is string url)
			{
				Process.Start(new ProcessStartInfo(url) { UseShellExecute = true });
			}
		}

		public Task RefreshStatusAsync() => AreActionsEnabled ? _item.RefreshStatusAsync(CancellationToken.None) : Task.CompletedTask;

		public void StopWaiting()
		{
			if (AreActionsEnabled)
			{
				_item.Cancel();
			}
		}

		public async Task AddAsync()
			=> await TryAddAsync();

		internal async Task<bool> TryAddAsync()
		{
			if (!AreActionsEnabled || !CanInstall)
			{
				return false;
			}
			if (_item.ToolOwned?.RequiresInstallPlan == true)
			{
				return _showHostInstallDialog != null && await _showHostInstallDialog(_item, isUpdate: false);
			}
			if (_item.Current != null && _item.RuntimeStatus == ToolRuntimeStatus.Running && _showCloseDialog != null && !await _showCloseDialog(_item))
			{
				return false;
			}

			if (_item.IsInstallHandoffPending || _item.IsOwnedMsiRetryPending || !_item.SupportsManagedRootSelection || _showInstallDialog == null)
			{
				_item.Install();
				return true;
			}

			ManagedToolInstallRequest? request = await _showInstallDialog(_item);
			if (request != null)
			{
				await _item.InstallAsync(request);
				return true;
			}
			return false;
		}

		public void Repair()
		{
			if (AreActionsEnabled && _item.CanRepair)
			{
				_item.Repair();
			}
		}

		public void Remove()
		{
			if (AreActionsEnabled && CanRemove)
			{
				_item.Uninstall();
			}
		}

		public Task ForgetInstallationAsync(CurrentToolDeploymentInfo expectedDeployment)
			=> AreActionsEnabled ? _item.ForgetInstallationAsync(expectedDeployment) : Task.CompletedTask;

		// Call only after the user confirms. MCP has no equivalent.
		public Task DiscardInterruptedInstallationAsync()
			=> AreActionsEnabled && ShowDiscardInterruptedInstallation ? _item.DiscardInterruptedInstallationAsync() : Task.CompletedTask;

		/// <summary>Confirmation text shown before discarding an interrupted installation. It names why the kept package cannot be used.</summary>
		public string DiscardInterruptedInstallationPrompt
			=> (_item.IsInterruptedInstallationPackageChanged
				? $"The package kept from the interrupted installation of {Name} changed or is missing since Toolbox checked it, and Toolbox runs no other package for that installation."
				: $"Toolbox can no longer verify the package kept from the interrupted installation of {Name}, and that version is not available to download again.")
				+ " Discarding forgets the interrupted installation without running its installer, so you can install the current version. Part of the application may already be installed. Its own installer can repair or remove it.";

		// Call only after the user confirms. MCP has no equivalent.
		// Does nothing while actions are disabled, as the other actions do. A withdrawn offer is reported, because the user confirmed a dialog that
		// no longer applies.
		public Task RemoveWithoutUninstallCommandAsync(CurrentToolDeploymentInfo expectedDeployment)
			=> !AreActionsEnabled ? Task.CompletedTask
				: ShowRemoveWithoutUninstallCommand ? _item.RemoveWithoutUninstallCommandAsync(expectedDeployment)
				: Task.FromException(new ToolCatalog.InstallationChangedException());

		/// <summary>Confirmation text shown before removing a tool without running its refused uninstall command.</summary>
		public string RemoveWithoutUninstallCommandPrompt
			=> $"Toolbox doesn't run the uninstall command of {Name}, because it {ToolCommand.DescribeWindowsInstallerRefusal(_item.RefusedUninstallArgument)}. "
				+ $"This deletes the tool's files and Toolbox's record of it without running that command. If {Name} installed a Windows program, remove that from Windows Settings > Apps.";

		/// <summary>
		/// Error text for a recovery action that failed. A tool process still running has its own close-and-retry guidance, and a changed or still
		/// needed installation says so.
		/// </summary>
		public string GetRecoveryFailureMessage(Exception exception)
			=> exception switch
			{
				ToolCatalog.ToolProcessRunningException => $"A {Name} process is still running from the tool's folder. Close it, then try again.",
				ToolCatalog.InstallationChangedException or ToolCatalog.ToolRequiredByException => exception.Message,
				_ => "The installation changed or the record could not be saved. Refresh the tool list and try again.",
			};

		public Task RetrySavingAsync() => AreActionsEnabled ? _item.RetrySavingAsync() : Task.CompletedTask;

		public Task RecheckLocationAsync() => AreActionsEnabled ? _item.RecheckLocationAsync() : Task.CompletedTask;

		public async Task<bool> UpdateAsync()
		{
			if (!AreActionsEnabled || !CanInstall)
			{
				return false;
			}
			if (_item.ToolOwned is ToolOwnedToolInfo owned)
			{
				return owned.CanUpdate && _showHostInstallDialog != null && await _showHostInstallDialog(_item, isUpdate: true);
			}
			if (_item.RuntimeStatus == ToolRuntimeStatus.Running && _showCloseDialog != null && !await _showCloseDialog(_item))
			{
				return false;
			}
			_item.Install();
			return true;
		}

		bool IsOwnedInstallRetry => _item.IsOwnedMsiRetryPending && _item.Pending?.Deployment is not (CurrentToolDeploymentInfo or MsiRepairDeploymentInfo);
		bool IsOwnedRemoveRetry => _item.IsOwnedMsiRetryPending && _item.Pending?.Deployment is CurrentToolDeploymentInfo;

		bool CanRetryPendingOperation(PendingToolDeploymentInfo? pending, bool hasUsableCurrent)
			=> pending is { Failed: true, Deployment: not null } && (pending.Deployment switch
			{
				MsiRepairDeploymentInfo => _item.CanRepair,
				CurrentToolDeploymentInfo => CanRemove && (hasUsableCurrent || IsOwnedRemoveRetry),
				_ => CanInstall,
			});

		public async Task StatusBadgeCommandAsync()
		{
			if (!AreActionsEnabled)
			{
				return;
			}
			if (IsMetadataOnly)
			{
				ShowMetadataDetails();
				return;
			}
			if (ActiveMigration is MigrationItemViewModel migration)
			{
				migration.Migrate();
				return;
			}
			if (ShowRetrySaving)
			{
				await RetrySavingAsync();
				return;
			}
			if (ShowRecheckLocation)
			{
				await RecheckLocationAsync();
				return;
			}
			PendingToolDeploymentInfo? pending = _item.Pending;
			if (String.Equals(StatusText, "Retry", StringComparison.Ordinal) && pending?.Deployment != null)
			{
				if (pending.Deployment is MsiRepairDeploymentInfo)
				{
					Repair();
				}
				else if (pending.Deployment is CurrentToolDeploymentInfo)
				{
					Remove();
				}
				else if (_item.Current == null)
				{
					await AddAsync();
				}
				else
				{
					await UpdateAsync();
				}
			}
			else if (String.Equals(StatusText, "Update", StringComparison.Ordinal))
			{
				await UpdateAsync();
			}
			else if (String.Equals(StatusText, "Install", StringComparison.Ordinal))
			{
				await AddAsync();
			}
		}

		public void SecondaryBadgeCommand()
		{
			if (String.Equals(SecondaryBadgeText, "Run", StringComparison.Ordinal))
			{
				Run();
			}
			else if (String.Equals(SecondaryBadgeText, "Open", StringComparison.Ordinal))
			{
				OpenFolder();
			}
		}
	}
}
