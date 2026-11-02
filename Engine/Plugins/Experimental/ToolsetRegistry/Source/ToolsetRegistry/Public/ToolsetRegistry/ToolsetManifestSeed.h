// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "ToolsetManifestSeed.generated.h"

/**
 * Seed asset for cook-time toolset manifest generation.
 *
 * ToolsetRegistry ships the only instance, at /ToolsetRegistry/ToolsetManifestSeed. The seed itself
 * is empty -- it exists only so the cooker can attach FToolsetManifestCookPackageSplitter to it.
 * During cook, the splitter emits one UToolsetRegistryManifest per plugin that called
 * UToolsetRegistry::EnableCookedRuntimeSupport, at /ToolsetRegistry/ToolsetManifestSeed/_Generated_/<PluginName>.
 */
UCLASS(MinimalAPI)
class UToolsetManifestSeed : public UObject
{
	GENERATED_BODY()
};
