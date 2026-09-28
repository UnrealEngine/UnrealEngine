// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGComponentBase.h"
#include "PCGComponentBaseExecutionState.h"
#include "PCGGraphExecutionStateInterface.h"

#include "PCGComponentLite.generated.h"

/** Lightweight PCG execution-source host. */
UCLASS(MinimalAPI, BlueprintType, Hidden, ClassGroup = (Procedural))
class UPCGComponentLite : public UPCGComponentBase
{
	GENERATED_BODY()

public:
	PCG_API UPCGComponentLite(const FObjectInitializer& InObjectInitializer);

	PCG_API virtual IPCGGraphExecutionState& GetExecutionState() override;
	PCG_API virtual const IPCGGraphExecutionState& GetExecutionState() const override;

private:
	FPCGComponentBaseExecutionState ExecutionState;
};
