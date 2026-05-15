// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SceneComponent.h"
#include "GaussianSplat.h"

#include "GaussianSplatComponent.generated.h"

#define UE_API GAUSSIANSPLAT_API

class IGaussianSplatRenderer;

UCLASS(BlueprintType)
class UGaussianSplatComponent : public USceneComponent
{
	GENERATED_UCLASS_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "GaussianSplat")
	TObjectPtr<UGaussianSplat> Asset;

	UPROPERTY(EditAnywhere, Category = "GaussianSplat", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PointScaleFactor;

	UPROPERTY(EditAnywhere, Category = "GaussianSplat", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float OpacityScale;

public:

	UE_API bool HasValidSplatData() const;

	//~ Begin UActorComponent interface
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;
	//~ End UActorComponent interface

	UE_API void RebindRenderer();

private:
	/** The renderer chosen at OnRegister; cleared on OnUnregister. Lifetime owned by the renderer's module. */
	IGaussianSplatRenderer* ActiveRenderer = nullptr;
};

#undef UE_API
