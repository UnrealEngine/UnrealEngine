// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetRegistryManifest.h"

class UObject;

namespace UE::ToolsetRegistry
{
	/// Bakes editor-only toolset metadata for the given plugin into a UToolsetRegistryManifest.
	///
	/// Walks the currently-registered toolsets, keeps those whose
	/// backing UClass lives in one of the plugin's script modules (i.e. /Script/<ModuleName>),
	/// and captures the JSON schema + the metadata atoms that don't survive cook
	/// (function/parameter tooltips, parameter defaults, WorldContext param overrides).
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

	/// Bakes a single UToolsetDefinition subclass into an FToolsetManifestEntry by walking its
	/// AICallable UFunctions and reading their metadata. Editor-only
	///
	/// Returns an empty entry (no Tools) if the class has no AICallable functions.
	FToolsetManifestEntry BakeEntryForToolsetClass(UClass* Class);

	/// Bakes a single UFunction into an FToolsetToolManifestEntry. Captures the per-function
	/// JSON schema and the per-parameter atoms (description, default value, world-context
	/// param name). Does NOT check AICallable; this exists so unit tests can construct
	/// FObjectFunctionToolCall around any UFunction, including ones on non-UToolsetDefinition
	/// fixtures.
	FToolsetToolManifestEntry BakeEntryForToolFunction(UFunction* Function);

	/// Bakes a manifest for the given plugin and saves it to a .uasset on disk.
	///
	/// Asset path is fixed by convention: /<PluginName>/Generated/ToolsetManifest. The plugin
	/// must have CanContainContent=true in its .uplugin so its content path is mounted.
	///
	/// Returns the saved manifest on success, nullptr on failure (plugin not found, content
	/// support disabled, no toolsets registered, or SavePackage error). Failures are logged.
	UToolsetRegistryManifest* SaveManifestForPlugin(FName PluginName);
}
