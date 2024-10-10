// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "NamedElementTypes.generated.h"

USTRUCT()
struct FSkeletonNamedAttributeType_Transform
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Value;
};