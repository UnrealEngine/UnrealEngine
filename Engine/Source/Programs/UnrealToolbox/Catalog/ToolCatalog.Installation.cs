// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Net;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		static int? FindToolProcessId(string directory)
		{
			string normalizedDirectory;
			try
			{
				normalizedDirectory = Path.GetFullPath(directory);
				if (!Path.EndsInDirectorySeparator(normalizedDirectory))
				{
					normalizedDirectory += Path.DirectorySeparatorChar;
				}
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is PathTooLongException)
			{
				return null;
			}

			foreach (Process process in Process.GetProcesses())
			{
				try
				{
					string? executablePath = process.MainModule?.FileName;
					if (executablePath != null
						&& Path.GetFullPath(executablePath).StartsWith(normalizedDirectory, StringComparison.OrdinalIgnoreCase))
					{
						return process.Id;
					}
				}
				catch (Exception ex) when (ex is ArgumentException || ex is InvalidOperationException || ex is NotSupportedException || ex is PathTooLongException || ex is System.ComponentModel.Win32Exception)
				{
				}
				finally
				{
					process.Dispose();
				}
			}
			return null;
		}

		void ThrowIfToolProcessRunning(DirectoryReference? directory)
		{
			int? processId = directory == null || !_isWindows() ? null : _toolProcessIdProbe(directory.FullName);
			if (processId != null)
			{
				throw new ToolProcessRunningException(processId.Value);
			}
		}

		async Task<ToolOperationResult> InstallAsync(Item item, DirectoryReference toolDir, ToolDeploymentInfo deploymentInfo, ToolOperationContext operationContext, IReadOnlyDictionary<string, string>? extractedMsiSha256, CancellationToken cancellationToken)
		{
			ItemState stateBeforeInstall = GetItemStateSnapshot(item);
			ThrowIfLifecycleTransitionBlocked(stateBeforeInstall);
			ToolConfig toolConfig = LoadToolConfig(toolDir, deploymentInfo.Version);
			// Refuse before an update removes the current version.
			if (toolConfig.RequiresElevation)
			{
				ThrowIfOtherUsersCanChangeElevatedFiles(item, toolDir.FullName);
			}
			MsiInstallerDeclaration? manifestInstaller = LoadManifestMsiInstaller(toolDir);
			if (stateBeforeInstall.MsiLifecycleIntent?.InstallHandoff != null && manifestInstaller == null)
			{
				throw new InvalidDataException("The retained installation handoff requires its original MSI manifest.");
			}
			if (manifestInstaller != null)
			{
				manifestInstaller = manifestInstaller with { Config = toolConfig };
			}
			ToolCommand? updateCommand = toolConfig.UpdateCommand;
			string? legacyMsiProductId = stateBeforeInstall.MsiProductId;
			bool isLegacyMsi = _isWindows() && !String.IsNullOrEmpty(legacyMsiProductId);
			bool isManagedPortable = manifestInstaller == null && !isLegacyMsi && IsManagedPortable(toolConfig, stateBeforeInstall.Current?.Config);
			bool isInPlaceUpdate = stateBeforeInstall.Current != null
				&& stateBeforeInstall.Current.Id != deploymentInfo.Id
				&& stateBeforeInstall.CurrentMsiProductCode == null
				&& String.IsNullOrEmpty(legacyMsiProductId)
				&& manifestInstaller == null
				&& updateCommand != null;
			ToolboxTelemetryInstallKind installKind = GetInstallKind(item, toolConfig, manifestInstaller != null || isLegacyMsi, isInPlaceUpdate);
			operationContext.InstallKind = installKind;
			operationContext.RequiresElevation = toolConfig.RequiresElevation;
			bool hasCurrentManifestMsi = stateBeforeInstall.Current != null && stateBeforeInstall.IsManifestMsi;
			if (stateBeforeInstall.Current != null && hasCurrentManifestMsi != (manifestInstaller != null))
			{
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Remove the current version before changing the installer type.", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });
				return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, null, installKind, toolConfig.RequiresElevation);
			}
			if (manifestInstaller != null)
			{
				return await InstallManifestMsiAsync(item, toolDir, deploymentInfo, manifestInstaller, installKind, operationContext, extractedMsiSha256, cancellationToken);
			}
			if (isManagedPortable)
			{
				_prepareLaunchRegistration(item.Id.ToString(), toolConfig.Launchers);
				CurrentToolDeploymentInfo portableCurrent = new CurrentToolDeploymentInfo(deploymentInfo.Id, deploymentInfo.Version, toolDir, toolConfig);
				ItemState candidate = GetItemStateSnapshot(item) with { Current = portableCurrent, Pending = null, PostInstallPending = true, ObservedVersion = null };
				try
				{
					await PersistPortableActivationAsync(item, candidate);
				}
				catch (Exception exception)
				{
					throw new PortableActivationWriteException(exception);
				}
				return new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, null, installKind, toolConfig.RequiresElevation);
			}

			int? exitCode = null;
			bool installerProcessStarted = false;
			FileReference? legacyMsiFile = null;
			MsiProductInstance? installedLegacyInstance = null;

			if (!isInPlaceUpdate
				&& toolConfig.InstallCommand == null
				&& isLegacyMsi)
			{
				legacyMsiFile = DirectoryReference.EnumerateFiles(toolDir, "*.msi").FirstOrDefault();
				if (legacyMsiFile == null)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "MSI file not found", deploymentInfo);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.MissingFile, null, installKind, toolConfig.RequiresElevation);
				}
			}

			// Hold the package with read-only sharing until msiexec exits, so the hashed bytes are the bytes msiexec reads.
			using FileStream? legacyMsiLease = legacyMsiFile == null ? null : new FileStream(legacyMsiFile.FullName, FileMode.Open, FileAccess.Read, FileShare.Read);
			string? legacyMsiSha256 = null;
			if (legacyMsiFile != null && legacyMsiLease != null)
			{
				legacyMsiSha256 = await VerifyMsiPackageAsync(item, legacyMsiLease, legacyMsiFile, toolDir, extractedMsiSha256, null, cancellationToken);
				string expectedProductCode = legacyMsiProductId ?? throw new InvalidOperationException("Legacy MSI ProductCode was not captured before installation.");
				if (!_msiPackageIdentityReader(legacyMsiFile, out MsiPackageIdentityInfo? packageIdentity)
					|| packageIdentity == null
					|| !String.Equals(packageIdentity.ProductCode, expectedProductCode, StringComparison.Ordinal))
				{
					throw new InvalidDataException($"MSI package '{legacyMsiFile.FullName}' does not match declared ProductCode '{expectedProductCode}'.");
				}
			}

			// Prepare stable launchers before any command can change the installed tool.
			if (toolConfig.Launchers is { Count: > 0 })
			{
				_prepareLaunchRegistration(item.Id.ToString(), toolConfig.Launchers);
			}

			if (isInPlaceUpdate && updateCommand != null)
			{
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "Running update actions...", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });

				exitCode = await RunCommandAsync(item, updateCommand, toolDir.FullName,
					toolConfig.RequiresElevation, toolConfig.Hidden, cancellationToken);
				operationContext.ExitCode = exitCode;
				installerProcessStarted = true;
				if (exitCode != 0)
				{
					pending = new PendingToolDeploymentInfo(true, $"Update failed ({exitCode}).", deploymentInfo, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
			}
			else
			{
				ToolUninstallResult uninstallResult = await UninstallInternalAsync(item, operationContext, cancellationToken);
				if (!uninstallResult.Success)
				{
					ToolboxTelemetryErrorKind errorKind = uninstallResult.ErrorKind == ToolboxTelemetryErrorKind.Unknown
						? (isLegacyMsi ? ToolboxTelemetryErrorKind.MsiFailed : ToolboxTelemetryErrorKind.ProcessFailed)
						: uninstallResult.ErrorKind;
					return new ToolOperationResult(false, errorKind, uninstallResult.ExitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: uninstallResult.MsiProcessStarted);
				}
				installerProcessStarted |= uninstallResult.MsiProcessStarted;
				operationContext.ExitCode = null;
			}

			if (!isInPlaceUpdate && toolConfig.InstallCommand != null)
			{
				PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(false, "Running install actions...", deploymentInfo);
				UpdateStateAndNotify(item, state => state with { Pending = pending });

				exitCode = await RunCommandAsync(item, toolConfig.InstallCommand, toolDir.FullName,
					toolConfig.RequiresElevation, toolConfig.Hidden, cancellationToken);
				operationContext.ExitCode = exitCode;
				if (exitCode != 0)
				{
					pending = new PendingToolDeploymentInfo(true, $"Installation failed ({exitCode})", deploymentInfo, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
			}
			else if (isLegacyMsi)
			{
				string expectedProductCode = legacyMsiProductId ?? throw new InvalidOperationException("Legacy MSI ProductCode was not captured before installation.");
				FileReference msiFile = legacyMsiFile ?? throw new InvalidOperationException("Legacy MSI package validation did not run before installation.");
				await PersistMsiInstallIntentAsync(item, deploymentInfo, expectedProductCode, null, isUpdate: stateBeforeInstall.Current != null, expectedPackageSha256: legacyMsiSha256);

				PendingToolDeploymentInfo waiting = new PendingToolDeploymentInfo(false, "Waiting to install...", deploymentInfo);
				PendingToolDeploymentInfo running = new PendingToolDeploymentInfo(false, "Running installer...", deploymentInfo);
				ProcessStartInfo startInfo = CreateMsiProcessStartInfo(toolDir.FullName, new[] { "/I", msiFile.FullName, "/norestart" }, toolConfig.RequiresElevation, toolConfig.Hidden);
				MsiProcessResult result = await RunMsiCommandWithSemaphoreAsync(item, waiting, running, startInfo, operationContext, cancellationToken);
				exitCode = result.ExitCode;
				installerProcessStarted |= result.ProcessStarted;
				if (!result.ProcessStarted)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, result.Cancelled ? "Installation cancelled." : "Installer could not start.", deploymentInfo, ShowLogLink: result.Failure != null);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
				if (!result.TerminalExitObserved || result.Failure != null)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installer failed before its terminal result could be used.", deploymentInfo, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.ProcessFailed, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
				if (result.Cancelled)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Installation cancelled.", deploymentInfo);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.Cancelled, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
				if (operationContext.PrimaryFailure is ToolOperationResult completedFailure)
				{
					// Preserve the verified failure and its diagnostics without another MSI query.
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Installation failed ({exitCode}).", deploymentInfo, ShowLogLink: true);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return completedFailure;
				}
				MsiProductResolution installedProduct = ResolveMsiProductSafely(expectedProductCode, null, stateBeforeInstall.CurrentMsiInstallContext, stateBeforeInstall.CurrentMsiUserSid);
				if (exitCode != 0 || installedProduct.Status != MsiProductResolutionStatus.Installed || installedProduct.Instance == null)
				{
					if (installedProduct.Status == MsiProductResolutionStatus.Ambiguous
						|| installedProduct.Status == MsiProductResolutionStatus.Advertised
						|| installedProduct.Status == MsiProductResolutionStatus.QueryFailed)
					{
						SetMsiLifecycleBlocked(item, "The MSI registration could not be confirmed.");
					}
					UpdateStateAndNotify(item, state => state with { Pending = null });
					return new ToolOperationResult(false, GetMsiFailureKind(exitCode), exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted);
				}
				installedLegacyInstance = installedProduct.Instance;
			}

			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentInfo.Id, deploymentInfo.Version, toolDir, toolConfig);
			MsiLifecycleIntent? durableMsiLifecycleIntent = item._state.MsiLifecycleIntent;
			UpdateStateAndNotify(item, state =>
			{
				// An archive-only install changes Current here. A completed installer must still be recorded.
				if (!isInPlaceUpdate && toolConfig.InstallCommand == null && !isLegacyMsi)
				{
					ThrowIfLifecycleTransitionBlocked(state);
				}
				return state with
				{
					Pending = null,
					Current = current,
					PostInstallPending = toolConfig.PostInstallCommand != null || toolConfig.Launchers is { Count: > 0 } || stateBeforeInstall.Current?.Config.Launchers is { Count: > 0 },
					CurrentMsiProductCode = installedLegacyInstance?.ProductCode,
					CurrentMsiUpgradeCode = null,
					CurrentMsiInstallContext = installedLegacyInstance?.Context,
					CurrentMsiUserSid = installedLegacyInstance?.UserSid,
					CurrentMsiManualInstall = false,
					CurrentMsiRequiresElevation = false,
					CurrentMsiRequiresToolbox = false,
					CurrentMsiPackageSha256 = installedLegacyInstance != null ? legacyMsiSha256 : null,
					ObservedVersion = null,
					MsiLifecycleIntent = null,
					MsiLifecycleBlocked = false,
					LifecycleError = state.MsiLifecycleBlocked ? null : state.LifecycleError,
					IsManifestMsi = false,
				};
			});
			return new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, exitCode, installKind, toolConfig.RequiresElevation, InstallerProcessStarted: installerProcessStarted, DurableMsiLifecycleIntent: durableMsiLifecycleIntent);
		}

		void RecordToolOperation(Item item, ToolDeploymentInfo deploymentInfo, bool isUpdate, long durationMs, ToolOperationResult result, bool usesCustomManagedRoot, string? eventName = null)
		{
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["toolId"] = item.Id.ToString(),
				["deploymentId"] = deploymentInfo.Id.ToString(),
				["toolVersion"] = deploymentInfo.Version,
				["sourceKind"] = GetSourceKind(item._state.MarketplaceSource),
				["installKind"] = result.InstallKind,
				["success"] = result.Success,
				["durationMs"] = durationMs,
				["errorKind"] = result.ErrorKind,
				["exitCode"] = result.ExitCode,
				["requiresElevation"] = result.RequiresElevation,
				["usesCustomManagedRoot"] = usesCustomManagedRoot,
			};

			if (!result.Success && result.FailureStage.HasValue)
			{
				properties["failureStage"] = result.FailureStage.Value;
			}

			eventName ??= isUpdate ? ToolboxTelemetryEventNames.ToolUpdateCompleted : ToolboxTelemetryEventNames.ToolInstallCompleted;
			_telemetry.Record(_telemetryEventBuilder.Create(eventName, properties));
		}

		static ToolboxTelemetryInstallKind GetInstallKind(Item item, ToolConfig toolConfig, bool isMsi, bool isInPlaceUpdate, bool isUninstall = false)
		{
			if (item.Id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
			{
				return ToolboxTelemetryInstallKind.Local;
			}
			bool usesCommand = isUninstall ? toolConfig.UninstallCommand != null : toolConfig.InstallCommand != null || isInPlaceUpdate;
			if (usesCommand)
			{
				return ToolboxTelemetryInstallKind.Command;
			}
			if (isMsi)
			{
				return ToolboxTelemetryInstallKind.Msi;
			}

			return ToolboxTelemetryInstallKind.DownloadOnly;
		}

		async Task<ToolUninstallResult> UninstallWithResultAsync(Item item, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			ToolUninstallResult result = await UninstallInternalAsync(item, operationContext, cancellationToken);
			if (!result.Success)
			{
				return result;
			}

			MsiLifecycleIntent? durableMsiLifecycleIntent = item._state.MsiLifecycleIntent ?? result.DurableMsiLifecycleIntent;
			UpdateStateAndNotify(item, state =>
			{
				if (result.ExitCode == null && !result.MsiProcessStarted)
				{
					ValidateRemovalSnapshot(item, operationContext.ExpectedRemoval);
					ThrowIfLifecycleTransitionBlocked(state);
				}
				return state with
				{
					Pending = null,
					Current = null,
					PostInstallPending = false,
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
					HasValidManifestMsiPolicy = false,
				};
			});
			return result with { DurableMsiLifecycleIntent = durableMsiLifecycleIntent };
		}

		async Task<ToolUninstallResult> UninstallInternalAsync(Item item, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			ValidateRemovalSnapshot(item, operationContext.ExpectedRemoval);
			ThrowIfLifecycleTransitionBlocked(GetItemStateSnapshot(item));
			CurrentToolDeploymentInfo? current = item._state.Current;
			bool isUgs = item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync;
			bool msiProcessStarted = false;
			int? exitCode = null;
			if (current != null)
			{
				ThrowIfToolProcessRunning(current.Dir);
				if (item._state.IsManifestMsi)
				{
					return await UninstallManifestMsiAsync(item, current, operationContext, cancellationToken);
				}
				if (isUgs && current.Config.RequiresElevation)
				{
					throw new UnrealGameSyncCommandException("Elevated UGS removal cannot be observed safely. Use the standard UGS-managed installation.");
				}
				// Removal is confirmed through the UGS source by the tool's GUID, so never remove a tool whose removal could not be verified
				// afterwards. Saved UGS tools stay listed while the UGS source is turned off.
				Guid ugsToolGuid = Guid.Empty;
				if (isUgs && (!Guid.TryParse(current.Version, out ugsToolGuid) || (_verifiesUgsUninstallThroughMarketplace && !_marketplaces.OfType<UnrealGameSyncMarketplace>().Any())))
				{
					throw new UnrealGameSyncCommandException("UGS removal cannot be verified because the UGS source or the tool identity is unavailable. Nothing was removed.");
				}
				if (current.Config.UninstallCommand != null && (current.Dir != null || item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync))
				{
					PendingToolDeploymentInfo? pending = new PendingToolDeploymentInfo(false, $"Removing {current.Version}", null);
					UpdateStateAndNotify(item, state => state with { Pending = pending });

					string? ugsFailure = null;
					string ugsToolName = item._state.Name;
					Action<string>? observeOutput = isUgs ? line =>
					{
						string? failure = UnrealGameSyncInterop.GetReportedUninstallFailure(line, ugsToolGuid, ugsToolName);
						if (failure != null)
						{
							Interlocked.CompareExchange(ref ugsFailure, failure, null);
						}
					} : null;
					exitCode = await RunCommandWithOutputAsync(item, current.Config.UninstallCommand, current.Dir?.FullName ?? AppContext.BaseDirectory,
						current.Config.RequiresElevation, current.Config.Hidden, observeOutput, operationContext.ExpectedRemoval, cancellationToken);
					operationContext.ExitCode = exitCode;
					if (exitCode != 0)
					{
						// UGS explains a failure in its output, which says more than the exit code
						string message = Volatile.Read(ref ugsFailure) is string uninstallFailure ? $"UGS reported an uninstall failure: {uninstallFailure}" : $"Uninstall failed ({exitCode}).";
						pending = new PendingToolDeploymentInfo(true, message, current, ShowLogLink: isUgs);
						UpdateStateAndNotify(item, state => state with { Pending = pending, Current = current });
						return new ToolUninstallResult(false, ErrorKind: ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: exitCode);
					}
					if (isUgs)
					{
						if (Volatile.Read(ref ugsFailure) is string reportedFailure)
						{
							throw new UnrealGameSyncCommandException($"UGS reported an uninstall failure: {reportedFailure}");
						}
						// Once verified, the removal has happened, so it is recorded even if Toolbox is shutting down
						await _verifyUgsUninstall(current, cancellationToken);
					}
					UpdateStateAndNotify(item, state => state with { Current = null, ObservedVersion = null });
				}
				else if (isUgs)
				{
					throw new UnrealGameSyncCommandException("The UGS uninstall command is unavailable. Repair its UGS installation before retrying.");
				}
				else if (_isWindows() && IsLegacyMsi(item._state))
				{
					MsiProductResolution preUninstallResolution = ResolveLegacyMsiRegistration(item);
					ReconcileLegacyMsiResolution(item, preUninstallResolution, clearWhenNotInstalled: false);
					if (preUninstallResolution.Status == MsiProductResolutionStatus.NotInstalled)
					{
						return new ToolUninstallResult(true, MsiProcessStarted: msiProcessStarted);
					}
					if (preUninstallResolution.Status != MsiProductResolutionStatus.Installed || preUninstallResolution.Instance == null)
					{
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.MsiFailed);
					}

					string productCode = preUninstallResolution.Instance.ProductCode;
					PendingToolDeploymentInfo waiting = new PendingToolDeploymentInfo(false, "Waiting to run installer...", current);
					PendingToolDeploymentInfo running = new PendingToolDeploymentInfo(false, "Running installer...", current);
					await PersistMsiUninstallIntentAsync(item, current, productCode, null);
					ProcessStartInfo startInfo = CreateMsiProcessStartInfo(Directory.GetCurrentDirectory(), new[] { "/x", $"{{{productCode}}}", "/norestart" }, current.Config.RequiresElevation, current.Config.Hidden);
					MsiProcessResult result = await RunMsiCommandWithSemaphoreAsync(item, waiting, running, startInfo, operationContext, cancellationToken);
					msiProcessStarted = result.ProcessStarted;
					exitCode = result.ExitCode;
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
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: result.Cancelled ? ToolboxTelemetryErrorKind.Cancelled : ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: exitCode);
					}
					if (!result.TerminalExitObserved || result.Failure != null)
					{
						PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall failed before its terminal result could be used.", current, ShowLogLink: true);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.ProcessFailed, ExitCode: exitCode);
					}
					MsiProductResolution postUninstallResolution = ResolveLegacyMsiRegistration(item);
					ReconcileLegacyMsiResolution(item, postUninstallResolution, clearWhenNotInstalled: false);
					if (postUninstallResolution.Status != MsiProductResolutionStatus.NotInstalled
						&& (postUninstallResolution.Status != MsiProductResolutionStatus.Installed || postUninstallResolution.Instance == null))
					{
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.MsiFailed, ExitCode: exitCode);
					}
					bool productIsRegistered = postUninstallResolution.Status == MsiProductResolutionStatus.Installed && postUninstallResolution.Instance != null;
					if (result.Cancelled)
					{
						PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "Uninstall cancelled.", current);
						if (productIsRegistered)
						{
							UpdateStateAndNotify(item, state => state with { Pending = pending });
							return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.Cancelled, ExitCode: exitCode);
						}

						ClearLegacyMsiState(item);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						operationContext.PrimaryFailure = operationContext.GetFailure(ToolboxTelemetryErrorKind.Cancelled, ToolboxTelemetryFailureStage.DeploymentApplication);
						await SaveStateAsync(CancellationToken.None);
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.Cancelled, ExitCode: exitCode);
					}
					if (result.ExitCode != 0 || productIsRegistered)
					{
						PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, $"Uninstall failed ({result.ExitCode}).", current);
						UpdateStateAndNotify(item, state => state with { Pending = pending });
						return new ToolUninstallResult(false, MsiProcessStarted: msiProcessStarted, ErrorKind: GetMsiFailureKind(result.ExitCode), ExitCode: exitCode);
					}
					// Removal is confirmed even if a later install is blocked. Retain MSI identity for its update intent.
					UpdateStateAndNotify(item, state => state with { Current = null, ObservedVersion = null });
				}
			}
			return new ToolUninstallResult(true, MsiProcessStarted: msiProcessStarted, ErrorKind: ToolboxTelemetryErrorKind.None, ExitCode: exitCode);
		}

		async Task VerifyUgsUninstallAsync(CurrentToolDeploymentInfo current, CancellationToken cancellationToken)
		{
			UnrealGameSyncMarketplace? marketplace = _marketplaces.OfType<UnrealGameSyncMarketplace>().FirstOrDefault();
			if (marketplace == null || !Guid.TryParse(current.Version, out Guid toolGuid))
			{
				throw new UnrealGameSyncCommandException("UGS removal cannot be verified because its source or tool identity is unavailable.");
			}
			await marketplace.Interop.VerifyToolUninstalledAsync(toolGuid, cancellationToken);
		}

		Task<int> RunCommandAsync(Item item, ToolCommand command, string workingDir, bool elevateProcess, bool hidden, CancellationToken cancellationToken)
			=> RunCommandWithOutputAsync(item, command, workingDir, elevateProcess, hidden, null, null, cancellationToken);

		async Task<int> RunCommandWithOutputAsync(Item item, ToolCommand command, string workingDir, bool elevateProcess, bool hidden, Action<string>? observeOutput, ToolRemovalSnapshot? expectedRemoval, CancellationToken cancellationToken)
		{
			string toolName = item.Id.ToString();
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			properties.Add("ToolDir", workingDir);

			List<string> argumentList = command.Arguments?.ConvertAll(x => StringUtils.ExpandProperties(x, properties)) ?? new List<string>();
			string arguments = CommandLineArguments.Join(argumentList);

			string effectiveWorkingDir = workingDir;
			if (!String.IsNullOrEmpty(command.WorkingDirectory))
			{
				string expandedWorkingDir = StringUtils.ExpandProperties(command.WorkingDirectory, properties);
				effectiveWorkingDir = ToolCommand.ResolveWorkingDirectory(workingDir, expandedWorkingDir);
			}

			string expandedFileName = StringUtils.ExpandProperties(command.FileName, properties);
			string fileName = ToolCommand.ResolveExecutablePath(workingDir, effectiveWorkingDir, expandedFileName);
			DirectoryReference workingDirRef = new DirectoryReference(effectiveWorkingDir);
			
			_logger.LogInformation("{ToolName}> Running {FileName} {Arguments}", toolName, CommandLineArguments.Quote(fileName), arguments);

			IAwaitableLaunchBlock launch;
			if (elevateProcess)
			{
				ThrowIfOtherUsersCanChangeElevatedFiles(item, workingDir);
				// Elevation goes through ShellExecute (runas), which cannot redirect output so this branch captures nothing.
				_logger.LogInformation("{ToolName}> Tool install runs as an elevated process. To read process output, check the installer's own logging mechanism.", toolName);
				launch = new ElevatedLaunch(fileName, argumentList, workingDirRef, hidden ? ProcessWindowStyle.Hidden : ProcessWindowStyle.Normal);
			}
			else
			{
				launch = new CapturedLaunch(fileName, argumentList, workingDirRef)
				{
					EnvironmentOverrides = GetToolLaunchEnvironment(),
					Output = new MergedOutputBlock(line =>
					{
						_logger.LogInformation("{ToolName}> {Line}", toolName, line);
						observeOutput?.Invoke(line);
					}),
					WindowStyle = hidden ? ProcessWindowStyle.Hidden : ProcessWindowStyle.Normal,
				};
			}

			IAwaitableProcessHandle handle;
			lock (_workerThreadLockObject)
			{
				ValidateRemovalSnapshot(item, expectedRemoval);
				ThrowIfLifecycleTransitionBlocked(item._state);
				cancellationToken.ThrowIfCancellationRequested();
				handle = _processRunner.Start(launch);
			}
			await using (handle)
			{
				// A started action owns its deployment resources until it reports a terminal result.
				int exitCode = await handle.WaitForExitAsync(CancellationToken.None);
				_logger.LogInformation("{ToolName}> Exit code {ExitCode}", toolName, exitCode);
				return exitCode;
			}
		}

		// Another user who can change the managed tools folder could swap the files that an elevated run executes and so run code as administrator.
		void ThrowIfOtherUsersCanChangeElevatedFiles(Item item, string runDirectory)
		{
			DirectoryReference root = new DirectoryReference(item._state.ManagedToolsRoot ?? _toolsDir.FullName);
			if (OperatingSystem.IsWindows() && new DirectoryReference(runDirectory).IsUnderDirectory(root)
				&& !ManagedToolStorage.TryValidateOnlyTrustedCanChange(root.FullName, out string? error))
			{
				throw new SharedManagedRootException($"{error} Folder: {root.FullName}");
			}
		}

		internal static string GetDeploymentFailureMessage(string toolName, Exception exception)
		{
			for (Exception? current = exception; current != null; current = current.InnerException)
			{
				if (current is InstallHandoffProbeException || current is SharedManagedRootException)
				{
					return current.Message;
				}
				if (current is ToolProcessRunningException)
				{
					return $"A {toolName} process is still running. Close it and retry.";
				}
				if (current is UnauthorizedAccessException || (current is IOException && (current.HResult & 0xffff) == 5))
				{
					return $"Access to a tool file or folder was denied. Close {toolName} and apps using its files, then retry. If it persists, ask IT to check folder permissions or security software. Choose Show Log for details.";
				}
				if (current is IOException)
				{
					switch (current.HResult & 0xffff)
					{
						case 32:
						case 33:
							return $"Another process is using a required file or folder. Close {toolName} and apps using its files, then retry. If it persists, choose Show Log and ask IT to identify the process.";
						case 39:
						case 112:
							return "The disk is full. Free space on the affected drive, then retry. Choose Show Log to identify the path.";
						case 2:
						case 3:
							return "A required file or folder is missing or unavailable. Check the path in Show Log and make sure its drive or network location is available, then retry. If the file is still missing, share the log with support.";
					}
				}
			}

			return "The operation failed. Choose Show Log for details before retrying. If it keeps failing, share the log with support.";
		}

		internal static ToolboxTelemetryErrorKind ClassifyErrorKind(Exception ex)
		{
			if (ex is TimeoutException || ex is TaskCanceledException)
			{
				return ToolboxTelemetryErrorKind.Timeout;
			}
			if (ex is HttpRequestException httpException)
			{
				if (httpException.StatusCode is HttpStatusCode.Unauthorized or HttpStatusCode.Forbidden)
				{
					return ToolboxTelemetryErrorKind.Auth;
				}

				return ToolboxTelemetryErrorKind.Network;
			}
			if (ex is System.Security.Authentication.InvalidCredentialException)
			{
				return ToolboxTelemetryErrorKind.Auth;
			}
			if (ex is UnauthorizedAccessException)
			{
				return ToolboxTelemetryErrorKind.Permission;
			}
			if (ex is PlatformNotSupportedException)
			{
				return ToolboxTelemetryErrorKind.UnsupportedPlatform;
			}
			if (ex is FileNotFoundException or DirectoryNotFoundException)
			{
				return ToolboxTelemetryErrorKind.MissingFile;
			}
			if (ex is MsiPackageHashMismatchException)
			{
				return ToolboxTelemetryErrorKind.MsiHashMismatch;
			}
			if (ex is InvalidDataException or JsonException)
			{
				return ToolboxTelemetryErrorKind.InvalidManifest;
			}
			if (ex is IOException)
			{
				return ToolboxTelemetryErrorKind.Io;
			}
			if (ex is System.ComponentModel.Win32Exception win32Exception)
			{
				return win32Exception.NativeErrorCode switch
				{
					5 => ToolboxTelemetryErrorKind.Permission,
					740 => ToolboxTelemetryErrorKind.ElevationRequired,
					1618 => ToolboxTelemetryErrorKind.MsiBusy,
					_ => ToolboxTelemetryErrorKind.ProcessFailed,
				};
			}
			if (ex is ToolProcessRunningException)
			{
				return ToolboxTelemetryErrorKind.ProcessFailed;
			}
			if (ex is MsiLifecycleIntentWriteException or InstallHandoffProbeException && ex.InnerException != null)
			{
				return ClassifyErrorKind(ex.InnerException);
			}

			return ToolboxTelemetryErrorKind.Unknown;
		}
	}
}
