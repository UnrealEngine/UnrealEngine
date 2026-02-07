// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowAnyType.h"
#include "StructUtils/InstancedStruct.h"

#include "DataflowSamplerTypes.generated.h"

/**
* A float sampler, sample at a specific 3D position  and return a single float value per position 
*/
USTRUCT()
struct FDataflowFloatSamplerBase
{
	GENERATED_BODY();
public:
	virtual ~FDataflowFloatSamplerBase() = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const {};
	virtual FBox GetRenderBounds() const { return FBox(EForceInit::ForceInitToZero); };
};

USTRUCT()
struct FDataflowFloatSampler : public FDataflowFloatSamplerBase
{
	GENERATED_BODY()

public:
	FDataflowFloatSampler() = default;
	FDataflowFloatSampler(const TSharedPtr<const FDataflowFloatSamplerBase>& InImpl);

	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const override;
	virtual FBox GetRenderBounds() const override;
	
	const TSharedPtr<const FDataflowFloatSamplerBase>& GetImpl() const { return Impl; }

private:
	TSharedPtr<const FDataflowFloatSamplerBase> Impl;
};

