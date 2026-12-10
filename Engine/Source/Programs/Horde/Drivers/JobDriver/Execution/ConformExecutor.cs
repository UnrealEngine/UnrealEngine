// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Leases;
using JobDriver.Utility;
using Horde.Common.Rpc;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace JobDriver.Execution
{
	class ConformExecutor
	{
		readonly IHordeClient _hordeClient;
		readonly DirectoryReference _workingDir;
		readonly AgentId _agentId;
		readonly LeaseId _leaseId;
		readonly IEnumerable<IWorkspaceMaterializerFactory> _materializerFactories;
		readonly ConformTask _conformTask;
		readonly DriverSettings _driverSettings;
		readonly Tracer _tracer;
		readonly ILogger _logger;

		public ConformExecutor(IHordeClient hordeClient, IEnumerable<IWorkspaceMaterializerFactory> materializerFactories,
			DirectoryReference workingDir, AgentId agentId, LeaseId leaseId, ConformTask conformTask, DriverSettings driverSettings, Tracer tracer, ILogger logger)
		{
			_hordeClient = hordeClient;
			_workingDir = workingDir;
			_agentId = agentId;
			_leaseId = leaseId;
			_materializerFactories = materializerFactories;
			_conformTask = conformTask;
			_driverSettings = driverSettings;
			_tracer = tracer;
			_logger = logger;
		}

		public async Task ExecuteAsync(CancellationToken cancellationToken)
		{
			try
			{
				await ExecuteInternalAsync(cancellationToken);
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Unhandled exception while running conform: {Message}", ex.Message);
				throw;
			}
		}

		/// <summary>
		/// True when the workspace names no materializer in its Method (or names ManagedWorkspace
		/// explicitly), in which case it conforms through the ManagedWorkspace path.
		/// </summary>
		internal static bool IsManagedWorkspace(string method)
		{
			string? name = PerforceExecutor.GetMaterializerName(method);
			return name == null || String.Equals(name, ManagedWorkspaceMaterializer.TypeName, StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Offers each directory under the working directory that no workspace claims to every
		/// <see cref="IOrphanedWorkspaceHandler"/>, before conform deletes it. A directory holding
		/// <see cref="IOrphanedWorkspaceHandler.GuardFileName"/> that no handler released is kept, since
		/// the driver that can release it may not be the one running this conform.
		/// </summary>
		/// <returns>Directories conform must leave in place</returns>
		internal static async Task<List<DirectoryReference>> ReleaseOrphanedDirectoriesAsync(IEnumerable<IWorkspaceMaterializerFactory> factories, DirectoryReference workingDir, IReadOnlyCollection<DirectoryReference> workspaceDirs, ILogger logger, CancellationToken cancellationToken)
		{
			List<DirectoryReference> keepDirs = [];
			if (!DirectoryReference.Exists(workingDir))
			{
				return keepDirs;
			}

			List<IOrphanedWorkspaceHandler> handlers = factories.OfType<IOrphanedWorkspaceHandler>().ToList();
			HashSet<DirectoryReference> claimedDirs = new HashSet<DirectoryReference>(workspaceDirs);
			foreach (DirectoryReference dir in DirectoryReference.EnumerateDirectories(workingDir))
			{
				if (claimedDirs.Contains(dir))
				{
					continue;
				}

				OrphanedDirectoryAction action = OrphanedDirectoryAction.NotHandled;
				foreach (IOrphanedWorkspaceHandler handler in handlers)
				{
					try
					{
						action = await handler.ReleaseOrphanedDirectoryAsync(dir, logger, cancellationToken);
					}
					catch (Exception ex) when (ex is not OperationCanceledException)
					{
						// Deleting what a handler could not inspect may be the unrecoverable outcome; keeping it is not
						logger.LogWarning(ex, "Keeping {Dir}: {Handler} failed to inspect it: {Message}", dir, handler.GetType().Name, ex.Message);
						action = OrphanedDirectoryAction.Keep;
					}
					if (action != OrphanedDirectoryAction.NotHandled)
					{
						break;
					}
				}

				FileReference guardFile = FileReference.Combine(dir, IOrphanedWorkspaceHandler.GuardFileName);
				if (action == OrphanedDirectoryAction.NotHandled && FileReference.Exists(guardFile))
				{
					// Keep what the guard file names and reclaim the rest of the directory
					List<string> guardedEntries = ReadGuardedEntries(guardFile, logger);
					logger.LogWarning("Keeping {Entries} in {Dir}: it holds a resource an ordinary delete cannot release (see {GuardFile}), and no materializer loaded by this driver released it. A conform run by the driver that created it releases it.",
						guardedEntries.Count > 0 ? String.Join(", ", guardedEntries) : "everything", dir, IOrphanedWorkspaceHandler.GuardFileName);
					if (guardedEntries.Count > 0)
					{
						DeleteUnguardedEntries(dir, guardedEntries, logger);
					}
					action = OrphanedDirectoryAction.Keep;
				}

				if (action == OrphanedDirectoryAction.Keep)
				{
					keepDirs.Add(dir);
				}
			}
			return keepDirs;
		}

		/// <summary>
		/// Reads the entry names a guard file lists: one per line, '#' starts a comment. Names with a path
		/// separator or naming a parent are ignored, so a guard can only protect its own directory's entries.
		/// </summary>
		internal static List<string> ReadGuardedEntries(FileReference guardFile, ILogger logger)
		{
			List<string> entries = [];
			try
			{
				foreach (string line in FileReference.ReadAllLines(guardFile))
				{
					string name = line.Trim();
					if (name.Length == 0 || name.StartsWith('#'))
					{
						continue;
					}
					if (name is "." or ".." || name.IndexOfAny(['/', '\\']) >= 0)
					{
						logger.LogWarning("Ignoring entry '{Entry}' in {GuardFile}: it must name an entry of the guard file's own directory", name, guardFile);
						continue;
					}
					entries.Add(name);
				}
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				// Unreadable: protect the whole directory
				logger.LogWarning(ex, "Could not read {GuardFile}; keeping its whole directory: {Message}", guardFile, ex.Message);
				entries.Clear();
			}
			return entries;
		}

		/// <summary>
		/// Deletes every entry of an orphaned directory except the guard file and the entries it names.
		/// Best effort: an entry that cannot be deleted is reported and left for the next conform.
		/// </summary>
		static void DeleteUnguardedEntries(DirectoryReference dir, List<string> guardedEntries, ILogger logger)
		{
			HashSet<string> keep = new HashSet<string>(guardedEntries, StringComparer.OrdinalIgnoreCase) { IOrphanedWorkspaceHandler.GuardFileName };
			foreach (FileSystemInfo entry in dir.ToDirectoryInfo().EnumerateFileSystemInfos())
			{
				if (keep.Contains(entry.Name))
				{
					continue;
				}
				try
				{
					if (entry is DirectoryInfo subDir)
					{
						FileUtils.ForceDeleteDirectory(new DirectoryReference(subDir), usePosixFallback: true, logger);
					}
					else
					{
						FileUtils.ForceDeleteFile(new FileReference((FileInfo)entry), usePosixFallback: true, logger);
					}
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or WrappedFileOrDirectoryException)
				{
					logger.LogWarning(ex, "Could not delete {Entry}: {Message}", entry.FullName, ex.Message);
				}
			}
		}

		async Task ExecuteInternalAsync(CancellationToken cancellationToken)
		{
			_logger.LogInformation("Conforming, lease {LeaseId}", _leaseId);
			await TerminateProcessHelper.TerminateProcessesAsync(TerminateCondition.BeforeConform, _workingDir, _driverSettings.ProcessesToTerminate, _logger, cancellationToken);

			bool removeUntrackedFiles = _conformTask.RemoveUntrackedFiles;
			IList<RpcAgentWorkspace> pendingWorkspaces = _conformTask.Workspaces;
			for (; ; )
			{
				bool isPerforceExecutor = _driverSettings.Executor.Equals(PerforceExecutor.Name, StringComparison.OrdinalIgnoreCase);
				bool isWorkspaceExecutor = _driverSettings.Executor.Equals(WorkspaceExecutor.Name, StringComparison.OrdinalIgnoreCase);

				// Dispatch strictly on the materializer named in each workspace's Method. Workspaces
				// naming no materializer (or the explicit ManagedWorkspace one) conform through the
				// ManagedWorkspace path; any other name resolves its IWorkspaceMaterializerFactory from
				// DI, so drivers registering extra factories (e.g. LoreDriver) conform their own
				// workspace types and an unknown name fails loudly instead of being conformed with p4.
				List<RpcAgentWorkspace> managedWorkspaces = pendingWorkspaces
					.Where(x => IsManagedWorkspace(x.Method))
					.ToList();

				List<RpcAgentWorkspace> materializerWorkspaces = pendingWorkspaces
					.Where(x => !IsManagedWorkspace(x.Method))
					.ToList();

				// Executors that never materialize a workspace (Local, Test) have nothing to conform
				bool isExecutorConformCompatible = isPerforceExecutor || isWorkspaceExecutor;

				if (managedWorkspaces.Count > 0 && materializerWorkspaces.Count > 0)
				{
					_logger.LogInformation("Agent contains a mix of workspace materializers");
				}

				foreach (RpcAgentWorkspace raw in managedWorkspaces)
				{
					_logger.LogInformation("ManagedWorkspace: Stream={Stream} Identifier={Identifier} Incremental={Incremental} Method={Method}",
						raw.Stream, raw.Identifier, raw.Incremental, raw.Method);
				}

				foreach (RpcAgentWorkspace raw in materializerWorkspaces)
				{
					_logger.LogInformation("Materializer '{Materializer}': Stream={Stream} Identifier={Identifier} Incremental={Incremental} Method={Method}",
						PerforceExecutor.GetMaterializerName(raw.Method), raw.Stream, raw.Identifier, raw.Incremental, raw.Method);
				}

				// Get the workspace metadata dirs to protect from deletion when running the MW-based vs materializer-based conform
				// This is cheating a bit since we infer the metadata dir without asking the implementations for it
				List<DirectoryReference> workspaceMetadataDirs = pendingWorkspaces
					.Select(x => DirectoryReference.Combine(_workingDir, x.Identifier)).ToList();

				// Run the conform task
				if (isExecutorConformCompatible && _driverSettings.PerforceExecutor.RunConform)
				{
					// Both conform paths delete every directory no workspace claims. Let factories whose
					// workspaces an ordinary delete cannot remove release them first, or keep them.
					workspaceMetadataDirs.AddRange(await ReleaseOrphanedDirectoriesAsync(_materializerFactories, _workingDir, workspaceMetadataDirs, _logger, cancellationToken));

					if (managedWorkspaces.Count > 0)
					{
						_logger.LogInformation("Conforming ManagedWorkspaces...");
						await PerforceExecutor.ConformAsync(_workingDir, managedWorkspaces, removeUntrackedFiles, workspaceMetadataDirs, _tracer, _logger, cancellationToken);
					}
					if (materializerWorkspaces.Count > 0)
					{
						_logger.LogInformation("Conforming materializer-based workspaces...");
						await PerforceExecutor.ConformMaterializersAsync(_materializerFactories, _workingDir, materializerWorkspaces, removeUntrackedFiles, workspaceMetadataDirs, _tracer, _logger, cancellationToken);
					}
				}
				else
				{
					_logger.LogInformation("Skipping conform. Executor={Executor} RunConform={RunConform}", _driverSettings.Executor, _driverSettings.PerforceExecutor.RunConform);
				}

				// Update the new set of workspaces
				RpcUpdateAgentWorkspacesRequest request = new RpcUpdateAgentWorkspacesRequest();
				request.AgentId = _agentId.ToString();
				request.Workspaces.AddRange(pendingWorkspaces);
				request.RemoveUntrackedFiles = removeUntrackedFiles;

				JobRpc.JobRpcClient hordeRpc = await _hordeClient.CreateGrpcClientAsync<JobRpc.JobRpcClient>(cancellationToken);

				RpcUpdateAgentWorkspacesResponse response = await hordeRpc.UpdateAgentWorkspacesAsync(request, cancellationToken: cancellationToken);
				if (!response.Retry)
				{
					_logger.LogInformation("Conform finished");
					break;
				}

				_logger.LogInformation("Pending workspaces have changed - running conform again...");
				pendingWorkspaces = response.PendingWorkspaces;
				removeUntrackedFiles = response.RemoveUntrackedFiles;
			}
		}
	}
}
