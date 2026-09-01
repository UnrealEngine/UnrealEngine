// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

#include "TakesCVarOverrides.generated.h"

/** Console variable values applied for the duration of a recording. */
USTRUCT(BlueprintType)
struct FTakesCVarOverrides
{
	GENERATED_BODY()

	/** The overrides stored in this map. Keyed by name so two entries cannot refer to the same console variable in different cases. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CVars")
	TMap<FName, FString> CVars;
};
