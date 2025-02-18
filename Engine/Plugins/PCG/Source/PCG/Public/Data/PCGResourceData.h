// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGData.h"

#include "Engine/StreamableManager.h"

#include "PCGResourceData.generated.h"

/** Data that wrap/represent an asset, like a Static Mesh or Texture. */
UCLASS(Abstract, BlueprintType, ClassGroup = (Procedural))
class PCG_API UPCGResourceData : public UPCGData
{
	GENERATED_BODY()

public:
	//~ Begin UPCGData interface
	virtual EPCGDataType GetDataType() const override { return EPCGDataType::Resource; }
	//~ End UPCGData interface

	virtual FSoftObjectPath GetResourcePath() const PURE_VIRTUAL(UPCGResourceData::GetResourcePath, return FSoftObjectPath(););

	TSharedPtr<FStreamableHandle> RequestResourceLoad(bool bAsynchronous = true) const;
};
