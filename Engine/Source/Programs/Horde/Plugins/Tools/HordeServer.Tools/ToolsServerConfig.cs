// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Horde.Tools;
using HordeServer.Plugins;
using HordeServer.Tools;

#pragma warning disable CA2227 // Change x to be read-only by removing the property setter

namespace HordeServer
{
	/// <summary>
	/// Server configuration for bundled tools
	/// </summary>
	public class ToolsServerConfig : PluginServerConfig
	{
		/// <summary>
		/// Tools bundled along with the server. Data for each tool can be produced using the 'bundle create' command, and should be stored in the Tools directory.
		/// </summary>
		public List<BundledToolConfig> BundledTools { get; set; } = new List<BundledToolConfig>();

		/// <summary>
		/// Whether to precompute a compressed tar archive blob for each tool deployment. Doing so lets downloads
		/// be served straight from the storage backend rather than being rebuilt for every request. Archives are
		/// built by a background service rather than as part of creating the deployment, and a new deployment is
		/// not published until its archive exists. New deployments are rejected while this is disabled.
		/// </summary>
		public bool EnablePrecomputedToolBlobs { get; set; } = true;

		/// <summary>
		/// Whether to precompute a zip archive for each tool deployment alongside the tar archive, and serve zip
		/// downloads (including agent upgrades through DownloadSoftware) from it. While enabled, a new deployment is
		/// not published until both archives exist. Disabling this is a kill switch: zip downloads are built on the
		/// fly for every request again, no zips are built, and deployments are published once their tar archive
		/// exists. Zips are only built while <see cref="EnablePrecomputedToolBlobs"/> is enabled too.
		/// </summary>
		public bool EnablePrecomputedToolZips { get; set; } = true;

		/// <summary>
		/// Number of worker threads to use when compressing precomputed tool blobs. Zero compresses on the
		/// calling thread.
		/// </summary>
		public int PrecomputedToolBlobWorkers { get; set; }

		/// <summary>
		/// Number of precomputed tool blobs to build concurrently on a single server. Deployments are rare
		/// events, so the default of one keeps the CPU cost of compression bounded.
		/// </summary>
		public int PrecomputedToolBlobMaxConcurrency { get; set; } = 1;

		/// <summary>
		/// Attempts to get a bundled tool with the given id
		/// </summary>
		/// <param name="toolId">The tool id</param>
		/// <param name="bundledToolConfig">Configuration for the bundled tool</param>
		/// <returns>True if the tool was found</returns>
		public bool TryGetBundledTool(ToolId toolId, [NotNullWhen(true)] out BundledToolConfig? bundledToolConfig)
		{
			bundledToolConfig = BundledTools.FirstOrDefault(x => x.Id == toolId);
			return bundledToolConfig != null;
		}
	}
}
