// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComputeFramework/ComputeSource.h"

#include "PCGComputeSource.generated.h"

UCLASS()
class UPCGComputeSource : public UComputeSource
{
	GENERATED_BODY()

public:
	//~ Begin UComputeSource Interface.
	FString GetSource() const override;
	FString GetVirtualPath() const override;
	//~ End UComputeSource Interface.

#if WITH_EDITOR
	void SetSource(FString const& InSource) { Source = InSource; }

protected:
	FString Source;
#endif
};
