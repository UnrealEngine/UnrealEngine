// Copyright Epic Games, Inc. All Rights Reserved.

using System.Web;
using EpicGames.Horde.Jobs;
using HordeCommon.Rpc.Messages;
using HordeServer.Agents;
using HordeServer.Jobs;
using HordeServer.Streams;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace HordeServer.VersionControl.Lore
{
	/// <summary>
	/// Workspace message enricher that populates Lore-specific credentials.
	/// This bridges the gap between the VCS-agnostic public code and Lore-specific configuration.
	/// </summary>
	public class LoreWorkspaceEnricher : IWorkspaceMessageEnricher
	{
		private readonly ILoreWorkspaceService _loreWorkspaceService;
		private readonly LoreService _loreService;
		private readonly IOptionsMonitor<LoreConfig> _config;
		private readonly IOptionsMonitor<BuildConfig> _buildConfig;
		private readonly ILogger<LoreWorkspaceEnricher> _logger;

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreWorkspaceEnricher(ILoreWorkspaceService loreWorkspaceService, LoreService loreService, IOptionsMonitor<LoreConfig> config, IOptionsMonitor<BuildConfig> buildConfig, ILogger<LoreWorkspaceEnricher> logger)
		{
			_loreWorkspaceService = loreWorkspaceService;
			_loreService = loreService;
			_config = config;
			_buildConfig = buildConfig;
			_logger = logger;
		}

		/// <inheritdoc/>
		public async Task EnrichAsync(RpcAgentWorkspace workspace, AgentWorkspaceInfo workspaceInfo, IAgent agent, IJob job, CancellationToken cancellationToken)
		{
			// Only enrich Lore workspaces
			if (!_loreWorkspaceService.IsLoreWorkspace(workspace))
			{
				return;
			}

			// For Lore workspaces, CommitId.Name contains the revision number or hash
			// For preflights, use PreflightCommitId (the preflight commit) instead of CommitId (the base commit)
			string? revisionIdentifier = job.PreflightCommitId?.Name ?? job.CommitId.Name;

			_logger.LogDebug("Enriching Lore workspace {Identifier} for agent {AgentId} with revision {RevisionId}",
				workspace.Identifier, agent.Id, revisionIdentifier);

			// Add the repository name to the Method query string so the agent materializer knows which repo to clone
			if (_buildConfig.CurrentValue.TryGetStream(job.StreamId, out StreamConfig? streamConfig) && !String.IsNullOrEmpty(streamConfig.RepositoryName))
			{
				UpdateMethodWithParam(workspace, "repository", streamConfig.RepositoryName);
			}

			// For preflights, resolve the branch from the commit hash and update the Method query string
			// Only do this if branch resolution is enabled in config
			// Branch resolution requires a 64-char hex hash; numeric revision numbers cannot be used directly
			// TODO: This branch resolution is limited - only works when commit is HEAD of a branch.
			// Future improvement: Accept branch name directly in dashboard UI.
			if (_config.CurrentValue.EnablePreflightBranchResolution && job.PreflightCommitId != null && !String.IsNullOrEmpty(revisionIdentifier))
			{
				// Skip branch resolution for numeric revision numbers - it requires a 64-char hex hash
				if (revisionIdentifier.Length == 64 && revisionIdentifier.All(Char.IsAsciiHexDigit))
				{
					await ResolveAndSetPreflightBranchAsync(workspace, job, revisionIdentifier, cancellationToken);
				}
				else
				{
					_logger.LogDebug("Skipping branch resolution for numeric preflight revision {RevisionId} - branch resolution requires a commit hash", revisionIdentifier);
				}
			}

			// Populate Lore credentials and revision identifier from LoreConfig
			_loreWorkspaceService.PopulateLoreCredentials(workspace, revisionIdentifier);
		}

		/// <summary>
		/// Resolves the branch for a preflight commit and updates the workspace Method query string.
		/// </summary>
		private async Task ResolveAndSetPreflightBranchAsync(RpcAgentWorkspace workspace, IJob job, string commitHash, CancellationToken cancellationToken)
		{
			try
			{
				// Get repository name from stream config
				if (!_buildConfig.CurrentValue.TryGetStream(job.StreamId, out StreamConfig? streamConfig))
				{
					_logger.LogWarning("Stream {StreamId} not found for preflight branch resolution", job.StreamId);
					return;
				}

				if (String.IsNullOrEmpty(streamConfig.RepositoryName))
				{
					_logger.LogWarning("Stream {StreamId} does not have a RepositoryName configured", job.StreamId);
					return;
				}

				string? branchName = await _loreService.ResolvePreflightBranchAsync(streamConfig.RepositoryName, commitHash, cancellationToken);

				if (branchName != null)
				{
					_logger.LogInformation("Resolved preflight commit {CommitHash} to branch {BranchName}",
						commitHash.Substring(0, Math.Min(12, commitHash.Length)), branchName);

					// Update the Method query string to include the resolved branch
					// This will be parsed by LoreMaterializer.FromMethodString() on the agent
					UpdateMethodWithParam(workspace, "branch", branchName);
				}
				else
				{
					// TODO: This is expected to fail when commit is not HEAD of any branch.
					// When we add "accept branch name in UI", this warning should become an error for hash-only inputs.
					_logger.LogWarning(
						"Could not resolve branch for preflight commit {CommitHash}. " +
						"This may fail at sync time if the commit is not on the configured branch. " +
						"Consider specifying the branch directly in the dashboard.",
						commitHash.Substring(0, Math.Min(12, commitHash.Length)));
				}
			}
			catch (Exception ex)
			{
				// Log but don't fail - let the agent try to sync anyway
				// The sync may still succeed if the commit happens to be on the default branch
				_logger.LogWarning(ex, "Failed to resolve branch for preflight commit {CommitHash}",
					commitHash.Substring(0, Math.Min(12, commitHash.Length)));
			}
		}

		/// <summary>
		/// Updates a parameter in the workspace Method query string.
		/// </summary>
		private static void UpdateMethodWithParam(RpcAgentWorkspace workspace, string key, string value)
		{
			System.Collections.Specialized.NameValueCollection queryParams = HttpUtility.ParseQueryString(workspace.Method ?? String.Empty);
			queryParams[key] = value;
			workspace.Method = queryParams.ToString();
		}
	}
}
