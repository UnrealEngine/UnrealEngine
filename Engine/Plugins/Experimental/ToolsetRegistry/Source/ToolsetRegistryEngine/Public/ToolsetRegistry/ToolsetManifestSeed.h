// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "UObject/ObjectMacros.h"

#include "ToolsetManifestSeed.generated.h"

/**
 * Seed asset for cook-time toolset manifest generation.
 *
 * A plugin whose toolsets need to be available from cooked runtime ships ONE instance of this
 * class as a .uasset under its Content directory (convention: /<PluginName>/ToolsetManifestSeed).
 * The seed itself is empty -- it exists only so the cooker can attach
 * FToolsetManifestCookPackageSplitter to it. During cook, the splitter walks the plugin's script
 * modules for UToolsetDefinition subclasses and emits a UToolsetRegistryManifest as a generated
 * sibling package at /<PluginName>/ToolsetManifestSeed/_Generated_/ToolsetManifest.
 *
 * Editor-only toolset plugins that never load in a cooked runtime do NOT need a seed asset.
*
 * Not intended to be created through the Content Browser -- ToolsetRegistryEditor auto-creates
 * the asset (unsaved) in the correct location when a plugin registers cooked-runtime toolsets
 * without one. The developer then just needs to save + commit it. See
 * FToolsetRegistryEditorModule::StartupModule for the auto-create logic.
 */
UCLASS(MinimalAPI)
class UToolsetManifestSeed : public UDataAsset
{
	GENERATED_BODY()
};
