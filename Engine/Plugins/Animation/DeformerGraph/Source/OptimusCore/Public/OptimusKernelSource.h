// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComputeFramework/ComputeKernelSource.h"
#include "OptimusKernelSource.generated.h"

UCLASS(MinimalAPI)
class UOptimusKernelSource :
	public UComputeKernelSource
{
	GENERATED_BODY()

public:
	void SetSource(FString const& InSource)
	{
		Source = InSource;
	}
	
#if WITH_EDITOR
	//~ Begin UComputeKernelSource Interface.
	FString GetSource() const override
	{
		return Source;
	}
	//~ End UComputeKernelSource Interface.
#endif

protected:
	UPROPERTY()
	FString Source;
};
