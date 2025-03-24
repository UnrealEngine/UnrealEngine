// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/Texture2D.h"
#include "Runtime/Engine/Internal/MaterialCache/MaterialCacheVirtualTextureDescriptor.h"
#include "MaterialCacheVirtualTexture.generated.h"

class UMaterialCacheStackProvider;
struct FMaterialCacheVirtualBaton;

UCLASS()
class RENDERER_API UMaterialCacheVirtualTexture : public UTexture
{
	GENERATED_UCLASS_BODY()

public:
	virtual ~UMaterialCacheVirtualTexture() override;
	
	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	TWeakObjectPtr<UPrimitiveComponent> OwningComponent;

	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	TWeakObjectPtr<UMaterialCacheStackProvider> MaterialStackProvider;

	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	FIntPoint TileCount = FIntPoint(8, 8);

	/** Flush all relevant pages and re-composite */
	void Flush();

	/** Deregister this texture from the scene */
	void Unregister();

public: /** UTexture */
	virtual void GetVirtualTextureBuildSettings(FVirtualTextureBuildSettings& OutSettings) const override;
	virtual void UpdateResourceWithParams(EUpdateResourceFlags InFlags) override;
	virtual EMaterialValueType GetMaterialType() const override;
	virtual uint32 GetSurfaceArraySize() const override;
	virtual float GetSurfaceDepth() const override;
	virtual float GetSurfaceHeight() const override;
	virtual float GetSurfaceWidth() const override;
	virtual ETextureClass GetTextureClass() const override;
	virtual FTextureResource* CreateResource() override;
	virtual bool IsCurrentlyVirtualTextured() const override;

private:
	FVirtualTexture2DResource* GetVirtualTexture2DResource();

private:
	FMaterialCacheVirtualBaton* DestructionBaton = nullptr;
};