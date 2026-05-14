// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVFoliageInfo.h"

#include "PVGraftInfo.generated.h"

USTRUCT()
struct PROCEDURALVEGETATION_API FPVGraftInfo
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Info")
	bool bUseAsMask = false;
	
	UPROPERTY(EditAnywhere, Category="Info", meta=(ShowInnerProperties, FullyExpand="true", Tooltip=""))
	FPVDistributionConditions Attributes;
};
