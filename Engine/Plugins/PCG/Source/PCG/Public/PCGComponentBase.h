// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGGraphExecutionStateInterface.h"

#include "Components/ActorComponent.h"
#include "HAL/Platform.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"

#include "PCGComponentBase.generated.h"

class FObjectInitializer;

/**
 * Actor-component host for PCG execution sources.
 * Concrete subclasses own their execution-state adapter and generation policy.
 */
UCLASS(Abstract, MinimalAPI)
class UPCGComponentBase : public UActorComponent, public IPCGGraphExecutionSource
{
	GENERATED_BODY()

public:
	/** Subclasses must supply both overloads; the base does not allocate an execution state. */
	virtual IPCGGraphExecutionState& GetExecutionState() override PURE_VIRTUAL(UPCGComponentBase::GetExecutionState, UE_ASSUME(false););
	virtual const IPCGGraphExecutionState& GetExecutionState() const override PURE_VIRTUAL(UPCGComponentBase::GetExecutionState, UE_ASSUME(false););

protected:
	PCG_API UPCGComponentBase(const FObjectInitializer& InObjectInitializer);
};
