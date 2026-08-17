// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetRegistryManifest.h"

class UObject;

#if WITH_EDITOR

namespace UE::ToolsetRegistry
{
	/// Bakes editor-only toolset metadata for the given plugin into a UToolsetRegistryManifest.
	///
	/// Walks the currently-registered toolsets, keeps those whose backing UClass lives in
	/// one of the plugin's script modules (i.e. /Script/<ModuleName>) or under the plugin's
	/// content mount (/<PluginName>/... -- covers Python-generated UClasses), and captures
	/// the JSON schema + the metadata atoms that don't survive cook (function/parameter
	/// tooltips, parameter defaults, WorldContext param overrides).
	///
	/// Only toolsets explicitly registered via UToolsetRegistry::RegisterToolsetClass at bake
	/// time are included; unregistered UToolsetDefinition subclasses (e.g. test fixtures that
	/// were never registered, abstract intermediates) are omitted, matching what the live
	/// editor exposes to MCP.
	///
	/// Returns nullptr when the plugin isn't found, the subsystem isn't available, or no
	/// matching toolsets are registered.
	UToolsetRegistryManifest* BakeManifestForPlugin(
		FName PluginName, UObject* Outer);

	/// Bakes (or returns cached) per-plugin manifest
	UToolsetRegistryManifest* GetOrBakeManifestForPlugin(FName PluginName);
}

#endif // WITH_EDITOR
