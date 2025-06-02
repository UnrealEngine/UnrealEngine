// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Components/SceneCaptureComponent2D.h"

#include "CompositeShadowReflectionCatcherComponent.generated.h"

#define UE_API COMPOSITE_API

UCLASS(MinimalAPI, ClassGroup = Composite, EditInlineNew, meta = (BlueprintSpawnableComponent))
class UCompositeShadowReflectionCatcherComponent : public USceneCaptureComponent2D
{
	GENERATED_UCLASS_BODY()

public:

#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif //WITH_EDITOR

	/** Find or create the active scene capture render target. */
	UE_API UTextureRenderTarget2D* FindOrCreateRenderTarget(int32 InSizeX, int32 InSizeY);
};

#undef UE_API

