// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal sealed record MsiRepairDeploymentInfo(ToolDeploymentId Id, string Version) : ToolDeploymentInfo(Id, Version);

	partial class ToolCatalog
	{
		// Repair reruns the retained package, so it needs the hash Toolbox saved when it verified that package.
		static bool CanRepairMsi(ItemState state)
			=> state.Current != null && state.IsManifestMsi && state.HasValidManifestMsiPolicy
				&& !state.CurrentMsiRequiresToolbox && state.CurrentMsiPackageSha256 != null
				&& state.CurrentMsiProductCode != null && state.CurrentMsiInstallContext != null
				&& (state.Current.Config.Installer?.InstallHandoff == null || state.Current.Config.Installer.NativeRepair)
				&& state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
				&& state.SaveRecovery == null && state.Pending is not { Failed: false }
				&& !IsMsiLifecycleBlocked(state);

		void QueueMsiRepair(Item item, bool requestedByMcp = false)
		{
			lock (_workerThreadLockObject)
			{
				if (!_isWindows() || !CanRepairMsi(item._state) || ShouldIgnoreManualDeployment(item))
				{
					return;
				}
				CurrentToolDeploymentInfo current = item._state.Current!;
				MsiRepairDeploymentInfo deployment = new MsiRepairDeploymentInfo(current.Id, current.Version);
				bool customRoot = !ManagedToolStorage.IsSamePath(item._state.ManagedToolsRoot ?? _toolsDir.FullName, _toolsDir.FullName);
				item._deploymentTask = new DeploymentTask(deployment,
					CreateManagedActivity(item, deployment, ToolActivityKind.Repair, ToolActivityOrigin.User,
						token => RepairMsiAsync(item, current, deployment, requestedByMcp, token)), item._deploymentTask, customRoot);
				UpdateStateAndNotify(item, state => state with
				{
					Pending = new PendingToolDeploymentInfo(false, "Waiting to repair...", deployment),
					LifecycleError = null,
				});
			}
		}

		async Task RepairMsiAsync(Item item, CurrentToolDeploymentInfo expectedCurrent, MsiRepairDeploymentInfo deployment, bool requestedByMcp, CancellationToken cancellationToken)
		{
			bool semaphoreHeld = false;
			ItemState previousState = GetItemStateSnapshot(item);
			try
			{
				await _msiSemaphore.WaitAsync(cancellationToken);
				semaphoreHeld = true;
				ThrowIfMsiTerminalExitPoisoned();
				ItemState state = GetItemStateSnapshot(item);
				if (!ReferenceEquals(state.Current, expectedCurrent) || state.SaveRecovery != null || IsMsiLifecycleBlocked(state))
				{
					throw new InvalidOperationException("The installation changed before Repair could start. Refresh Toolbox and retry.");
				}

				if (!ManagedToolStorage.TryNormalizeRoot(state.ManagedToolsRoot, out string root, out string? error)
					|| !ManagedToolStorage.TryValidateOwnedToolDirectory(root, item.Id, out error)
					|| !ManagedToolStorage.TryValidateDeploymentDirectory(root, item.Id, expectedCurrent.Id, out error))
				{
					throw new InvalidOperationException(error ?? "Repair requires the original Toolbox-owned deployment directory.");
				}
				DirectoryReference toolDir = ManagedToolStorage.GetDeploymentDirectory(root, item.Id, expectedCurrent.Id);
				if (state.CurrentMsiRequiresElevation)
				{
					ThrowIfOtherUsersCanChangeElevatedFiles(item, toolDir.FullName);
				}
				if (ManagedToolStorage.IsReparsePoint(FileReference.Combine(toolDir, "Toolbox.json").FullName))
				{
					throw new InvalidDataException("The retained Repair manifest is a link.");
				}
				MsiInstallerDeclaration declaration = LoadManifestMsiInstaller(toolDir)
					?? throw new InvalidDataException("Repair requires the exact retained MSI and its manifest. No newer release or Windows cache package will be substituted.");
				if (declaration.Config.Installer?.RequiresToolbox == true)
				{
					RejectRetiredToolboxOwnedMsi(item);
				}
				if (declaration.Config.Installer?.InstallHandoff != null && !declaration.Config.Installer.NativeRepair)
				{
					throw new InvalidOperationException("Repair is not available for a package that requires an install handoff. Its native maintenance safety boundary must be qualified first.");
				}

				// Keep the validated package read-only for the native operation. Repair never extracts Latest.
				if (state.CurrentMsiPackageSha256 == null)
				{
					throw new MsiPackageHashUnavailableException("Toolbox has no verified hash for this installation's MSI package, so it cannot run Repair. Remove the tool and install it again to enable Repair.");
				}
				using MsiPackageLease packageLease = OpenMsiPackageLease(declaration.PackageFile);
				await VerifyMsiPackageAsync(item, packageLease.Stream, declaration.PackageFile, toolDir, null, state.CurrentMsiPackageSha256, cancellationToken);
				if (declaration.ProductCode != state.CurrentMsiProductCode || declaration.UpgradeCode != state.CurrentMsiUpgradeCode
					|| !_msiPackageIdentityReader(packageLease.PackageFile, out MsiPackageIdentityInfo? identity) || identity == null
					|| identity.ProductCode != state.CurrentMsiProductCode || identity.UpgradeCode != state.CurrentMsiUpgradeCode
					|| (declaration.Config.InstalledVersion?.WindowsMsiProductVersion == true
						&& (!MsiProductVersion.IsValid(identity.ProductVersion) || identity.ProductVersion != expectedCurrent.Version))
					|| !MsiProductCode.TryNormalize(identity.PackageCode, out string packageCode))
				{
					throw new InvalidDataException("The retained MSI identity does not match the current installation. Repair will not substitute another package.");
				}
				if (!RepairRegistrationMatches(state, packageCode))
				{
					SetMsiLifecycleBlocked(item, "Repair requires an unambiguous registration for the current MSI product and install context.");
					return;
				}
				ThrowIfToolProcessRunning(toolDir);
				cancellationToken.ThrowIfCancellationRequested();
				MsiLifecycleIntent intent = new MsiLifecycleIntent(MsiLifecycleOperation.Repair, root,
					expectedCurrent.Id, expectedCurrent.Version, declaration.ProductCode, declaration.ProductCode,
					declaration.UpgradeCode, state.CurrentMsiInstallContext, state.CurrentMsiUserSid, ExpectedPackageCode: packageCode,
					ExpectedPackageSha256: state.CurrentMsiPackageSha256);
				ToolOperationContext context = new ToolOperationContext { RequestedByMcp = requestedByMcp };
				ProcessStartInfo startInfo = CreateMsiProcessStartInfo(toolDir.FullName,
					new[] { "/favums", packageLease.PackageFile.FullName, "/norestart" }, state.CurrentMsiRequiresElevation, declaration.Config.Hidden);
				await PersistMsiLifecycleIntentAsync(item, intent);
				MsiProcessResult result = await RunMsiCommandWithSemaphoreHeldAsync(item,
					new PendingToolDeploymentInfo(false, "Repairing installed version...", deployment), startInfo, context, cancellationToken);

				bool registered = RepairRegistrationMatches(state, packageCode);
				bool terminal = result.ProcessStarted && result.TerminalExitObserved && result.Failure == null;
				bool success = terminal && !result.Cancelled && result.ExitCode == 0 && registered;
				bool retryable = !result.ProcessStarted || (terminal && result.ExitCode is 1602 or 1603 or 1618 && registered);
				if (!success && !retryable)
				{
					SetMsiLifecycleBlocked(item, "Repair did not produce a confirmed terminal result. MSI recovery is required before another operation.");
					UpdateStateAndNotify(item, current => current with
					{
						Pending = new PendingToolDeploymentInfo(true, $"Repair could not be confirmed ({result.ExitCode}).", deployment, ShowLogLink: true),
					});
					return;
				}

				UpdateStateAndNotify(item, current => current with
				{
					Pending = success ? null : new PendingToolDeploymentInfo(true,
						result.Cancelled ? "Repair cancelled." : $"Repair failed ({result.ExitCode}). Retry Repair.", deployment, ShowLogLink: true),
					MsiLifecycleIntent = null,
					MsiLifecycleBlocked = false,
					LifecycleError = null,
				});
				try
				{
					await SaveStateAsync(CancellationToken.None);
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to persist Repair result for {ToolId}", item.Id);
					RestoreAfterCommitFailure(item, previousState, deployment, intent, requestCleanup: false);
				}
				_logger.LogInformation("Repair of {ToolId} version {Version} completed with {ExitCode}, success {Success}",
					item.Id, expectedCurrent.Version, result.ExitCode, success);
			}
			catch (OperationCanceledException)
			{
				UpdateStateAndNotify(item, state => state with
				{
					Pending = new PendingToolDeploymentInfo(true, "Repair cancelled.", deployment),
				});
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to repair current MSI for {ToolId}", item.Id);
				if (GetItemStateSnapshot(item).MsiLifecycleIntent != null)
				{
					SetMsiLifecycleBlocked(item, "Repair could not be confirmed. MSI lifecycle recovery is required.");
				}
				UpdateStateAndNotify(item, state => state with
				{
					Pending = new PendingToolDeploymentInfo(true, $"Repair unavailable: {ex.Message}", deployment, ShowLogLink: true),
				});
			}
			finally
			{
				// Validation failures also terminate the queued UI state without changing Current.
				UpdateStateAndNotify(item, state => state.Pending is { Failed: false, Deployment: MsiRepairDeploymentInfo }
					? state with { Pending = new PendingToolDeploymentInfo(true, state.LifecycleError ?? "Repair could not start.", deployment, ShowLogLink: true) }
					: state);
				if (semaphoreHeld)
				{
					_msiSemaphore.Release();
				}
			}
		}

		bool RepairRegistrationMatches(ItemState state, string packageCode)
		{
			MsiProductResolution resolution = ResolveMsiProductSafely(state.CurrentMsiProductCode!, state.CurrentMsiUpgradeCode,
				state.CurrentMsiInstallContext, state.CurrentMsiUserSid);
			return resolution.Status == MsiProductResolutionStatus.Installed && resolution.Instance != null
				&& resolution.Instance.ProductCode == state.CurrentMsiProductCode
				&& resolution.Instance.Context == state.CurrentMsiInstallContext
				&& resolution.Instance.UserSid == state.CurrentMsiUserSid
				&& _msiProductPackageCodeReader(resolution.Instance) == packageCode;
		}
	}
}
