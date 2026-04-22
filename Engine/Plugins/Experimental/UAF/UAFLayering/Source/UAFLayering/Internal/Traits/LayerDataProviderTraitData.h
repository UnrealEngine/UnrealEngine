// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AlphaBlend.h"
#include "BindableValue/UAFBindableTypes.h"
#include "Curves/CurveFloat.h"
#include "TraitCore/TraitBinding.h"
#include "TraitCore/TraitSharedData.h"
#include "UAF/BlendMask/UAFBlendMask.h"

#include "LayerDataProviderTraitData.generated.h"

class UCurveFloat;

USTRUCT(BlueprintType)
struct FUAFLayerProperties
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Layering")
	FBindableBool LayerEnabled = true;
	
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Layering")
	FBindableFloat DesiredLayerWeight = 1.0f;
	
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Layering")
	FBindableFloat BlendInTime = 0.0f;
	
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Layering")
	FBindableFloat BlendOutTime = 0.0f;
	
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Layering")
	FBindableObject BlendMask = FBindableObject(UUAFBlendMask::StaticClass());
	
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Layering")
	FBindableObject BlendCurve = FBindableObject(UCurveFloat::StaticClass());
	
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Layering")
	FBindableEnum BlendOption = FBindableEnum(EAlphaBlendOption::Linear);
};

/** A trait that provides blend data based the outer layer stack */
USTRUCT(meta = (DisplayName = "Layer Data Provider", ShowTooltip=true, Hidden))
struct FUAFLayerDataProviderTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Layer", meta = (Inline))
	FUAFLayerProperties LayerProperties;
	
	// The index of this layer in its owning layer stack
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (Inline))
	int32 LayerIndex = INDEX_NONE;

	// The layer name of this layer 
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (Inline))
	FName LayerName = NAME_None;
	
	// The soft object path to the owning layer stack
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (Inline))
	FString LayerStackPath;
	
	// If this is true we will allocate the input to allow for update/eval of cache only branches of the tree
	bool bCreateCacheInput = false;

	// This is only used to enqueue Cache Only layers to the graph update without actually blending them in in-place 
	UPROPERTY()
	FAnimNextTraitHandle CacheOnlyInput;

};
