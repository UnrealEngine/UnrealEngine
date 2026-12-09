// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"
#include "OutfitAssetWeightedValue.generated.h"

/**
 * Weighted value for the outfit simulation config nodes, with the same fields as the cloth FChaosClothAssetWeightedValue.
 * The cloth type lives in an editor module the outfit nodes can't depend on, keeping the same layout lets the nodes switch to a shared type later.
 */
USTRUCT()
struct FChaosOutfitAssetWeightedValue
{
	GENERATED_BODY()

	// TODO: Replace with FChaosClothAssetWeightedValue once it moves to a module shared by the cloth and outfit config nodes, the layout is kept identical for that

	/** Whether the property can ever be updated/animated in real time. */
	UPROPERTY(EditAnywhere, Category = "Weighted Value")
	bool bIsAnimatable = true;

	/** Property value corresponding to a weight of 0, and the value used for every vertex when the weight map is missing. */
	UPROPERTY(EditAnywhere, Category = "Weighted Value", Meta = (DisplayName = "Low Weight"))
	float Low = 0.f;

	/** Property value corresponding to a weight of 1. */
	UPROPERTY(EditAnywhere, Category = "Weighted Value", Meta = (DisplayName = "High Weight"))
	float High = 1.f;

	/** The name of the weight map for this property, looked up on both pieces. A spring averages its two end point weights, or uses the one side's weight when only one piece has the map. */
	UPROPERTY(EditAnywhere, Category = "Weighted Value", Meta = (DataflowInput))
	FString WeightMap = TEXT("WeightMap");
};
