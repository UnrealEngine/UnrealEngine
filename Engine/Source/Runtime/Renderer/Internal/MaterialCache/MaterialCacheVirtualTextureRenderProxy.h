// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MaterialCache/MaterialCacheVirtualTextureInterface.h"
#include "MaterialCache/MaterialCacheStackProvider.h"
#include "Templates/UniquePtr.h"
#include "TextureResource.h"
#include "Math/MathFwd.h"

class UMaterialCacheVirtualTextureRenderProxy : public FMaterialCacheVirtualTextureRenderProxyInterface
{
public: /** UMaterialCacheVirtualTextureRenderProxyInterface */
	virtual FUintVector2 GetTextureDescriptor() override
	{
		return TextureDescriptor;
	}

	virtual void Flush(FSceneInterface* Scene) override;

	/** Component owning the virtual texture */
	FPrimitiveComponentId PrimitiveCID{};

	/** Optional, owned stack provider render proxy */
	TUniquePtr<FMaterialCacheStackProviderRenderProxy> StackProviderRenderProxy;

	/** Packed virtual texturing descriptor */
	FUintVector2 TextureDescriptor = FUintVector2(0, 0);

	/** UV channel used for unwrapping */
	uint32 UVCoordinateIndex = 0;
};
