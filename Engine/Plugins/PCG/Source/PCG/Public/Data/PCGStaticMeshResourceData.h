// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGResourceData.h"

#include "PCGStaticMeshResourceData.generated.h"

class UStaticMesh;

/** Data that wraps a Static Mesh soft object path. */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class PCG_API UPCGStaticMeshResourceData : public UPCGResourceData
{
	GENERATED_BODY()

public:
	void Initialize(TSoftObjectPtr<UStaticMesh> InStaticMesh);

	//~ Begin UPCGData interface
	virtual EPCGDataType GetDataType() const override { return EPCGDataType::StaticMeshResource; }
	//~ End UPCGData interface

	//~ Begin UPCGResourceData interface
	virtual FSoftObjectPath GetResourcePath() const override;
	//~ End UPCGResourceData interface

protected:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = StaticMesh)
	TSoftObjectPtr<UStaticMesh> StaticMesh = nullptr;
};