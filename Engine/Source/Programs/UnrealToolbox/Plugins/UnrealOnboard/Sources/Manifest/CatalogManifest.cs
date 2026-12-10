// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json.Serialization;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A deserialized Perforce catalog manifest: a thin, author-controlled index (D-PCM-1) of package entries under an
/// optional top-level <paramref name="Label"/>. It references each package's ticket via <see cref="PackageEntry.Source"/>;
/// it holds no ticket payloads and no package-specific data (D-PCM-7).
/// </summary>
sealed record CatalogManifest(string ManifestVersion, string? Label, IReadOnlyList<PackageEntry> Packages);

/// <summary>
/// One package index entry: generic display metadata plus a type-discriminated <see cref="Source"/> locating its
/// ticket. <paramref name="Image"/> is an optional depot path to the entry's hero art. Package-specifics (stream,
/// builtbytes) are absent — they come from the pass at hydrate, not the manifest (D-PCM-7).
/// </summary>
sealed record PackageEntry(string Id, string Label, string? Description, bool Featured, string? Image, PackageSource Source);

/// <summary>
/// Where a package's ticket is fetched from — a type-discriminated union keyed on <c>type</c> (D-PCM-3), extensible
/// to future kinds (Horde, HTTP). The <c>type</c> value is matched exact-case (<c>"perforce"</c>); an entry with an
/// unknown or mis-cased <c>type</c> is skipped at load, not fatal (REQ-PCM-4).
/// </summary>
[JsonPolymorphic(TypeDiscriminatorPropertyName = "type")]
[JsonDerivedType(typeof(PerforcePackageSource), "perforce")]
abstract record PackageSource;

/// <summary>A Perforce source: <paramref name="Path"/> is the depot path to the pre-authored ticket JSON.</summary>
sealed record PerforcePackageSource(string Path) : PackageSource;
