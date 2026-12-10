// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Net;
using System.Runtime.CompilerServices;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		// The messages are shown to users unchanged. Each says what the user can do from where the command was refused.
		internal const string MsiexecCommandRefusalMessage = "This command starts Windows Installer (msiexec) for more than removing a product by its product code, so Toolbox did not start it. Toolbox runs an installer package only from a tool manifest's installer declaration, after checking its hash. Ask the tool maintainer to declare the package there.";
		// A local tool's launcher is written by its user, so there is no maintainer to ask.
		internal const string MsiexecLauncherRefusalMessage = "Toolbox doesn't start Windows Installer (msiexec) from a launcher for more than removing a product by its product code. Run the installer yourself.";

		// The installed version's own uninstall command cannot be fixed by a new release, so the message names the argument that broke the rule and
		// the way out. A tool that others require cannot be removed, so it names them first. The message reaches the Toolbox UI, the local log and
		// MCP clients, never telemetry or Sentry. See ToolCommand.DescribeWindowsInstallerRefusal.
		internal static string GetMsiexecUninstallRefusalMessage(string? disallowedArgument, IReadOnlyList<string> requiredBy)
			=> $"Toolbox can't remove or update this tool because its uninstall command {ToolCommand.DescribeWindowsInstallerRefusal(disallowedArgument)}. "
				+ (requiredBy.Count == 0
					? "To remove the tool, choose Remove without running its uninstall command. If the tool installed a Windows program, remove that from Windows Settings > Apps."
					: $"It is required by {String.Join(", ", requiredBy)}. Remove those tools before using Remove without running its uninstall command.");

		// An expected refusal: logged as a warning, reported as refused, and kept out of Sentry. It carries the argument that broke the rule for the user.
		internal sealed class MsiexecCommandException(string message = MsiexecCommandRefusalMessage, string? disallowedArgument = null) : Exception(message)
		{
			public string? DisallowedArgument { get; } = disallowedArgument;
		}

		/// <summary>
		/// Applies the msiexec rule where a command starts, using its expanded file name, resolved path and expanded arguments.
		/// Outside MCP, msiexec runs only to uninstall a product by its braced product code, because Toolbox verifies a package only through
		/// the installer declaration. Through MCP every msiexec form is refused, product-code removal included, because MCP never starts
		/// Windows Installer. The rule covers msiexec started directly by Toolbox. A wrapper such as cmd /c msiexec runs as the manifest author wrote it.
		/// </summary>
		internal static void ThrowIfCommandRunsMsiexec(string? fileName, string? resolvedFileName, IEnumerable<string?>? arguments, bool requestedByMcp,
			string refusalMessage = MsiexecCommandRefusalMessage, ILogger? logger = null)
		{
			if (!ToolCommand.IsWindowsInstallerExecutable(fileName) && !ToolCommand.IsWindowsInstallerExecutable(resolvedFileName))
			{
				return;
			}
			if (requestedByMcp)
			{
				throw new McpInstallerRefusedException();
			}
			if (!ToolCommand.IsProductCodeUninstall(arguments, out string? disallowedArgument))
			{
				// Written to the local log only, so the refusal can be diagnosed. Arguments can name user paths, so they stay out of Sentry and telemetry,
				// and they come from a manifest, so they are cleaned like the user-facing text. The log keeps a longer bound, so a full path stays readable.
				logger?.LogWarning("Refused to start {FileName}: {Argument} is not part of an uninstall by braced product code",
					Path.GetFileName((resolvedFileName ?? fileName)?.Trim().Trim('"')),
					disallowedArgument != null ? ToolCommand.SanitizeRefusedArgument(disallowedArgument, maxLength: 1024) : "no /x or /uninstall argument");
				throw new MsiexecCommandException(refusalMessage, disallowedArgument);
			}
		}

		// Checks a command from a release before anything starts, expanded and resolved as the runner will start it from the deployment folder.
		// The resolved path matters here because an update can remove the current version before the runner's own check refuses the command.
		void ThrowIfCommandRunsMsiexec(ToolCommand? command, string workingDir, bool requestedByMcp)
		{
			if (command != null)
			{
				(string expandedFileName, string fileName, List<string> arguments, _) = PrepareCommand(command, workingDir, _resolveExecutablePath);
				ThrowIfCommandRunsMsiexec(expandedFileName, fileName, arguments, requestedByMcp, logger: _logger);
			}
		}

		// Expands $(ToolDir) in a command's file name and arguments, as the runner does. Pure string work, with no file system access.
		static (string FileName, List<string> Arguments) ExpandCommand(ToolCommand command, string workingDir)
		{
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase) { ["ToolDir"] = workingDir };
			List<string> argumentList = command.Arguments?.ConvertAll(x => StringUtils.ExpandProperties(x, properties)) ?? new List<string>();
			return (StringUtils.ExpandProperties(command.FileName, properties), argumentList);
		}

		// Expands and resolves a command the way the runner starts it, so the msiexec rule sees the same file name and arguments wherever it is applied.
		// Resolution reads the file system, PATH and App Paths, so it runs only where an install or a command is about to start.
		static (string ExpandedFileName, string FileName, List<string> Arguments, string WorkingDirectory) PrepareCommand(ToolCommand command, string workingDir, ToolExecutableResolver resolveExecutablePath)
		{
			(string expandedFileName, List<string> argumentList) = ExpandCommand(command, workingDir);
			string effectiveWorkingDir = workingDir;
			if (!String.IsNullOrEmpty(command.WorkingDirectory))
			{
				string expandedWorkingDir = StringUtils.ExpandProperties(command.WorkingDirectory, new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase) { ["ToolDir"] = workingDir });
				effectiveWorkingDir = ToolCommand.ResolveWorkingDirectory(workingDir, expandedWorkingDir);
			}
			return (expandedFileName, resolveExecutablePath(workingDir, effectiveWorkingDir, expandedFileName), argumentList, effectiveWorkingDir);
		}

		/// <summary>
		/// Whether the msiexec rule refuses this deployment's own uninstall command, judged by name with no file system access: the expanded
		/// declared file name is msiexec and the expanded arguments break the rule. This decides whether Remove without running its uninstall
		/// command is offered. It errs one way only: the runner also refuses by declared name, so the offer never appears for a command that would run.
		/// Accepted gap: a declared name that is not msiexec but resolves to it through PATH or App Paths is refused when it runs but gets no offer.
		/// That is unrealistic, and Forget installation and deleting the folder still remain. The removal repeats this check before skipping.
		/// </summary>
		internal static bool IsUninstallCommandRefusedByName(CurrentToolDeploymentInfo current, out string? disallowedArgument)
		{
			disallowedArgument = null;
			try
			{
				if (current.Config.UninstallCommand is not ToolCommand command || current.Dir == null)
				{
					return false;
				}
				(string fileName, List<string> arguments) = ExpandCommand(command, current.Dir.FullName);
				return ToolCommand.IsWindowsInstallerExecutable(fileName) && !ToolCommand.IsProductCodeUninstall(arguments, out disallowedArgument);
			}
			catch (Exception)
			{
				// Only an offer depends on this, so anything unexpected withholds it.
				disallowedArgument = null;
				return false;
			}
		}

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

		// setupOnly becomes true when the call only reruns the pending setup of the installed release and leaves deploymentInfo uninstalled.
		async Task<ToolOperationResult> InstallAsync(Item item, DirectoryReference toolDir, ToolDeploymentInfo deploymentInfo, ToolOperationContext operationContext, IReadOnlyDictionary<string, string>? extractedMsiSha256, StrongBox<bool> setupOnly, CancellationToken cancellationToken)
		{
			ItemState stateBeforeInstall = GetItemStateSnapshot(item);
			ThrowIfLifecycleTransitionBlocked(stateBeforeInstall);
			ToolConfig toolConfig;
			try
			{
				toolConfig = LoadToolConfig(toolDir, deploymentInfo.Version);
			}
			catch (InvalidDataException ex) when (CanReuseRetainedMsiPackage(stateBeforeInstall, deploymentInfo.Id))
			{
				// The kept files were checked when they were downloaded, so a manifest that no longer resolves its package means they changed or went missing.
				throw new RetainedMsiPackageChangedException(ex);
			}
			// Refuse before an update removes the current version.
			if (operationContext.RequestedByMcp && InstallRunsWindowsInstallerOrElevates(toolConfig, stateBeforeInstall, _isWindows()))
			{
				throw new McpInstallerRefusedException();
			}
			// Checked before any change so a release whose later removal would be refused is never installed.
			foreach (ToolCommand? command in new[] { toolConfig.InstallCommand, toolConfig.UpdateCommand, toolConfig.UninstallCommand, toolConfig.PostInstallCommand })
			{
				ThrowIfCommandRunsMsiexec(command, toolDir.FullName, operationContext.RequestedByMcp);
			}
			if (toolConfig.RequiresElevation)
			{
				ThrowIfOtherUsersCanChangeElevatedFiles(item, toolDir.FullName);
			}
			MsiInstallerDeclaration? manifestInstaller;
			try
			{
				manifestInstaller = LoadManifestMsiInstaller(toolDir);
			}
			catch (InvalidDataException ex) when (CanReuseRetainedMsiPackage(stateBeforeInstall, deploymentInfo.Id))
			{
				// The kept files were checked when they were downloaded, so a declaration that no longer resolves means they changed or went missing.
				throw new RetainedMsiPackageChangedException(ex);
			}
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
			bool isManagedPortable = manifestInstaller == null && !isLegacyMsi && IsManagedPortable(toolConfig, stateBeforeInstall.Current?.Config, stateBeforeInstall.PostInstallPending);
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
			if (stateBeforeInstall.PostInstallPending && stateBeforeInstall.Current is { } retained
				&& (isInPlaceUpdate || toolConfig.InstallCommand != null))
			{
				setupOnly.Value = true;
				operationContext.InstallKind = ToolboxTelemetryInstallKind.DownloadOnly;
				operationContext.RequiresElevation = retained.Config.RequiresElevation;
				return await CompletePostInstallationAsync(item,
					new ToolOperationResult(true, ToolboxTelemetryErrorKind.None, null, ToolboxTelemetryInstallKind.DownloadOnly, retained.Config.RequiresElevation), operationContext, cancellationToken);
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
				ThrowIfRequestedByMcp(operationContext);
				legacyMsiFile = DirectoryReference.EnumerateFiles(toolDir, "*.msi").FirstOrDefault();
				if (legacyMsiFile == null)
				{
					PendingToolDeploymentInfo pending = new PendingToolDeploymentInfo(true, "MSI file not found", deploymentInfo);
					UpdateStateAndNotify(item, state => state with { Pending = pending });
					return new ToolOperationResult(false, ToolboxTelemetryErrorKind.MissingFile, null, installKind, toolConfig.RequiresElevation);
				}
			}

			using MsiPackageLease? legacyMsiLease = legacyMsiFile == null ? null : OpenMsiPackageLease(legacyMsiFile);
			string? legacyMsiSha256 = null;
			if (legacyMsiFile != null && legacyMsiLease != null)
			{
				legacyMsiSha256 = await VerifyMsiPackageAsync(item, legacyMsiLease.Stream, legacyMsiFile, toolDir, extractedMsiSha256, null, cancellationToken);
				string expectedProductCode = legacyMsiProductId ?? throw new InvalidOperationException("Legacy MSI ProductCode was not captured before installation.");
				if (!_msiPackageIdentityReader(legacyMsiLease.PackageFile, out MsiPackageIdentityInfo? packageIdentity)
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
					toolConfig.RequiresElevation, toolConfig.Hidden, operationContext, cancellationToken);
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
					toolConfig.RequiresElevation, toolConfig.Hidden, operationContext, cancellationToken);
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
				FileReference msiFile = legacyMsiLease?.PackageFile ?? throw new InvalidOperationException("Legacy MSI package validation did not run before installation.");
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
					PostInstallPending = stateBeforeInstall.PostInstallPending || toolConfig.PostInstallCommand != null || toolConfig.Launchers is { Count: > 0 } || stateBeforeInstall.Current?.Config.Launchers is { Count: > 0 },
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

			if (result.Refused)
			{
				// A policy refusal, such as an MCP request that needs a Windows installer. Success rates exclude it.
				properties["refused"] = true;
			}
			else if (!result.Success && result.FailureStage.HasValue)
			{
				properties["failureStage"] = result.FailureStage.Value;
			}
			if (result.UninstallCommandSkipped)
			{
				// The user removed the tool without running its uninstall command, which the msiexec rule refused.
				properties[ToolboxTelemetrySchema.UninstallCommandSkippedProperty] = true;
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
				// `ugs tools -Uninstall` runs the uninstall action the tool defines, which can start an installer.
				if (isUgs)
				{
					ThrowIfRequestedByMcp(operationContext);
				}
				// Removal is confirmed through the UGS source by the tool's GUID, so never remove a tool whose removal could not be verified
				// afterwards. Saved UGS tools stay listed while the UGS source is turned off.
				Guid ugsToolGuid = Guid.Empty;
				if (isUgs && (!Guid.TryParse(current.Version, out ugsToolGuid) || (_verifiesUgsUninstallThroughMarketplace && !_marketplaces.OfType<UnrealGameSyncMarketplace>().Any())))
				{
					throw new UnrealGameSyncCommandException("UGS removal cannot be verified because the UGS source or the tool identity is unavailable. Nothing was removed.");
				}
				if (operationContext.SkipsRefusedUninstallCommand)
				{
					// Only a command the runner would refuse is skipped. The offer exists only when the name check refuses, and a refusal by declared name
					// holds whatever the executable resolves to, so the same uncached name check confirms it here. A resolution error cannot veto the
					// confirmed action. Anything else keeps its normal removal. The caller clears the record after checking the confirmed snapshot,
					// as it does for a tool without an uninstall command.
					if (isUgs || !IsUninstallCommandRefusedByName(current, out _))
					{
						throw new InstallationChangedException();
					}
					_logger.LogInformation("{ToolId}> Removing version {Version} without running its refused uninstall command", item.Id, current.Version);
				}
				else if (current.Config.UninstallCommand != null && (current.Dir != null || item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync))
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
					try
					{
						exitCode = await RunCommandWithOutputAsync(item, current.Config.UninstallCommand, current.Dir?.FullName ?? AppContext.BaseDirectory,
							current.Config.RequiresElevation, current.Config.Hidden, observeOutput, operationContext, cancellationToken);
					}
					catch (MsiexecCommandException ex) when (!isUgs)
					{
						// A new release cannot change the recorded command, so the message names the way out. See CanRemoveWithoutUninstallCommand.
						throw new MsiexecCommandException(GetMsiexecUninstallRefusalMessage(ex.DisallowedArgument, GetCurrentDependentNames(item.Id)), ex.DisallowedArgument);
					}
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
					ThrowIfRequestedByMcp(operationContext);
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

		Task<int> RunCommandAsync(Item item, ToolCommand command, string workingDir, bool elevateProcess, bool hidden, ToolOperationContext? operationContext, CancellationToken cancellationToken)
			=> RunCommandWithOutputAsync(item, command, workingDir, elevateProcess, hidden, null, operationContext, cancellationToken);

		async Task<int> RunCommandWithOutputAsync(Item item, ToolCommand command, string workingDir, bool elevateProcess, bool hidden, Action<string>? observeOutput, ToolOperationContext? operationContext, CancellationToken cancellationToken)
		{
			ToolRemovalSnapshot? expectedRemoval = operationContext?.ExpectedRemoval;
			string toolName = item.Id.ToString();
			(string expandedFileName, string fileName, List<string> argumentList, string effectiveWorkingDir) = PrepareCommand(command, workingDir, _resolveExecutablePath);
			string arguments = CommandLineArguments.Join(argumentList);
			DirectoryReference workingDirRef = new DirectoryReference(effectiveWorkingDir);
			// The resolved path also catches msiexec found through PATH or App Paths.
			ThrowIfCommandRunsMsiexec(expandedFileName, fileName, argumentList, operationContext?.RequestedByMcp == true, logger: _logger);
			if (elevateProcess)
			{
				// Checked where the elevated launch is built, so no path can elevate for MCP.
				ThrowIfRequestedByMcp(operationContext);
			}
			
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
				if (current is InstallHandoffProbeException || current is SharedManagedRootException || current is McpInstallerRefusedException
					|| current is MsiPackageHashUnavailableException || current is MsiPackageHashMismatchException || current is DownloadVerificationException
					|| current is MsiexecCommandException || current is RetainedMsiPackageChangedException || current is MsiPackageLeaseException
					|| current is InstallationChangedException || current is ToolInUseException)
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
			if (ex is MsiPackageHashUnavailableException)
			{
				return ToolboxTelemetryErrorKind.MsiHashUnavailable;
			}
			if (ex is DownloadVerificationException)
			{
				return ToolboxTelemetryErrorKind.DownloadHashMismatch;
			}
			if (ex is McpInstallerRefusedException)
			{
				return ToolboxTelemetryErrorKind.McpInstallerRefused;
			}
			if (ex is MsiexecCommandException or MsiPackageLeaseException or RetainedMsiPackageChangedException or InvalidDataException or JsonException)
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
