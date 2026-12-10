// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;

#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// Source-agnostic representation of a tool available from a marketplace.
	/// </summary>
	/// <param name="Id">Identifier for the tool</param>
	/// <param name="Name">Display name of the tool</param>
	/// <param name="Description">Description of the tool</param>
	/// <param name="MsiProductId">Optional MSI product ID for Windows installer detection</param>
	/// <param name="LatestDeployment">Latest available deployment, if any</param>
	/// <param name="Source">Provenance information indicating where this tool originates from</param>
	/// <param name="CurrentDeployment">If the tool is already installed externally, its current deployment info</param>
	/// <param name="DependencyIds">Tool IDs that this tool depends on</param>
	/// <param name="IconData">Optional icon data supplied by the marketplace for display before installation</param>
	/// <param name="ToolOwnedIntegration">Validated source-bound metadata, separate from application deployments</param>
	record class MarketplaceTool(ToolId Id, string Name, string Description, string? MsiProductId, MarketplaceToolDeployment? LatestDeployment, ToolSourceInfo? Source = null, CurrentToolDeploymentInfo? CurrentDeployment = null, IReadOnlyList<ToolId>? DependencyIds = null, byte[]? IconData = null, ToolOwnedIntegration? ToolOwnedIntegration = null)
	{
		public bool HasValidLifecycleContract => ToolOwnedIntegration == null
			? CurrentDeployment == null || ((CurrentDeployment.Config.LifecycleOwner == null || CurrentDeployment.Config.LifecycleOwner == "managed")
				&& CurrentDeployment.Config.ExternalInstallation == null)
			: ToolOwnedIntegration.ToolId == Id && Equals(ToolOwnedIntegration.Source, Source)
				&& MsiProductId == null && LatestDeployment == null && CurrentDeployment == null;
	}

	/// <summary>
	/// Source-agnostic representation of a tool deployment from a marketplace.
	/// </summary>
	/// <param name="Id">Identifier for this deployment</param>
	/// <param name="Version">Version string for this deployment</param>
	record class MarketplaceToolDeployment(ToolDeploymentId Id, string Version)
	{
		/// <summary>
		/// Whether this deployment came from persisted metadata and still needs a live marketplace refresh before install.
		/// </summary>
		public bool IsCached { get; init; }

		/// <summary>
		/// Optional exact match for an installed ID produced by an older identity scheme.
		/// A match preserves the installed folder while retaining this live deployment's download context.
		/// </summary>
		public Func<ToolDeploymentId, bool>? MatchesLegacyId { get; init; }

		/// <summary>
		/// Delegate that extracts the deployment content into the given directory.
		/// For Horde, this wraps <c>IToolDeployment.Content.ExtractAsync</c>.
		/// For other sources, this could copy files, checkout from git, etc.
		/// </summary>
		public required Func<DirectoryInfo, CancellationToken, Task> ExtractAsync { get; init; }

		/// <summary>
		/// Extraction from a verified source that also returns the SHA-256 hex of each extracted MSI, in the form
		/// <see cref="MsiPackageHashes"/> describes. Toolbox uses it in place of <see cref="ExtractAsync"/> and checks
		/// each MSI against its hash just before msiexec runs it. Toolbox refuses to run an MSI from a deployment without it.
		/// </summary>
		public Func<DirectoryInfo, CancellationToken, Task<IReadOnlyDictionary<string, string>>>? ExtractWithMsiHashesAsync { get; init; }

		// Marketplaces create new delegates on every poll, and delegates compare by reference.
		// Comparing them would make the catalog report every poll as a change to every tool.
		// Add each new data member to this comparison, or the catalog does not show changes to it.
		public virtual bool Equals(MarketplaceToolDeployment? other)
			=> other is not null
				&& EqualityContract == other.EqualityContract
				&& Id == other.Id
				&& String.Equals(Version, other.Version, StringComparison.Ordinal)
				&& IsCached == other.IsCached;

		public override int GetHashCode()
			=> HashCode.Combine(Id, Version, IsCached);
	}
}
