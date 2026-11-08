// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		sealed record RuntimeObservation(CurrentToolDeploymentInfo? Current, ToolOwnedIntegration? Integration, string? ExecutablePath, ToolRuntimeStatus Status)
		{
			public bool Matches(ItemState state) => ReferenceEquals(Current, state.Current)
				&& ReferenceEquals(Integration, state.ToolOwnedIntegration)
				&& ToolProcessSnapshot.PathComparer.Equals(ExecutablePath, GetRuntimeExecutablePath(state));
		}

		readonly BackgroundTask _runtimeTask;
		readonly ToolProcessSnapshot _processSnapshot;
		readonly ToolRuntimeProbe? _runtimeProbe;
		sealed record RuntimeTarget(Item Item, ItemState State, string? ExecutablePath);

		static bool HasRuntimeTarget(ItemState state) => state.ToolOwnedIntegration != null
			? state.ExternalObservation is { Presence: ExternalToolPresence.Present } or { Presence: ExternalToolPresence.Unknown, LastConfirmedPresence: ExternalToolPresence.Present }
			: state.Current?.Config.RunCommand != null;

		static ToolRuntimeStatus? GetRuntimeStatus(ItemState state) => !HasRuntimeTarget(state) ? null
			: state.RuntimeObservation is RuntimeObservation observation && observation.Matches(state) ? observation.Status
			: ToolRuntimeStatus.Unknown;

		static bool HasInterpreterRuntime(ItemState state) => state.ToolOwnedIntegration != null
			&& state.ExternalObservation is ExternalToolObservation observation
			&& observation.Installations.FirstOrDefault(installation => installation.Id == observation.SelectedInstallationId)?.RuntimePath != null;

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
			string[] paths = targets.Select(target => target.ExecutablePath).OfType<string>().Distinct(ToolProcessSnapshot.PathComparer).ToArray();
			string[] runtimes = targets.Where(target => HasInterpreterRuntime(target.State)).Select(target => target.ExecutablePath)
				.OfType<string>().Distinct(ToolProcessSnapshot.PathComparer).ToArray();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses;
			try
			{
				statuses = paths.Length == 0 ? new Dictionary<string, ToolRuntimeStatus>() : _runtimeProbe?.Invoke(paths, cancellationToken)
					?? ToolProcessSnapshot.MatchRuntime(paths, _processSnapshot.Observe(false, cancellationToken), OperatingSystem.IsWindows(), runtimes, cancellationToken);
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
					RuntimeObservation identity = new RuntimeObservation(before.Current, before.ToolOwnedIntegration, target.ExecutablePath, ToolRuntimeStatus.Unknown);
					if (!_items.TryGetValue(item.Id, out Item? current) || !ReferenceEquals(current, item) || !identity.Matches(item._state))
					{
						continue;
					}
					string? executable = target.ExecutablePath;
					ToolRuntimeStatus? status = HasRuntimeTarget(before)
						? executable != null && statuses.TryGetValue(executable, out ToolRuntimeStatus observed) ? observed : ToolRuntimeStatus.Unknown
						: null;
					if (status == ToolRuntimeStatus.Running && HasInterpreterRuntime(before))
					{
						// A running shared runtime does not identify which application it hosts.
						status = ToolRuntimeStatus.Unknown;
					}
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
			return items.Select(item => new RuntimeTarget(item.Key, item.Value, GetRuntimeExecutablePath(item.Value))).ToArray();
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
					string? externalPath = observation.Installations.FirstOrDefault(installation => installation.Id == observation.SelectedInstallationId)?.RuntimePath
						?? observation.ExecutablePath;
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
