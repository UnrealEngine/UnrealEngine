// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The plugin's persisted store (its own <c>UnrealOnboard.json</c> under the app data dir). Holds source
/// config (<see cref="P4ManifestPaths"/>) and the user state that augments the static catalog — which passes
/// are <see cref="Favorites"/> and the Discover section collapse state — so all of it survives a restart.
/// </summary>
sealed class UnrealOnboardSettings
{
	/// <summary>
	/// The depot paths of the Perforce catalog manifests the P4 source loads (D-PCM-1). Each is loaded
	/// independently. Unset is an empty list — never a placeholder path (REQ-PCM-NF-3).
	/// </summary>
	public List<string> P4ManifestPaths { get; set; } = new List<string>();

	/// <summary>
	/// The deploy action's Horde tool id — a visible, editable default (D-STM-2, OQ-LC-1). Platform/variant is baked
	/// into the id (Horde has no separate variant axis), so this is the whole tool identity.
	/// </summary>
	public string DeployToolId { get; set; } = "deploy-tool-windows";

	/// <summary>
	/// The pinned Horde deployment id for the deploy tool, or <c>null</c> for <b>latest</b> (the default). Unset is
	/// modeled as null — never an empty string (REQ-STM-NF-2).
	/// </summary>
	public string? DeployToolPinnedDeploymentId { get; set; }

	/// <summary>Identifiers the user has favorited.</summary>
	public List<string> Favorites { get; set; } = new List<string>();

	/// <summary>Whether the Discover "Featured" / "Favorites" accordions are expanded.</summary>
	public bool DiscoverFeaturedExpanded { get; set; } = true;
	public bool DiscoverFavoritesExpanded { get; set; } = true;
}
