// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		#region Cleanup

		TaskCompletionSource? TryBeginToolCleanup(ToolId toolId)
		{
			lock (_workerThreadLockObject)
			{
				if (_toolCleanupCompletions.ContainsKey(toolId)
					|| (_items.TryGetValue(toolId, out Item? item) && item._deploymentTask is { IsCompleted: false }))
				{
					return null;
				}
				TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				_toolCleanupCompletions.Add(toolId, completion);
				return completion;
			}
		}

		void EndToolCleanup(ToolId toolId, TaskCompletionSource completion)
		{
			lock (_workerThreadLockObject)
			{
				_toolCleanupCompletions.Remove(toolId);
			}
			completion.SetResult();
		}

		Task WaitForToolCleanupAsync(ToolId toolId, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			Task cleanupTask;
			lock (_workerThreadLockObject)
			{
				cleanupTask = _toolCleanupCompletions.TryGetValue(toolId, out TaskCompletionSource? completion) ? completion.Task : Task.CompletedTask;
			}
			return cleanupTask.WaitAsync(cancellationToken);
		}

		async Task CleanupAsync(CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				Task cleanupTask = _cleanupEvent.Task;

				bool success = false;
				try
				{
					success = CleanupOnce();
				}
				catch (OperationCanceledException)
				{
					break;
				}
				catch (Exception ex)
				{
					_logger.LogError(ex, "Exception while running cleanup over installed tools: {Message}", ex.Message);
				}

				Task waitTask = cleanupTask.WaitAsync(cancellationToken);
				if (!success)
				{
					waitTask = Task.WhenAny(waitTask, Task.Delay(TimeSpan.FromMinutes(1.0), cancellationToken));
				}

				await waitTask;
			}
		}

		internal bool CleanupOnce()
		{
			List<(ToolId Id, ItemState State)> items;
			lock (_workerThreadLockObject)
			{
				items = _items.Values.Select(item => (item.Id, item._state)).ToList();
			}

			bool result = true;
			foreach ((ToolId id, ItemState state) in items)
			{
				if (IsMsiLifecycleBlocked(state))
				{
					result = false;
					continue;
				}
				if (state.Current == null && state.ToolOwnedIntegration == null && state.InvalidToolOwnedState == null
					&& state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync)
				{
					TaskCompletionSource? completion = TryBeginToolCleanup(id);
					if (completion == null)
					{
						result = false;
						continue;
					}
					try
					{
						using IDisposable? mutation = ToolLaunchLease.TryAcquireMutation(LaunchDataDirectory, id.ToString());
						lock (_workerThreadLockObject)
						{
							if (mutation == null || (_items.TryGetValue(id, out Item? item)
								&& (item._deploymentTask is { IsCompleted: false } || item._state.Current != null
									|| item._state.Pending is { Failed: false } || item._state.SaveRecovery != null
									|| item._state.ToolOwnedIntegration != null || item._state.InvalidToolOwnedState != null
									|| item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync || IsMsiLifecycleBlocked(item._state))))
							{
								result = false;
								continue;
							}
						}
						_removeLaunchRegistration(id.ToString());
					}
					catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException or InvalidDataException or TimeoutException)
					{
						_logger.LogWarning(exception, "Unable to remove launch registrations for {ToolId}", id);
						result = false;
					}
					finally
					{
						EndToolCleanup(id, completion);
					}
				}
			}

			HashSet<string> roots = new HashSet<string>(ProjectContextPath.Comparer) { _toolsDir.FullName };
			string? configuredRoot = _generalSettings?.Current.ManagedToolsRoot;
			if (!String.IsNullOrWhiteSpace(configuredRoot) && ManagedToolStorage.TryNormalizeRoot(configuredRoot, out string normalizedGlobalRoot, out string? _))
			{
				roots.Add(normalizedGlobalRoot);
			}
			foreach ((ToolId _, ItemState state) in items)
			{
				if (state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
					&& !String.IsNullOrWhiteSpace(state.ManagedToolsRoot)
					&& ManagedToolStorage.TryNormalizeRoot(state.ManagedToolsRoot, out string normalizedRoot, out string? _))
				{
					roots.Add(normalizedRoot);
				}
			}

			foreach (string root in roots)
			{
				ManagedToolRootStatus rootStatus = _managedToolRootProbe(root);
				if (rootStatus.Availability == ManagedToolRootAvailability.Inaccessible)
				{
					result = false;
					continue;
				}
				if (rootStatus.Availability != ManagedToolRootAvailability.Available || rootStatus.NormalizedRoot == null)
				{
					continue;
				}

				foreach ((ToolId id, ItemState state) in items)
				{
					if (IsMsiLifecycleBlocked(state))
					{
						result = false;
						continue;
					}
					if (state.ToolOwnedIntegration != null || state.InvalidToolOwnedState != null || state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
					{
						// Leave UGS installations and legacy synthetic folders untouched.
						continue;
					}
					string retainedRoot = String.IsNullOrWhiteSpace(state.ManagedToolsRoot) ? _toolsDir.FullName : state.ManagedToolsRoot;
					if (ManagedToolStorage.TryNormalizeRoot(retainedRoot, out string normalizedRetainedRoot, out string? _)
						&& ManagedToolStorage.IsSamePath(normalizedRetainedRoot, rootStatus.NormalizedRoot))
					{
						TaskCompletionSource? completion = TryBeginToolCleanup(id);
						if (completion == null)
						{
							result = false;
							continue;
						}
						try
						{
							result &= CleanupKnownToolDirectory(rootStatus.NormalizedRoot, id, requireMarker: true);
						}
						catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
						{
							_logger.LogWarning(exception, "Unable to clean managed tool {ToolId} in {ManagedToolsRoot}", id, rootStatus.NormalizedRoot);
							result = false;
						}
						finally
						{
							EndToolCleanup(id, completion);
						}
					}
				}
			}
			return result;
		}

		bool CleanupKnownToolDirectory(string root, ToolId toolId, bool requireMarker)
		{
			using IDisposable? mutation = ToolLaunchLease.TryAcquireMutation(LaunchDataDirectory, toolId.ToString());
			if (mutation == null)
			{
				return false;
			}
			lock (_workerThreadLockObject)
			{
				if (_items.TryGetValue(toolId, out Item? item))
				{
					if (item._deploymentTask is { IsCompleted: false })
					{
						return false;
					}
				}
			}
			string toolPath = ManagedToolStorage.GetToolDirectory(root, toolId).FullName;
			if (_managedToolPathProbe(toolPath) == ManagedToolRootAvailability.Missing)
			{
				return true;
			}
			if (_managedToolPathProbe(toolPath) != ManagedToolRootAvailability.Available || ManagedToolStorage.IsReparsePoint(toolPath))
			{
				return false;
			}
			if (requireMarker && !ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _))
			{
				return true;
			}

			List<DirectoryInfo> deletedDirectories = new List<DirectoryInfo>();
			try
			{
				List<DirectoryInfo> deploymentDirectories = new DirectoryInfo(toolPath).EnumerateDirectories().ToList();
				foreach (DirectoryInfo deploymentDirectory in deploymentDirectories.Where(directory => directory.Name.EndsWith(".dead", StringComparison.OrdinalIgnoreCase)))
				{
					if (!requireMarker && !ManagedToolStorage.IsCanonicalDeploymentDirectoryName(deploymentDirectory.Name))
					{
						continue;
					}
					if (!ManagedToolStorage.TryValidateDirectoryTree(deploymentDirectory.FullName, out string? _))
					{
						return false;
					}
					if (!ForceDeleteDir(deploymentDirectory))
					{
						return false;
					}
				}
				lock (_workerThreadLockObject)
				{
					if (!_items.TryGetValue(toolId, out Item? item))
					{
						return true;
					}
					// A queued successor can replace Pending while its predecessor still owns these files.
					if (item._deploymentTask is { IsCompleted: false })
					{
						return false;
					}
					ItemState liveState = item._state;
					string retainedRoot = String.IsNullOrWhiteSpace(liveState.ManagedToolsRoot) ? _toolsDir.FullName : liveState.ManagedToolsRoot;
					if (!ManagedToolStorage.TryNormalizeRoot(retainedRoot, out string normalizedRetainedRoot, out string? _)
						|| !ManagedToolStorage.IsSamePath(normalizedRetainedRoot, root))
					{
						return true;
					}

					foreach (DirectoryInfo deploymentDirectory in deploymentDirectories.Where(directory => !directory.Name.EndsWith(".dead", StringComparison.OrdinalIgnoreCase)))
					{
						if (!requireMarker && !ManagedToolStorage.IsCanonicalDeploymentDirectoryName(deploymentDirectory.Name))
						{
							continue;
						}
						if (!ManagedToolStorage.TryValidateDirectoryTree(deploymentDirectory.FullName, out string? _))
						{
							return false;
						}
						bool isCurrent = liveState.Current != null && String.Equals(deploymentDirectory.Name, liveState.Current.Id.ToString(), StringComparison.Ordinal);
						bool isActivePending = liveState.Pending is { Failed: false, Deployment: not null }
							&& (String.Equals(deploymentDirectory.Name, liveState.Pending.Deployment.Id.ToString(), StringComparison.Ordinal)
								|| deploymentDirectory.Name.StartsWith($".{liveState.Pending.Deployment.Id}.staging-", StringComparison.Ordinal));
						bool isActiveMsiIntent = liveState.MsiLifecycleIntent is MsiLifecycleIntent intent
							&& ManagedToolStorage.TryNormalizeRoot(intent.ManagedStagingRoot, out string normalizedIntentRoot, out string? _)
							&& ManagedToolStorage.IsSamePath(normalizedIntentRoot, root)
							&& String.Equals(deploymentDirectory.Name, intent.DeploymentId.ToString(), StringComparison.Ordinal);
						if (isCurrent || isActivePending || isActiveMsiIntent)
						{
							continue;
						}
						string deadPath = deploymentDirectory.FullName + ".dead";
						if (!TryRenameDir(deploymentDirectory, deadPath))
						{
							return false;
						}
						deletedDirectories.Add(new DirectoryInfo(deadPath));
					}
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Unable to enumerate managed tool directory {ToolDirectory}", toolPath);
				return false;
			}

			bool result = true;
			foreach (DirectoryInfo directory in deletedDirectories)
			{
				result &= ForceDeleteDir(directory);
			}
			bool removeEmptyToolDirectory = false;
			if (result && requireMarker)
			{
				lock (_workerThreadLockObject)
				{
					if (!_items.TryGetValue(toolId, out Item? item))
					{
						return true;
					}
					ItemState liveState = item._state;
					string retainedRoot = String.IsNullOrWhiteSpace(liveState.ManagedToolsRoot) ? _toolsDir.FullName : liveState.ManagedToolsRoot;
					if (liveState.Current != null
						|| liveState.Pending is { Failed: false }
						|| !ManagedToolStorage.TryNormalizeRoot(retainedRoot, out string normalizedRetainedRoot, out string? _)
						|| !ManagedToolStorage.IsSamePath(normalizedRetainedRoot, root)
						|| !ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _))
					{
						return result;
					}

					try
					{
						removeEmptyToolDirectory = IsMarkerOnlyOwnedToolDirectory(root, toolId, toolPath);
					}
					catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
					{
						_logger.LogWarning(ex, "Unable to remove empty managed tool directory {ToolDirectory}", toolPath);
						return false;
					}
				}
			}
			if (removeEmptyToolDirectory)
			{
				try
				{
					if (IsMarkerOnlyOwnedToolDirectory(root, toolId, toolPath))
					{
						File.Delete(Path.Combine(toolPath, ManagedToolStorage.MarkerFileName));
						result &= TryDeleteDir(new DirectoryInfo(toolPath));
					}
				}
				catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to remove empty managed tool directory {ToolDirectory}", toolPath);
					return false;
				}
			}
			return result;
		}

		static bool IsMarkerOnlyOwnedToolDirectory(string root, ToolId toolId, string toolPath)
		{
			if (!ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _))
			{
				return false;
			}
			FileSystemInfo[] entries = new DirectoryInfo(toolPath).EnumerateFileSystemInfos().ToArray();
			return entries.Length == 1 && String.Equals(entries[0].Name, ManagedToolStorage.MarkerFileName, StringComparison.Ordinal);
		}

		void CleanupOrphanedStagingDirectories(IEnumerable<string?> managedRoots, IReadOnlySet<ToolId> externalToolIds)
		{
			HashSet<string> roots = new HashSet<string>(ProjectContextPath.Comparer) { _toolsDir.FullName };
			string? configuredRoot = _generalSettings?.Current.ManagedToolsRoot;
			if (!String.IsNullOrWhiteSpace(configuredRoot) && ManagedToolStorage.TryNormalizeRoot(configuredRoot, out string normalizedConfiguredRoot, out string? _))
			{
				roots.Add(normalizedConfiguredRoot);
			}
			foreach (string? managedRoot in managedRoots)
			{
				if (!String.IsNullOrWhiteSpace(managedRoot) && ManagedToolStorage.TryNormalizeRoot(managedRoot, out string normalizedManagedRoot, out string? _))
				{
					roots.Add(normalizedManagedRoot);
				}
			}

			foreach (string root in roots)
			{
				DirectoryInfo toolsDirectory = new DirectoryInfo(root);
				if (!toolsDirectory.Exists || !ManagedToolStorage.TryValidateDirectoryTree(root, out string? _))
				{
					continue;
				}

				try
				{
					foreach (DirectoryInfo toolDirectory in toolsDirectory.EnumerateDirectories())
					{
						if (externalToolIds.Any(id => String.Equals(id.ToString(), toolDirectory.Name, StringComparison.OrdinalIgnoreCase)))
						{
							continue;
						}
						if (ManagedToolStorage.IsReparsePoint(toolDirectory.FullName))
						{
							continue;
						}
						if (!ManagedToolStorage.IsSamePath(root, _toolsDir.FullName))
						{
							ToolId toolId;
							try
							{
								toolId = new ToolId(toolDirectory.Name);
							}
							catch (ArgumentException)
							{
								continue;
							}
							if (!ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _))
							{
								continue;
							}
						}
						foreach (DirectoryInfo stagingDirectory in toolDirectory.EnumerateDirectories())
						{
							if (!ManagedToolStorage.TryValidateDirectoryTree(stagingDirectory.FullName, out string? _))
							{
								continue;
							}
							string name = stagingDirectory.Name;
							int marker = name.IndexOf(".staging-", StringComparison.Ordinal);
							if (name.StartsWith(".", StringComparison.Ordinal)
								&& marker > 1
								&& marker == 25
								&& BinaryId.TryParse(name[1..marker], out _)
								&& Guid.TryParseExact(name[(marker + 9)..], "N", out _))
							{
								string deadDirectory = $"{stagingDirectory.FullName}.{Guid.NewGuid():N}.dead";
								if (TryRenameDir(stagingDirectory, deadDirectory))
								{
									ForceDeleteDir(new DirectoryInfo(deadDirectory));
								}
							}
						}
					}
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to enumerate orphaned staging directories: {Message}", ex.Message);
				}
			}
		}

		bool TryRenameDir(DirectoryInfo dirInfo, string newName)
		{
			try
			{
				dirInfo.MoveTo(newName);
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to rename directory {DirName}: {Message}", dirInfo.FullName, ex.Message);
				return false;
			}
		}

		bool ForceDeleteDir(DirectoryInfo dirInfo)
		{
			try
			{
				FileUtils.ForceDeleteDirectory(dirInfo);
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to delete directory {DirName}: {Message}", dirInfo.FullName, ex.Message);
				return false;
			}
		}

		bool TryDeleteDir(DirectoryInfo dirInfo)
		{
			try
			{
				dirInfo.Delete(false);
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to delete directory {DirName}: {Message}", dirInfo.FullName, ex.Message);
				return false;
			}
		}

		#endregion
	}
}
