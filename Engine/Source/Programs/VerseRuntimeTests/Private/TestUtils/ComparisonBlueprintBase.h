// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "ComparisonBlueprintBase.generated.h"

UCLASS(Abstract, Blueprintable)
class USolarisComparisonTestBase : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintImplementableEvent)
	int32 Returns42();
};
