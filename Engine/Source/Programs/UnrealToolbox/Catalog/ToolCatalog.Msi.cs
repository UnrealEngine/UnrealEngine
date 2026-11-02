// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using EpicGames.Core;
using Microsoft.Win32.SafeHandles;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		const string RetiredToolboxOwnedMsiMessage = "This package uses a retired Toolbox-only MSI protocol. Keep its package and logs, and ask the tool maintainer for a compatible package or recovery instructions.";

		bool ReconcileMsiLifecycleIntents(JsonState state, ISet<ToolId> recoveredMsiInstallToolIds)
		{
			bool changed = false;
			foreach (JsonItemState? jsonItem in state.Items)
			{
				if (jsonItem == null)
				{
					continue;
				}
				if (jsonItem.SourceKind == ToolSourceKind.UnrealGameSync)
				{
					changed |= ClearUnrealGameSyncMsiState(jsonItem);
					continue;
				}
				MsiLifecycleIntent? intent = jsonItem.MsiLifecycleIntent;
				if (intent == null)
				{
					continue;
				}
				if (!IsValidMsiLifecycleIntent(intent) || intent.InstallHandoff != null
					|| (intent.ToolboxOperationId.HasValue && !HasOwnedMsiReceipt(jsonItem.Id, intent)))
				{
					continue;
				}

				MsiProductResolution resolution = ResolveMsiProductSafely(intent.ExpectedProductCode, intent.DeclaredUpgradeCode, intent.IntendedInstallContext, intent.IntendedUserSid);
				if (intent.Operation == MsiLifecycleOperation.Uninstall
					&& resolution.Status == MsiProductResolutionStatus.NotInstalled)
				{
					ClearRecoveredMsiUninstallState(jsonItem);
					changed = true;
					continue;
				}
				if (resolution.Status != MsiProductResolutionStatus.Installed || resolution.Instance == null)
				{
					continue;
				}

				MsiProductInstance instance = resolution.Instance;
				if (intent.ToolboxOperationId.HasValue
					&& (!MsiProductCode.TryNormalize(intent.ExpectedPackageCode, out string expectedPackageCode)
						|| _msiProductPackageCodeReader(instance) != expectedPackageCode))
				{
					continue;
				}
				if ((intent.Operation == MsiLifecycleOperation.Install || intent.Operation == MsiLifecycleOperation.Update
					|| (intent.Operation == MsiLifecycleOperation.Repair && intent.ToolboxOperationId.HasValue))
					&& String.Equals(instance.ProductCode, intent.ExpectedProductCode, StringComparison.Ordinal))
				{
					bool isLegacyMsiLifecycleIntent = IsLegacyMsiLifecycleIntent(jsonItem, intent);
					SetRecoveredMsiInstallState(jsonItem, intent, instance, !isLegacyMsiLifecycleIntent);
					if (!isLegacyMsiLifecycleIntent)
					{
						jsonItem.CurrentMsiManualInstall = null;
						jsonItem.CurrentMsiRequiresElevation = null;
						jsonItem.CurrentMsiRequiresToolbox = null;
						recoveredMsiInstallToolIds.Add(jsonItem.Id);
					}
					jsonItem.CurrentMsiRequiresToolbox = intent.ToolboxOperationId.HasValue ? true : null;
					changed = true;
				}
			}
			return changed;
		}

		static bool ClearUnrealGameSyncMsiState(JsonItemState jsonItem)
		{
			bool changed = jsonItem.MsiProductId != null
				|| jsonItem.CurrentMsiProductCode != null
				|| jsonItem.CurrentMsiIsManifest != null
				|| jsonItem.CurrentMsiUpgradeCode != null
				|| jsonItem.CurrentMsiInstallContext != null
				|| jsonItem.CurrentMsiUserSid != null
				|| jsonItem.CurrentMsiPackageSha256 != null
				|| jsonItem.CurrentMsiManualInstall != null
				|| jsonItem.CurrentMsiRequiresElevation != null
				|| jsonItem.CurrentMsiRequiresToolbox != null
				|| jsonItem.MsiLifecycleIntent != null;
			jsonItem.MsiProductId = null;
			jsonItem.CurrentMsiProductCode = null;
			jsonItem.CurrentMsiIsManifest = null;
			jsonItem.CurrentMsiUpgradeCode = null;
			jsonItem.CurrentMsiInstallContext = null;
			jsonItem.CurrentMsiUserSid = null;
			jsonItem.CurrentMsiPackageSha256 = null;
			jsonItem.CurrentMsiManualInstall = null;
			jsonItem.CurrentMsiRequiresElevation = null;
			jsonItem.CurrentMsiRequiresToolbox = null;
			jsonItem.MsiLifecycleIntent = null;
			return changed;
		}

		static bool IsLegacyMsiLifecycleIntent(JsonItemState jsonItem, MsiLifecycleIntent intent)
			=> !String.IsNullOrEmpty(jsonItem.MsiProductId)
				&& !jsonItem.CurrentMsiManualInstall.HasValue
				&& !jsonItem.CurrentMsiRequiresElevation.HasValue
				&& String.Equals(jsonItem.MsiProductId, intent.ExpectedProductCode, StringComparison.Ordinal);

		static void SetRecoveredMsiInstallState(JsonItemState jsonItem, MsiLifecycleIntent intent, MsiProductInstance instance, bool isManifestMsi)
		{
			jsonItem.Current = new JsonDeploymentState { Id = intent.DeploymentId, Version = intent.MarketplaceVersion };
			jsonItem.CurrentMsiProductCode = instance.ProductCode;
			jsonItem.CurrentMsiIsManifest = isManifestMsi;
			jsonItem.CurrentMsiUpgradeCode = intent.DeclaredUpgradeCode;
			jsonItem.CurrentMsiInstallContext = instance.Context;
			jsonItem.CurrentMsiUserSid = instance.UserSid;
			jsonItem.CurrentMsiPackageSha256 = intent.ExpectedPackageSha256;
			jsonItem.ManagedToolsRoot = intent.ManagedStagingRoot;
			jsonItem.MsiLifecycleIntent = null;
		}

		static void ClearRecoveredMsiUninstallState(JsonItemState jsonItem)
		{
			jsonItem.Current = null;
			jsonItem.CurrentMsiProductCode = null;
			jsonItem.CurrentMsiIsManifest = null;
			jsonItem.CurrentMsiUpgradeCode = null;
			jsonItem.CurrentMsiInstallContext = null;
			jsonItem.CurrentMsiUserSid = null;
			jsonItem.CurrentMsiPackageSha256 = null;
			jsonItem.CurrentMsiManualInstall = null;
			jsonItem.CurrentMsiRequiresElevation = null;
			jsonItem.CurrentMsiRequiresToolbox = null;
			jsonItem.MsiLifecycleIntent = null;
		}

		static bool IsValidMsiLifecycleIntent(MsiLifecycleIntent intent)
		{
			if (!intent.HasOperation
				|| !intent.HasDeploymentId
				|| intent.DeploymentId.Id.Equals(default(BinaryId))
				|| intent.Operation != MsiLifecycleOperation.Install
				&& intent.Operation != MsiLifecycleOperation.Update
				&& intent.Operation != MsiLifecycleOperation.Uninstall
				&& intent.Operation != MsiLifecycleOperation.Repair)
			{
				return false;
			}
			if (String.IsNullOrWhiteSpace(intent.ManagedStagingRoot)
				|| !ManagedToolStorage.TryNormalizeRoot(intent.ManagedStagingRoot, out string _, out string? _)
				|| String.IsNullOrWhiteSpace(intent.MarketplaceVersion)
				|| !MsiProductCode.TryNormalize(intent.ExpectedProductCode, out string _)
				|| ((intent.Operation == MsiLifecycleOperation.Update || intent.Operation == MsiLifecycleOperation.Uninstall || intent.Operation == MsiLifecycleOperation.Repair) && !MsiProductCode.TryNormalize(intent.PreviousProductCode, out string _))
				|| (intent.PreviousProductCode != null && !MsiProductCode.TryNormalize(intent.PreviousProductCode, out string _))
				|| (intent.DeclaredUpgradeCode != null && !MsiProductCode.TryNormalize(intent.DeclaredUpgradeCode, out string _)))
			{
				return false;
			}

			if (intent.ToolboxRetryAllowed && !intent.ToolboxOperationId.HasValue)
			{
				return false;
			}
			if (intent.ToolboxOperationId.HasValue && (intent.ToolboxOperationId == Guid.Empty || intent.InstallHandoff != null
				|| !MsiProductCode.TryNormalize(intent.ExpectedPackageCode, out string _) || intent.IntendedInstallContext != MsiInstallContext.UserUnmanaged
				|| String.IsNullOrWhiteSpace(intent.IntendedUserSid)))
			{
				return false;
			}
			if (intent.Operation == MsiLifecycleOperation.Repair
				&& (intent.ExpectedProductCode != intent.PreviousProductCode || !MsiProductCode.TryNormalize(intent.ExpectedPackageCode, out string _)))
			{
				return false;
			}

			if (intent.InstallHandoff != null && (intent.Operation == MsiLifecycleOperation.Uninstall || intent.Operation == MsiLifecycleOperation.Repair
				|| String.IsNullOrWhiteSpace(intent.InstallHandoff)
				|| !intent.InstallHandoff.EndsWith(".exe", StringComparison.Ordinal)
				|| intent.InstallHandoff.Contains(':', StringComparison.Ordinal) || intent.InstallHandoff.Contains('\\', StringComparison.Ordinal)
				|| intent.InstallHandoff.StartsWith("/", StringComparison.Ordinal)
				|| intent.InstallHandoff.Split('/').Any(part => part == "..")))
			{
				return false;
			}

			if (!intent.IntendedInstallContext.HasValue)
			{
				return intent.IntendedUserSid == null
					&& (intent.Operation == MsiLifecycleOperation.Install || intent.Operation == MsiLifecycleOperation.Update);
			}

			return intent.IntendedInstallContext.Value switch
			{
				MsiInstallContext.Machine => intent.IntendedUserSid == null,
				MsiInstallContext.UserManaged or MsiInstallContext.UserUnmanaged => !String.IsNullOrWhiteSpace(intent.IntendedUserSid),
				_ => false,
			};
		}

		static bool CanResumeInstallHandoff(ItemState state, ToolDeploymentId? deploymentId)
			=> state.MsiLifecycleIntent is { InstallHandoff: not null } intent
				&& IsValidMsiLifecycleIntent(intent) && intent.Operation != MsiLifecycleOperation.Uninstall
				&& deploymentId == intent.DeploymentId;

		static bool IsMsiLifecycleBlocked(ItemState state)
			=> state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
				&& (state.CurrentMsiRequiresToolbox
					|| state.MsiLifecycleBlocked
					|| state.MsiLifecycleIntent != null
					|| (state.IsManifestMsi && state.CurrentMsiProductCode != null && !state.HasValidManifestMsiPolicy));

		void RejectRetiredToolboxOwnedMsi(Item item)
		{
			SetMsiLifecycleBlocked(item, RetiredToolboxOwnedMsiMessage);
			throw new InvalidOperationException(RetiredToolboxOwnedMsiMessage);
		}

		bool TryBeginMsiLifecycleOperation(Item item)
		{
			if (!IsMsiLifecycleBlocked(item._state))
			{
				return true;
			}

			SetMsiLifecycleBlocked(item, item._state.LifecycleError ?? MsiLifecycleRecoveryRequiredMessage);
			return false;
		}

		void SetMsiLifecycleBlocked(Item item, string error)
			=> UpdateStateAndNotify(item, state => state with { LifecycleError = error, ObservedVersion = null, MsiLifecycleBlocked = true, MsiLifecycleBlockReason = error });

		static MsiInstallerDeclaration? LoadManifestMsiInstaller(DirectoryReference toolDir)
		{
			FileReference rootManifest = FileReference.Combine(toolDir, "Toolbox.json");
			if (FileReference.Exists(rootManifest))
			{
				return MsiInstallerManifest.LoadForRuntimeIfPresent(rootManifest, toolDir);
			}

			FileReference incomingManifest = FileReference.Combine(toolDir, "Toolbox.json.incoming");
			MsiInstallerDeclaration? incomingInstaller = MsiInstallerManifest.LoadForRuntimeIfPresent(incomingManifest, toolDir);
			if (incomingInstaller != null)
			{
				throw new InvalidDataException($"MSI installer declaration in incoming manifest '{incomingManifest.FullName}' cannot be activated before the root manifest is present.");
			}

			return null;
		}

		async Task<ToolOperationResult> InstallManifestMsiAsync(Item item, DirectoryReference toolDir, ToolDeploymentInfo deploymentInfo, MsiInstallerDeclaration declaration, ToolboxTelemetryInstallKind installKind, ToolOperationContext operationContext, IReadOnlyDictionary<string, string>? extractedMsiSha256, CancellationToken cancellationToken)
		{
			ThrowIfRequestedByMcp(operationContext);
			if (!_isWindows())
			{
				throw new PlatformNotSupportedException("MSI installer declarations require Windows.");
			}
			if (declaration.Config.Installer?.RequiresToolbox == true)
			{
				RejectRetiredToolboxOwnedMsi(item);
			}

			// The hash is checked on the lease before msi.dll reads the package, so Windows Installer never parses unverified bytes. A kept package that
			// changed then fails as a hash mismatch, which offers Discard. The identity is read from the same leased file, and msiexec runs under the lease.
			using MsiPackageLease packageLease = OpenMsiPackageLease(declaration.PackageFile);
			MsiLifecycleIntent? previousIntent = item._state.MsiLifecycleIntent;
			// Only a hash saved for this deployment can vouch for its kept package. Another deployment's intent is refused below.
			string? retainedSha256 = previousIntent?.DeploymentId == deploymentInfo.Id ? previousIntent.ExpectedPackageSha256 : null;
			string packageSha256 = await VerifyMsiPackageAsync(item, packageLease.Stream, declaration.PackageFile, toolDir, extractedMsiSha256, retainedSha256, cancellationToken);
			// A verified file whose identity does not match its declaration means the manifest is wrong, not the file.
			if (!_msiPackageIdentityReader(packageLease.PackageFile, out MsiPackageIdentityInfo? packageIdentity)
				|| packageIdentity == null
				|| !String.Equals(packageIdentity.ProductCode, declaration.ProductCode, StringComparison.Ordinal)
				|| (declaration.UpgradeCode != null && !String.Equals(packageIdentity.UpgradeCode, declaration.UpgradeCode, StringComparison.Ordinal)))
			{
				throw new InvalidDataException($"MSI package '{declaration.PackageFile.FullName}' does not match declared ProductCode '{declaration.ProductCode}'.");
			}
			if (declaration.Config.InstalledVersion?.WindowsMsiProductVersion == true
				&& (!MsiProductVersion.IsValid(packageIdentity.ProductVersion)
					|| !String.Equals(packageIdentity.ProductVersion, deploymentInfo.Version, StringComparison.Ordinal)))
			{
				throw new InvalidDataException($"MSI package '{declaration.PackageFile.FullName}' ProductVersion does not match marketplace version '{deploymentInfo.Version}'.");
			}
			if (item._state.CurrentMsiRequiresToolbox && declaration.Config.Installer?.RequiresToolbox != true)
			{
				throw new InvalidOperationException("A Toolbox-owned MSI cannot be replaced by an unowned package.");
			}
			if (previousIntent != null && (!CanResumeInstallHandoff(item._state, deploymentInfo.Id)
				|| previousIntent.ExpectedProductCode != declaration.ProductCode
				|| previousIntent.DeclaredUpgradeCode != declaration.UpgradeCode
				|| previousIntent.InstallHandoff != declaration.Config.Installer?.InstallHandoff))
			{
				throw new InvalidDataException("The retained install handoff does not match this package.");
			}
			if (previousIntent != null && previousIntent.ExpectedPackageSha256 == null)
			{
				// The retained intent had no hash, so the package was downloaded again. Save its hash so a later retry can reuse this package.
				await PersistMsiLifecycleIntentAsync(item, previousIntent with { ExpectedPackageSha256 = packageSha256 });
			}
			bool useInstallHandoff = declaration.InstallHandoff != null
				&& (previousIntent != null || await RequiresInstallHandoffAsync(item, declaration, declaration.InstallHandoff, cancellationToken));
			if (previousIntent == null)
			{
				await PersistMsiInstallIntentAsync(item, deploymentInfo, declaration.ProductCode, declaration.UpgradeCode,
					useInstallHandoff ? declaration.Config.Installer?.InstallHandoff : null, expectedPackageSha256: packageSha256);
			}
			PendingToolDeploymentInfo waiting = new PendingToolDeploymentInfo(false, "Waiting to install...", deploymentInfo);
			PendingToolDeploymentInfo running = new PendingToolDeploymentInfo(false, "Running installer...", deploymentInfo);
			ProcessStartInfo startInfo = CreateMsiProcessStartInfo(toolDir.FullName, new[] { "/I", packageLease.PackageFile.FullName, "/norestart" }, declaration.Config.RequiresElevation, declaration.Config.Hidden);
			if (useInstallHandoff && declaration.InstallHandoff != null)
			{
				startInfo.FileName = declaration.InstallHandoff.FullName;
				startInfo.ArgumentList.Clear();
				startInfo.ArgumentList.Add("--toolbox-install");
				startInfo.ArgumentList.Add(packageLease.PackageFile.FullName);
				startInfo.ArgumentList.Add("--product-code");
				startInfo.ArgumentList.Add(declaration.ProductCode);
			}
			MsiProcessResult result = await RunMsiCommandWithSemaphoreAsync(item, waiting, running, startInfo, operationContext, cancellationToken);

			if (useInstallHandoff
				&& (!result.ProcessStarted || !result.TerminalExitObserved || result.Failure != null || result.Cancelled || result.ExitCode != 0))
			{
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installation handoff did not complete. Retry to resume the package's recovery flow.", deploymentInfo, ShowLogLink: true);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, result.ExitCode, installKind, false, InstallerProcessStarted: result.ProcessStarted);
			}
			if (!result.ProcessStarted)
			{
				if (!result.Cancelled)
				{
					ReconcileFailedManifestMsiUpdate(item);
				}
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, result.Cancelled ? "Installation cancelled." : "Installer could not start.", deploymentInfo, ShowLogLink: result.Failure != null);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, result.ExitCode, installKind, declaration.Config.RequiresElevation);
			}
			if (!result.TerminalExitObserved || result.Failure != null)
			{
				if (result.TerminalExitObserved)
				{
					ReconcileFailedManifestMsiUpdate(item);
				}
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installer failed before its terminal result could be used.", deploymentInfo, ShowLogLink: true);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, result.ExitCode, installKind, declaration.Config.RequiresElevation, InstallerProcessStarted: result.ProcessStarted);
			}
			if (operationContext.PrimaryFailure is ToolOperationResult completedFailure)
			{
				// The failed native operation was already reconciled and saved under the MSI gate.
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, result.Cancelled ? "Installation cancelled." : $"Installation failed ({result.ExitCode}).", deploymentInfo, ShowLogLink: !result.Cancelled);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return completedFailure;
			}
			if (result.Cancelled)
			{
				ReconcileFailedManifestMsiUpdate(item);
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installation cancelled.", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, ToolboxTelemetryErrorKind.Cancelled, result.ExitCode, installKind, declaration.Config.RequiresElevation, InstallerProcessStarted: result.ProcessStarted);
			}
			MsiProductResolution installedProduct = ResolveMsiProductSafely(declaration.ProductCode, declaration.UpgradeCode, null, null);
			if (result.ExitCode != 0
				|| installedProduct.Status != MsiProductResolutionStatus.Installed
				|| installedProduct.Instance == null
				|| !String.Equals(installedProduct.Instance.ProductCode, declaration.ProductCode, StringComparison.Ordinal))
			{
				if (!useInstallHandoff)
				{
					ReconcileFailedManifestMsiUpdate(item);
				}
				if (!useInstallHandoff && (installedProduct.Status == MsiProductResolutionStatus.Ambiguous
					|| installedProduct.Status == MsiProductResolutionStatus.Advertised
					|| installedProduct.Status == MsiProductResolutionStatus.QueryFailed))
				{
					SetMsiLifecycleBlocked(item, "The MSI registration could not be confirmed.");
				}
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Installation failed ({result.ExitCode}).", deploymentInfo, ShowLogLink: true);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, GetMsiFailureKind(result.ExitCode), result.ExitCode, installKind, declaration.Config.RequiresElevation, InstallerProcessStarted: result.ProcessStarted);
			}

			MsiProductInstance installedInstance = installedProduct.Instance;
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentInfo.Id, deploymentInfo.Version, toolDir, declaration.Config);
			MsiLifecycleIntent? durableMsiLifecycleIntent = item._state.MsiLifecycleIntent;
			UpdateStateAndNotify(item, state => state with
			{
				Pending = null,
				Current = current,
				CurrentMsiProductCode = installedInstance.ProductCode,
				CurrentMsiUpgradeCode = declaration.UpgradeCode,
				CurrentMsiInstallContext = installedInstance.Context,
				CurrentMsiUserSid = installedInstance.UserSid,
				CurrentMsiManualInstall = declaration.Config.ManualInstall,
				CurrentMsiRequiresElevation = declaration.Config.RequiresElevation,
				CurrentMsiRequiresToolbox = declaration.Config.Installer?.RequiresToolbox == true,
				CurrentMsiPackageSha256 = packageSha256,
				ObservedVersion = null,
				MsiLifecycleIntent = null,
				MsiLifecycleBlocked = false,
				LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
				IsManifestMsi = true,
				HasValidManifestMsiPolicy = true,
			});
			return new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, result.ExitCode, installKind, declaration.Config.RequiresElevation, InstallerProcessStarted: result.ProcessStarted, DurableMsiLifecycleIntent: durableMsiLifecycleIntent);
		}

		internal TimeSpan InstallHandoffProbeTimeout { get; set; } = TimeSpan.FromSeconds(30);

		async Task<bool> RequiresInstallHandoffAsync(Item item, MsiInstallerDeclaration declaration, FileReference handoff, CancellationToken cancellationToken)
		{
			if (declaration.Config.Installer?.InstallHandoffProbe != true)
			{
				return true;
			}
			MsiProductResolution product = ResolveMsiProductSafely(declaration.ProductCode, declaration.UpgradeCode, null, null);
			if (product.Status == MsiProductResolutionStatus.Installed && product.Instance != null)
			{
				return false;
			}
			if (product.Status != MsiProductResolutionStatus.NotInstalled)
			{
				throw new InstallHandoffProbeException("Windows Installer could not identify this application's installation. No installer was started. Keep the Toolbox log and contact the application support team to repair its Windows Installer registration.");
			}

			// A read-only probe runs before any durable installation intent is recorded.
			ContainedLaunch probe = new ContainedLaunch(handoff.FullName, new[] { "--toolbox-probe" }, handoff.Directory)
			{
				CloseStandardInput = true,
				Output = new MergedOutputBlock(line => _logger.LogInformation("{ToolId}> {Line}", item.Id, line)),
			};
			cancellationToken.ThrowIfCancellationRequested();
			using CancellationTokenSource deadline = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			deadline.CancelAfter(InstallHandoffProbeTimeout);
			try
			{
				_logger.LogInformation("{ToolId}> Running {FileName} --toolbox-probe", item.Id, handoff.FullName);
				await using IAwaitableProcessHandle process = _processRunner.Start(probe);
				int exitCode = await process.WaitForExitAsync(deadline.Token);
				cancellationToken.ThrowIfCancellationRequested();
				_logger.LogInformation("{ToolId}> Exit code {ExitCode}", item.Id, exitCode);
				if (exitCode is not (0 or 10))
				{
					throw new InstallHandoffProbeException($"Installation detection stopped with exit code {exitCode}. No installer was started. Choose Show Log to see the reason the application reported, resolve it, then retry Install. If the check fails again, share the log with the application support team.");
				}
				return exitCode == 10;
			}
			catch (OperationCanceledException ex) when (!cancellationToken.IsCancellationRequested && deadline.IsCancellationRequested)
			{
				throw new InstallHandoffProbeException("Toolbox stopped installation detection because it did not finish in time. No installer was started. Retry Install. If the check times out again, choose Show Log and share the log with the application support team.",
					new TimeoutException($"The install handoff probe did not exit within {InstallHandoffProbeTimeout}.", ex));
			}
		}

		internal sealed class MsiPackageLease : IDisposable
		{
			readonly IReadOnlyList<SafeFileHandle> _directories;

			internal FileStream Stream { get; }
			internal FileReference PackageFile { get; }

			internal MsiPackageLease(FileStream stream, FileReference packageFile, IReadOnlyList<SafeFileHandle> directories)
			{
				Stream = stream;
				PackageFile = packageFile;
				_directories = directories;
			}

			public void Dispose()
			{
				try
				{
					Stream.Dispose();
				}
				finally
				{
					foreach (SafeFileHandle directory in _directories)
					{
						directory.Dispose();
					}
				}
			}
		}

		// Keep the file and every directory in its native path open without delete sharing through the native operation.
		// Resolve drive aliases from the held file, then verify that the pinned path still names that file.
		internal static MsiPackageLease OpenMsiPackageLease(FileReference packageFile)
		{
			ThrowIfMsiPackagePathHasLink(packageFile);
			FileStream stream = new FileStream(packageFile.FullName, FileMode.Open, FileAccess.Read, FileShare.Read);
			List<SafeFileHandle> directories = new List<SafeFileHandle>();
			try
			{
				ThrowIfMsiPackagePathHasLink(packageFile);
				FileReference nativePackageFile = packageFile;
				if (OperatingSystem.IsWindows())
				{
					nativePackageFile = ReadMsiPackagePath(stream.SafeFileHandle);
					for (string? path = Path.GetDirectoryName(nativePackageFile.FullName); path != null; path = Path.GetDirectoryName(path))
					{
						// FILE_LIST_DIRECTORY participates in sharing checks. Metadata-only access does not.
						SafeFileHandle directory = CreateFileW(path, 1, FileShare.ReadWrite, IntPtr.Zero, 3, 0x02200000, IntPtr.Zero);
						directories.Add(directory);
						if (directory.IsInvalid || !GetFileInformationByHandle(directory, out ByHandleFileInformation information))
						{
							throw new IOException("The MSI package directory could not be held open.", new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error()));
						}
						if (((FileAttributes)information.FileAttributes & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != FileAttributes.Directory)
						{
							throw new MsiPackageLeaseException("The MSI package path contains a link.");
						}
					}
				}
				ThrowIfLeaseIsNotPackage(stream, nativePackageFile);
				return new MsiPackageLease(stream, nativePackageFile, directories);
			}
			catch
			{
				try
				{
					stream.Dispose();
				}
				finally
				{
					foreach (SafeFileHandle directory in directories)
					{
						directory.Dispose();
					}
				}
				throw;
			}
		}

		static FileReference ReadMsiPackagePath(SafeFileHandle file)
		{
			char[] buffer = new char[32768];
			uint length = GetFinalPathNameByHandleW(file, buffer, (uint)buffer.Length, 0);
			if (length == 0 || length >= buffer.Length)
			{
				throw new IOException("The MSI package's final path could not be read.", new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error()));
			}
			string path = new string(buffer, 0, (int)length);
			// Windows Installer package opening requires ordinary DOS or UNC syntax.
			if (path.StartsWith(@"\\?\UNC\", StringComparison.OrdinalIgnoreCase))
			{
				path = @"\\" + path[8..];
			}
			else if (path.Length >= 7 && path.StartsWith(@"\\?\", StringComparison.Ordinal) && path[5] == ':' && path[6] == '\\')
			{
				path = path[4..];
			}
			return new FileReference(path);
		}

		static void ThrowIfMsiPackagePathHasLink(FileReference packageFile)
		{
			for (string? path = packageFile.FullName; path != null; path = Path.GetDirectoryName(path))
			{
				if (ManagedToolStorage.IsReparsePoint(path))
				{
					throw new MsiPackageLeaseException("The MSI package path contains a link.");
				}
			}
		}

		// A link swapped in while the lease opened and swapped back before the link check would leave the leased file different from the one at the path.
		// Tests pass an identity reader to reach the mismatch branch on any platform. Production reads the Windows file ID and does nothing elsewhere.
		internal static void ThrowIfLeaseIsNotPackage(FileStream lease, FileReference packageFile, Func<SafeFileHandle, (ulong Volume, UInt128 Index)>? readFileIdentity = null)
		{
			if (readFileIdentity == null)
			{
				if (!OperatingSystem.IsWindows())
				{
					return;
				}
				readFileIdentity = ReadWindowsFileIdentity;
			}
			using FileStream atPath = new FileStream(packageFile.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
			if (readFileIdentity(lease.SafeFileHandle) != readFileIdentity(atPath.SafeFileHandle))
			{
				throw new MsiPackageLeaseException("The MSI package at its path is not the file Toolbox opened.");
			}
		}

		static (ulong Volume, UInt128 Index) ReadWindowsFileIdentity(SafeFileHandle file)
		{
			if (!GetFileInformationByHandleEx(file, 18, out FileIdInformation information, (uint)Marshal.SizeOf<FileIdInformation>()))
			{
				throw new IOException("The MSI package's file identity could not be read.", new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error()));
			}
			return (information.VolumeSerialNumber, ((UInt128)information.FileIdHigh << 64) | information.FileIdLow);
		}

		// FILE_ID_INFO preserves the full file identity on ReFS as well as NTFS.
		[StructLayout(LayoutKind.Sequential)]
		readonly struct FileIdInformation
		{
			public readonly ulong VolumeSerialNumber;
			public readonly ulong FileIdLow;
			public readonly ulong FileIdHigh;
		}

		// BY_HANDLE_FILE_INFORMATION. Only the native call writes it.
		[StructLayout(LayoutKind.Sequential)]
		readonly struct ByHandleFileInformation
		{
			public readonly uint FileAttributes;
			public readonly System.Runtime.InteropServices.ComTypes.FILETIME CreationTime;
			public readonly System.Runtime.InteropServices.ComTypes.FILETIME LastAccessTime;
			public readonly System.Runtime.InteropServices.ComTypes.FILETIME LastWriteTime;
			public readonly uint VolumeSerialNumber;
			public readonly uint FileSizeHigh;
			public readonly uint FileSizeLow;
			public readonly uint NumberOfLinks;
			public readonly uint FileIndexHigh;
			public readonly uint FileIndexLow;
		}

		[DllImport("kernel32.dll", ExactSpelling = true, SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool GetFileInformationByHandle(SafeFileHandle file, out ByHandleFileInformation information);

		[DllImport("kernel32.dll", ExactSpelling = true, SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool GetFileInformationByHandleEx(SafeFileHandle file, int informationClass, out FileIdInformation information, uint size);

		[DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
		static extern SafeFileHandle CreateFileW(string path, uint access, FileShare share, IntPtr security, uint creation, uint flags, IntPtr template);

		[DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
		static extern uint GetFinalPathNameByHandleW(SafeFileHandle file, [Out] char[] path, uint length, uint flags);

		// A separate type lets telemetry count these refusals apart from malformed manifests.
		sealed class MsiPackageHashMismatchException(string message) : Exception(message);

		// The package at its path is not a file Toolbox can lease as itself: reached through a link, or swapped while the lease opened.
		// Telemetry counts it like other untrusted package content. A separate type lets an interrupted installation tell it apart from other refusals.
		internal sealed class MsiPackageLeaseException(string message) : Exception(message);

		// The message is shown to users unchanged. A separate type lets telemetry count packages that had no hash to check.
		sealed class MsiPackageHashUnavailableException(string message = "Toolbox could not verify this MSI package against its download, so it did not run it. Install the tool again in Toolbox to download a verified copy.") : Exception(message);

		// Every MSI run needs the hash of a verified download: from this extraction, or saved with the retained package.
		internal static string GetExpectedMsiSha256(IReadOnlyDictionary<string, string>? extractedMsiSha256, string packageKey, string? retainedSha256)
		{
			string? expectedSha256 = retainedSha256;
			if (extractedMsiSha256 != null && !extractedMsiSha256.TryGetValue(packageKey, out expectedSha256))
			{
				throw new MsiPackageHashMismatchException("The MSI package was not in the verified download. Toolbox did not run it.");
			}
			return expectedSha256 ?? throw new MsiPackageHashUnavailableException();
		}

		// The lease must come from OpenMsiPackageLease.
		async Task<string> VerifyMsiPackageAsync(Item item, FileStream packageLease, FileReference packageFile, DirectoryReference toolDir, IReadOnlyDictionary<string, string>? extractedMsiSha256, string? retainedSha256, CancellationToken cancellationToken)
		{
			string expectedSha256 = GetExpectedMsiSha256(extractedMsiSha256, MsiPackageHashes.GetKey(toolDir.FullName, packageFile.FullName), retainedSha256);
			string actualSha256 = Convert.ToHexString(await SHA256.HashDataAsync(packageLease, cancellationToken));
			if (!String.Equals(actualSha256, expectedSha256, StringComparison.OrdinalIgnoreCase))
			{
				_logger.LogWarning("MSI package {PackageFile} for {ToolId} has SHA-256 {ActualSha256}, expected {ExpectedSha256}", packageFile.FullName, item.Id, actualSha256, expectedSha256);
				throw new MsiPackageHashMismatchException("The MSI package changed after Toolbox downloaded it. Toolbox did not run it.");
			}
			return expectedSha256;
		}

		async Task PersistMsiInstallIntentAsync(Item item, ToolDeploymentInfo deploymentInfo, string expectedProductCode, string? upgradeCode, string? installHandoff = null, bool isUpdate = false, string? expectedPackageSha256 = null)
		{
			ItemState state = GetItemStateSnapshot(item);
			MsiLifecycleOperation operation = isUpdate || state.Current != null ? MsiLifecycleOperation.Update : MsiLifecycleOperation.Install;
			string? previousProductCode = operation == MsiLifecycleOperation.Update
				? state.CurrentMsiProductCode ?? state.MsiProductId
				: null;
			MsiInstallContext? intendedInstallContext = operation == MsiLifecycleOperation.Update
				? state.CurrentMsiInstallContext
				: null;
			string? intendedUserSid = operation == MsiLifecycleOperation.Update
				? state.CurrentMsiUserSid
				: null;
			MsiLifecycleIntent intent = new MsiLifecycleIntent(
				operation,
				state.ManagedToolsRoot ?? _toolsDir.FullName,
				deploymentInfo.Id,
				deploymentInfo.Version,
				expectedProductCode,
				previousProductCode,
				upgradeCode,
				intendedInstallContext,
				intendedUserSid, InstallHandoff: installHandoff, ExpectedPackageSha256: expectedPackageSha256);
			await PersistMsiLifecycleIntentAsync(item, intent);
		}

		async Task PersistMsiUninstallIntentAsync(Item item, CurrentToolDeploymentInfo current, string expectedProductCode, string? upgradeCode)
		{
			ItemState state = GetItemStateSnapshot(item);
			MsiLifecycleIntent intent = new MsiLifecycleIntent(
				MsiLifecycleOperation.Uninstall,
				state.ManagedToolsRoot ?? _toolsDir.FullName,
				current.Id,
				current.Version,
				expectedProductCode,
				state.CurrentMsiProductCode ?? expectedProductCode,
				upgradeCode,
				state.CurrentMsiInstallContext,
				state.CurrentMsiUserSid);
			await PersistMsiLifecycleIntentAsync(item, intent);
		}

		async Task PersistMsiLifecycleIntentAsync(Item item, MsiLifecycleIntent intent)
		{
			ItemState stateBeforeIntent = UpdateStateAndNotify(item, state => state with { MsiLifecycleIntent = intent });
			try
			{
				await SaveStateAsync(CancellationToken.None);
			}
			catch (Exception ex)
			{
				UpdateStateAndNotify(item, state => ReferenceEquals(state.MsiLifecycleIntent, intent)
					? state with { MsiLifecycleIntent = stateBeforeIntent.MsiLifecycleIntent }
					: state);
				throw new MsiLifecycleIntentWriteException(ex);
			}
		}

		async Task ClearMsiLifecycleIntentAsync(Item item)
		{
			MsiLifecycleIntent? intent = GetItemStateSnapshot(item).MsiLifecycleIntent;
			if (intent == null)
			{
				return;
			}

			UpdateStateAndNotify(item, state => ReferenceEquals(state.MsiLifecycleIntent, intent)
				? state with { MsiLifecycleIntent = null }
				: state);
			try
			{
				await SaveStateAsync(CancellationToken.None);
			}
			catch (Exception ex)
			{
				UpdateStateAndNotify(item, state => state.MsiLifecycleIntent == null
					? state with { MsiLifecycleIntent = intent }
					: state);
				throw new MsiLifecycleIntentWriteException(ex);
			}
		}

		async Task ClearFailedMsiInstallIntentAsync(Item item, MsiProcessResult result, MsiProductResolution? preInstallResolution, ToolOperationContext operationContext)
		{
			// These MSI outcomes are terminal failures, not success-with-reboot or process crashes.
			if (!result.ProcessStarted || !result.TerminalExitObserved || result.Failure != null
				|| result.ExitCode is not (1602 or 1603 or 1618))
			{
				return;
			}
			ItemState state = GetItemStateSnapshot(item);
			if (state.MsiLifecycleIntent is not { Operation: MsiLifecycleOperation.Install or MsiLifecycleOperation.Update, InstallHandoff: null, ToolboxOperationId: null } intent
				|| !IsValidMsiLifecycleIntent(intent))
			{
				return;
			}

			MsiProductResolution resolution = ResolveMsiProductSafely(intent.ExpectedProductCode, intent.DeclaredUpgradeCode, intent.IntendedInstallContext, intent.IntendedUserSid);
			bool firstInstallAbsent = state.Current == null && state.CurrentMsiProductCode == null && !state.IsManifestMsi
				&& intent.Operation == MsiLifecycleOperation.Install && intent.PreviousProductCode == null
				&& resolution.Status == MsiProductResolutionStatus.NotInstalled;
			bool olderProductUnchanged = intent.DeclaredUpgradeCode != null
				&& preInstallResolution is { Status: MsiProductResolutionStatus.Installed, Instance: not null }
				&& resolution is { Status: MsiProductResolutionStatus.Installed, Instance: not null }
				&& resolution.Instance == preInstallResolution.Instance
				&& resolution.Instance.ProductCode != intent.ExpectedProductCode;
			if (firstInstallAbsent || olderProductUnchanged)
			{
				operationContext.PrimaryFailure = operationContext.GetFailure(result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : GetMsiFailureKind(result.ExitCode), ToolboxTelemetryFailureStage.DeploymentApplication);
				await ClearMsiLifecycleIntentAsync(item);
				if (state.IsManifestMsi && olderProductUnchanged)
				{
					ReconcileManifestMsiResolution(item, resolution, clearWhenNotInstalled: false);
				}
				_logger.LogInformation("{ToolId}> MSI installation ended with {ExitCode} and no target product. Cleared the failed intent while preserving any unchanged older installation.", item.Id, result.ExitCode);
			}
		}

		void ReconcileFailedManifestMsiUpdate(Item item)
		{
			if (item._state.IsManifestMsi && _isWindows())
			{
				ResolveAndReconcileManifestMsiRegistration(item);
			}
		}

		static ToolboxTelemetryErrorKind GetMsiFailureKind(int? exitCode)
		{
			return exitCode == 1618 ? ToolboxTelemetryErrorKind.MsiBusy : ToolboxTelemetryErrorKind.MsiFailed;
		}

		MsiProductResolution ResolveMsiProduct(string productCode, string? upgradeCode, MsiInstallContext? context, string? userSid)
		{
			if (_msiProductRegistrationQuery != null)
			{
				if (!_msiProductRegistrationQuery(productCode) || !MsiProductCode.TryNormalize(productCode, out string normalizedProductCode))
				{
					return new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
				}
				MsiInstallContext resolvedContext = context ?? MsiInstallContext.Machine;
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(normalizedProductCode, resolvedContext, resolvedContext == MsiInstallContext.Machine ? null : userSid));
			}
			return MsiProductRegistration.Resolve(productCode, upgradeCode, context, userSid);
		}

		MsiProductResolution ResolveMsiProductSafely(string productCode, string? upgradeCode, MsiInstallContext? context, string? userSid)
		{
			try
			{
				return _msiProductResolver(productCode, upgradeCode, context, userSid);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to resolve MSI registration for ProductCode {ProductCode}", productCode);
				return new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null);
			}
		}

		void ReconcileManifestMsiRegistration(Item item)
		{
			string? productCode = item._state.CurrentMsiProductCode;
			if (!_isWindows()
				|| productCode == null
				|| item._state.CurrentMsiRequiresToolbox
				|| item._state.MsiLifecycleIntent?.ToolboxOperationId != null
				|| item._state.MsiLifecycleIntent?.Operation == MsiLifecycleOperation.Repair
				|| item._state.MsiLifecycleIntent?.InstallHandoff != null
				|| Volatile.Read(ref _msiTerminalExitPoisoned) != 0
				|| (item._deploymentTask != null && !item._deploymentTask.IsCompleted))
			{
				return;
			}

			ResolveAndReconcileManifestMsiRegistration(item);
		}

		MsiProductResolution ResolveAndReconcileManifestMsiRegistration(Item item)
		{
			MsiProductResolution resolution = ResolveManifestMsiRegistration(item);
			ReconcileManifestMsiResolution(item, resolution, clearWhenNotInstalled: true);
			return resolution;
		}

		MsiProductResolution ResolveManifestMsiRegistration(Item item)
		{
			string productCode = item._state.CurrentMsiProductCode ?? throw new InvalidOperationException("Manifest MSI registration reconciliation requires a ProductCode.");
			return ResolveMsiProductSafely(productCode, item._state.CurrentMsiUpgradeCode, item._state.CurrentMsiInstallContext, item._state.CurrentMsiUserSid);
		}

		void ReconcileManifestMsiResolution(Item item, MsiProductResolution resolution, bool clearWhenNotInstalled)
		{
			if (resolution.Status == MsiProductResolutionStatus.NotInstalled)
			{
				if (clearWhenNotInstalled)
				{
					ClearManifestMsiState(item);
				}
			}
			else if (resolution.Status == MsiProductResolutionStatus.Installed && resolution.Instance != null)
			{
				MsiProductInstance instance = resolution.Instance;
				UpdateStateAndNotify(item, state =>
				{
					bool msiLifecycleBlocked = state.MsiLifecycleIntent != null;
					return state with
					{
						CurrentMsiProductCode = instance.ProductCode,
						CurrentMsiInstallContext = instance.Context,
						CurrentMsiUserSid = instance.UserSid,
						MsiLifecycleBlocked = msiLifecycleBlocked,
						LifecycleError = msiLifecycleBlocked ? state.LifecycleError : (state.MsiLifecycleBlocked ? null : state.LifecycleError),
					};
				});
			}
			else
			{
				SetMsiLifecycleBlocked(item, "The MSI registration could not be confirmed.");
			}
		}

		static bool IsLegacyMsi(ItemState state)
			=> !state.IsManifestMsi && !String.IsNullOrEmpty(state.MsiProductId);

		MsiProductResolution ResolveLegacyMsiRegistration(Item item)
		{
			if (!_isWindows())
			{
				return new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			}

			string productCode = item._state.MsiProductId ?? throw new InvalidOperationException("Legacy MSI registration requires a ProductCode.");
			return ResolveMsiProductSafely(productCode, null, item._state.CurrentMsiInstallContext, item._state.CurrentMsiUserSid);
		}

		void ReconcileLegacyMsiResolution(Item item, MsiProductResolution resolution, bool clearWhenNotInstalled)
		{
			if (resolution.Status == MsiProductResolutionStatus.NotInstalled)
			{
				if (clearWhenNotInstalled)
				{
					ClearLegacyMsiState(item);
				}
			}
			else if (resolution.Status == MsiProductResolutionStatus.Installed && resolution.Instance != null)
			{
				MsiProductInstance instance = resolution.Instance;
				UpdateStateAndNotify(item, state =>
				{
					bool msiLifecycleBlocked = state.MsiLifecycleIntent != null;
					return state with
					{
						CurrentMsiProductCode = instance.ProductCode,
						CurrentMsiUpgradeCode = null,
						CurrentMsiInstallContext = instance.Context,
						CurrentMsiUserSid = instance.UserSid,
						CurrentMsiManualInstall = false,
						CurrentMsiRequiresElevation = false,
				CurrentMsiRequiresToolbox = false,
						MsiLifecycleBlocked = msiLifecycleBlocked,
						LifecycleError = msiLifecycleBlocked ? state.LifecycleError : (state.MsiLifecycleBlocked ? null : state.LifecycleError),
						IsManifestMsi = false,
					};
				});
			}
			else
			{
				SetMsiLifecycleBlocked(item, "The MSI registration could not be confirmed.");
			}
		}

		async Task<ToolUninstallResult> UninstallManifestMsiAsync(Item item, CurrentToolDeploymentInfo current, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			ThrowIfRequestedByMcp(operationContext);
			if (!_isWindows())
			{
				throw new PlatformNotSupportedException("MSI installer declarations require Windows.");
			}

			if (item._state.CurrentMsiRequiresToolbox)
			{
				RejectRetiredToolboxOwnedMsi(item);
			}
			string productCode = item._state.CurrentMsiProductCode ?? throw new InvalidOperationException("Manifest MSI removal requires a persisted ProductCode.");
			PendingToolDeploymentInfo waiting = new PendingToolDeploymentInfo(false, "Waiting to run installer...", current);
			PendingToolDeploymentInfo running = new PendingToolDeploymentInfo(false, "Running installer...", current);
			using (ToolboxSentry.Operation? waitingOperation = _sentry.StartChild("msi.wait"))
			{
				try
				{
					if (!await _msiSemaphore.WaitAsync(0, cancellationToken))
					{
						Task waitForMsi = _msiSemaphore.WaitAsync(cancellationToken);
						UpdateStateAndNotify(item, state => state with { Pending = waiting });
						await waitForMsi;
					}
					waitingOperation?.SetOutcome("acquired");
				}
				catch (Exception ex)
				{
					waitingOperation?.Fail(ex, capture: false);
					throw;
				}
			}

			try
			{
				ThrowIfMsiTerminalExitPoisoned();
				IReadOnlyList<string> dependentNames = GetCurrentDependentNames(item.Id);
				if (dependentNames.Count > 0)
				{
					_logger.LogWarning("Cannot uninstall '{ToolName}': required by {Dependents}", item.Id, String.Join(", ", dependentNames));
					UpdateStateAndNotify(item, state => state with { Pending = null });
					return new ToolUninstallResult(false, ErrorKind: ToolboxTelemetryErrorKind.DependencyBlocked);
				}
				MsiProductResolution preUninstallResolution = ResolveManifestMsiRegistration(item);
				ReconcileManifestMsiResolution(item, preUninstallResolution, clearWhenNotInstalled: false);
				if (preUninstallResolution.Status == MsiProductResolutionStatus.NotInstalled)
				{
					return new ToolUninstallResult(true, ErrorKind: ToolboxTelemetryErrorKind.None);
				}
				if (preUninstallResolution.Status != MsiProductResolutionStatus.Installed || preUninstallResolution.Instance == null)
				{
					return new ToolUninstallResult(false, ErrorKind: ToolboxTelemetryErrorKind.MsiFailed);
				}

				productCode = preUninstallResolution.Instance.ProductCode;
				ProcessStartInfo startInfo = CreateMsiProcessStartInfo(Directory.GetCurrentDirectory(), new[] { "/x", $"{{{productCode}}}", "/norestart" }, item._state.CurrentMsiRequiresElevation, current.Config.Hidden);
				await PersistMsiUninstallIntentAsync(item, current, productCode, item._state.CurrentMsiUpgradeCode);
				MsiProcessResult result = await RunMsiCommandWithSemaphoreHeldAsync(item, running, startInfo, operationContext, cancellationToken);
				if (!result.ProcessStarted)
				{
					if (result.Cancelled)
					{
						UpdateStateAndNotify(item, state => state with { Pending = null });
					}
					else
					{
						PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall failed before the installer started.", current, ShowLogLink: result.Failure != null);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
					}
					return new ToolUninstallResult(false, ErrorKind: result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: result.ExitCode);
				}
				if (!result.TerminalExitObserved || result.Failure != null)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall failed before its terminal result could be used.", current, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: result.ExitCode);
				}

				MsiProductResolution postUninstallResolution = ResolveManifestMsiRegistration(item);
				ReconcileManifestMsiResolution(item, postUninstallResolution, clearWhenNotInstalled: false);
				if (postUninstallResolution.Status != MsiProductResolutionStatus.NotInstalled
					&& (postUninstallResolution.Status != MsiProductResolutionStatus.Installed || postUninstallResolution.Instance == null))
				{
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.MsiFailed, ExitCode: result.ExitCode);
				}
				bool productIsRegistered = postUninstallResolution.Status == MsiProductResolutionStatus.Installed && postUninstallResolution.Instance != null;
				if (productIsRegistered && postUninstallResolution.Instance == preUninstallResolution.Instance
					&& result.ExitCode is 1602 or 1603 or 1618)
				{
					// A completed failure leaves this installation available for repair or retry.
					// Retain the deployment and report the failure without claiming file integrity.
					operationContext.PrimaryFailure = operationContext.GetFailure(result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : GetMsiFailureKind(result.ExitCode), ToolboxTelemetryFailureStage.DeploymentApplication);
					await ClearMsiLifecycleIntentAsync(item);
					ReconcileManifestMsiResolution(item, postUninstallResolution, clearWhenNotInstalled: false);
				}
				if (result.Cancelled)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall cancelled.", current);
					if (productIsRegistered)
					{
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.Cancelled, ExitCode: result.ExitCode);
					}

					ClearManifestMsiState(item);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					operationContext.PrimaryFailure = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, ToolboxTelemetryFailureStage.DeploymentApplication);
					await SaveStateAsync(CancellationToken.None);
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.Cancelled, ExitCode: result.ExitCode);
				}
				if (productIsRegistered)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({result.ExitCode}).", current);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: GetMsiFailureKind(result.ExitCode), ExitCode: result.ExitCode);
				}
				if (result.ExitCode != 0)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({result.ExitCode}).", current);
					ClearManifestMsiState(item);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					operationContext.PrimaryFailure = operationContext.GetFailure(GetMsiFailureKind(result.ExitCode), ToolboxTelemetryFailureStage.DeploymentApplication);
					await SaveStateAsync(CancellationToken.None);
					return new ToolUninstallResult(false, MsiProcessStarted: true, ErrorKind: GetMsiFailureKind(result.ExitCode), ExitCode: result.ExitCode);
				}

				return new ToolUninstallResult(true, MsiProcessStarted: true, ErrorKind: ToolboxTelemetryErrorKind.None, ExitCode: result.ExitCode);
			}
			finally
			{
				_msiSemaphore.Release();
			}
		}

		void ClearManifestMsiState(Item item)
		{
			UpdateStateAndNotify(item, state => state with
			{
				Current = null,
				CurrentMsiProductCode = null,
				CurrentMsiUpgradeCode = null,
				CurrentMsiInstallContext = null,
				CurrentMsiUserSid = null,
				CurrentMsiPackageSha256 = null,
				CurrentMsiManualInstall = false,
				CurrentMsiRequiresElevation = false,
				CurrentMsiRequiresToolbox = false,
				ObservedVersion = null,
				MsiLifecycleIntent = null,
				MsiLifecycleBlocked = false,
				LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
				IsManifestMsi = false,
			});
		}

		void ClearLegacyMsiState(Item item)
		{
			UpdateStateAndNotify(item, state => state with
			{
				Current = null,
				CurrentMsiProductCode = null,
				CurrentMsiUpgradeCode = null,
				CurrentMsiInstallContext = null,
				CurrentMsiUserSid = null,
				CurrentMsiPackageSha256 = null,
				CurrentMsiManualInstall = false,
				CurrentMsiRequiresElevation = false,
				CurrentMsiRequiresToolbox = false,
				ObservedVersion = null,
				MsiLifecycleIntent = null,
				MsiLifecycleBlocked = false,
				LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
				IsManifestMsi = false,
			});
		}

		ProcessStartInfo CreateMsiProcessStartInfo(string workingDirectory, IReadOnlyList<string> arguments, bool elevateProcess, bool hidden)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo
			{
				FileName = _msiExecutablePath(),
				WorkingDirectory = workingDirectory,
				CreateNoWindow = true,
			};
			foreach (string argument in arguments)
			{
				startInfo.ArgumentList.Add(argument);
			}

			if (hidden)
			{
				startInfo.WindowStyle = ProcessWindowStyle.Hidden;
				// Hiding msiexec's window alone leaves its confirmation dialogs waiting invisibly.
				startInfo.ArgumentList.Add("/qn");
			}

			if (elevateProcess)
			{
				startInfo.UseShellExecute = true;
				startInfo.Verb = "runas";
			}
			else
			{
				startInfo.UseShellExecute = false;
				startInfo.RedirectStandardOutput = true;
				startInfo.RedirectStandardError = true;
			}

			return startInfo;
		}

		async Task<MsiProcessResult> RunMsiCommandWithSemaphoreAsync(Item item, PendingToolDeploymentInfo waiting, PendingToolDeploymentInfo running, ProcessStartInfo startInfo, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			bool semaphoreHeld = false;
			try
			{
				using (ToolboxSentry.Operation? waitingOperation = _sentry.StartChild("msi.wait"))
				{
					try
					{
						if (!await _msiSemaphore.WaitAsync(0, cancellationToken))
						{
							UpdateStateAndNotify(item, state => state with { Pending = waiting });
							await _msiSemaphore.WaitAsync(cancellationToken);
						}
						waitingOperation?.SetOutcome("acquired");
					}
					catch (Exception ex)
					{
						waitingOperation?.Fail(ex, capture: false);
						throw;
					}
				}
				semaphoreHeld = true;

				try
				{
					ThrowIfMsiTerminalExitPoisoned();
				}
				catch (Exception ex)
				{
					operationContext.PrimaryFailure = operationContext.GetFailure(ClassifyErrorKind(ex), ToolboxTelemetryFailureStage.DeploymentApplication);
					if (item._state.MsiLifecycleIntent?.InstallHandoff == null && item._state.MsiLifecycleIntent?.ToolboxOperationId == null)
					{
						await ClearMsiLifecycleIntentAsync(item);
					}
					throw;
				}
				return await RunMsiCommandWithSemaphoreHeldAsync(item, running, startInfo, operationContext, cancellationToken);
			}
			catch (OperationCanceledException) when (!semaphoreHeld)
			{
				operationContext.PrimaryFailure = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, ToolboxTelemetryFailureStage.DeploymentApplication);
				if (item._state.MsiLifecycleIntent?.InstallHandoff == null && item._state.MsiLifecycleIntent?.ToolboxOperationId == null)
				{
					await ClearMsiLifecycleIntentAsync(item);
				}
				throw;
			}
			finally
			{
				if (semaphoreHeld)
				{
					_msiSemaphore.Release();
				}
			}
		}

		void ThrowIfMsiTerminalExitPoisoned()
		{
			if (Volatile.Read(ref _msiTerminalExitPoisoned) != 0)
			{
				throw new InvalidOperationException("A previous MSI process started but its terminal exit could not be observed. Restart Toolbox before starting another MSI operation.");
			}
		}

		async Task<MsiProcessResult> RunMsiCommandWithSemaphoreHeldAsync(Item item, PendingToolDeploymentInfo running, ProcessStartInfo startInfo, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			// Every msiexec and install handoff start passes here. Nothing started, so a plain intent this operation recorded is cleared.
			if (operationContext.RequestedByMcp)
			{
				if (item._state.MsiLifecycleIntent?.InstallHandoff == null && item._state.MsiLifecycleIntent?.ToolboxOperationId == null)
				{
					await ClearMsiLifecycleIntentAsync(item);
				}
				throw new McpInstallerRefusedException();
			}
			UpdateStateAndNotify(item, state => state with { Pending = running });
			MsiLifecycleIntent? intent = GetItemStateSnapshot(item).MsiLifecycleIntent;
			MsiProductResolution? preInstallResolution = intent is { Operation: MsiLifecycleOperation.Install or MsiLifecycleOperation.Update, DeclaredUpgradeCode: not null, InstallHandoff: null, ToolboxOperationId: null }
				&& IsValidMsiLifecycleIntent(intent)
				? ResolveMsiProductSafely(intent.ExpectedProductCode, intent.DeclaredUpgradeCode, intent.IntendedInstallContext, intent.IntendedUserSid)
				: null;
			MsiProcessResult result;
			using (ToolboxSentry.Operation? operation = _sentry.StartChild("msi.execute"))
			{
				try
				{
					Task<MsiProcessResult> processTask;
					lock (_workerThreadLockObject)
					{
						ValidateRemovalSnapshot(item, operationContext.ExpectedRemoval);
						// Check after the semaphore and preparation waits, atomically with process admission.
						// Do not cancel an installer that has started. Its terminal result must be persisted.
						processTask = item._state.LifecycleTransitionBlocked
							? Task.FromResult(new MsiProcessResult(false, false, true, null, null))
							: _msiCommandRunner(item.Id.ToString(), startInfo, cancellationToken);
					}
					result = await processTask;
					bool success = result.ProcessStarted && result.TerminalExitObserved && result.Failure == null && result.ExitCode == 0;
					operation?.SetOutcome(success ? "success" : result.Cancelled ? "cancelled" : "failed",
						success ? Sentry.SpanStatus.Ok : result.Cancelled ? Sentry.SpanStatus.Cancelled : Sentry.SpanStatus.InternalError);
					operation?.SetTag("process.started", result.ProcessStarted ? "true" : "false");
					operation?.SetTag("terminal.observed", result.TerminalExitObserved ? "true" : "false");
					if (result.Failure != null && !result.Cancelled)
					{
						CaptureOperationFailure(result.Failure, "msi.execute");
					}
				}
				catch (Exception ex)
				{
					operation?.Fail(ex, capture: false);
					throw;
				}
			}
			operationContext.ExitCode = result.ExitCode;
			operationContext.InstallerProcessStarted |= result.ProcessStarted;
			if (!result.ProcessStarted)
			{
				operationContext.PrimaryFailure = operationContext.GetFailure(result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, ToolboxTelemetryFailureStage.DeploymentApplication);
				if (item._state.MsiLifecycleIntent?.InstallHandoff == null && item._state.MsiLifecycleIntent?.ToolboxOperationId == null)
				{
					await ClearMsiLifecycleIntentAsync(item);
				}
			}
			else
			{
				// Still under the MSI semaphore. Persist the resolved outcome before another
				// operation can start, and retain the intent if that write fails.
				await ClearFailedMsiInstallIntentAsync(item, result, preInstallResolution, operationContext);
			}
			if (result.ProcessStarted && !result.TerminalExitObserved)
			{
				Volatile.Write(ref _msiTerminalExitPoisoned, 1);
			}
			return result;
		}

		async Task<MsiProcessResult> RunMsiCommandAsync(string toolName, ProcessStartInfo startInfo, CancellationToken cancellationToken)
		{
			List<string> arguments = startInfo.ArgumentList.ToList();
			_logger.LogInformation("{ToolName}> Running {FileName} {Arguments}", toolName, CommandLineArguments.Quote(startInfo.FileName), CommandLineArguments.Join(arguments));

			using Process process = new Process();
			process.StartInfo = startInfo;
			DataReceivedEventHandler? onDataReceived = null;
			if (!startInfo.UseShellExecute)
			{
				onDataReceived = (sender, args) =>
				{
					if (args.Data != null)
					{
						_logger.LogInformation("{ToolName}> {Line}", toolName, args.Data);
					}
				};
				process.OutputDataReceived += onDataReceived;
				process.ErrorDataReceived += onDataReceived;
			}
			else
			{
				_logger.LogInformation("MSI install runs as an elevated process. To read process output, check the installer's own logging mechanism.");
			}

			try
			{
				bool StartProcess()
					=> process.Start();

				async Task WaitForExitAsync()
				{
					if (!startInfo.UseShellExecute)
					{
						process.BeginOutputReadLine();
						process.BeginErrorReadLine();
					}
					await process.WaitForExitAsync(CancellationToken.None);
				}

				MsiProcessResult result = await MsiInvocation.RunProcessAsync(cancellationToken, StartProcess, WaitForExitAsync, process.WaitForExit, () => process.ExitCode);
				if (result.ExitCode != null)
				{
					_logger.LogInformation("{ToolName}> Exit code {ExitCode}", toolName, result.ExitCode);
				}
				return result;
			}
			finally
			{
				if (onDataReceived != null)
				{
					process.OutputDataReceived -= onDataReceived;
					process.ErrorDataReceived -= onDataReceived;
				}
			}
		}
	}
}
