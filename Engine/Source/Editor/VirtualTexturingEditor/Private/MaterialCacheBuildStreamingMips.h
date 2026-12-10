// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
