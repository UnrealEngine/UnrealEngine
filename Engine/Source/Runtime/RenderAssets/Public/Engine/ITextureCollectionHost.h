// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

class UTexture;
class UTextureCollection;

/** What UTextureCollection needs from the layers above RenderAssets. Registered with UTextureCollection::SetHost. */
class ITextureCollectionHost
{
public:
	/** The texture that stands in for empty entries. */
	virtual UTexture* GetDefaultTexture() = 0;

#if WITH_EDITOR
	/** Recompiles the materials that use Collection. */
	virtual void NotifyMaterials(UTextureCollection& Collection) = 0;
#endif

protected:
	~ITextureCollectionHost() = default;
};
