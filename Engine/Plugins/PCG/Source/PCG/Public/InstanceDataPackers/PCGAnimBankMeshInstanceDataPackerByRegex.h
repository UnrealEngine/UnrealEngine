// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGAnimBankMeshInstanceDataPackerBase.h"

#include "PCGAnimBankMeshInstanceDataPackerByRegex.generated.h"

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGAnimBankMeshInstanceDataPackerByRegex : public UPCGAnimBankMeshInstanceDataPackerBase 
{
	GENERATED_BODY()

public:
	virtual void PackInstances_Implementation(UPARAM(ref) FPCGContext& Context, const UPCGSpatialData* InSpatialData, UPARAM(ref) const FPCGAnimBankMeshInstanceList& InstanceList, FPCGAnimBankMeshPackedCustomData& OutPackedCustomData) const override;

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = InstanceDataPacker)
	TArray<FString> RegexPatterns; 
};
