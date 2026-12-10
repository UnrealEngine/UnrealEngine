// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Runtime.CompilerServices;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		static void ThrowIfLifecycleTransitionBlocked(ItemState state)
		{
			if (state.LifecycleTransitionBlocked)
			{
				throw new OperationCanceledException("The lifecycle owner changed. Confirm the transition before making changes.");
			}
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

		bool QueueUninstall(Item item, ToolRemovalSnapshot? expected = null, bool requestedByMcp = false, bool skipRefusedUninstallCommand = false)
		{
			ItemState state = GetItemStateSnapshot(item);
			ValidateRemovalSnapshot(item, expected);
			if (state.ToolOwnedIntegration != null || state.InvalidToolOwnedState != null)
			{
				return false;
			}
			if (state.LifecycleTransitionBlocked || state.SaveRecovery != null || !TryBeginMsiLifecycleOperation(item))
			{
				return false;
			}
			bool usesCustomManagedRoot = false;
			if (UsesManagedRoot(item))
			{
				if (!TryGetPersistedManagedRoot(item, requireWritable: true, out string? managedToolsRoot, out string? error))
				{
					SetLifecycleError(item, error ?? "The managed tools folder is unavailable.");
					return false;
				}
				usesCustomManagedRoot = !ManagedToolStorage.IsSamePath(managedToolsRoot!, _toolsDir.FullName);
			}

			lock (_workerThreadLockObject)
			{
				ValidateRemovalSnapshot(item, expected);
				if (item._state.LifecycleTransitionBlocked || item._state.SaveRecovery != null)
				{
					return false;
				}
				IReadOnlyList<string> dependentNames = GetCurrentDependentNames(item.Id);
				if (dependentNames.Count > 0)
				{
					_logger.LogWarning("Cannot uninstall '{ToolName}': required by {Dependents}", item.Id, String.Join(", ", dependentNames));
					return false;
				}

				DeploymentTask? lastDeploymentTask = item._deploymentTask;
				if (item._state.Current != null)
				{
					ToolDeploymentInfo deploymentInfo = item._state.Current;
					item._deploymentTask = new DeploymentTask(deploymentInfo,
						CreateManagedActivity(item, deploymentInfo, ToolActivityKind.Remove, ToolActivityOrigin.User,
							token => UninstallDeploymentAsync(item, deploymentInfo, usesCustomManagedRoot, expected, requestedByMcp, skipRefusedUninstallCommand, token)), lastDeploymentTask, usesCustomManagedRoot);
					return true;
				}
				return false;
			}
		}

		// Offered while the msiexec rule refuses the current deployment's own uninstall command, which a new release cannot change, and only where
		// Remove itself would be offered. MSI-based and UGS tools have their own removal, and a local tool is not removed by Toolbox.
		// Dependents are checked by the caller. The cheap state checks come first, and the name-only command check last.
		static bool CanRemoveWithoutUninstallCommand(ToolId toolId, ItemState state)
			=> state.Current is { Dir: not null } current
				&& state.Pending is not { Failed: false } && state.SaveRecovery == null && !state.LifecycleTransitionBlocked
				&& String.IsNullOrWhiteSpace(state.LifecycleError)
				&& state.ToolOwnedIntegration == null && state.InvalidToolOwnedState == null
				&& state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
				&& !toolId.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase)
				&& !IsMsiLifecycleBlocked(state) && !state.IsManifestMsi && !IsLegacyMsi(state) && state.CurrentMsiProductCode == null
				&& IsUninstallCommandRefusedByName(current, out _);

		// Removes the current deployment through the normal removal path, skipping only the refused uninstall command, so the user is not left
		// with a tool that can be neither removed nor updated. Toolbox UI only, after the user confirms. Completes once the removal is queued.
		async Task RemoveWithoutUninstallCommandAsync(Item item, CurrentToolDeploymentInfo expectedDeployment, bool requestedByMcp = false)
		{
			if (requestedByMcp)
			{
				throw new InvalidOperationException("Removing a tool without running its uninstall command needs the user's confirmation, so it must be done in Unreal Toolbox.");
			}
			ToolRemovalSnapshot snapshot = GetRemovalWithoutUninstallCommandSnapshot(item, expectedDeployment);
			// The probe reads the process list, so it runs off the UI thread.
			await Task.Run(() => ThrowIfToolProcessRunning(expectedDeployment.Dir));
			if (GetRemovalWithoutUninstallCommandSnapshot(item, expectedDeployment) != snapshot
				|| !QueueUninstall(item, snapshot, requestedByMcp: false, skipRefusedUninstallCommand: true))
			{
				throw new InstallationChangedException();
			}
		}

		ToolRemovalSnapshot GetRemovalWithoutUninstallCommandSnapshot(Item item, CurrentToolDeploymentInfo expectedDeployment)
		{
			lock (_workerThreadLockObject)
			{
				if (!ReferenceEquals(item._state.Current, expectedDeployment) || item._deploymentTask is { IsCompleted: false }
					|| !CanRemoveWithoutUninstallCommand(item.Id, item._state)
					|| CreateRemovalSnapshot(item.Id, item._state) is not ToolRemovalSnapshot snapshot)
				{
					throw new InstallationChangedException();
				}
				IReadOnlyList<string> dependentNames = GetCurrentDependentNames(item.Id);
				if (dependentNames.Count != 0)
				{
					throw new ToolRequiredByException(dependentNames);
				}
				return snapshot;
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

		static bool IsInstalledManagedPortable(ItemState state)
			=> !state.IsManifestMsi && !IsLegacyMsi(state)
				&& state.ToolOwnedIntegration == null && state.InvalidToolOwnedState == null
				&& state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
				&& state.Current?.Config is { Installer: null } config && IsManagedPortable(config, postInstallPending: state.PostInstallPending);

		// A release that fixes a failing setup action must be able to install. Rerunning setup alone
		// would repeat the retained release's failure on every Update.
		// Only a managed archive qualifies. Replacing any other installation runs its uninstall, update,
		// or Windows Installer step, and a failure after the uninstall step leaves the tool uninstalled.
		static bool ReplacesPendingSetup(ItemState state, MarketplaceToolDeployment? offered)
			=> offered is { IsCached: false } && state.Current is { } retained && offered.Id != retained.Id && IsInstalledManagedPortable(state);

		void UpdateMarketplaceDeployment(Item item, MarketplaceToolDeployment deployment, bool isAutomaticUpdate = false, Guid? operationId = null, bool requestedByMcp = false)
		{
			lock (_workerThreadLockObject)
			{
				if (item._state.PostInstallPending && item._state.Current is { } retained)
				{
					if (isAutomaticUpdate)
					{
						return;
					}
					if (!ReplacesPendingSetup(item._state, deployment))
					{
						deployment = CreatePostInstallationRetry(retained);
					}
				}
				if (item._state.LifecycleTransitionBlocked || item._state.SaveRecovery != null || (!isAutomaticUpdate && ShouldIgnoreManualDeployment(item)) || ((isAutomaticUpdate || !CanResumeRetainedMsi(item._state, deployment.Id)) && !TryBeginMsiLifecycleOperation(item)))
				{
					return;
				}
			}
			if (deployment.IsCached)
			{
				RequestRefreshPass(requestedByMcp);
				return;
			}
			if (item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
			{
				QueueUnrealGameSyncDeployment(item, deployment, isAutomaticUpdate, operationId, requestedByMcp);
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
				if (item._state.LifecycleTransitionBlocked || item._state.SaveRecovery != null || (!isAutomaticUpdate && ShouldIgnoreManualDeployment(item)))
				{
					return;
				}
				if (isAutomaticUpdate
					&& (!IsAutomaticUpdateEnabled(item) || item._state.PostInstallPending || (lastDeploymentTask != null
					&& !lastDeploymentTask.IsCompleted
					&& (!lastDeploymentTask.IsAutomaticUpdate || lastDeploymentTask.Deployment.Id == deployment.Id))))
				{
					return;
				}

				ToolDeploymentInfo deploymentInfo = new ToolDeploymentInfo(deployment.Id, deployment.Version);
				item._deploymentTask = new DeploymentTask(deploymentInfo,
					CreateManagedActivity(item, deploymentInfo, null, isAutomaticUpdate ? ToolActivityOrigin.Automatic : ToolActivityOrigin.User,
						token =>
						{
							ThrowIfAutomaticUpdatePaused(item, deploymentInfo, isAutomaticUpdate);
							return UpdateMarketplaceDeploymentAsync(item, deployment, deploymentInfo, managedToolsRoot, usesCustomManagedRoot, null, requestedByMcp, isAutomaticUpdate, token);
						}, operationId), lastDeploymentTask, usesCustomManagedRoot, isAutomaticUpdate);
				UpdateStateAndNotify(item, state => state with
				{
					Pending = new PendingToolDeploymentInfo(false, $"Preparing {deployment.Version}", deploymentInfo),
					LifecycleError = null,
				});
			}
		}

		// A Toolbox update can be staged while a queued automatic update waits for the previous task to stop.
		// The next refresh after the restart offers the update again.
		void ThrowIfAutomaticUpdatePaused(Item item, ToolDeploymentInfo deploymentInfo, bool isAutomaticUpdate)
		{
			if (isAutomaticUpdate && _isToolboxUpdatePending())
			{
				// A newer deployment queued behind this one already shows its own progress.
				UpdateStateAndNotify(item, state => state.Pending is { Failed: false } && state.Pending.Deployment != deploymentInfo ? state : state with { Pending = null });
				throw new OperationCanceledException();
			}
		}

		// Caller holds the worker lock so queued work is visible before another request is admitted.
		static bool ShouldIgnoreManualDeployment(Item item)
		{
			DeploymentTask? task = item._deploymentTask;
			// A terminal failure is retryable even while its task finishes persisting the result.
			return item._state.LifecycleTransitionBlocked || item._state.SaveRecovery != null || (task != null && !task.IsCompleted && item._state.Pending?.Failed != true);
		}

		void QueueMarketplaceDeployment(Item item, ManagedToolInstallRequest? request, TaskCompletionSource? queueCompletion = null, bool requestedByMcp = false)
		{
			try
			{
				ItemState state;
				MarketplaceToolDeployment? deployment;
				lock (_workerThreadLockObject)
				{
					if (ShouldIgnoreManualDeployment(item))
					{
						queueCompletion?.TrySetResult();
						return;
					}
					state = item._state;
					if (state.ToolOwnedIntegration != null || state.InvalidToolOwnedState != null)
					{
						queueCompletion?.TrySetResult();
						return;
					}
					deployment = state.LatestMarketplace;
					if (state.PostInstallPending && state.Current is { } retained && !ReplacesPendingSetup(state, deployment))
					{
						deployment = CreatePostInstallationRetry(retained);
					}
					if (CanResumeRetainedMsi(state, state.MsiLifecycleIntent?.DeploymentId) && state.MsiLifecycleIntent is MsiLifecycleIntent intent)
					{
						RetainedMsiPackageSource packageSource = GetRetainedMsiPackageSource(intent.ExpectedPackageSha256, intent.DeploymentId, state.LatestMarketplace);
						if (packageSource == RetainedMsiPackageSource.Unavailable)
						{
							SetLifecycleError(item, RetainedMsiPackageUnavailableMessage);
							queueCompletion?.TrySetResult();
							return;
						}
						deployment = packageSource == RetainedMsiPackageSource.Download
							? state.LatestMarketplace
							: new MarketplaceToolDeployment(intent.DeploymentId, intent.MarketplaceVersion)
							{
								ExtractAsync = (_, _) => throw new InvalidOperationException("An interrupted installation must use its retained package."),
							};
					}
					if (CanResumeRetainedMsi(state, state.MsiLifecycleIntent?.DeploymentId) && state.MsiLifecycleIntent != null && request != null
						&& !ManagedToolStorage.IsSamePath(request.ManagedToolsRoot, state.MsiLifecycleIntent.ManagedStagingRoot))
					{
						SetLifecycleError(item, InstallHandoffRootChangedMessage);
						queueCompletion?.TrySetResult();
						return;
					}
					if (IsMsiLifecycleBlocked(state) && !CanResumeRetainedMsi(state, deployment?.Id))
					{
						SetMsiLifecycleBlocked(item, state.LifecycleError ?? MsiLifecycleRecoveryRequiredMessage);
						queueCompletion?.TrySetResult();
						return;
					}
				}
				if (deployment == null)
				{
					queueCompletion?.TrySetResult();
					return;
				}
				if (state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
				{
					if (request == null)
					{
						QueueUnrealGameSyncDeployment(item, deployment, isAutomaticUpdate: false, requestedByMcp: requestedByMcp);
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
					UpdateMarketplaceDeployment(item, deployment, requestedByMcp: requestedByMcp);
					queueCompletion?.TrySetResult();
					return;
				}
				if (deployment.IsCached)
				{
					RequestRefreshPass(requestedByMcp);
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
						CreateManagedActivity(item, deploymentInfo, null, ToolActivityOrigin.User,
							token => PersistManagedRootAndUpdateMarketplaceDeploymentAsync(item, deployment, deploymentInfo, normalizedRoot, previousState, usesCustomManagedRoot, queueCompletion, requestedByMcp, token)),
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
			bool requestedByMcp,
			CancellationToken cancellationToken)
		{
			using ToolboxSentry.Operation? operation = _sentry.StartOperation("tool.install");
			operation?.SetTag("tool.id", item.Id.ToString());
			try
			{
				await SaveStateAsync(CancellationToken.None);
			}
			catch (Exception ex)
			{
				operation?.Fail(ex, capture: false);
				CaptureOperationFailure(ex, "tool.install");
				_logger.LogWarning(ex, "Unable to persist managed tools folder for {ToolId}", item.Id);
				UpdateStateAndNotify(item, currentState => String.Equals(currentState.ManagedToolsRoot, normalizedRoot, StringComparison.Ordinal)
					&& currentState.Pending?.Deployment == deploymentInfo
						? currentState with
						{
							ManagedToolsRoot = previousState.ManagedToolsRoot,
							Pending = new PendingToolDeploymentInfo(false, "The managed tools folder could not be saved.", deploymentInfo),
							LifecycleError = "The managed tools folder could not be saved.",
							SaveRecovery = new PendingStateSave(currentState with { Pending = previousState.Pending, LifecycleError = null }, RequestCleanup: false),
						}
						: currentState);
				queueCompletion?.TrySetResult();
				return;
			}

			queueCompletion?.TrySetResult();
			await UpdateMarketplaceDeploymentAsync(item, deployment, deploymentInfo, normalizedRoot, usesCustomManagedRoot, operation, requestedByMcp, isAutomaticUpdate: false, cancellationToken);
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
				UpdateStateAndNotify(item, state => state.SaveRecovery == null && String.Equals(state.LifecycleError, expectedError, StringComparison.Ordinal)
					? state with { LifecycleError = null }
					: state);
			}
		}

		void QueueUnrealGameSyncDeployment(Item item, MarketplaceToolDeployment deployment, bool isAutomaticUpdate, Guid? operationId = null, bool requestedByMcp = false)
		{
			if (deployment.IsCached)
			{
				RequestRefreshPass(requestedByMcp);
				return;
			}
			bool usesCustomManagedRoot = false;
			lock (_workerThreadLockObject)
			{
				DeploymentTask? lastDeploymentTask = item._deploymentTask;
				if (item._state.LifecycleTransitionBlocked || item._state.SaveRecovery != null || (!isAutomaticUpdate && ShouldIgnoreManualDeployment(item)))
				{
					return;
				}
				if (isAutomaticUpdate
					&& (!IsAutomaticUpdateEnabled(item) || (lastDeploymentTask != null
					&& !lastDeploymentTask.IsCompleted
					&& (!lastDeploymentTask.IsAutomaticUpdate || lastDeploymentTask.Deployment.Id == deployment.Id))))
				{
					return;
				}

				ToolDeploymentInfo deploymentInfo = new ToolDeploymentInfo(deployment.Id, deployment.Version);
				item._deploymentTask = new DeploymentTask(deploymentInfo,
					CreateManagedActivity(item, deploymentInfo, null, isAutomaticUpdate ? ToolActivityOrigin.Automatic : ToolActivityOrigin.User,
						token =>
						{
							ThrowIfAutomaticUpdatePaused(item, deploymentInfo, isAutomaticUpdate);
							return UpdateUnrealGameSyncDeploymentAsync(item, deployment, deploymentInfo, usesCustomManagedRoot, requestedByMcp, token);
						}, operationId), lastDeploymentTask, usesCustomManagedRoot, isAutomaticUpdate);
				UpdateStateAndNotify(item, state => state with
				{
					Pending = new PendingToolDeploymentInfo(false, $"Preparing {deployment.Version}", deploymentInfo),
					LifecycleError = null,
				});
			}
		}

		async Task UpdateUnrealGameSyncDeploymentAsync(Item item, MarketplaceToolDeployment deployment, ToolDeploymentInfo deploymentInfo, bool usesCustomManagedRoot, bool requestedByMcp, CancellationToken cancellationToken)
		{
			ItemState stateBeforeUpdate = GetItemStateSnapshot(item);
			bool isUpdate = stateBeforeUpdate.Current != null;
			using ToolboxSentry.Operation? operation = _sentry.StartOperation(isUpdate ? "tool.update" : "tool.install");
			operation?.SetTag("tool.id", item.Id.ToString());
			operation?.SetTag("source.kind", "UnrealGameSync");
			Stopwatch stopwatch = Stopwatch.StartNew();
			ToolboxTelemetryFailureStage failureStage = ToolboxTelemetryFailureStage.Preparation;
			try
			{
				// `ugs tools -Install` runs the install action the tool defines, which can start an installer.
				if (requestedByMcp)
				{
					throw new McpInstallerRefusedException();
				}
				if (isUpdate && !await CloseApplicationBeforeUpdateAsync(item, cancellationToken))
				{
					return;
				}
				ThrowIfToolProcessRunning(stateBeforeUpdate.Current?.Dir);
				CurrentToolDeploymentInfo current;
				// Legacy synthetic folders do not change ownership of an existing UGS installation.
				if (stateBeforeUpdate.Current is { } externalCurrent)
				{
					UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, $"Updating to {deployment.Version}", deploymentInfo), LifecycleError = null });
					failureStage = ToolboxTelemetryFailureStage.DeploymentApplication;
					using (ToolboxSentry.Operation? stage = _sentry.StartChild("ugs.install_handoff"))
					{
						try
						{
							await deployment.ExtractAsync(new DirectoryInfo(AppContext.BaseDirectory), cancellationToken);
							stage?.SetOutcome("success");
						}
						catch (Exception ex)
						{
							stage?.Fail(ex, capture: false);
							throw;
						}
					}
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
						operation?.SetOutcome("invalid_path", Sentry.SpanStatus.FailedPrecondition);
						return;
					}
					ThrowIfToolProcessRunning(toolDir);
					UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, $"Updating to {deployment.Version}", deploymentInfo), LifecycleError = null });
					DirectoryReference.CreateDirectory(toolDir);
					failureStage = ToolboxTelemetryFailureStage.DeploymentApplication;
					using (ToolboxSentry.Operation? stage = _sentry.StartChild("ugs.install_handoff"))
					{
						try
						{
							await deployment.ExtractAsync(toolDir.ToDirectoryInfo(), cancellationToken);
							stage?.SetOutcome("success");
						}
						catch (Exception ex)
						{
							stage?.Fail(ex, capture: false);
							throw;
						}
					}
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
					operation?.Fail(ex, capture: false);
					CaptureOperationFailure(ex, "catalog.persist");
					_logger.LogWarning(ex, "Unable to persist UnrealGameSync deployment state for {ToolId}", item.Id);
					RestoreAfterCommitFailure(item, stateBeforeUpdate, deploymentInfo, requestCleanup: false);
					RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), new ToolOperationResult(false, ClassifyErrorKind(ex), null, ToolboxTelemetryInstallKind.DownloadOnly, RequiresElevation: false, FailureStage: ToolboxTelemetryFailureStage.StatePersistence), usesCustomManagedRoot);
					return;
				}
				operation?.SetOutcome("success");
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, null, ToolboxTelemetryInstallKind.DownloadOnly, RequiresElevation: false), usesCustomManagedRoot);
			}
			catch (OperationCanceledException)
			{
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, "Cancelled.", deploymentInfo) });
				await SaveTerminalStateAsync(item, deploymentInfo, ToolboxTelemetryErrorKind.Cancelled, failureStage, isUpdate, stopwatch, usesCustomManagedRoot, requestCleanup: false, operation: operation);
			}
			catch (Exception ex)
			{
				bool refused = IsExpectedRefusal(ex);
				FailSentryOperation(operation, ex);
				CaptureOperationFailure(ex, isUpdate ? "tool.update" : "tool.install", item.Id);
				LogDeploymentFailure(item, deploymentInfo, ex, "Error updating UnrealGameSync deployment");
				if (refused)
				{
					RememberRefusal(item, deploymentInfo.Id, ex);
				}
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, GetDeploymentFailureMessage(item._state.Name, ex), deploymentInfo, ShowLogLink: !refused) });
				await SaveTerminalStateAsync(item, deploymentInfo, ClassifyErrorKind(ex), failureStage, isUpdate, stopwatch, usesCustomManagedRoot, requestCleanup: false, operation: operation, refused: refused);
			}
		}

		async Task SaveTerminalStateAsync(Item item, ToolDeploymentInfo deploymentInfo, ToolboxTelemetryErrorKind errorKind, ToolboxTelemetryFailureStage failureStage, bool isUpdate, Stopwatch stopwatch, bool usesCustomManagedRoot, bool requestCleanup = true, ToolboxSentry.Operation? operation = null, bool refused = false)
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
				CaptureOperationFailure(ex, "catalog.persist");
				_logger.LogWarning(ex, "Unable to complete terminal deployment state at {FailureStage} for {ToolId}", terminalStage, item.Id);
				RestoreAfterCommitFailure(item, GetItemStateSnapshot(item), deploymentInfo, requestCleanup: requestCleanup);
			}
			ToolOperationResult result = new ToolOperationResult(false, errorKind, null, ToolboxTelemetryInstallKind.Unknown, RequiresElevation: false, FailureStage: failureStage, Refused: refused);
			if (refused)
			{
				CompleteSentryToolOperation(operation, result);
			}
			else
			{
				operation?.SetOutcome(errorKind.ToString(), errorKind == ToolboxTelemetryErrorKind.Cancelled ? Sentry.SpanStatus.Cancelled : Sentry.SpanStatus.InternalError);
			}
			RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), result, usesCustomManagedRoot);
		}

		async Task UpdateMarketplaceDeploymentAsync(Item item, MarketplaceToolDeployment deployment, ToolDeploymentInfo deploymentInfo, string? managedToolsRoot, bool usesCustomManagedRoot, ToolboxSentry.Operation? parentOperation, bool requestedByMcp, bool isAutomaticUpdate, CancellationToken cancellationToken)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			ItemState previousState = GetItemStateSnapshot(item);
			CurrentToolDeploymentInfo? currentBeforeUpdate = previousState.Current;
			bool isUpdate = currentBeforeUpdate != null;
			using ToolboxSentry.Operation? ownedOperation = parentOperation == null ? _sentry.StartOperation(isUpdate ? "tool.update" : "tool.install") : null;
			ToolboxSentry.Operation? operation = parentOperation ?? ownedOperation;
			operation?.SetTag("tool.id", item.Id.ToString());
			ToolOperationContext operationContext = new ToolOperationContext { RequestedByMcp = requestedByMcp };
			ToolboxTelemetryFailureStage failureStage = ToolboxTelemetryFailureStage.Preparation;
			DirectoryReference? promotionDirectory = null;
			IDisposable? mutation = null;
			bool isManifestMsiReplacement = currentBeforeUpdate != null
				&& currentBeforeUpdate.Id != deploymentInfo.Id
				&& previousState.IsManifestMsi;
			try
			{
				await WaitForToolCleanupAsync(item.Id, cancellationToken);
				ThrowIfLifecycleTransitionBlocked(GetItemStateSnapshot(item));
				if (isUpdate && !await CloseApplicationBeforeUpdateAsync(item, cancellationToken))
				{
					return;
				}
				mutation = AcquireToolMutation(item.Id.ToString());
				// An automatic update that was queued before setup became pending only reruns setup.
				if (previousState.PostInstallPending && currentBeforeUpdate is { Dir: not null } && (isAutomaticUpdate || !ReplacesPendingSetup(previousState, deployment)))
				{
					ThrowIfToolProcessRunning(currentBeforeUpdate.Dir);
					ToolOperationResult retryResult = await CompletePostInstallationAsync(item,
						new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, null, ToolboxTelemetryInstallKind.DownloadOnly, currentBeforeUpdate.Config.RequiresElevation), operationContext, cancellationToken);
					try
					{
						_requestCleanup();
					}
					catch (Exception ex)
					{
						CaptureOperationFailure(ex, "catalog.persist");
						_logger.LogWarning(ex, "Unable to request cleanup after setup for {ToolId}", item.Id);
						RestoreAfterCommitFailure(item, GetItemStateSnapshot(item), deploymentInfo);
						if (retryResult.Success)
						{
							retryResult = retryResult with { Success = false, ErrorKind = ClassifyErrorKind(ex), FailureStage = ToolboxTelemetryFailureStage.CleanupRequest };
						}
					}
					CompleteSentryToolOperation(operation, retryResult);
					RecordToolOperation(item, currentBeforeUpdate, isUpdate, GetElapsedMilliseconds(stopwatch), retryResult, usesCustomManagedRoot);
					return;
				}
				if (currentBeforeUpdate?.Id == deploymentInfo.Id && IsManagedPortable(currentBeforeUpdate.Config))
				{
					UpdateStateAndNotify(item, state => state with { Pending = null });
					return;
				}
				if (managedToolsRoot != null && !ManagedToolStorage.TryClaimToolDirectory(managedToolsRoot, item.Id, out string? ownershipError))
				{
					string error = ownershipError ?? "The managed tool folder cannot be claimed.";
					UpdateStateAndNotify(item, state => state with
					{
						Pending = new PendingToolDeploymentInfo(true, error, deploymentInfo),
						LifecycleError = error,
					});
					operation?.SetOutcome("invalid_path", Sentry.SpanStatus.FailedPrecondition);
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
					operation?.SetOutcome("invalid_path", Sentry.SpanStatus.FailedPrecondition);
					return;
				}
				ThrowIfToolProcessRunning(currentBeforeUpdate?.Dir);
				ThrowIfToolProcessRunning(toolDir);

				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, $"Updating to {deployment.Version}", deploymentInfo) });
				IReadOnlyDictionary<string, string>? extractedMsiSha256 = null;
				if (!CanReuseRetainedMsiPackage(previousState, deploymentInfo.Id))
				{
					DirectoryReference toolRootDir = DirectoryReference.Combine(new DirectoryReference(deploymentRoot), item.Id.ToString());
					DirectoryReference stagingDir = DirectoryReference.Combine(toolRootDir, $".{deploymentInfo.Id}.staging-{Guid.NewGuid():N}");
					DirectoryReference.CreateDirectory(stagingDir);
					try
					{
						failureStage = ToolboxTelemetryFailureStage.PayloadAcquisition;
						using (ToolboxSentry.Operation? stage = _sentry.StartChild("payload.acquire_extract"))
						{
							try
							{
								if (deployment.ExtractWithMsiHashesAsync != null)
								{
									extractedMsiSha256 = MsiPackageHashes.Copy(await deployment.ExtractWithMsiHashesAsync(stagingDir.ToDirectoryInfo(), cancellationToken));
								}
								else
								{
									await deployment.ExtractAsync(stagingDir.ToDirectoryInfo(), cancellationToken);
								}
								stage?.SetOutcome("success");
							}
							catch (Exception ex)
							{
								stage?.Fail(ex, capture: false);
								throw;
							}
						}
						cancellationToken.ThrowIfCancellationRequested();
						failureStage = ToolboxTelemetryFailureStage.DeploymentApplication;
						using (ToolboxSentry.Operation? stage = _sentry.StartChild("deployment.promote"))
						{
							try
							{
								bool retiredDeploymentDirectory = false;
								lock (_workerThreadLockObject)
								{
									ThrowIfLifecycleTransitionBlocked(item._state);
									if (DirectoryReference.Exists(toolDir))
									{
										DirectoryInfo existingDirectory = toolDir.ToDirectoryInfo();
										string deadDirectory = $"{toolDir.FullName}.{Guid.NewGuid():N}.dead";
										if (!TryRenameDir(existingDirectory, deadDirectory))
										{
											throw new IOException($"Unable to retire failed deployment directory '{toolDir.FullName}'.");
										}
										retiredDeploymentDirectory = true;
										_requestCleanup();
									}
								}
								promotionDirectory = toolRootDir;
								for (int retry = 0; ; retry++)
								{
									cancellationToken.ThrowIfCancellationRequested();
									try
									{
										lock (_workerThreadLockObject)
										{
											// Retirement and replacement are one admitted action. Finish it even after an ownership change.
											// Without retirement, a transition can still stop promotion. InstallAsync checks authority separately.
											if (!retiredDeploymentDirectory)
											{
												ThrowIfLifecycleTransitionBlocked(item._state);
											}
											Directory.Move(stagingDir.FullName, toolDir.FullName);
										}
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
								stage?.SetOutcome("success");
							}
							catch (Exception ex)
							{
								stage?.Fail(ex, capture: false);
								throw;
							}
						}
					}
					finally
					{
						if (DirectoryReference.Exists(stagingDir))
						{
							ForceDeleteDir(stagingDir.ToDirectoryInfo());
						}
					}
				}

				ToolOperationResult operationResult;
				if (isUpdate && !await CloseApplicationBeforeUpdateAsync(item, cancellationToken))
				{
					return;
				}
				StrongBox<bool> setupOnly = new StrongBox<bool>();
				using (ToolboxSentry.Operation? stage = _sentry.StartChild("deployment.apply"))
				{
					try
					{
						operationResult = await InstallAsync(item, toolDir, deploymentInfo, operationContext, extractedMsiSha256, setupOnly, cancellationToken);
						CompleteSentryToolOperation(stage, operationResult);
					}
					catch (Exception ex)
					{
						FailSentryOperation(stage, ex);
						throw;
					}
				}
				operationResult = operationResult with { FailureStage = operationResult.Success ? null : ToolboxTelemetryFailureStage.DeploymentApplication };
				// A setup rerun never installed the offered release, so its outcome belongs to the installed release and the offered release stays eligible.
				ToolDeploymentInfo recordedDeployment = setupOnly.Value && currentBeforeUpdate != null ? currentBeforeUpdate : deploymentInfo;
				if (!operationResult.Success && !setupOnly.Value && operationResult.ErrorKind != ToolboxTelemetryErrorKind.MsiBusy)
				{
					// A failed release usually fails the same way again, and each retry can show the elevation prompt again, so automatic updates skip it until a restart or a new release.
					// This includes a returned Cancelled, such as a declined msiexec elevation prompt or Cancel in the installer window, so the prompt or the installer does not open again on every refresh. A busy Windows Installer (1618) clears on its own.
					UpdateStateAndNotify(item, state => state with { FailedDeploymentId = deploymentInfo.Id });
				}
				try
				{
					failureStage = ToolboxTelemetryFailureStage.StatePersistence;
					if (!operationResult.Success || item._state.Current?.Config is not { } config || !IsManagedPortable(config, previousState.Current?.Config, previousState.PostInstallPending))
					{
						await SaveStateAsync(CancellationToken.None);
					}
					if (operationResult.Success && GetItemStateSnapshot(item).PostInstallPending)
					{
						// Setup may retire the old application. Recovery must retain the committed deployment.
						previousState = GetItemStateSnapshot(item);
						operationResult = await CompletePostInstallationAsync(item, operationResult, operationContext, cancellationToken);
						previousState = GetItemStateSnapshot(item);
					}
					else if (operationResult.Success && previousState.PostInstallPending)
					{
						// InstallAsync finished the setup of the retained release. Recovery must not mark that setup pending again.
						previousState = GetItemStateSnapshot(item);
					}
					failureStage = ToolboxTelemetryFailureStage.CleanupRequest;
					_requestCleanup();
				}
				catch (Exception ex)
				{
					CaptureOperationFailure(ex, "catalog.persist");
					_logger.LogWarning(ex, "Unable to complete deployment state at {FailureStage} for {ToolId}", failureStage, item.Id);
					MarkActivity(item, ToolActivityOutcome.Unconfirmed, failureStage == ToolboxTelemetryFailureStage.CleanupRequest ? ToolActivityReason.Cleanup : ToolActivityReason.StateSave);
					RestoreAfterCommitFailure(item, previousState, deploymentInfo, operationResult.DurableMsiLifecycleIntent);
					ToolOperationResult failureResult = operationResult.Success
						? operationResult with { Success = false, ErrorKind = ClassifyErrorKind(ex), FailureStage = failureStage }
						: operationResult;
					CompleteSentryToolOperation(operation, failureResult);
					RecordToolOperation(item, recordedDeployment, isUpdate, GetElapsedMilliseconds(stopwatch), failureResult, usesCustomManagedRoot);
					return;
				}
				CompleteSentryToolOperation(operation, operationResult);
				RecordToolOperation(item, recordedDeployment, isUpdate, GetElapsedMilliseconds(stopwatch), operationResult, usesCustomManagedRoot);

				if (operationResult.Success && item._state.Current?.Config.RunCommand?.GetWorkspaceTemplate() != null)
				{
					StartProjectContextPreparation(startRefresh: false);
				}
			}
			catch (OperationCanceledException cancellation)
			{
				_logger.LogInformation("Marketplace deployment cancelled");
				ToolOperationResult failureResult = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, failureStage);
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, $"Cancelled.", deploymentInfo) });
				if (cancellation.InnerException is System.ComponentModel.Win32Exception { NativeErrorCode: 1223 })
				{
					// A declined elevation prompt for a tool's install, update or uninstall command arrives as a cancellation. Remember it like a returned Cancelled so the prompt is not shown again on every refresh.
					// Other cancellation exceptions, such as Cancel during a download or a newer release replacing this one, stay retryable.
					UpdateStateAndNotify(item, state => state with { FailedDeploymentId = deploymentInfo.Id });
				}
				try
				{
					failureStage = ToolboxTelemetryFailureStage.StatePersistence;
					await SaveStateAsync(CancellationToken.None);
					failureStage = ToolboxTelemetryFailureStage.CleanupRequest;
					_requestCleanup();
				}
				catch (Exception ex)
				{
					CaptureOperationFailure(ex, "catalog.persist");
					_logger.LogWarning(ex, "Unable to complete cancelled deployment at {FailureStage} for {ToolId}", failureStage, item.Id);
					RestoreAfterCommitFailure(item, previousState, deploymentInfo);
				}
				CompleteSentryToolOperation(operation, failureResult);
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), failureResult, usesCustomManagedRoot);
			}
			catch (Exception ex)
			{
				bool refused = IsExpectedRefusal(ex);
				FailSentryOperation(operation, ex);
				CaptureOperationFailure(ex, isUpdate ? "tool.update" : "tool.install", item.Id);
				LogDeploymentFailure(item, deploymentInfo, ex, "Error updating marketplace deployment");
				if (refused)
				{
					RememberRefusal(item, deploymentInfo.Id, ex);
				}
				if (CanReuseRetainedMsiPackage(previousState, deploymentInfo.Id) && !operationContext.InstallerProcessStarted && IsRetainedMsiPackageRejection(ex))
				{
					RememberRejectedRetainedMsiPackage(item, previousState.MsiLifecycleIntent!);
				}
				ToolOperationResult failureResult = operationContext.GetFailure(ClassifyErrorKind(ex), ex is MsiLifecycleIntentWriteException ? ToolboxTelemetryFailureStage.StatePersistence : failureStage) with { Refused = refused };
				string failureMessage = GetDeploymentFailureMessage(item._state.Name, ex);
				if (ex is PortableActivationWriteException)
				{
					UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, ex.Message, deploymentInfo, ShowLogLink: true) });
					CompleteSentryToolOperation(operation, failureResult);
					RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), failureResult with { FailureStage = ToolboxTelemetryFailureStage.StatePersistence }, usesCustomManagedRoot);
					return;
				}
				if (promotionDirectory != null)
				{
					failureMessage = $"Couldn't finish preparing {item._state.Name}. {failureMessage}\nTool folder: {promotionDirectory.FullName}";
				}
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, failureMessage, deploymentInfo, ShowLogLink: !refused) });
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
					CaptureOperationFailure(saveException, "catalog.persist");
					_logger.LogWarning(saveException, "Unable to complete failed deployment at {FailureStage} for {ToolId}", failureStage, item.Id);
					RestoreAfterCommitFailure(item, previousState, deploymentInfo, requestCleanup: requestCleanup);
				}
				CompleteSentryToolOperation(operation, failureResult);
				RecordToolOperation(item, deploymentInfo, isUpdate, GetElapsedMilliseconds(stopwatch), failureResult, usesCustomManagedRoot);
			}
			finally
			{
				mutation?.Dispose();
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			}
		}

		async Task UninstallDeploymentAsync(Item item, ToolDeploymentInfo deploymentInfo, bool usesCustomManagedRoot, ToolRemovalSnapshot? expected, bool requestedByMcp, bool skipRefusedUninstallCommand, CancellationToken cancellationToken)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			ItemState previousState = GetItemStateSnapshot(item);
			CurrentToolDeploymentInfo? current = previousState.Current;
			bool isMsi = previousState.IsManifestMsi || (_isWindows() && IsLegacyMsi(previousState));
			ToolboxTelemetryInstallKind installKind = current == null ? ToolboxTelemetryInstallKind.Unknown : GetInstallKind(item, current.Config, isMsi, isInPlaceUpdate: false, isUninstall: true);
			bool requiresElevation = previousState.CurrentMsiRequiresElevation || current?.Config.RequiresElevation == true;
			ToolOperationContext operationContext = new ToolOperationContext { InstallKind = installKind, RequiresElevation = requiresElevation, ExpectedRemoval = expected, RequestedByMcp = requestedByMcp, SkipsRefusedUninstallCommand = skipRefusedUninstallCommand && !requestedByMcp };
			ToolboxTelemetryFailureStage failureStage = ToolboxTelemetryFailureStage.DeploymentApplication;
			ToolOperationResult? operationResult = null;
			IDisposable? mutation = null;
			try
			{
				ValidateRemovalSnapshot(item, expected);
				if (requestedByMcp && RunsWindowsInstallerOrElevates(previousState, _isWindows()))
				{
					throw new McpInstallerRefusedException();
				}
				Task cleanupTask = WaitForToolCleanupAsync(item.Id, cancellationToken);
				if (!cleanupTask.IsCompleted)
				{
					UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, "Preparing to uninstall...", deploymentInfo) });
				}
				await cleanupTask;
				mutation = AcquireToolMutation(item.Id.ToString());
				ValidateRemovalSnapshot(item, expected);
				ToolUninstallResult uninstallResult = await UninstallWithResultAsync(item, operationContext, cancellationToken);
				if (uninstallResult.Success)
				{
					try
					{
						failureStage = ToolboxTelemetryFailureStage.StatePersistence;
						await SaveStateAsync(CancellationToken.None);
						failureStage = ToolboxTelemetryFailureStage.CleanupRequest;
						_requestCleanup();
						if (previousState.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
						{
							RequestUpdate();
						}
						operationResult = new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, uninstallResult.ExitCode, installKind, requiresElevation, uninstallResult.MsiProcessStarted);
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Unable to complete uninstall at {FailureStage} for {ToolId}", failureStage, item.Id);
						MarkActivity(item, ToolActivityOutcome.Unconfirmed, failureStage == ToolboxTelemetryFailureStage.CleanupRequest ? ToolActivityReason.Cleanup : ToolActivityReason.StateSave);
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
				bool refused = IsExpectedRefusal(ex);
				LogDeploymentFailure(item, deploymentInfo, ex, "Error updating deployment");
				if (refused)
				{
					RememberRefusal(item, deploymentInfo.Id, ex);
				}
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(true, ex is UnrealGameSyncCommandException ? ex.Message : GetDeploymentFailureMessage(item._state.Name, ex), deploymentInfo, ShowLogLink: !refused) });
				operationResult = operationContext.GetFailure(ex is UnrealGameSyncCommandException ? ToolboxTelemetryErrorKind.ProcessFailed : ClassifyErrorKind(ex), ex is MsiLifecycleIntentWriteException ? ToolboxTelemetryFailureStage.StatePersistence : failureStage) with { Refused = refused };
			}
			finally
			{
				mutation?.Dispose();
				if (operationResult != null)
				{
					// Marked only when the files and record really went without the command.
					operationResult = operationResult with { UninstallCommandSkipped = operationContext.SkipsRefusedUninstallCommand && operationResult.Success };
					RecordToolOperation(item, deploymentInfo, isUpdate: false, GetElapsedMilliseconds(stopwatch), operationResult, usesCustomManagedRoot, ToolboxTelemetryEventNames.ToolUninstallCompleted);
					_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
				}
			}
		}

		void RestoreAfterCommitFailure(Item item, ItemState previousState, ToolDeploymentInfo deploymentInfo, MsiLifecycleIntent? durableMsiLifecycleIntent = null, bool requestCleanup = true)
		{
			PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "The deployment state could not be saved.", deploymentInfo);
			UpdateStateAndNotify(item, state =>
			{
				if (state.MsiLifecycleIntent != null && !ReferenceEquals(state.MsiLifecycleIntent, durableMsiLifecycleIntent))
				{
					return state;
				}
				PendingStateSave? recovery = state.Pending is not { Failed: false } && !IsMsiLifecycleBlocked(state)
					? new PendingStateSave(state, requestCleanup)
					: null;
				MsiLifecycleIntent? msiLifecycleIntent = state.MsiLifecycleIntent ?? durableMsiLifecycleIntent;
				return ApplyDeploymentState(state, previousState) with { Pending = pending, LifecycleError = "The deployment state could not be saved.", MsiLifecycleIntent = msiLifecycleIntent, SaveRecovery = recovery };
			});
		}
	}
}
