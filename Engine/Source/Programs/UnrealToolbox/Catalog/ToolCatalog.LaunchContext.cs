// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		static ToolLaunchContext? GetToolLaunchContext(ToolId id, ItemState state)
		{
			if (state.ToolOwnedIntegration is ToolOwnedIntegration integration)
			{
				if (state.ExternalObservation?.LastConfirmedPresence != ExternalToolPresence.Present)
				{
					return null;
				}
				ToolOwnedToolDescriptor descriptor = integration.ReadDescriptor();
				ExternalHostInstallation? host = state.ExternalObservation.Installations.FirstOrDefault(candidate => candidate.Id == state.ExternalObservation.SelectedInstallationId && candidate.IsUsable);
				string executable = descriptor.ContractVersion == 2 ? host?.LauncherPath ?? String.Empty : Environment.ExpandEnvironmentVariables(descriptor.ExternalInstallation!.ExecutablePath);
				if (!Path.IsPathFullyQualified(executable))
				{
					return null;
				}
				string? applicationUserModelId = null;
				if (descriptor.ContractVersion == 2 && host != null)
				{
					if (descriptor.Platform == "windows" && host.UsesPackageVersion)
					{
						applicationUserModelId = host.ApplicationUserModelId;
						if (applicationUserModelId == null || !WindowsPackagedApplicationLaunch.IsValidApplicationId(applicationUserModelId)
							|| host.PackageIdentity == null || !applicationUserModelId.StartsWith(host.PackageIdentity + "_", StringComparison.Ordinal))
						{
							return null;
						}
					}
					descriptor.RunCommand = new ToolCommand
					{
						FileName = host.RuntimePath ?? executable,
						Arguments = host.RuntimePath == null ? null : new List<string> { executable },
						LaunchHelper = descriptor.Platform is "windows" or "macos"
							&& descriptor.ExternalInstallation!.AdapterId is "claude-code" or "codex" or "opencode" or "copilot-cli" or "gateway" ? "terminal" : null,
					};
				}
				return new ToolLaunchContext(id, new ToolLaunchProfileId { ExternalIdentity = integration.ProfileIdentity },
					new DirectoryReference(Path.GetDirectoryName(executable)!), descriptor, Path.GetFullPath(executable), applicationUserModelId)
				{
					CodexNpmPackageRoot = descriptor.ExternalInstallation?.AdapterId == "codex" && host is { Source: "npm", RuntimePath: null } ? host.PackagePath : null,
					RuntimeExecutablePaths = host?.RuntimeExecutablePaths ?? Array.Empty<string>(),
					RuntimeScriptPaths = GetInterpreterRuntimePaths(state),
				};
			}
			return state.Current is { Dir: not null } current && String.IsNullOrWhiteSpace(state.LifecycleError)
				? ToolLaunchContext.FromDeployment(id, current) : null;
		}

		bool TryGetToolLaunchContext(Item item, out ToolLaunchContext? context, out string? error)
		{
			ItemState state = GetItemStateSnapshot(item);
			if (state.ToolOwnedIntegration != null)
			{
				_ = RefreshExternalLaunchObservationAsync(item);
				context = GetToolLaunchContext(item.Id, state);
				error = "The application executable is unavailable. Refresh status or use the owner's guidance.";
				if (state.ToolOwnedIntegration.ReadDescriptor().ContractVersion == 1 && !_isWindows() || HasExternalMutation(state))
				{
					context = null;
					error = "Owner setup or removal is in progress, or this integration is unavailable on this platform.";
					return false;
				}
				// Version and catalog refresh failures do not override independently valid launch evidence.
				if (context?.ExternalExecutablePath == null || !File.Exists(context.ExternalExecutablePath)
					|| !Directory.Exists(context.ApplicationDirectory.FullName))
				{
					context = null;
					return false;
				}
				error = null;
				return true;
			}
			context = TryGetOperationDeployment(item, out CurrentToolDeploymentInfo? current) && current is { Dir: not null }
				? ToolLaunchContext.FromDeployment(item.Id, current) : null;
			error = context == null ? "The tool is unavailable or an install/uninstall is in progress." : null;
			return context != null;
		}

		async Task RefreshExternalLaunchObservationAsync(Item item)
		{
			try
			{
				await RefreshExternalStatusAsync(item, _externalOperationsShutdown.Token);
			}
			catch (OperationCanceledException) when (_externalOperationsShutdown.IsCancellationRequested)
			{
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to refresh launch observation for external tool {ToolId}", item.Id);
			}
		}

		static ToolCommand ResolveExternalLaunchCommand(ToolLaunchContext context, ToolCommand command, bool terminal, string? selectedDirectory)
		{
			ToolCommand expanded = ExpandExternalCommand(command);
			string directory = terminal ? ResolveTerminalWorkingDirectory(expanded, context.ApplicationDirectory.FullName, selectedDirectory)
				: ToolCommand.ResolveWorkingDirectory(context.ApplicationDirectory.FullName, expanded.WorkingDirectory);
			if (!Directory.Exists(directory))
			{
				throw new DirectoryNotFoundException("The selected application working directory is unavailable.");
			}
			expanded.FileName = ToolCommand.ResolveExistingExecutable(context.ApplicationDirectory.FullName, directory, expanded.FileName)
				?? throw new FileNotFoundException("The declared application action could not be found. Refresh status or use the owner's guidance.");
			return expanded;
		}

		static ToolLaunchProfile? ResolveRequestedProfile(IReadOnlyList<ToolLaunchProfile> profiles, ToolLaunchProfileId id)
		{
			ToolLaunchProfile? exact = profiles.FirstOrDefault(profile => profile.Id == id);
			if (exact != null || id.ExternalIdentity == null)
			{
				return exact;
			}
			return new ToolLaunchProfileSelection
			{
				ExternalIdentity = id.ExternalIdentity,
				CommandKey = id.CommandKey,
				ToolDefinedIndex = id.ToolDefinedIndex,
				ProjectContextId = id.ProjectContextId,
			}.Resolve(profiles);
		}

		bool RunToolPopupCommand(Item item, ToolLaunchContext expectedContext, ToolCommand command, out string? error)
		{
			error = "The popup action or application context changed. Reopen the tray menu.";
			if (!TryGetToolLaunchContext(item, out ToolLaunchContext? context, out string? contextError) || context == null)
			{
				error = contextError;
				return false;
			}
			if (!context.MatchesApplication(expectedContext)
				|| !EnumeratePopupCommands(context.Config.PopupMenu).Any(current => ToolLaunchProfileSelection.GetCommandKey(current) == ToolLaunchProfileSelection.GetCommandKey(command)))
			{
				return false;
			}
			try
			{
				ToolCommand launchCommand = context.ExternalExecutablePath == null ? command : ResolveExternalLaunchCommand(context, command, false, null);
				LaunchContextCommand(context, launchCommand, Array.Empty<string>());
				error = null;
				return true;
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to launch popup action for {ToolId} source {Source} revision {Revision}", item.Id,
					context.Identity.ExternalIdentity?.Source, context.Identity.ExternalIdentity?.Revision);
				error = IsExpectedRefusal(exception) ? exception.Message : "The popup action could not start. Use Show Log or the owner's guidance.";
				return false;
			}
		}

		static IEnumerable<ToolCommand> EnumeratePopupCommands(ToolMenuItem? menu)
		{
			if (menu?.Children is { Count: > 0 } children)
			{
				return children.SelectMany(EnumeratePopupCommands);
			}
			return menu?.Command is ToolCommand command ? new[] { command } : Array.Empty<ToolCommand>();
		}

		// A local tool's launcher is written by its user, so its refusal does not send them to a tool maintainer.
		static string GetMsiexecRefusalMessage(ToolId toolId)
			=> toolId.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase) ? MsiexecLauncherRefusalMessage : MsiexecCommandRefusalMessage;

		// Every launch applies the msiexec rule to the resolved executable and the final arguments. See ThrowIfCommandRunsMsiexec.
		void LaunchContextCommand(ToolLaunchContext context, ToolCommand command, IReadOnlyList<string> additionalArguments, bool requestedByMcp = false)
		{
			if (context.ExternalExecutablePath == null)
			{
				// Checked on the resolved executable before either launch below, so a local tool cannot skip it.
				ProcessStartInfo startInfo = command.CreateStartInfo(context.ApplicationDirectory.FullName, additionalArguments);
				ThrowIfCommandRunsMsiexec(command.FileName, startInfo.FileName, startInfo.ArgumentList, requestedByMcp, GetMsiexecRefusalMessage(context.ToolId), _logger);
				if (context.ToolId.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
				{
					Process.Start(startInfo)?.Dispose();
					return;
				}
				LaunchLeasedContext(context, new CapturedLaunch(startInfo.FileName, startInfo.ArgumentList.ToArray(), new DirectoryReference(startInfo.WorkingDirectory))
				{
					CreateNoWindow = startInfo.CreateNoWindow,
					WindowStyle = startInfo.WindowStyle,
					EnvironmentOverrides = GetToolLaunchEnvironment(),
				});
				return;
			}
			// An owner command arrives with its executable already resolved.
			string[] arguments = (command.Arguments ?? Enumerable.Empty<string>()).Concat(additionalArguments).ToArray();
			ThrowIfCommandRunsMsiexec(command.FileName, null, arguments, requestedByMcp, logger: _logger);
			if (context.ApplicationUserModelId != null && String.Equals(command.FileName, context.ExternalExecutablePath, StringComparison.OrdinalIgnoreCase))
			{
				_processRunner.Start(new WindowsPackagedApplicationLaunch(context.ApplicationUserModelId, arguments));
				return;
			}
			string directory = ToolCommand.ResolveWorkingDirectory(context.ApplicationDirectory.FullName, command.WorkingDirectory);
			_processRunner.Start(new DetachedLaunch(command.FileName, arguments, new DirectoryReference(directory)));
		}

		void LaunchLeasedContext(ToolLaunchContext context, CapturedLaunch launch)
		{
			IDisposable lease = ToolLaunchLease.AcquireRead(LaunchDataDirectory, context.ToolId.ToString());
			try
			{
				lock (_workerThreadLockObject)
				{
					if (!_items.TryGetValue(context.ToolId, out Item? item)
						|| !TryGetToolLaunchContext(item, out ToolLaunchContext? current, out _) || current == null
						|| !current.MatchesApplication(context))
					{
						throw new InvalidOperationException("The active tool changed. Retry the launch.");
					}
				}
				string cli = GetToolLaunchEnvironment()["UNREAL_TOOLBOX_CLI"]!;
				IAwaitableProcessHandle process = _processRunner.Start(new LeasedToolLaunch(cli, LaunchDataDirectory, context.ToolId.ToString(), launch));
				_ = RetainLaunchLeaseAsync(process, lease);
			}
			catch
			{
				lease.Dispose();
				throw;
			}
		}

		async Task RetainLaunchLeaseAsync(IAwaitableProcessHandle process, IDisposable lease)
		{
			using (lease)
			await using (process)
			{
				try
				{
					await process.WaitForExitAsync(CancellationToken.None);
				}
				catch (Exception exception)
				{
					_logger.LogWarning(exception, "Unable to observe tool process exit");
				}
			}
		}
	}
}
