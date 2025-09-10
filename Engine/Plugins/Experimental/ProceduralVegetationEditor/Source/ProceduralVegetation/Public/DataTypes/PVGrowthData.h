// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PVData.h"

#include "PVGrowthData.generated.h"

USTRUCT()
struct FPVDataTypeInfoGrowth : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowthData : public UPVData
{
	GENERATED_BODY()

public:
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowth)
	//~ End UPCGData interface
};