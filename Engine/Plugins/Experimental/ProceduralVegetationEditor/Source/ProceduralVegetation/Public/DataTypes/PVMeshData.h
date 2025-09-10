// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PVData.h"

#include "PVMeshData.generated.h"

USTRUCT()
struct FPVDataTypeInfoMesh : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVMeshData : public UPVData
{
	GENERATED_BODY()

public:
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoMesh)
	//~ End UPCGData interface
};