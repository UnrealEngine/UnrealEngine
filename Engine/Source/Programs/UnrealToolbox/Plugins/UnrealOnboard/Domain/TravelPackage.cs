// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A resolved travel package — the abstract unit a journey deploys. The base carries only the identity and the
/// raw payload the runner stages and a leg consumes (opaque to generic code); concrete package types add their
/// own typed fields and supply their own card/summary UX (resolved by type). A <see cref="BoardingPass"/> is the
/// Perforce kind.
/// </summary>
abstract record TravelPackage(string Identifier, string RawJson)
{
	/// <summary>
	/// The package's generic dimensions, mirroring <see cref="CatalogEntry.Facets"/> — the projection a concrete
	/// package type makes of its typed fields into provider-agnostic <see cref="Facet"/>s. Generic code (the journey
	/// record) reads these without knowing the package type.
	/// </summary>
	public abstract IReadOnlyList<Facet> Facets { get; }

	/// <summary>
	/// The legs this package declares — its own leg set, read as data. Generic code (selection, the runner) resolves
	/// each entry's <see cref="DeclaredLeg.Type"/> to a leg class and orders execution by its
	/// <see cref="DeclaredLeg.DependsOn"/>, without knowing the package type.
	/// </summary>
	public abstract IReadOnlyList<DeclaredLeg> Legs { get; }

	/// <summary>
	/// The package's own user-facing label, parsed from a dedicated field in the source payload; null when the source
	/// carries none. Never derived from <see cref="Identifier"/> or other fields — a display falls back to the
	/// identifier when this is null.
	/// </summary>
	public string? Label { get; init; }
}
