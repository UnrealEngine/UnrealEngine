// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UMaterialCacheVirtualTexture;
class UWorld;

namespace MaterialCacheStreamingMips
{
	/**
	 * Build streaming mips for a material cache virtual texture.
	 * Renders tiles at the configured level using the existing MC render pipeline.
	 */
	bool Build(UMaterialCacheVirtualTexture* InTexture, UWorld* InWorld);
}
