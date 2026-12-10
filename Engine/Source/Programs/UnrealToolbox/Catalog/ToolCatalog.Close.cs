// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			List<string> paths = new List<string>(context.RuntimeExecutablePaths);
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

		(ToolRuntimeStatus Status, ToolProcessSnapshot.ProcessInfo[] Processes) ReadCloseProcesses(string[] paths, IReadOnlyDictionary<string, string> runtimes, CancellationToken cancellationToken)
		{
			IReadOnlyList<ToolProcessSnapshot.ProcessInfo> snapshot = _processSnapshot.Observe(true, cancellationToken);
			List<ToolProcessSnapshot.ProcessInfo> processes = new List<ToolProcessSnapshot.ProcessInfo>();
			bool running = false;
			bool unknown = paths.Length == 0 || ToolProcessSnapshot.MatchRuntime(paths, Array.Empty<ToolProcessSnapshot.ProcessInfo>(), OperatingSystem.IsWindows(), runtimes, cancellationToken: cancellationToken)
				.Values.Any(status => status == ToolRuntimeStatus.Unknown);
			foreach (ToolProcessSnapshot.ProcessInfo process in snapshot)
			{
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(paths, new[] { process }, OperatingSystem.IsWindows(), runtimes, snapshot, cancellationToken: cancellationToken);
				if (statuses.Values.Any(status => status == ToolRuntimeStatus.Running))
				{
					running = true;
					bool ownsMainApplication = runtimes.Count == 0 || ToolProcessSnapshot.MatchRuntime(paths,
						new[] { process }, OperatingSystem.IsWindows(), runtimes, snapshot, includePreloads: false, cancellationToken: cancellationToken)
						.Values.Any(status => status == ToolRuntimeStatus.Running);
					// A loaded CLI blocks updates, but Close owns only its main application.
					if (ownsMainApplication)
					{
						processes.Add(process);
					}
				}
				unknown |= statuses.Values.Any(status => status == ToolRuntimeStatus.Unknown);
			}
			return (running ? ToolRuntimeStatus.Running : unknown ? ToolRuntimeStatus.Unknown : ToolRuntimeStatus.NotRunning, processes.ToArray());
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
			ItemState state;
			ToolLaunchContext? context;
			lock (_workerThreadLockObject)
			{
				state = item._state;
				context = GetCloseContext(item, state);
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
				IReadOnlyDictionary<string, string> runtimes = GetInterpreterRuntimePaths(state);
				if (runtimes.Count > 0)
				{
					paths = GetRuntimeExecutablePaths(state);
				}
				(ToolRuntimeStatus status, ToolProcessSnapshot.ProcessInfo[] identities) = await Task.Run(() => ReadCloseProcesses(paths, runtimes, token), token).ConfigureAwait(false);
				if (!IsCurrentCloseContext(item, context, commands))
				{
					return new ToolCloseResult(false, "The application changed. Try Close again.");
				}
				if (status == ToolRuntimeStatus.NotRunning)
				{
					return new ToolCloseResult(true);
				}
				if (status == ToolRuntimeStatus.Running && identities.Length == 0 && context.Config.CloseCommand == null && context.Config.CloseMcp == null)
				{
					return new ToolCloseResult(false, "This CLI is still running in another application. Close that application, then try Close again.");
				}
				// A declared close request needs no process identity, so it still runs for an unidentified process.
				if (status == ToolRuntimeStatus.Unknown && context.Config.CloseCommand == null && context.Config.CloseMcp == null)
				{
					return new ToolCloseResult(false, "Toolbox could not identify this app's process. Close the app, then select Refresh status. Open the log if the check fails again.");
				}
				using ToolCloseProcesses processes = await Task.Run(() => new ToolCloseProcesses(identities), token).ConfigureAwait(false);
				Func<CancellationToken, Task>? close = context.Config.CloseCommand != null || context.Config.CloseMcp != null
					? closeToken => InvokeDeclaredCloseAsync(context, closeToken) : null;
				ToolCloseResult result = await processes.CloseAsync(close, confirmForceClose,
					closeToken => Task.FromResult(IsCurrentCloseContext(item, context, commands)), _logger, cancellationToken: token).ConfigureAwait(false);
				if (result.Closed)
				{
					Stopwatch exitWait = Stopwatch.StartNew();
					while (true)
					{
						(ToolRuntimeStatus finalStatus, _) = await Task.Run(() => ReadCloseProcesses(paths, runtimes, token), token).ConfigureAwait(false);
						if (!IsCurrentCloseContext(item, context, commands))
						{
							result = new ToolCloseResult(false, "The application changed. Try Close again.");
							break;
						}
						if (finalStatus == ToolRuntimeStatus.NotRunning)
						{
							break;
						}
						if (paths.Length == 0 || exitWait.Elapsed >= ToolCloseProcesses.GracePeriod)
						{
							result = new ToolCloseResult(false, "Application exit could not be confirmed. Close the application manually or try Close again.");
							break;
						}
						await Task.Delay(100, token).ConfigureAwait(false);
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
