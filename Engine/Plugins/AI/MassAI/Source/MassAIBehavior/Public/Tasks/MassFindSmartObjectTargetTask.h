// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tasks/MassNavMeshPathFollowTask.h"
#include "MassStateTreeTypes.h"
#include "SmartObjectRuntime.h"
#include "MassFindSmartObjectTargetTask.generated.h"

class USmartObjectSubsystem;

USTRUCT()
struct MASSAIBEHAVIOR_API FMassFindSmartObjectTargetInstanceData
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = Input)
	FSmartObjectClaimHandle ClaimedSlot;

	UPROPERTY(EditAnywhere, Category = Output)
	FMassTargetLocation SmartObjectLocation;
};

/** Computes move target to a smart object based on current location. */
USTRUCT(meta = (DisplayName = "Find Smart Object Target"))
struct MASSAIBEHAVIOR_API FMassFindSmartObjectTargetTask : public FMassStateTreeTaskBase
{
	GENERATED_BODY()

	using FInstanceDataType = FMassFindSmartObjectTargetInstanceData;

protected:
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<USmartObjectSubsystem> SmartObjectSubsystemHandle;
};
