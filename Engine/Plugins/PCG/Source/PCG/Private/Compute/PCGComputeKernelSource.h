// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComputeFramework/ComputeKernelSource.h"

#include "PCGComputeKernelSource.generated.h"

UCLASS(MinimalAPI)
class UPCGComputeKernelSource : public UComputeKernelSource
{
	GENERATED_BODY()

#if WITH_EDITOR
public:
	//~ Begin UComputeKernelSource Interface.
	FString GetSource() const override
	{
		return Source;
	}
	//~ End UComputeKernelSource Interface.

	void SetSource(FString const& InSource) { Source = InSource; }

protected:
	FString Source;
#endif
};
