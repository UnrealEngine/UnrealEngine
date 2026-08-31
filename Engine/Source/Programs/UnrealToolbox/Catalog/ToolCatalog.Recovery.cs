// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		bool CanForgetInstallation(ToolId toolId, ItemState state)
		{
			if (state.Current == null || state.Pending is { Failed: false }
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
				UpdateStateAndNotify(item, state => state with { Current = null, ManagedToolsRoot = null, ObservedVersion = null });
				await SaveStateContentsAsync(CancellationToken.None);
				UpdateStateAndNotify(item, state => state with { Pending = null });
				_logger.LogInformation("Forgot missing deployment record for {ToolId}. No uninstaller was run.", item.Id);
				completion.TrySetResult();
			}
			catch (Exception ex)
			{
				UpdateStateAndNotify(item, state => state with
				{
					Current = previousState.Current,
					ManagedToolsRoot = previousState.ManagedToolsRoot,
					ObservedVersion = previousState.ObservedVersion,
					Pending = previousState.Pending,
					LifecycleError = "The installation record could not be saved. Try forgetting it again.",
				});
				_logger.LogWarning(ex, "Unable to forget missing deployment for {ToolId}", item.Id);
				completion.TrySetException(ex);
			}
			finally
			{
				_stateWriteSemaphore.Release();
			}
		}
	}
}