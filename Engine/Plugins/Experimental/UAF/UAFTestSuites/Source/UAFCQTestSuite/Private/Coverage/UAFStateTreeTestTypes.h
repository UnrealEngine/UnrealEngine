// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Reflected helper types for the UAFCov_StateTree* coverage tests.

#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"
#include "GameplayTagContainer.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeTaskBase.h"
#include "StateTreeEvaluatorBase.h"
#include "BindableValue/UAFBindableOutputTypes.h"
#include "BindableValue/UAFBindableTypes.h"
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

// The State Tree compile rejects a task without instance data.
USTRUCT()
struct FUAFTestBindableTaskInstanceData
{
	GENERATED_BODY()
};

// Test-only task holding a read binding and a write binding, for the tests of the binding walk over State Tree tasks.
// No UAF State Tree task holds either kind.
USTRUCT(meta = (DisplayName = "UAF Cov Bindable Task (test)", Hidden))
struct FUAFTestBindableTask : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()

	using FInstanceDataType = FUAFTestBindableTaskInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }

	UPROPERTY(EditAnywhere, Category = Test)
	FBindableFloat Input;

	UPROPERTY(EditAnywhere, Category = Test)
	FBindableOutputFloat Output;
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
