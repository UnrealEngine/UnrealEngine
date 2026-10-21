// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Math/Rotator.h"

#include "RotatorConverterTest.generated.h"

USTRUCT(BlueprintType)
struct FRotatorConverterTest
{
	GENERATED_BODY()
public:
	UPROPERTY()
	FRotator TestRotator = FRotator::ZeroRotator;

	UPROPERTY()
	TOptional<FRotator> TestOptionalRotator;
};
