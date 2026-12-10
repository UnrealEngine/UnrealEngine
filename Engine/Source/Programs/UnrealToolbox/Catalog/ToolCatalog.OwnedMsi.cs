// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		static bool CanResumeRetainedMsi(ItemState state, ToolDeploymentId? deployment)
			=> CanResumeInstallHandoff(state, deployment);

		internal enum RetainedMsiPackageSource
		{
			Retained,
			Download,
			Unavailable,
		}

		// An interrupted installation reuses its retained package only when its intent saved the hash of the verified download.
		// Older intents have none, so the same deployment is downloaded and verified again while the source still offers it.
		internal static RetainedMsiPackageSource GetRetainedMsiPackageSource(string? expectedPackageSha256, ToolDeploymentId retainedDeployment, MarketplaceToolDeployment? latest)
			=> expectedPackageSha256 != null ? RetainedMsiPackageSource.Retained
				: latest is { IsCached: false } && latest.Id == retainedDeployment ? RetainedMsiPackageSource.Download
				: RetainedMsiPackageSource.Unavailable;

		static bool CanReuseRetainedMsiPackage(ItemState state, ToolDeploymentId? deployment)
			=> CanResumeRetainedMsi(state, deployment) && state.MsiLifecycleIntent?.ExpectedPackageSha256 != null;

		// Lifecycle errors an interrupted installation's resume sets, or that an attempt blocked by it sets. Discarding the installation clears only these.
		const string RetainedMsiPackageUnavailableMessage = "Toolbox could not verify the package kept from the interrupted installation, so it did not run it. Refresh the catalog to download that version again, then retry. If that version is no longer available, discard the interrupted installation, then install the current version.";
		const string InstallHandoffRootChangedMessage = "Resume the install handoff from its original managed tools folder.";
		const string MsiLifecycleRecoveryRequiredMessage = "MSI lifecycle recovery is required.";

		// A retained package that fails its own check before the installer starts cannot be used, because Toolbox never substitutes another package
		// for an intent with a saved hash. Only failures of the package itself count: its hash, or its file missing, linked or swapped.
		// Other refusals, such as a ProductVersion that does not match the release, are not a reason to discard. Kept in memory for that intent only.
		static bool IsRetainedMsiPackageRejection(Exception exception)
			=> exception is MsiPackageHashMismatchException or MsiPackageHashUnavailableException or MsiPackageLeaseException or RetainedMsiPackageChangedException
				or FileNotFoundException or DirectoryNotFoundException;

		// The message is shown to users unchanged.
		internal sealed class RetainedMsiPackageChangedException(Exception innerException)
			: Exception("The kept installation files are missing, changed, or no longer valid, so Toolbox did not run the installer. Discard the interrupted installation, then install the current version.", innerException);

		void RememberRejectedRetainedMsiPackage(Item item, MsiLifecycleIntent rejected)
			=> UpdateStateAndNotify(item, state => state.MsiLifecycleIntent is MsiLifecycleIntent intent && intent.DeploymentId == rejected.DeploymentId
				&& intent.ExpectedPackageSha256 == rejected.ExpectedPackageSha256 ? state with { RejectedRetainedMsiIntent = intent } : state);

		// The user's way out when an interrupted installation's package can be neither verified nor downloaded again, for example after the release moved on,
		// or when the package kept with a saved hash changed or went missing. Without a saved hash, a cached release may still turn out to be
		// the same deployment, so the catalog must be refreshed first.
		static bool CanDiscardInterruptedInstallation(ItemState state)
			=> CanResumeRetainedMsi(state, state.MsiLifecycleIntent?.DeploymentId) && state.MsiLifecycleIntent is MsiLifecycleIntent intent
				&& (state.RejectedRetainedMsiIntent == intent
					|| (GetRetainedMsiPackageSource(intent.ExpectedPackageSha256, intent.DeploymentId, state.LatestMarketplace) == RetainedMsiPackageSource.Unavailable
						&& state.LatestMarketplace?.IsCached != true))
				&& state.Pending is not { Failed: false } && state.SaveRecovery == null && !state.LifecycleTransitionBlocked;

		// Forgets the interrupted installation without running msiexec or its handoff, so the user can install the current release.
		// Only the Toolbox UI offers this, after the user confirms. Lifecycle errors and blocks that the intent did not set are kept.
		async Task DiscardInterruptedInstallationAsync(Item item, bool requestedByMcp = false)
		{
			if (requestedByMcp)
			{
				throw new InvalidOperationException("Discarding an interrupted installation needs the user's confirmation, so it must be done in Unreal Toolbox.");
			}
			MsiLifecycleIntent intent;
			lock (_workerThreadLockObject)
			{
				if (!CanDiscardInterruptedInstallation(item._state) || item._deploymentTask is { IsCompleted: false } || item._state.MsiLifecycleIntent == null)
				{
					throw new InvalidOperationException("The interrupted installation changed. Review its current status and try again.");
				}
				intent = item._state.MsiLifecycleIntent;
			}
			// The handoff coordinator may still be running from the retained folder. The probe reads the process list, so it runs off the UI thread.
			DirectoryReference retainedDirectory = DirectoryReference.Combine(new DirectoryReference(intent.ManagedStagingRoot), item.Id.ToString(), intent.DeploymentId.ToString());
			await Task.Run(() => ThrowIfToolProcessRunning(retainedDirectory));
			TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			DeploymentTask discardTask;
			lock (_workerThreadLockObject)
			{
				if (!ReferenceEquals(item._state.MsiLifecycleIntent, intent) || !CanDiscardInterruptedInstallation(item._state) || item._deploymentTask is { IsCompleted: false })
				{
					throw new InvalidOperationException("The interrupted installation changed. Review its current status and try again.");
				}
				PendingToolDeploymentInfo? previousPending = item._state.Pending;
				ToolDeploymentInfo deployment = new ToolDeploymentInfo(intent.DeploymentId, intent.MarketplaceVersion);
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, "Discarding interrupted installation...", deployment) });
				discardTask = new DeploymentTask(deployment, _ => DiscardInterruptedInstallationCoreAsync(item, intent, previousPending, completion), item._deploymentTask,
					usesCustomManagedRoot: !ManagedToolStorage.IsSamePath(intent.ManagedStagingRoot, _toolsDir.FullName));
				item._deploymentTask = discardTask;
			}
			await discardTask.WaitAsync(CancellationToken.None);
			await completion.Task;
		}

		async Task DiscardInterruptedInstallationCoreAsync(Item item, MsiLifecycleIntent intent, PendingToolDeploymentInfo? previousPending, TaskCompletionSource completion)
		{
			try
			{
				await _stateWriteSemaphore.WaitAsync(CancellationToken.None);
				try
				{
					// Keep the intent live for cleanup and recovery until its removal is durable.
					ItemState completed = WithoutInterruptedInstallation(GetItemStateSnapshot(item) with { Pending = previousPending }, intent);
					await SaveStateContentsAsync(CancellationToken.None, item, completed);
					UpdateStateAndNotify(item, state => WithoutInterruptedInstallation(state with { Pending = previousPending }, intent));
				}
				finally
				{
					_stateWriteSemaphore.Release();
				}
				_logger.LogInformation("Discarded the interrupted installation of {ToolId} deployment {DeploymentId} without running its installer", item.Id, intent.DeploymentId);
				_requestCleanup();
				completion.TrySetResult();
			}
			catch (Exception ex)
			{
				UpdateStateAndNotify(item, state => ReferenceEquals(state.MsiLifecycleIntent, intent)
					? state with { Pending = previousPending }
					: state);
				_logger.LogWarning(ex, "Unable to discard interrupted installation for {ToolId}", item.Id);
				completion.TrySetException(ex);
			}
		}

		// The block a restart derives from the intent goes with it. A block whose reason is still shown was set for something else, so it stays,
		// as does one the installed version needs. The failure of an attempt at the discarded deployment goes too.
		static ItemState WithoutInterruptedInstallation(ItemState state, MsiLifecycleIntent intent)
		{
			string? keptError = state.LifecycleError is RetainedMsiPackageUnavailableMessage or InstallHandoffRootChangedMessage or MsiLifecycleRecoveryRequiredMessage ? null : state.LifecycleError;
			bool unrelatedBlock = state.MsiLifecycleBlocked && keptError != null && String.Equals(state.MsiLifecycleBlockReason, keptError, StringComparison.Ordinal);
			return state with
			{
				MsiLifecycleIntent = null,
				RejectedRetainedMsiIntent = null,
				MsiLifecycleBlocked = state.CurrentMsiRequiresToolbox || unrelatedBlock,
				LifecycleError = keptError,
				Pending = state.Pending is { Failed: true } pending && pending.Deployment?.Id == intent.DeploymentId ? null : state.Pending,
			};
		}

		bool HasOwnedMsiReceipt(ToolId toolId, MsiLifecycleIntent intent)
			=> intent.ToolboxOperationId is Guid operationId && ToolboxMsiGate.HasCleanReceipt(toolId.ToString(), operationId, _ownedMsiStateDirectory);
	}
}
