// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimNextStateTreeTypes.h"
#include "StateTreeStatePath.h"
#include "StateTreeTypes.h"

#include "UAF/UAFAssetData.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"

#include "UAFAnimationTask.generated.h"

struct FUAFStateTreeContext;

USTRUCT()
struct UAFSTATETREE_API FUAFAnimationTaskInstanceData
{
	GENERATED_BODY()

	FUAFAnimationTaskInstanceData() = default;
	~FUAFAnimationTaskInstanceData() = default;
	FUAFAnimationTaskInstanceData(const FUAFAnimationTaskInstanceData&) = default;
	FUAFAnimationTaskInstanceData(FUAFAnimationTaskInstanceData&&) = default;
	FUAFAnimationTaskInstanceData& operator=(const FUAFAnimationTaskInstanceData&) = default;
	FUAFAnimationTaskInstanceData& operator=(FUAFAnimationTaskInstanceData&&) = default;
};

/**
 * How long the state of a UAF Animation task has been active, for the Time In State condition.
 * It lives in the task's execution runtime data, which outlives the state's instance data, so the time can carry across a re-entry.
 */
USTRUCT(MinimalAPI)
struct FUAFAnimationTaskRuntimeData
{
	GENERATED_BODY()

	/** Seconds since the state was last entered or re-entered. */
	UPROPERTY()
	float TimeInState = 0.0f;

	/**
	 * Seconds since the state was entered from another state.
	 * A transition that re-enters the state keeps counting.
	 */
	UPROPERTY()
	float TimeIgnoringReentry = 0.0f;

private:
	friend struct FUAFAnimationTask;

	// The transition that last exited the state.
	// A re-entry that reactivates the state enters it again in the same transition and frame.
	uint16 ExitStateChangeCount = 0;
	FStateTreeStateHandle ExitTargetState;
	UE::StateTree::FActiveFrameID ExitFrameID;
};

// Basic task pushing AnimationGraph onto blend stack
USTRUCT(meta = (DisplayName = "UAF Animation"))
struct UAFSTATETREE_API FUAFAnimationTask : public FAnimNextStateTreeTaskBase
{
	GENERATED_BODY()

	using FInstanceDataType = FUAFAnimationTaskInstanceData;
	using FExecutionRuntimeDataType = FUAFAnimationTaskRuntimeData;

	// Animation Transition Blend settings to use by default when entering this node.
	UPROPERTY(EditAnywhere, NoClear, Category = AnimNode)
	TInstancedStruct<UE::UAF::FUAFTransitionDesc> DefaultTransitionBlend = UE::UAF::MakeDefaultTransitionDesc();
	
	// Anim Node to instantiate
	UPROPERTY(EditAnywhere, Category = AnimNode)
	UE::UAF::FUAFAnimNodeDescEx AnimNode;

	virtual bool Link(FStateTreeLinker& Linker) override;
protected:
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual const UStruct* GetExecutionRuntimeDataType() const override { return FExecutionRuntimeDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;

	// Returns null for a state tree compiled before the task had execution runtime data.
	FUAFAnimationTaskRuntimeData* GetRuntimeData(FStateTreeExecutionContext& Context) const;
#if WITH_EDITOR
	virtual FText GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView, const IStateTreeBindingLookup& BindingLookup, EStateTreeNodeFormatting Formatting = EStateTreeNodeFormatting::Text) const override;
	virtual void GetObjectReferences(TArray<const UObject*>& OutReferencedObjects, const FStateTreeDataView InstanceDataView) const override;
#endif
	
	TStateTreeExternalDataHandle<FUAFStateTreeContext> UAFContextHandle;
};
