// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaMaterialContainerState.generated.h"

class UMaterialInterface;

/** Base struct for all material container states */
USTRUCT()
struct FAvaMaterialContainerState
{
	GENERATED_BODY()
};

/** Material container state that holds the materials as an array-like api */
USTRUCT()
struct FAvaMaterialArrayState : public FAvaMaterialContainerState
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> Materials;
};
