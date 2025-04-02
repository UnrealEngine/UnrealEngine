// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "OptimusFunctionNodeGraphHeaderWithGuid.generated.h"

class UOptimusNode_FunctionReference;

USTRUCT()
struct OPTIMUSCORE_API FOptimusFunctionNodeGraphHeaderWithGuid
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid FunctionGraphGuid;

	UPROPERTY()
	FName FunctionName;

	UPROPERTY()
	FName Category;
};

USTRUCT()
struct OPTIMUSCORE_API FOptimusFunctionNodeGraphHeaderWithGuidArray
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FOptimusFunctionNodeGraphHeaderWithGuid> Headers;
};

