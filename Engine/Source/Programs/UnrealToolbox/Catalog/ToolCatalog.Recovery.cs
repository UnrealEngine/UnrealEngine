// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		record PendingStateSave(ItemState State, bool RequestCleanup);

		// Recovery changes deployment state only. Discovery and pin edits may have happened since the failed write.
		static ItemState ApplyDeploymentState(ItemState live, ItemState completed)
			=> completed with
			{
				Name = live.Name,
				Description = live.Description,
				MsiProductId = live.MsiProductId,
				LatestMarketplace = live.LatestMarketplace,
				MarketplaceRefreshError = live.MarketplaceRefreshError,
				MarketplaceSource = live.MarketplaceSource,
				LifecycleTransitionBlocked = live.LifecycleTransitionBlocked,
				IsPinned = live.IsPinned,
				PinOrder = live.PinOrder,
				AutoUpdateOverride = live.AutoUpdateOverride,
				DependencyNames = live.DependencyNames,
				DependencyIds = live.DependencyIds,
				MarketplaceIcon = live.MarketplaceIcon,
				SaveRecovery = null,
				IsSaving = false,
			};

		static bool CanRetrySaving(ItemState state)
			=> state.SaveRecovery != null && !state.IsSaving
				&& Equals(state.MarketplaceSource, state.SaveRecovery.State.MarketplaceSource);

		Task RetrySavingAsync(Item item)
		{
			lock (_workerThreadLockObject)
			{
				if (item._state.SaveRecovery is not PendingStateSave recovery || !CanRetrySaving(item._state) || item._deploymentTask is { IsCompleted: false })
				{
					return Task.CompletedTask;
				}

				ToolDeploymentInfo? deployment = item._state.Pending?.Deployment ?? recovery.State.Current;
				if (deployment == null && recovery.State.LatestMarketplace is MarketplaceToolDeployment latest)
				{
					deployment = new ToolDeploymentInfo(latest.Id, latest.Version);
				}
				if (deployment == null)
				{
					return Task.CompletedTask;
				}
				PendingToolDeploymentInfo? previousPending = item._state.Pending;
				TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				UpdateStateAndNotify(item, state => state with { IsSaving = true, Pending = new PendingToolDeploymentInfo(false, "Saving installation record...", deployment), LifecycleError = null });
				item._deploymentTask = new DeploymentTask(deployment,
					_ => RetrySavingCoreAsync(item, recovery, previousPending, completion), item._deploymentTask,
					usesCustomManagedRoot: !ManagedToolStorage.IsSamePath(recovery.State.ManagedToolsRoot ?? _toolsDir.FullName, _toolsDir.FullName));
				return completion.Task;
			}
		}

		async Task RetrySavingCoreAsync(Item item, PendingStateSave recovery, PendingToolDeploymentInfo? previousPending, TaskCompletionSource completion)
		{
			bool hasStateWriteLock = false;
			try
			{
				ItemState state = GetItemStateSnapshot(item);
				if (state.MsiLifecycleIntent is MsiLifecycleIntent intent)
				{
					MsiProductResolution resolution = ResolveMsiProductSafely(intent.ExpectedProductCode, intent.DeclaredUpgradeCode, intent.IntendedInstallContext, intent.IntendedUserSid);
					bool matches = intent.Operation == MsiLifecycleOperation.Uninstall
						? resolution.Status == MsiProductResolutionStatus.NotInstalled
						: resolution.Status == MsiProductResolutionStatus.Installed && resolution.Instance != null
							&& String.Equals(resolution.Instance.ProductCode, recovery.State.CurrentMsiProductCode, StringComparison.Ordinal)
							&& resolution.Instance.Context == recovery.State.CurrentMsiInstallContext
							&& String.Equals(resolution.Instance.UserSid, recovery.State.CurrentMsiUserSid, StringComparison.Ordinal);
					if (intent.Operation == MsiLifecycleOperation.Repair && resolution.Instance != null)
					{
						matches &= intent.ExpectedPackageCode != null && _msiProductPackageCodeReader(resolution.Instance) == intent.ExpectedPackageCode;
					}
					if ((intent.ToolboxOperationId.HasValue && !HasOwnedMsiReceipt(item.Id, intent)) || !matches || Volatile.Read(ref _msiTerminalExitPoisoned) != 0)
					{
						UpdateStateAndNotify(item, current => current with { LifecycleError = "The MSI result cannot be confirmed. Restart Toolbox to reconcile the installation." });
						return;
					}
				}

				// MSI registration queries must not block unrelated catalog writes.
				await _stateWriteSemaphore.WaitAsync(CancellationToken.None);
				hasStateWriteLock = true;
				state = GetItemStateSnapshot(item);
				if (!ReferenceEquals(state.SaveRecovery, recovery) || !Equals(state.MarketplaceSource, recovery.State.MarketplaceSource))
				{
					UpdateStateAndNotify(item, current => current with { LifecycleError = "The tool source changed while saving. Refresh the tool list before retrying." });
					return;
				}

				// Serialize the completed result without exposing it to launch or cleanup before the write succeeds.
				ItemState completed = recovery.State;
				if (completed.PostInstallPending && completed.Current is { } currentDeployment)
				{
					completed = completed with { Pending = new PendingToolDeploymentInfo(true, "The installed version is available. Retry to finish setup.", new ToolDeploymentInfo(currentDeployment.Id, currentDeployment.Version), ShowLogLink: true) };
				}
				await SaveStateContentsAsync(CancellationToken.None, item, completed);
				UpdateStateAndNotify(item, current => ReferenceEquals(current.SaveRecovery, recovery) && Equals(current.MarketplaceSource, recovery.State.MarketplaceSource)
					? ApplyDeploymentState(current, completed)
					: current with { LifecycleError = "The installation changed while saving. Refresh the tool list before retrying." });
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to retry saving deployment state for {ToolId}", item.Id);
				UpdateStateAndNotify(item, state => state with { LifecycleError = "The installation record could not be saved. Retry saving when storage is available." });
			}
			finally
			{
				if (hasStateWriteLock)
				{
					_stateWriteSemaphore.Release();
				}
				UpdateStateAndNotify(item, state => state with
				{
					IsSaving = false,
					Pending = ReferenceEquals(state.SaveRecovery, recovery) ? previousPending : state.Pending,
				});
				completion.TrySetResult();
			}

			bool cleanupFailed = false;
			if (GetItemStateSnapshot(item).SaveRecovery == null && recovery.RequestCleanup)
			{
				try
				{
					_requestCleanup();
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to request cleanup after saving deployment state for {ToolId}", item.Id);
					cleanupFailed = true;
				}
			}
			ResolveActivityRecovery(item, cleanupFailed);
		}

		static bool CanRecheckLocation(ToolId toolId, ItemState state)
			=> state.Current != null && state.SaveRecovery == null && state.Pending is not { Failed: false }
				&& !String.IsNullOrWhiteSpace(state.LifecycleError) && !IsMsiLifecycleBlocked(state)
				&& state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
				&& !toolId.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase)
				&& state.ManagedToolsRoot != null;

		void RecheckLocation(Item item)
		{
			ItemState state;
			DeploymentTask? deploymentTask;
			lock (_workerThreadLockObject)
			{
				state = item._state;
				deploymentTask = item._deploymentTask;
				if (_projectContextRefreshStopping || !CanRecheckLocation(item.Id, state) || deploymentTask is { IsCompleted: false })
				{
					return;
				}
			}

			ItemState loaded;
			try
			{
				// Unreachable storage must not hold up other catalog operations.
				loaded = LoadItemState(new JsonItemState(item.Id, state), false, out bool _, allowLegacyAdoption: false);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to recheck deployment location for {ToolId}", item.Id);
				loaded = state with { LifecycleError = "The managed tool location could not be checked. See the Toolbox log." };
			}

			lock (_workerThreadLockObject)
			{
				// Shutdown closes admission and discards results without waiting for uncancellable storage I/O.
				// A deployment or catalog change while probing also makes this result stale.
				if (_projectContextRefreshStopping || !ReferenceEquals(item._state, state) || !ReferenceEquals(item._deploymentTask, deploymentTask))
				{
					return;
				}
				bool usable = loaded.Current?.Dir != null && loaded.LifecycleError == null && !IsMsiLifecycleBlocked(loaded);
				UpdateStateAndNotify(item, current => current with
				{
					Current = usable ? loaded.Current : current.Current,
					LifecycleError = usable ? null : loaded.LifecycleError ?? "The managed tool deployment is unavailable.",
				});
			}
		}

		bool CanForgetInstallation(ToolId toolId, ItemState state)
		{
			if (state.Current == null || state.SaveRecovery != null || state.Pending is { Failed: false }
				|| state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync
				|| toolId.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase)
				|| IsMsiLifecycleBlocked(state) || state.IsManifestMsi
				|| state.CurrentMsiProductCode != null || !String.IsNullOrEmpty(state.MsiProductId)
				|| !ManagedToolStorage.TryNormalizeRoot(state.ManagedToolsRoot, out string root, out string? _))
			{
				return false;
			}

			ManagedToolRootAvailability availability = _managedToolRootProbe(root).Availability;
			return availability == ManagedToolRootAvailability.Missing
				|| (availability == ManagedToolRootAvailability.Available
					&& _managedToolRootProbe(ManagedToolStorage.GetDeploymentDirectory(root, toolId, state.Current.Id).FullName).Availability == ManagedToolRootAvailability.Missing);
		}

		Task ForgetInstallationAsync(Item item, CurrentToolDeploymentInfo expectedDeployment)
		{
			lock (_workerThreadLockObject)
			{
				if (!ReferenceEquals(item._state.Current, expectedDeployment)
					|| item._deploymentTask is { IsCompleted: false }
					|| GetCurrentDependentNames(item.Id).Count != 0
					|| !CanForgetInstallation(item.Id, item._state))
				{
					return Task.FromException(new InvalidOperationException("The installation changed or cannot be forgotten. Refresh the tool list and try again."));
				}

				TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				ItemState previousState = item._state;
				UpdateStateAndNotify(item, state => state with
				{
					Pending = new PendingToolDeploymentInfo(false, "Forgetting installation...", expectedDeployment),
					LifecycleError = null,
				});
				item._deploymentTask = new DeploymentTask(expectedDeployment,
					_ => ForgetInstallationCoreAsync(item, previousState, completion), item._deploymentTask, usesCustomManagedRoot: !ManagedToolStorage.IsSamePath(previousState.ManagedToolsRoot ?? _toolsDir.FullName, _toolsDir.FullName));
				return completion.Task;
			}
		}

		async Task ForgetInstallationCoreAsync(Item item, ItemState previousState, TaskCompletionSource completion)
		{
			await _stateWriteSemaphore.WaitAsync(CancellationToken.None);
			try
			{
				UpdateStateAndNotify(item, state => state with { Current = null, ManagedToolsRoot = null, ObservedVersion = null, PostInstallPending = false });
				await SaveStateContentsAsync(CancellationToken.None);
				UpdateStateAndNotify(item, state => state with { Pending = null });
			}
			catch (Exception ex)
			{
				UpdateStateAndNotify(item, state => state with
				{
					Current = previousState.Current,
					PostInstallPending = previousState.PostInstallPending,
					ManagedToolsRoot = previousState.ManagedToolsRoot,
					ObservedVersion = previousState.ObservedVersion,
					Pending = previousState.Pending,
					LifecycleError = "The installation record could not be saved. Try forgetting it again.",
				});
				_logger.LogWarning(ex, "Unable to forget missing deployment for {ToolId}", item.Id);
				completion.TrySetException(ex);
				return;
			}
			finally
			{
				_stateWriteSemaphore.Release();
			}
			_logger.LogInformation("Forgot missing deployment record for {ToolId}. No uninstaller was run.", item.Id);
			try
			{
				_requestCleanup();
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to request cleanup after forgetting {ToolId}", item.Id);
			}
			completion.TrySetResult();
		}
	}
}
