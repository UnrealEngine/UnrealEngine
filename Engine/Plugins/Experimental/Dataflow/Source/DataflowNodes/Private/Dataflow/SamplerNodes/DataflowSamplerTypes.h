// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowAnyType.h"
#include "StructUtils/InstancedStruct.h"

#include "DataflowSamplerTypes.generated.h"

/**
* A Value sampler, sample at a specific 3D point and return a single value
*/
USTRUCT()
struct FDataflowValueSampler
{
	GENERATED_BODY();
public:
	virtual ~FDataflowValueSampler() = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const { check(false); }
};

/** Value sampler anytype */
USTRUCT()
struct FDataflowValueSamplerTypes : public FDataflowAnyType
{
	using FPolicyType = FDataflowUDerivedStructTypePolicy<FDataflowValueSampler>;
	using FStorageType = void;
	GENERATED_BODY()
};

namespace UE::Dataflow
{
	void RegisterValueSamplerTypes();
}
