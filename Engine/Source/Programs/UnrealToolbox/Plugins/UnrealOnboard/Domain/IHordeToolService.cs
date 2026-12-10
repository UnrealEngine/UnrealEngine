// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Owns the sub-tool lifecycle: resolve a tool descriptor to a concrete Horde deployment, fetch and extract it when
/// absent, and reuse a committed deployment directory by deployment identity. This is the <b>single
/// <c>EpicGames.Horde</c> boundary</b> in the plugin (D-LC-7 / D-STM-3): no Horde types cross its surface. Callers
/// receive a <see cref="ResolvedTool"/> containing the extracted directory and descriptive version metadata.
/// </summary>
interface IHordeToolService
{
	/// <summary>Checks cached or remote availability without extracting a tool or prompting for sign-in.</summary>
	Task CheckAvailabilityAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
		=> Task.CompletedTask;

	/// <summary>Stops new service work and awaits pending provisioning and cache work.</summary>
	Task StopAsync() => Task.CompletedTask;

	/// <summary>
	/// Resolves <paramref name="toolId"/> to an on-disk tool directory: the pinned deployment when
	/// <paramref name="pinnedDeploymentId"/> is set, otherwise the latest deployment. Fetches and extracts the tool
	/// (atomically) when it is not already cached. Throws a typed failure (D-EH-1) when Horde is unavailable, the
	/// tool or deployment is missing, or extraction fails.
	/// </summary>
	Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct);

	/// <summary>
	/// Lists every cached tool version with its on-disk size, by scanning the cache directory (it does <b>not</b> query
	/// Horde). Half-extracted staging directories are excluded. Abandoned mid-reclaim directories are deleted best-effort
	/// during the scan.
	/// </summary>
	Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct);

	/// <summary>
	/// Reclaims a cached tool version, freeing its disk. Removal is atomic — move aside then delete — so a concurrent
	/// resolve never observes a half-deleted directory it would treat as a valid cache (REQ-STM-NF-4). A version a
	/// running journey is using is reclaimed like any other: that journey's next use of the directory fails with the
	/// process layer's missing-executable error (D-LC-9).
	/// </summary>
	Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct);
}

/// <summary>
/// A Horde tool provisioned on disk: the <see cref="ToolId"/> and resolved <see cref="DeploymentId"/> it came from, the
/// extracted tool <see cref="Directory"/> (the leg that runs it composes its own entry executable from this — the
/// tool's binary name is the leg's knowledge, not the generic service's), and the descriptive <see cref="Version"/>.
/// </summary>
record ResolvedTool(string ToolId, DirectoryReference Directory, string DeploymentId, string Version);
