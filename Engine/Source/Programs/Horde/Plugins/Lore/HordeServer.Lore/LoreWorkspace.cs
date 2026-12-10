// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeCommon.Rpc.Messages;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;

namespace HordeServer.VersionControl.Lore
{
	/// <summary>
	/// Service for handling Lore workspace credential population
	/// </summary>
	public interface ILoreWorkspaceService
	{
		/// <summary>
		/// Checks if the given workspace uses Lore
		/// </summary>
		/// <param name="workspace">The workspace to check</param>
		/// <returns>True if the workspace uses Lore</returns>
		bool IsLoreWorkspace(RpcAgentWorkspace workspace);

		/// <summary>
		/// Populates Lore-specific credentials on a workspace message.
		/// This should be called after the workspace is created but before it's sent to the agent.
		/// </summary>
		/// <param name="workspace">The workspace message to enrich</param>
		/// <param name="revisionHash">The Lore revision hash to sync to</param>
		void PopulateLoreCredentials(RpcAgentWorkspace workspace, string? revisionHash = null);
	}

	/// <summary>
	/// Implementation of <see cref="ILoreWorkspaceService"/>
	/// </summary>
	public class LoreWorkspaceService : ILoreWorkspaceService
	{
		private readonly IOptionsMonitor<LoreConfig> _config;
		private readonly IOptionsMonitor<LoreServerConfig> _serverConfig;

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreWorkspaceService(IOptionsMonitor<LoreConfig> config, IOptionsMonitor<LoreServerConfig> serverConfig)
		{
			_config = config;
			_serverConfig = serverConfig;
		}

		/// <inheritdoc/>
		public bool IsLoreWorkspace(RpcAgentWorkspace workspace)
		{
			// Check if the Method field contains "name=Lore" (case-insensitive)
			return !String.IsNullOrEmpty(workspace.Method) &&
				   workspace.Method.Contains("name=Lore", StringComparison.OrdinalIgnoreCase);
		}

		/// <inheritdoc/>
		public void PopulateLoreCredentials(RpcAgentWorkspace workspace, string? revisionHash = null)
		{
			LoreConfig config = _config.CurrentValue;

			// Override the server URL and credentials with Lore-specific values
			// ServerAndPort = Lore server URL (analogous to Perforce server)
			// Ticket = API key for authentication (analogous to Perforce ticket)
			if (!String.IsNullOrEmpty(config.Address))
			{
				workspace.ServerAndPort = config.Address;
			}

			if (!String.IsNullOrEmpty(_serverConfig.CurrentValue.ApiKey))
			{
				workspace.Ticket = _serverConfig.CurrentValue.ApiKey;
			}

			// Set the revision hash if provided
			if (!String.IsNullOrEmpty(revisionHash))
			{
				workspace.RevisionHash = revisionHash;
			}
		}
	}

	/// <summary>
	/// Extension methods for Lore workspace handling
	/// </summary>
	public static class LoreWorkspaceExtensions
	{
		/// <summary>
		/// Adds Lore workspace services to the service collection
		/// </summary>
		public static IServiceCollection AddLoreWorkspaceServices(this IServiceCollection services)
		{
			services.AddSingleton<ILoreWorkspaceService, LoreWorkspaceService>();
			return services;
		}
	}
}
