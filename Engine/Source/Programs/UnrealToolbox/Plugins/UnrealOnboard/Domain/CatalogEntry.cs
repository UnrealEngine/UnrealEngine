// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Lightweight, package-type-agnostic catalog entry returned by <see cref="ITravelPackageSource.ListAsync"/>.
/// Carries only generic display metadata; provider-specific dimensions (e.g. a Perforce stream) ride as generic
/// <see cref="Facets"/>, so the catalog renders, filters, and groups without knowing any package type. The full
/// pass is fetched only on resolve. Whether an entry is a user <i>favorite</i> is deliberately absent — that is
/// user state, not source data.
/// </summary>
/// <remarks>
/// <see cref="Presentation"/> and <see cref="Detail"/> are both nullable: a source that builds the card from a
/// parsed ticket supplies them at ingest (the File source), while a thin-index source lists them null and the card
/// renders a generic form until it is hydrated (the P4 source, D-PCM-7). <see cref="Image"/> is a manifest-list-time
/// reference to the card's hero art (scheme + locator), set by the P4 source; the File source and the parsers leave
/// it null.
/// </remarks>
record CatalogEntry(
	string Identifier,
	string Label,
	PackageRef Ref,
	IReadOnlyList<Facet> Facets,
	string Description,
	bool IsFeatured,
	PackagePresentation? Presentation,
	PackageDetail? Detail,
	PackageRef? Image = null);

/// <summary>A scheme-and-locator reference to a boarding pass location.</summary>
record PackageRef(string Scheme, string Locator);
