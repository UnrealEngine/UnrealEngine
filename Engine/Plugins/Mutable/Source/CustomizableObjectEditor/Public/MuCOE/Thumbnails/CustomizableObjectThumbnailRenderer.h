// Copyright Epic Games, Inc. All Rights Reserved.

/**
 *
 * This thumbnail renderer displays a given Customizable Object
 */

#pragma once
#include "ThumbnailRendering/DefaultSizedThumbnailRenderer.h"

#include "CustomizableObjectThumbnailRenderer.generated.h"

#define UE_API CUSTOMIZABLEOBJECTEDITOR_API

class FCanvas;
class FRenderTarget;
class UObject;


UCLASS(MinimalAPI, config=Editor)
class UCustomizableObjectThumbnailRenderer : public UDefaultSizedThumbnailRenderer
{
public:
	GENERATED_BODY()

	UE_API UCustomizableObjectThumbnailRenderer();

	// Begin UThumbnailRenderer Object
	UE_API virtual void Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height, FRenderTarget*, FCanvas* Canvas, bool bAdditionalViewFamily) override;
	// End UThumbnailRenderer Object

	// UObject implementation
	UE_API virtual void BeginDestroy() override;

private:
	class FSkeletalMeshThumbnailScene* ThumbnailScene;

	UPROPERTY()
	TObjectPtr<class UCustomizableObjectInstance> CustomizableObjectInstance;

	UPROPERTY()
	TObjectPtr<class UTexture2D> NoImage;
};

#undef UE_API
