// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		readonly HashSet<ToolId> _closingTools = new HashSet<ToolId>();

		static ToolLaunchContext? GetCloseContext(Item item, ItemState state)
			=> state.ToolOwnedIntegration != null ? GetToolLaunchContext(item.Id, state)
				: state.Current is { Dir: not null } current ? ToolLaunchContext.FromDeployment(item.Id, current) : null;

		static string CloseCommandIdentity(ToolLaunchContext context)
			=> JsonSerializer.Serialize(new ToolConfig { RunCommand = context.Config.RunCommand, CloseCommand = context.Config.CloseCommand, CloseMcp = context.Config.CloseMcp });

		bool IsCurrentCloseContext(Item item, ToolLaunchContext expected, string commands)
		{
			lock (_workerThreadLockObject)
			{
				return _items.TryGetValue(item.Id, out Item? current) && ReferenceEquals(current, item)
					&& GetCloseContext(item, item._state) is ToolLaunchContext context
					&& expected.MatchesApplication(context) && CloseCommandIdentity(context) == commands;
			}
		}

		static string[] CloseExecutablePaths(ToolLaunchContext context)
		{
			List<string> paths = new List<string>();
			if (context.ExternalExecutablePath is string external && !ToolProcessSnapshot.IsSharedLauncher(external)
				&& Path.GetExtension(external).ToUpperInvariant() is not (".CMD" or ".BAT" or ".PS1" or ".SH" or ".PY" or ".JS"))
			{
				paths.Add(Path.GetFullPath(external));
			}
			ToolCommand? command = context.Config.RunCommand;
			foreach (ToolCommand leaf in command?.Children ?? (command == null ? Enumerable.Empty<ToolCommand>() : new[] { command }))
			{
				string directory = ToolCommand.ResolveWorkingDirectory(context.ApplicationDirectory.FullName, leaf.WorkingDirectory);
				string executable = ToolCommand.ResolveExecutablePath(context.ApplicationDirectory.FullName, directory, Environment.ExpandEnvironmentVariables(leaf.FileName));
				if (Path.IsPathFullyQualified(executable) && !ToolProcessSnapshot.IsSharedLauncher(executable)
					&& Path.GetExtension(executable).ToUpperInvariant() is not (".CMD" or ".BAT" or ".PS1" or ".SH" or ".PY" or ".JS"))
				{
					paths.Add(Path.GetFullPath(executable));
				}
			}
			return paths.Distinct(ToolProcessSnapshot.PathComparer).ToArray();
		}

		(ToolRuntimeStatus Status, ToolProcessSnapshot.ProcessInfo[] Processes) ReadCloseProcesses(string[] paths, CancellationToken cancellationToken)
		{
			IReadOnlyList<ToolProcessSnapshot.ProcessInfo> snapshot = _processSnapshot.Observe(true, cancellationToken);
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(paths, snapshot, OperatingSystem.IsWindows(), cancellationToken);
			ToolProcessSnapshot.ProcessInfo[] processes = snapshot.Where(process => ToolProcessSnapshot.Match(paths, new[] { process }, OperatingSystem.IsWindows(), cancellationToken)
				.Values.Any(status => status == ToolRuntimeStatus.Running)).ToArray();
			ToolRuntimeStatus status = processes.Length > 0 ? ToolRuntimeStatus.Running
				: paths.Length == 0 || statuses.Values.Any(value => value == ToolRuntimeStatus.Unknown) ? ToolRuntimeStatus.Unknown : ToolRuntimeStatus.NotRunning;
			return (status, processes);
		}

		async Task<bool> CloseApplicationBeforeUpdateAsync(Item item, CancellationToken cancellationToken)
		{
			ItemState state = GetItemStateSnapshot(item);
			ToolLaunchContext? context = GetCloseContext(item, state);
			if (context == null || (CloseExecutablePaths(context).Length == 0 && state.ToolOwnedIntegration == null))
			{
				// Commands without an attributable executable retain the deployment's directory and launch-lease checks.
				return true;
			}
			ToolCloseResult result = await CloseToolAsync(item, (_, _) => Task.FromResult(false), cancellationToken).ConfigureAwait(false);
			if (!result.Closed)
			{
				_logger.LogInformation("Tool update postponed because application exit was not confirmed for {ToolId}", item.Id);
				UpdateStateAndNotify(item, current => current.Pending == null ? current : current with
				{
					Pending = current.Pending with { Failed = true, Message = $"Update postponed. {current.Name} must close first." },
				});
			}
			return result.Closed;
		}

		async Task<ToolCloseResult> CloseToolAsync(Item item, Func<ToolCloseReason, CancellationToken, Task<bool>> confirmForceClose, CancellationToken cancellationToken)
		{
			ArgumentNullException.ThrowIfNull(confirmForceClose);
			ToolLaunchContext? context;
			lock (_workerThreadLockObject)
			{
				context = GetCloseContext(item, item._state);
				if (!_items.TryGetValue(item.Id, out Item? current) || !ReferenceEquals(current, item) || context == null)
				{
					return new ToolCloseResult(false, "The application's installation is unavailable. Refresh its status before closing it.");
				}
				if (!_closingTools.Add(item.Id))
				{
					return new ToolCloseResult(false, "A close request is already in progress for this application.");
				}
			}
			using CancellationTokenSource stopping = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, _externalOperationsShutdown.Token);
			CancellationToken token = stopping.Token;
			using IDisposable? scope = _logger.BeginScope("Closing tool {ToolId}", item.Id);
			try
			{
				string commands = CloseCommandIdentity(context);
				string[] paths = CloseExecutablePaths(context);
				ItemState state = GetItemStateSnapshot(item);
				if (HasInterpreterRuntime(state))
				{
					// A shared runtime cannot identify which application can receive a close request.
					string? executable = GetRuntimeExecutablePath(state);
					ToolRuntimeStatus runtime = executable == null ? ToolRuntimeStatus.Unknown
						: await Task.Run(() => ToolProcessSnapshot.MatchRuntime(new[] { executable }, _processSnapshot.Observe(true, token), OperatingSystem.IsWindows(), new[] { executable }, token)[executable], token).ConfigureAwait(false);
					return runtime == ToolRuntimeStatus.NotRunning ? new ToolCloseResult(true)
						: new ToolCloseResult(false, "Toolbox could not identify this app's process. Finish its session, then try Close again.");
				}
				(ToolRuntimeStatus status, ToolProcessSnapshot.ProcessInfo[] identities) = await Task.Run(() => ReadCloseProcesses(paths, token), token).ConfigureAwait(false);
				if (status == ToolRuntimeStatus.NotRunning)
				{
					return new ToolCloseResult(true);
				}
				if (!IsCurrentCloseContext(item, context, commands))
				{
					return new ToolCloseResult(false, "The application changed. Try Close again.");
				}
				using ToolCloseProcesses processes = await Task.Run(() => new ToolCloseProcesses(identities), token).ConfigureAwait(false);
				Func<CancellationToken, Task>? close = context.Config.CloseCommand != null || context.Config.CloseMcp != null
					? closeToken => InvokeDeclaredCloseAsync(context, closeToken) : null;
				ToolCloseResult result = await processes.CloseAsync(close, confirmForceClose,
					closeToken => Task.FromResult(IsCurrentCloseContext(item, context, commands)), _logger, cancellationToken: token).ConfigureAwait(false);
				if (result.Closed)
				{
					(ToolRuntimeStatus finalStatus, _) = await Task.Run(() => ReadCloseProcesses(paths, token), token).ConfigureAwait(false);
					if (finalStatus != ToolRuntimeStatus.NotRunning)
					{
						result = new ToolCloseResult(false, "Application exit could not be confirmed. Close the application manually or try Close again.");
					}
				}
				_logger.LogInformation("Application close completed, exit confirmed {Closed}, error {HasError}", result.Closed, result.Error != null);
				RefreshRuntimeStatuses(token);
				return result;
			}
			catch (OperationCanceledException)
			{
				_logger.LogInformation("Application close cancelled");
				throw;
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to close application");
				return new ToolCloseResult(false, "The application could not be closed. Review the Toolbox log.");
			}
			finally
			{
				lock (_workerThreadLockObject)
				{
					_closingTools.Remove(item.Id);
				}
			}
		}

		async Task InvokeDeclaredCloseAsync(ToolLaunchContext context, CancellationToken cancellationToken)
		{
			ToolConfig config = context.Config;
			if (config.CloseCommand != null && config.CloseMcp != null)
			{
				throw new InvalidOperationException("Declare either closeCommand or closeMcp, not both.");
			}
			ToolCommand? command = config.CloseCommand ?? config.CloseMcp?.ProxyCommand;
			ProcessStartInfo? start = command?.CreateStartInfo(context.ApplicationDirectory.FullName, null);
			if (start != null)
			{
				ThrowIfCommandRunsMsiexec(command!.FileName, start.FileName, start.ArgumentList, requestedByMcp: config.CloseMcp != null, logger: _logger);
			}
			if (config.CloseMcp is ToolMcpCloseCommand mcp)
			{
				await ToolMcpCloseInvoker.CallAsync(mcp, start, _logger, cancellationToken).ConfigureAwait(false);
				return;
			}
			_logger.LogInformation("Declared application close command starting");
			await using IAwaitableProcessHandle handle = _processRunner.Start(new CapturedLaunch(start!.FileName, start.ArgumentList.ToArray(), new DirectoryReference(start.WorkingDirectory))
			{
				CreateNoWindow = true,
				EnvironmentOverrides = GetToolLaunchEnvironment(),
			});
			int exitCode = await handle.WaitForExitAsync(cancellationToken).ConfigureAwait(false);
			_logger.LogInformation("Declared application close command exited with {ExitCode}", exitCode);
			if (exitCode != 0)
			{
				throw new InvalidOperationException("The declared application close command failed.");
			}
		}
	}
}
