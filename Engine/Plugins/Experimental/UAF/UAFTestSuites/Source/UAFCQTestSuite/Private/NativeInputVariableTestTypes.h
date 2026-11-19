// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Variables/UAFNativeInputVariables.h"
#include "NativeInputVariableTestTypes.generated.h"

// Native shared variable struct whose members are Input variables
USTRUCT(BlueprintType)
struct FUAFTestNativeInputSharedVariables : public FUAFNativeInputVariablesBase
{
	GENERATED_BODY()

	UPROPERTY()
	float NativeInput = 4.0f;
};

// Native shared variable struct whose members stay Internal
USTRUCT()
struct FUAFTestNativeInternalSharedVariables
{
	GENERATED_BODY()

	UPROPERTY()
	float NativeInternal = 2.0f;
};
