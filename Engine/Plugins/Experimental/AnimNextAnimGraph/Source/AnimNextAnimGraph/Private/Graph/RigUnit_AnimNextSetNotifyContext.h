// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/RigUnit_AnimNextBase.h"
#include "AnimNextExecuteContext.h"
#include "RigUnit_AnimNextSetNotifyContext.generated.h"

/** Sets up the context in which notifies are called */
USTRUCT(meta=(DisplayName="Set Notify Context", Category="Notifies", NodeColor="0, 1, 1", Keywords="Event,Output"))
struct ANIMNEXTANIMGRAPH_API FRigUnit_AnimNextSetNotifyContext : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	void Execute();

	// The mesh component to supply to any notify dispatches
	UPROPERTY(meta = (Input))
	TObjectPtr<USkeletalMeshComponent> SkeletalMeshComponent;

	UPROPERTY(meta = (Input, Output))
	FAnimNextExecuteContext ExecuteContext;
};
