// Copyright Epic Games, Inc. All Rights Reserved.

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
				string executable = Environment.ExpandEnvironmentVariables(descriptor.ExternalInstallation!.ExecutablePath);
				if (!Path.IsPathFullyQualified(executable))
				{
					return null;
				}
				return new ToolLaunchContext(id, new ToolLaunchProfileId { ExternalIdentity = integration.ProfileIdentity },
					new DirectoryReference(Path.GetDirectoryName(executable)!), descriptor, Path.GetFullPath(executable));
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
				if (!_isWindows() || HasExternalMutation(state))
				{
					context = null;
					error = "Owner setup or removal is in progress, or this integration requires Windows.";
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
				error = "The popup action could not start. Use Show Log or the owner's guidance.";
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

		void LaunchContextCommand(ToolLaunchContext context, ToolCommand command, IReadOnlyList<string> additionalArguments)
		{
			if (context.ExternalExecutablePath == null)
			{
				command.Launch(context.ApplicationDirectory.FullName, additionalArguments);
				return;
			}
			string directory = ToolCommand.ResolveWorkingDirectory(context.ApplicationDirectory.FullName, command.WorkingDirectory);
			_processRunner.Start(new DetachedLaunch(command.FileName, (command.Arguments ?? Enumerable.Empty<string>()).Concat(additionalArguments).ToArray(), new DirectoryReference(directory)));
		}
	}
}
