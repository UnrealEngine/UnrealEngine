// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Turns a raw package payload (e.g. boarding-pass JSON) into the plugin's model — a capability separate from
/// <i>transport</i> (where the bytes come from). One implementation per package schema, selected by first-match: a
/// transport source asks each parser, in order, and takes the first non-null result; a payload no parser
/// recognizes yields null and is skipped. Each method parses the payload <b>once</b> and builds only what its
/// caller needs — the catalog entry for listing, the package for running — so neither half is built and discarded.
/// </summary>
interface IPackageParser
{
	/// <summary>The catalog entry for this payload, or null if this parser does not recognize it.</summary>
	CatalogEntry? TryParseEntry(string identifier, PackageRef reference, string rawJson);

	/// <summary>The resolved package for this payload, or null if this parser does not recognize it.</summary>
	TravelPackage? TryParsePackage(string identifier, string rawJson);
}
