// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TechAudioToolsTypes.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "TechAudioToolsConversionFunctions.generated.h"

struct FCommonNumberFormattingOptions;

UCLASS(MinimalAPI)
class UTechAudioToolsConversionFunctions : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// Provides a float value as formatted text using the given display unit and format.
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "TechAudioTools", DisplayName = "Get Float Value Formatted (TechAudioTools)")
	static TECHAUDIOTOOLS_API FText GetFloatValueFormatted(float InValue, ETechAudioToolsFloatUnit DisplayUnit, FCommonNumberFormattingOptions InFormat);
};
