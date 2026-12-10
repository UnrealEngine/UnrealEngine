// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "Engine/EngineTypes.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "CurveLinearColorAtlas.generated.h"

#define UE_API ENGINE_API

static FName NAME_GradientTexture = FName("GradientTexture");
static FName NAME_GradientBias = FName("GradientBias");
static FName NAME_GradientScale = FName("GradientScale");
static FName NAME_GradientCount = FName("GradientCount");

class UCurveLinearColor;

/**
*  Manages gradient LUT textures for registered actors and assigns them to the corresponding materials on the actor
*/
UCLASS(MinimalAPI)
class UCurveLinearColorAtlas : public UTexture2D
{
	GENERATED_UCLASS_BODY()

#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const override;
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

#if WITH_EDITORONLY_DATA
	virtual FGuid BuildLightingGuid() override;
#endif

	virtual void PostLoad() override;

	UE_API bool GetCurveIndex(UCurveLinearColor* InCurve, int32& Index);

	UFUNCTION(BlueprintCallable, Category = "Math|Curves")
	UE_API bool GetCurvePosition(UCurveLinearColor* InCurve, float& Position);

	UPROPERTY(EditAnywhere, Category = "Curves", DisplayName = "Texture Width")
	uint32	TextureSize;						// Width of the lookup textures

	UPROPERTY(EditAnywhere, Category = "Curves")
	TArray<TObjectPtr<UCurveLinearColor>> GradientCurves;
};

#undef UE_API
