// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		readonly Action<string, IReadOnlyDictionary<string, ToolLauncher>?> _prepareLaunchRegistration;
		readonly Action<string, IReadOnlyDictionary<string, ToolLauncher>?> _completeLaunchRegistration;
		readonly Action<string> _removeLaunchRegistration;
		string LaunchDataDirectory => _configFile.Directory.FullName;

		IReadOnlyDictionary<string, string?> GetToolLaunchEnvironment()
			=> new Dictionary<string, string?>
			{
				["UNREAL_TOOLBOX_DATA_DIR"] = LaunchDataDirectory,
				["UNREAL_TOOLBOX_CLI"] = Path.Combine(AppContext.BaseDirectory, "cli", OperatingSystem.IsWindows() ? "UnrealToolbox.Cli.exe" : "UnrealToolbox.Cli"),
			};

		static bool IsManagedPortable(ToolConfig config, ToolConfig? previous = null, bool postInstallPending = false)
			=> (config.Launchers is { Count: > 0 } || config.PostInstallCommand != null || previous?.Launchers is { Count: > 0 } || postInstallPending) && config.InstallCommand == null
				&& config.UpdateCommand == null && config.UninstallCommand == null;

		static MarketplaceToolDeployment CreatePostInstallationRetry(CurrentToolDeploymentInfo current)
			=> new MarketplaceToolDeployment(current.Id, current.Version)
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("Setup must retry from the active package."),
			};

		sealed class ToolInUseException() : IOException("This tool is in use. Close it and retry.");

		IDisposable AcquireToolMutation(string toolId)
			=> ToolLaunchLease.TryAcquireMutation(LaunchDataDirectory, toolId)
				?? throw new ToolInUseException();

		sealed class PortableActivationWriteException(Exception inner) : IOException("The new deployment could not be saved. Retry the update.", inner);

		async Task PersistPortableActivationAsync(Item item, ItemState candidate)
		{
			await _stateWriteSemaphore.WaitAsync(CancellationToken.None);
			try
			{
				await SaveStateContentsAsync(CancellationToken.None, item, candidate);
				UpdateStateAndNotify(item, state => ApplyDeploymentState(state, candidate));
			}
			finally
			{
				_stateWriteSemaphore.Release();
			}
		}

		async Task<ToolOperationResult> CompletePostInstallationAsync(Item item, ToolOperationResult result, ToolOperationContext operationContext, CancellationToken cancellationToken)
		{
			ItemState committed = GetItemStateSnapshot(item);
			if (!committed.PostInstallPending || committed.Current is not { Dir: not null } current)
			{
				return result;
			}

			try
			{
				UpdateStateAndNotify(item, state => state with { Pending = new PendingToolDeploymentInfo(false, "Finishing setup...", new ToolDeploymentInfo(current.Id, current.Version)) });
				cancellationToken.ThrowIfCancellationRequested();
				if (current.Config.PostInstallCommand is ToolCommand command)
				{
					int exitCode = await RunCommandAsync(item, command, current.Dir.FullName,
						current.Config.RequiresElevation, current.Config.Hidden, operationContext, cancellationToken);
					result = result with { ExitCode = exitCode, InstallerProcessStarted = true };
					if (exitCode != 0)
					{
						throw new IOException($"Setup action failed ({exitCode}).");
					}
				}
				// An MSI migration can remove same-name shortcuts prepared before activation.
				_completeLaunchRegistration(item.Id.ToString(), current.Config.Launchers);
				await PersistPortableActivationAsync(item, GetItemStateSnapshot(item) with { PostInstallPending = false, Pending = null });
				return result;
			}
			catch (OperationCanceledException)
			{
				SetPostInstallationFailure(item, current, "Setup was cancelled. The installed version is available. Retry to finish setup.");
				return result with { Success = false, ErrorKind = ToolboxTelemetryErrorKind.Cancelled, FailureStage = ToolboxTelemetryFailureStage.DeploymentApplication };
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to finish setup for {ToolId}", item.Id);
				bool refused = IsExpectedRefusal(exception);
				if (refused)
				{
					RememberRefusal(item, current.Id, exception);
				}
				SetPostInstallationFailure(item, current, "The installed version is available, but setup needs a retry. " + exception.Message, showLogLink: !refused);
				return result with { Success = false, ErrorKind = ClassifyErrorKind(exception), FailureStage = ToolboxTelemetryFailureStage.DeploymentApplication, Refused = refused };
			}
		}

		void SetPostInstallationFailure(Item item, CurrentToolDeploymentInfo current, string message, bool showLogLink = true)
		{
			try
			{
				_prepareLaunchRegistration(item.Id.ToString(), current.Config.Launchers);
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to restore launch registrations after setup failed for {ToolId}", item.Id);
			}
			// Current and the retry marker were saved before the action. Never roll them back here.
			UpdateStateAndNotify(item, state => state with
			{
				Current = current,
				PostInstallPending = true,
				Pending = new PendingToolDeploymentInfo(true, message, new ToolDeploymentInfo(current.Id, current.Version), ShowLogLink: showLogLink),
			});
		}
	}
}
