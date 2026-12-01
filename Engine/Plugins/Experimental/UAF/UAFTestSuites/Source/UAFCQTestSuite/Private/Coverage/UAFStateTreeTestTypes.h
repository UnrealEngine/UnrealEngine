// Copyright Epic Games, Inc. All Rights Reserved.

// Reflected helper types for the UAFCov_StateTree* coverage tests.

#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"
#include "GameplayTagContainer.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeTaskBase.h"
#include "StateTreeEvaluatorBase.h"
#include "UAFStateTreeTestTypes.generated.h"

USTRUCT()
struct FUAFSendEventTaskInstanceData
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Ticks = 0;
};

// Test-only task: sends EventTag into its own State Tree on its SendOnTick-th tick. UAF exposes no API to send State
// Tree events into a running UAF State Tree node, so the event has to originate inside the tree.
USTRUCT(meta = (DisplayName = "UAF Cov Send Event (test)", Hidden))
struct FUAFSendEventTask : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()

	using FInstanceDataType = FUAFSendEventTaskInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;

	UPROPERTY()
	FGameplayTag EventTag;

	UPROPERTY()
	int32 SendOnTick = 3;
};

// Test-only evaluator: UAF State Tree schemas disallow evaluators, so this must be stripped by schema validation.
USTRUCT(meta = (DisplayName = "UAF Cov Evaluator (test)", Hidden))
struct FUAFTestEvaluator : public FStateTreeEvaluatorCommonBase
{
	GENERATED_BODY()
};

// A native struct variable provider for the Set Variable metadata tests.
// Weight carries editor metadata for the task's value to copy.
USTRUCT()
struct FUAFTestMetaDataVariables
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Test, meta = (ClampMin = "0", ClampMax = "1"))
	float Weight = 0.0f;
};
