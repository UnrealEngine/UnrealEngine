// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// Interface for a source of tools that can be discovered and installed via the tool catalog.
	/// </summary>
	interface IToolMarketplace
	{
		/// <summary>
		/// Event fired when the marketplace state changes (e.g. connection settings updated).
		/// The tool catalog will re-poll when this fires.
		/// </summary>
		event Action? OnStateChanged;

		/// <summary>
		/// Whether this marketplace has enough local configuration to attempt tool discovery.
		/// </summary>
		bool IsConfigured { get; }

		/// <summary>
		/// Gets the list of tools available from this marketplace.
		/// The marketplace is responsible for its own platform filtering.
		/// </summary>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>List of tools available from this source</returns>
		Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken);
	}

	/// <summary>
	/// Optional marketplace signals for refresh completion and whether the returned inventory
	/// can safely prune cached entries missing from the returned list.
	/// </summary>
	interface IToolMarketplaceRefreshState
	{
		/// <summary>
		/// Whether the last successful refresh result was a complete source snapshot.
		/// </summary>
		bool LastRefreshWasAuthoritative { get; }

		/// <summary>
		/// Outcome of the last refresh, including version checks, independent of inventory pruning.
		/// Sources without a separate version check retain their existing snapshot-based result.
		/// </summary>
		ToolCatalogRefreshResult LastRefreshResult => LastRefreshWasAuthoritative ? ToolCatalogRefreshResult.Success : ToolCatalogRefreshResult.Failed;

		/// <summary>
		/// Failures that left some tools out of the last returned list while the rest of the source refreshed.
		/// A source with any entry here must not report the refresh as authoritative.
		/// </summary>
		IReadOnlyList<ToolMarketplaceException> LastRefreshPartialFailures => Array.Empty<ToolMarketplaceException>();
	}

	/// <summary>
	/// Optional sign-in for a marketplace that only lists its tools after the user signs in.
	/// </summary>
	interface IToolMarketplaceSignIn
	{
		/// <summary>
		/// Name shown in the catalog's sign-in prompt, usually the marketplace's display name.
		/// </summary>
		string SignInName { get; }

		/// <summary>
		/// Whether the last refresh returned no tools because the user is not signed in.
		/// </summary>
		bool IsSignInRequired { get; }

		/// <summary>
		/// Signs in interactively. The marketplace raises its state change afterwards, which refreshes the catalog.
		/// </summary>
		Task SignInAsync(CancellationToken cancellationToken);
	}

	/// <summary>
	/// Optional stable identity for a marketplace that owns one authoritative source.
	/// </summary>
	interface IToolMarketplaceSource
	{
		/// <summary>
		/// Source identity used to prune only this marketplace's omitted tools.
		/// </summary>
		ToolSourceInfo Source { get; }
	}

	/// <summary>Optional repair of an existing marketplace verification cache.</summary>
	interface IToolMarketplaceCacheRepair : IToolMarketplaceSource
	{
		/// <summary>Inspects when the checksum is null. Otherwise repairs only the confirmed saved state.</summary>
		Task<ToolCacheRepairResult> RepairCacheAsync(string toolId, string? expectedStateSha256, CancellationToken cancellationToken);
	}

	sealed record ToolCacheRepairResult(string State, string Message, string CacheIdentity, string? SavedStateSha256,
		bool CanRepair, bool RequiresUserApproval);
}
