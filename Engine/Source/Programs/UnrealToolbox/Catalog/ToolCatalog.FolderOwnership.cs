// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		static bool CanInspectFolderOwnership(ToolId id, ItemState state)
			=> state.Current != null && state.ManagedToolsRoot != null && state.MarketplaceSource != null
				&& state.MarketplaceSource.Kind != ToolSourceKind.UnrealGameSync
				&& !id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase)
				&& state.ToolOwnedIntegration == null && state.InvalidToolOwnedState == null
				&& !state.LifecycleTransitionBlocked && !state.SourceIdentityUnverified
				&& !IsMsiLifecycleBlocked(state) && !state.IsManifestMsi && state.CurrentMsiProductCode == null
				&& String.IsNullOrEmpty(state.MsiProductId) && state.SaveRecovery == null;

		Task<ToolFolderOwnershipResult> CheckFolderOwnershipAsync(Item item, bool adopt, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			lock (_workerThreadLockObject)
			{
				ItemState expected = item._state;
				if (_projectContextRefreshStopping || !CanInspectFolderOwnership(item.Id, expected))
				{
					return Task.FromResult(new ToolFolderOwnershipResult("blocked", "The current installation does not support managed folder recovery."));
				}
				if (expected.Pending is { Failed: false } || item._deploymentTask is { IsCompleted: false })
				{
					return Task.FromResult(new ToolFolderOwnershipResult("busy", "Wait for the current tool operation to finish."));
				}
				if (!adopt)
				{
					return Task.Run(() => InspectFolderOwnership(item.Id, expected, cancellationToken), cancellationToken);
				}

				TaskCompletionSource<ToolFolderOwnershipResult> completion = new TaskCompletionSource<ToolFolderOwnershipResult>(TaskCreationOptions.RunContinuationsAsynchronously);
				CurrentToolDeploymentInfo current = expected.Current!;
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, "Checking folder ownership...", current) });
				item._deploymentTask = new DeploymentTask(current,
					token => AdoptFolderOwnershipAsync(item, expected, completion, cancellationToken, token), item._deploymentTask,
					usesCustomManagedRoot: !ManagedToolStorage.IsSamePath(expected.ManagedToolsRoot!, _toolsDir.FullName));
				return completion.Task;
			}
		}

		ToolFolderOwnershipResult InspectFolderOwnership(ToolId id, ItemState state, CancellationToken cancellationToken)
		{
			ToolFolderOwnershipResult result = InspectFolderOwnershipCore(id, state, cancellationToken);
			cancellationToken.ThrowIfCancellationRequested();
			return result with { CanForgetMissingInstallation = CanForgetInstallation(id, state) };
		}

		ToolFolderOwnershipResult InspectFolderOwnershipCore(ToolId id, ItemState state, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			if (UnrealGameSyncMarketplace.IsSyntheticDeployment(state.Current!.Id, state.Current.Version))
			{
				return new ToolFolderOwnershipResult("legacy_ugs", "The recorded deployment came from UGS. Do not adopt its folder as a Toolbox deployment. A confirmed missing managed deployment can be forgotten without uninstalling the UGS tool.");
			}
			ManagedToolRootStatus root = _managedToolRootProbe(state.ManagedToolsRoot!);
			if (root.Availability != ManagedToolRootAvailability.Available || root.NormalizedRoot == null)
			{
				return new ToolFolderOwnershipResult("blocked", root.Error ?? "The recorded managed tools folder is unavailable.");
			}
			string directory = ManagedToolStorage.GetToolDirectory(root.NormalizedRoot, id).FullName;
			if (!ManagedToolStorage.TryValidateLegacyToolDirectory(root.NormalizedRoot, id, state.Current!.Id, out string? error))
			{
				return new ToolFolderOwnershipResult("blocked", error ?? "The folder cannot be adopted safely.", directory);
			}
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(root.NormalizedRoot, id, state.Current.Id);
			if (_managedToolPathProbe(deploymentDirectory.FullName) != ManagedToolRootAvailability.Available || ManagedToolStorage.IsReparsePoint(deploymentDirectory.FullName))
			{
				return new ToolFolderOwnershipResult("blocked", "The recorded deployment folder is missing, inaccessible, or a link.", directory);
			}
			try
			{
				LoadToolConfig(deploymentDirectory, state.Current.Version);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException)
			{
				return new ToolFolderOwnershipResult("blocked", exception.Message, directory);
			}
			cancellationToken.ThrowIfCancellationRequested();
			bool owned = ManagedToolStorage.TryValidateOwnedToolDirectory(root.NormalizedRoot, id, out _);
			return owned
				? new ToolFolderOwnershipResult("owned", "The recorded folder already has a matching Toolbox ownership marker.", directory)
				: new ToolFolderOwnershipResult("adoptable", "The legacy folder matches the recorded Toolbox deployment. Explicit adoption can restore its ownership marker.", directory, CanAdopt: true);
		}

		Task AdoptFolderOwnershipAsync(Item item, ItemState expected, TaskCompletionSource<ToolFolderOwnershipResult> completion, CancellationToken requestCancellation, CancellationToken operationCancellation)
		{
			using CancellationTokenSource cancellation = CancellationTokenSource.CreateLinkedTokenSource(requestCancellation, operationCancellation);
			ToolFolderOwnershipResult result = new ToolFolderOwnershipResult("blocked", "Folder ownership was not changed.");
			try
			{
				ToolFolderOwnershipResult inspection = InspectFolderOwnership(item.Id, expected, cancellation.Token);
				result = inspection;
				if (!inspection.CanAdopt && inspection.State != "owned")
				{
					return Task.CompletedTask;
				}
				using IDisposable? mutation = ToolLaunchLease.TryAcquireMutation(LaunchDataDirectory, item.Id.ToString());
				if (mutation == null)
				{
					result = new ToolFolderOwnershipResult("busy", "Close the tool before repairing folder ownership.", inspection.ToolDirectory);
					return Task.CompletedTask;
				}
				void ConfirmInstallationUnchanged()
				{
					if (_projectContextRefreshStopping || !ReferenceEquals(item._state.Current, expected.Current)
						|| item._state.ManagedToolsRoot != expected.ManagedToolsRoot || item._state.MarketplaceSource != expected.MarketplaceSource
						|| !CanInspectFolderOwnership(item.Id, item._state))
					{
						throw new InvalidOperationException("The installation changed. Inspect it again before repairing ownership.");
					}
				}
				void ConfirmUnchanged()
				{
					cancellation.Token.ThrowIfCancellationRequested();
					lock (_workerThreadLockObject)
					{
						ConfirmInstallationUnchanged();
					}
				}
				ConfirmUnchanged();
				if (!ManagedToolStorage.TryAdoptLegacyToolDirectory(expected.ManagedToolsRoot!, item.Id, expected.Current!.Id, ConfirmUnchanged, out string? error))
				{
					result = new ToolFolderOwnershipResult("blocked", error ?? "The ownership marker could not be restored.", inspection.ToolDirectory);
					return Task.CompletedTask;
				}
				ItemState loaded = LoadItemState(new JsonItemState(item.Id, expected), false, out _, allowLegacyAdoption: false);
				// The marker is already written, so apply the verified state before honoring cancellation.
				lock (_workerThreadLockObject)
				{
					ConfirmInstallationUnchanged();
					bool usable = loaded.Current?.Dir != null && loaded.LifecycleError == null;
					UpdateStateAndNotify(item, state => state with { Current = usable ? loaded.Current : state.Current, LifecycleError = loaded.LifecycleError });
					result = usable
						? new ToolFolderOwnershipResult("adopted", "Toolbox ownership and the recorded deployment were verified.", inspection.ToolDirectory)
						: new ToolFolderOwnershipResult("blocked", loaded.LifecycleError ?? "The deployment remains unavailable.", inspection.ToolDirectory);
				}
				cancellation.Token.ThrowIfCancellationRequested();
			}
			catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
			{
				completion.TrySetCanceled(cancellation.Token);
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to recover folder ownership for {ToolId}", item.Id);
				result = new ToolFolderOwnershipResult("blocked", "Folder ownership could not be recovered. Inspect the installation again and check the Toolbox log.");
			}
			finally
			{
				UpdateStateAndNotify(item, state => state with { Pending = expected.Pending });
				completion.TrySetResult(result);
			}
			return Task.CompletedTask;
		}
	}
}
