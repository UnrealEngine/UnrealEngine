// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		sealed record RuntimeObservation(CurrentToolDeploymentInfo? Current, ToolOwnedIntegration? Integration, string CommandIdentity,
			string? ExecutablePath, IReadOnlyDictionary<string, string> RuntimePaths, IReadOnlyList<string> NativeExecutablePaths, ToolRuntimeStatus Status)
		{
			public bool Matches(ItemState state)
			{
				IReadOnlyDictionary<string, string> paths = GetInterpreterRuntimePaths(state);
				return ReferenceEquals(Current, state.Current)
					&& ReferenceEquals(Integration, state.ToolOwnedIntegration)
					&& CommandIdentity == RuntimeCommandIdentity(state)
					&& (Integration == null || ToolProcessSnapshot.PathComparer.Equals(ExecutablePath, GetRuntimeExecutablePath(state))
						&& RuntimePaths.Count == paths.Count && RuntimePaths.All(entry => paths.TryGetValue(entry.Key, out string? runtime) && ToolProcessSnapshot.PathComparer.Equals(entry.Value, runtime))
						&& NativeExecutablePaths.SequenceEqual(GetNativeRuntimeExecutablePaths(state), ToolProcessSnapshot.PathComparer));
			}
		}

		readonly BackgroundTask _runtimeTask;
		readonly ToolProcessSnapshot _processSnapshot;
		readonly ToolRuntimeProbe? _runtimeProbe;
		sealed record RuntimeTarget(Item Item, ItemState State, string CommandIdentity, string[] ExecutablePaths);

		static string RuntimeCommandIdentity(ItemState state) => state.Current == null ? String.Empty : JsonSerializer.Serialize(new ToolConfig { RunCommand = state.Current.Config.RunCommand });

		static IReadOnlyList<string> GetNativeRuntimeExecutablePaths(ItemState state) => state.ExternalObservation is ExternalToolObservation observation
			? observation.Installations.FirstOrDefault(installation => installation.Id == observation.SelectedInstallationId)?.RuntimeExecutablePaths ?? Array.Empty<string>()
			: Array.Empty<string>();

		static string[] GetRuntimeExecutablePaths(ItemState state) => GetRuntimeExecutablePath(state) is string path
			? new[] { path }.Concat(GetNativeRuntimeExecutablePaths(state)).Concat(GetInterpreterRuntimePaths(state).Keys).Distinct(ToolProcessSnapshot.PathComparer).ToArray() : Array.Empty<string>();

		static ToolRuntimeStatus GetObservedRuntimeStatus(IReadOnlyCollection<string> paths, IReadOnlyDictionary<string, ToolRuntimeStatus> statuses)
		{
			bool unknown = paths.Count == 0;
			foreach (string path in paths)
			{
				if (!statuses.TryGetValue(path, out ToolRuntimeStatus status) || status == ToolRuntimeStatus.Unknown)
				{
					unknown = true;
				}
				else if (status == ToolRuntimeStatus.Running)
				{
					return ToolRuntimeStatus.Running;
				}
			}
			return unknown ? ToolRuntimeStatus.Unknown : ToolRuntimeStatus.NotRunning;
		}

		static bool HasRuntimeTarget(ItemState state) => state.ToolOwnedIntegration != null
			? state.ExternalObservation is { Presence: ExternalToolPresence.Present } or { Presence: ExternalToolPresence.Unknown, LastConfirmedPresence: ExternalToolPresence.Present }
			: state.Current?.Config.RunCommand != null;

		static ToolRuntimeStatus? GetRuntimeStatus(ItemState state) => !HasRuntimeTarget(state) ? null
			: state.RuntimeObservation is RuntimeObservation observation && observation.Matches(state) ? observation.Status
			: ToolRuntimeStatus.Unknown;

		static IReadOnlyDictionary<string, string> GetInterpreterRuntimePaths(ItemState state)
		{
			Dictionary<string, string> paths = new Dictionary<string, string>(ToolProcessSnapshot.PathComparer);
			if (state.ToolOwnedIntegration != null && state.ExternalObservation is ExternalToolObservation observation
				&& observation.Installations.FirstOrDefault(installation => installation.Id == observation.SelectedInstallationId) is ExternalHostInstallation installation)
			{
				foreach ((string script, string runtime) in installation.RuntimeScriptPaths)
				{
					paths[script] = runtime;
				}
				if (installation.RuntimePath is string selectedRuntime && GetRuntimeExecutablePath(state) is string executable)
				{
					paths[executable] = selectedRuntime;
				}
			}
			return paths;
		}

		async Task PollRuntimeStatusesAsync(CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				RefreshRuntimeStatuses(cancellationToken);
				await Task.Delay(TimeSpan.FromSeconds(3), cancellationToken);
			}
		}

		internal void RefreshRuntimeStatuses(CancellationToken cancellationToken = default)
		{
			RuntimeTarget[] targets = CaptureRuntimeTargets();
			string[] paths = targets.SelectMany(target => target.ExecutablePaths).Distinct(ToolProcessSnapshot.PathComparer).ToArray();
			Dictionary<string, string> runtimes = new Dictionary<string, string>(ToolProcessSnapshot.PathComparer);
			foreach (RuntimeTarget target in targets)
			{
				foreach ((string path, string runtime) in GetInterpreterRuntimePaths(target.State))
				{
					runtimes[path] = runtime;
				}
			}
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses;
			try
			{
				statuses = paths.Length == 0 ? new Dictionary<string, ToolRuntimeStatus>() : _runtimeProbe?.Invoke(paths, cancellationToken)
				?? ToolProcessSnapshot.MatchRuntime(paths, _processSnapshot.Observe(false, cancellationToken), OperatingSystem.IsWindows(), runtimes, cancellationToken: cancellationToken);
			}
			catch (Exception exception) when (exception is not OperationCanceledException)
			{
				_logger.LogDebug(exception, "Application process status could not be checked.");
				statuses = new Dictionary<string, ToolRuntimeStatus>();
			}
			cancellationToken.ThrowIfCancellationRequested();
			bool changed = false;
			lock (_workerThreadLockObject)
			{
				foreach (RuntimeTarget target in targets)
				{
					Item item = target.Item;
					ItemState before = target.State;
					RuntimeObservation identity = new RuntimeObservation(before.Current, before.ToolOwnedIntegration, target.CommandIdentity,
						target.ExecutablePaths.FirstOrDefault(), GetInterpreterRuntimePaths(before), GetNativeRuntimeExecutablePaths(before), ToolRuntimeStatus.Unknown);
					if (!_items.TryGetValue(item.Id, out Item? current) || !ReferenceEquals(current, item) || !identity.Matches(item._state)
						|| before.ToolOwnedIntegration == null && !ToolProcessSnapshot.PathComparer.Equals(identity.ExecutablePath, GetRuntimeExecutablePath(item._state)))
					{
						continue;
					}
					ToolRuntimeStatus? status = HasRuntimeTarget(before)
						? GetObservedRuntimeStatus(target.ExecutablePaths, statuses)
						: null;
					if (item._state.RuntimeObservation?.Status != status || item._state.RuntimeObservation is RuntimeObservation previous && !previous.Matches(item._state))
					{
						item._state = item._state with { RuntimeObservation = status == null ? null : identity with { Status = status.Value } };
						changed = true;
					}
				}
			}
			if (changed)
			{
				PostMainThreadUpdate();
			}
		}

		RuntimeTarget[] CaptureRuntimeTargets()
		{
			KeyValuePair<Item, ItemState>[] items;
			lock (_workerThreadLockObject)
			{
				items = _items.Values.Select(item => new KeyValuePair<Item, ItemState>(item, item._state)).ToArray();
			}
			return items.Select(item => new RuntimeTarget(item.Key, item.Value, RuntimeCommandIdentity(item.Value), GetRuntimeExecutablePaths(item.Value))).ToArray();
		}

		static string? GetRuntimeExecutablePath(ItemState state)
		{
			if (!HasRuntimeTarget(state))
			{
				return null;
			}
			try
			{
				if (state.ToolOwnedIntegration != null)
				{
					if (state.ExternalObservation is not ExternalToolObservation observation)
					{
						return null;
					}
					string? externalPath = observation.ExecutablePath;
					return externalPath != null && Path.IsPathFullyQualified(externalPath) ? Path.GetFullPath(externalPath) : null;
				}
				if (state.Current is not CurrentToolDeploymentInfo current || current.Dir == null || current.Config.RunCommand is not ToolCommand command
					|| command.LaunchHelper != null || command.Children != null || command.GetWorkspaceTemplate() != null)
				{
					return null;
				}
				string workingDirectory = ToolCommand.ResolveWorkingDirectory(current.Dir.FullName, command.WorkingDirectory);
				string executable = ToolCommand.ResolveExecutablePath(current.Dir.FullName, workingDirectory, Environment.ExpandEnvironmentVariables(command.FileName));
				// A shared interpreter process does not identify the application it hosts.
				if (Path.GetExtension(executable).ToUpperInvariant() is ".CMD" or ".BAT" or ".PS1" or ".SH" or ".PY" or ".JS"
					|| ToolProcessSnapshot.IsSharedLauncher(executable))
				{
					return null;
				}
				return Path.IsPathFullyQualified(executable) ? Path.GetFullPath(executable) : null;
			}
			catch (Exception exception) when (exception is ArgumentException or IOException or NotSupportedException or UnauthorizedAccessException or System.Security.SecurityException)
			{
				return null;
			}
		}
	}
}
