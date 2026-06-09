// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "TestStructs.generated.h"

USTRUCT()
struct FUAFTestAttribute
{
	GENERATED_BODY()
	
	UPROPERTY()
	int32 Value = 42;
};