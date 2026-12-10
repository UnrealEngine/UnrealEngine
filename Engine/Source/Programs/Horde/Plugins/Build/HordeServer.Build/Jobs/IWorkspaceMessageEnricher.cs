// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Jobs;
using HordeCommon.Rpc.Messages;
using HordeServer.Agents;

namespace HordeServer.Jobs
{
	/// <summary>
	/// Interface for enriching workspace messages before they are sent to agents.
	/// Plugins can implement this to modify workspace credentials, add custom fields, etc.
	/// </summary>
	public interface IWorkspaceMessageEnricher
	{
		/// <summary>
		/// Enriches a workspace message before it's sent to an agent.
		/// Called after the base workspace message is created but before it's assigned to a task.
		/// </summary>
		/// <param name="workspace">The workspace message to enrich</param>
		/// <param name="workspaceInfo">The workspace configuration info</param>
		/// <param name="agent">The agent that will receive this workspace</param>
		/// <param name="job">The job being executed (provides access to commit info for VCS-specific enrichment)</param>
		/// <param name="forAutoSdk">Whether this is the AutoSDK workspace. AutoSDK inherits the main
		/// workspace's Method (so the driver picks a compatible materializer family) but always
		/// materializes from Perforce, so VCS-specific enrichers should typically skip it.</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <returns>Task that completes when enrichment is done</returns>
		Task EnrichAsync(RpcAgentWorkspace workspace, AgentWorkspaceInfo workspaceInfo, IAgent agent, IJob job, bool forAutoSdk, CancellationToken cancellationToken);

		/// <summary>
		/// Enriches a workspace message for a conform task, which has no associated job.
		/// IMPORTANT: implementations must only set fields that <see cref="AgentWorkspaceInfo(RpcAgentWorkspace)"/>
		/// ignores (e.g. ServerAndPort, Ticket, RevisionHash) - the conform loop converges by
		/// set-comparing reconstructed workspaces against the configured ones, and mutating a
		/// compared field (such as Method) makes the conform retry forever.
		/// IMPORTANT: callers must enrich only after every message for the agent has been added.
		/// ServerAndPort is ignored by the reconstruction but not by
		/// TryAddWorkspaceMessageAsync, which reuses the first same-cluster message's ServerAndPort
		/// to keep an agent on one server; a rewritten address on an already-added message therefore
		/// leaks into every workspace added after it in that cluster.
		/// </summary>
		/// <param name="workspace">The workspace message to enrich</param>
		/// <param name="agent">The agent that will receive this workspace</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <returns>Task that completes when enrichment is done</returns>
		Task EnrichConformWorkspaceAsync(RpcAgentWorkspace workspace, IAgent agent, CancellationToken cancellationToken) => Task.CompletedTask;

		/// <summary>
		/// Names the driver assembly a conform lease needs to conform this workspace, or null when
		/// the default JobDriver can handle it. Used to populate ConformTask.DriverName.
		/// </summary>
		/// <param name="workspace">The workspace message to inspect</param>
		string? GetConformDriverName(RpcAgentWorkspace workspace) => null;
	}
}
