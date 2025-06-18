// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/Texture.h"
#include "MaterialCacheVirtualTextureInterface.generated.h"

class FSceneInterface;

class FMaterialCacheVirtualTextureRenderProxyInterface
{
public:
	virtual ~FMaterialCacheVirtualTextureRenderProxyInterface() = default;

	/** Get the virtual texture descriptor */
	virtual FUintVector2 GetTextureDescriptor()
	{
		checkNoEntry();
		return FUintVector2::ZeroValue;
	}

	/** Flush all pages */
	virtual void Flush(FSceneInterface* Scene)
	{
		checkNoEntry();
	}
};

UCLASS(MinimalAPI, Abstract)
class UMaterialCacheVirtualTextureInterface : public UTexture
{
public:
	GENERATED_BODY()

	UMaterialCacheVirtualTextureInterface(const FObjectInitializer& Initializer) : Super(Initializer)
	{
		
	}

	/** Create a new render proxy, lifetime owned by caller */
	virtual FMaterialCacheVirtualTextureRenderProxyInterface* CreateRenderProxy(uint32 UVCoordinateIndex)
	{
		checkNoEntry();
		return nullptr;
	}
};
