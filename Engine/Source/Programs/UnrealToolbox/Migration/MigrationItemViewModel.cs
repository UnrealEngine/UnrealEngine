// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using CommunityToolkit.Mvvm.ComponentModel;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	enum MigrationItemState
	{
		Ready,
		Uninstalling,
		Installing,
		Completed,
		Failed,
		AlreadyMigrated,
		MissingSource,
		MissingTarget,
		CheckingSource,
		RecoveryRequired
	}

	partial class MigrationItemViewModel : ObservableObject, IDisposable
	{
		readonly ToolMigrationEntry _entry;
		readonly Func<bool, string?> _savePending;
		readonly Func<bool> _canStart;
		readonly ILogger? _logger;
		PendingToolDeploymentInfo? _pendingBeforeStart;
		IToolCatalogItem? _ugsItem;
		IToolCatalogItem? _targetItem;
		bool? _ugsInstalled;
		bool _hasAttempt;
		bool _removalConfirmed;
		bool _disposed;
		string? _failure;
		string _failureSummary = "Migration failed";

		public ToolMigrationEntry Entry => _entry;
		public string TargetSourceLabel => _entry.TargetSourceLabel;
		public bool IsConfigured { get; }
		public string ActionText => _hasAttempt ? "Retry" : "Migrate";
		public event Action? OnMigrationChanged;

		[ObservableProperty]
		string _statusText = String.Empty;

		[ObservableProperty]
		string _statusDetail = String.Empty;

		[ObservableProperty]
		bool _isBusy;

		[ObservableProperty]
		bool _canMigrate;

		[ObservableProperty]
		MigrationItemState _state;

		public MigrationItemViewModel(ToolMigrationEntry entry, IToolCatalogItem? ugsItem, IToolCatalogItem? targetItem, bool needsRecovery = false, Func<bool, string?>? savePending = null, Func<bool>? canStart = null, ILogger? logger = null, bool isConfigured = true)
		{
			_entry = entry.Normalize();
			IsConfigured = isConfigured;
			_logger = logger;
			_savePending = savePending ?? (_ => null);
			_canStart = canStart ?? (() => true);
			_hasAttempt = needsRecovery;
			// No UGS item yet means unknown, not removed, so recovery cannot finish before discovery confirms it
			UpdateCatalogItems(ugsItem, targetItem, ugsItem == null ? null : ugsItem.Current != null);
		}

		public void UpdateCatalogItems(IToolCatalogItem? ugsItem, IToolCatalogItem? targetItem, bool? ugsInstalled)
		{
			// Keep observing an in-flight operation even if discovery omits its row first.
			if (State == MigrationItemState.Uninstalling && ugsItem == null)
			{
				ugsItem = _ugsItem;
			}
			if (State == MigrationItemState.Installing && targetItem == null)
			{
				targetItem = _targetItem;
			}
			if (ugsInstalled == true && ugsItem?.Current != null)
			{
				_removalConfirmed = false;
			}
			Unsubscribe();
			_ugsItem = ugsItem;
			_targetItem = targetItem;
			_ugsInstalled = ugsInstalled;
			if (_ugsItem != null)
			{
				_ugsItem.OnItemChanged += OnItemChanged;
			}
			if (_targetItem != null)
			{
				_targetItem.OnItemChanged += OnItemChanged;
			}
			OnItemChanged();
		}

		bool TargetReady => _targetItem is { Latest: not null, IsInstallReady: true }
			&& _entry.MatchesTarget(_targetItem.Id, _targetItem.Source)
			&& _targetItem.Pending is not { Failed: false } && String.IsNullOrWhiteSpace(_targetItem.LifecycleError);

		bool TargetInstalled => _targetItem is { Current: not null, Pending: null }
			&& _entry.MatchesTarget(_targetItem.Id, _targetItem.Source)
			&& String.IsNullOrWhiteSpace(_targetItem.LifecycleError);

		bool CanRemoveSource => _ugsItem is { Current: not null } && _ugsItem.Pending is not { Failed: false }
			&& _ugsItem.RequiredByNames.Count == 0 && String.IsNullOrWhiteSpace(_ugsItem.LifecycleError);

		public void RefreshCanMigrate()
		{
			bool actionable = State is MigrationItemState.Ready or MigrationItemState.RecoveryRequired or MigrationItemState.Failed;
			bool sourceReady = _hasAttempt && (_removalConfirmed || _ugsInstalled == false) || _ugsInstalled == true && CanRemoveSource;
			bool readyOnItsOwn = IsConfigured && !_disposed && actionable && _ugsInstalled.HasValue && sourceReady && (TargetReady || TargetInstalled);
			CanMigrate = readyOnItsOwn && _canStart();
			WaitingOnOthers = readyOnItsOwn && !CanMigrate;
		}

		// Only something outside this tool, such as another migration, stops it from starting
		public bool WaitingOnOthers { get; private set; }

		public void Migrate()
		{
			RefreshCanMigrate();
			if (!CanMigrate)
			{
				return;
			}
			string? startFailure = _savePending(true);
			if (startFailure != null)
			{
				Fail(startFailure, "Not started");
				return;
			}
			_hasAttempt = true;
			_failure = null;
			OnPropertyChanged(nameof(ActionText));
			if (_removalConfirmed || _ugsInstalled == false)
			{
				BeginInstall();
				return;
			}
			_pendingBeforeStart = _ugsItem?.Pending;
			SetState(MigrationItemState.Uninstalling);
			try
			{
				_ugsItem!.Uninstall();
			}
			catch (OperationCanceledException exception)
			{
				_logger?.LogInformation(exception, "UGS removal was cancelled for {ToolId}", _entry.UgsToolId);
				Fail("UGS removal was cancelled. Refresh tool status and retry.", "Removal cancelled");
			}
			catch (Exception exception)
			{
				_logger?.LogWarning(exception, "Unable to start UGS removal for {ToolId}", _entry.UgsToolId);
				Fail("UGS removal could not start. Check the log and retry.", "Removal failed");
			}
		}

		void BeginInstall()
		{
			if (TargetInstalled)
			{
				Complete();
				return;
			}
			if (!TargetReady)
			{
				Fail($"UGS removal completed, but the {TargetSourceLabel} target is unavailable. Refresh and retry.", "Target unavailable");
				return;
			}
			_pendingBeforeStart = _targetItem?.Pending;
			SetState(MigrationItemState.Installing);
			try
			{
				_targetItem!.Install();
			}
			catch (OperationCanceledException exception)
			{
				_logger?.LogInformation(exception, "Target installation was cancelled for {ToolId}", _entry.TargetToolId);
				Fail($"{TargetSourceLabel} installation was cancelled. Refresh tool status and retry.", "Install cancelled");
			}
			catch (Exception exception)
			{
				_logger?.LogWarning(exception, "Unable to start target installation for {ToolId}", _entry.TargetToolId);
				Fail($"{TargetSourceLabel} installation could not start. Check the log and retry.", "Install failed");
			}
		}

		void OnItemChanged()
		{
			if (_disposed)
			{
				return;
			}
			if (State == MigrationItemState.Uninstalling)
			{
				if (_ugsItem?.Pending is { Failed: true } pending && !ReferenceEquals(pending, _pendingBeforeStart))
				{
					Fail(pending.Message ?? "UGS removal failed.", "Removal failed");
				}
				else if (!String.IsNullOrWhiteSpace(_ugsItem?.LifecycleError))
				{
					Fail(_ugsItem.LifecycleError, "Removal failed");
				}
				else if (_ugsItem is { Current: null, Pending: null })
				{
					_removalConfirmed = true;
					BeginInstall();
				}
				return;
			}
			if (State == MigrationItemState.Installing)
			{
				if (_targetItem != null && !_entry.MatchesTarget(_targetItem.Id, _targetItem.Source))
				{
					Fail("The destination source changed. Restore the configured source before retrying.", "Source changed");
					return;
				}
				if (_targetItem?.Pending is { Failed: true } pending && !ReferenceEquals(pending, _pendingBeforeStart))
				{
					Fail(pending.Message ?? $"{TargetSourceLabel} installation failed.", "Install failed");
				}
				else if (!String.IsNullOrWhiteSpace(_targetItem?.LifecycleError))
				{
					Fail(_targetItem.LifecycleError, "Install failed");
				}
				else if (TargetInstalled)
				{
					Complete();
				}
				return;
			}
			if (_hasAttempt && _ugsInstalled == false && TargetInstalled)
			{
				Complete();
			}
			else if (!_hasAttempt && _removalConfirmed && TargetInstalled)
			{
				SetState(MigrationItemState.AlreadyMigrated);
			}
			else if (!_ugsInstalled.HasValue)
			{
				SetState(MigrationItemState.CheckingSource);
			}
			else if (_failure != null)
			{
				SetState(MigrationItemState.Failed);
			}
			else if (_hasAttempt)
			{
				SetState(MigrationItemState.RecoveryRequired);
			}
			else if (_ugsInstalled == false)
			{
				SetState(TargetInstalled ? MigrationItemState.AlreadyMigrated : MigrationItemState.MissingSource);
			}
			else if (_ugsItem?.Current == null)
			{
				SetState(MigrationItemState.CheckingSource);
			}
			else
			{
				SetState(TargetReady || TargetInstalled ? MigrationItemState.Ready : MigrationItemState.MissingTarget);
			}
		}

		void Complete()
		{
			string? finishFailure = _savePending(false);
			if (finishFailure != null)
			{
				Fail(finishFailure, "Cannot finish");
				return;
			}
			_hasAttempt = false;
			_failure = null;
			OnPropertyChanged(nameof(ActionText));
			SetState(MigrationItemState.Completed);
		}

		void Fail(string message, string summary = "Migration failed")
		{
			_failure = message;
			_failureSummary = summary;
			SetState(MigrationItemState.Failed);
		}

		void SetState(MigrationItemState state)
		{
			State = state;
			IsBusy = state is MigrationItemState.Uninstalling or MigrationItemState.Installing;
			StatusDetail = state switch
			{
				MigrationItemState.Ready => CanRemoveSource ? "Ready" : "UGS removal is blocked. Check dependencies or tool status.",
				MigrationItemState.Uninstalling => "Removing UGS version...",
				MigrationItemState.Installing => $"Installing {TargetSourceLabel} version...",
				MigrationItemState.Completed => "Migrated",
				MigrationItemState.Failed => _failure ?? "Migration failed. Check the tool status and retry.",
				MigrationItemState.AlreadyMigrated => $"{TargetSourceLabel} version installed",
				MigrationItemState.MissingSource => "UGS version not installed",
				MigrationItemState.MissingTarget => $"{TargetSourceLabel} version unavailable",
				MigrationItemState.CheckingSource => "Waiting for successful UGS discovery and matching catalog state",
				MigrationItemState.RecoveryRequired => IsConfigured ? "Unfinished migration. Refresh tool status, then retry to continue." : "Unfinished migration is no longer configured. Restore the Toolbox mapping in the tool's UGS definition before retrying.",
				_ => String.Empty,
			};
			StatusText = state switch
			{
				MigrationItemState.Failed => _failureSummary,
				MigrationItemState.CheckingSource => "Checking UGS...",
				MigrationItemState.Ready when !CanRemoveSource => "Removal blocked",
				MigrationItemState.RecoveryRequired => IsConfigured ? "Recovery needed" : "Mapping unavailable",
				_ => StatusDetail,
			};
			RefreshCanMigrate();
			OnMigrationChanged?.Invoke();
		}

		void Unsubscribe()
		{
			if (_ugsItem != null)
			{
				_ugsItem.OnItemChanged -= OnItemChanged;
			}
			if (_targetItem != null)
			{
				_targetItem.OnItemChanged -= OnItemChanged;
			}
		}

		public void Dispose()
		{
			_disposed = true;
			Unsubscribe();
		}
	}
}
