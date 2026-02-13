// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationRuntime.h"
#include "AnimNextExecuteContext.h"
#include "UAFAnimChooser.h"
#include "ChooserTypes.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "Factory/AnimAssetParams.h"
#include "Graph/AnimNext_LODPose.h"
#include "Graph/RigUnit_AnimNextBase.h"
#include "AnimNode/UAFAnimNode.h"
#include "AnimNode/UAFTransition.h"

#include "UAFChooserPlayerNode.generated.h"

struct FUAFChooserPlayerNodeData;

namespace UE::UAF::Chooser
{
	
USTRUCT(BlueprintType)
struct FUAFChooserPlayerNodeSettings : public FChooserPlayerSettings
{
	GENERATED_BODY()

	const FUAFAnimNodeData* AnimNodeData = nullptr;
};

struct FUAFChooserPlayerNodeInstance : public FUAFAnimNodeInstance
{
	FUAFChooserPlayerNodeInstance(const FUAFChooserPlayerNodeData* InData, FUAFAnimNodeUpdateContext& Context);

	virtual void Update(FUAFAnimNodeUpdateContext& Context, float DeltaTime) override;
	virtual void* GetInterface(FAnimNodeInterfaceId Id) override;

private:
	void ChooseNewAnimation(FUAFAnimNodeUpdateContext& Context);

	// properties for determining if a new selection is actually new
	const FUAFAnimNodeData* CurrentSelection = nullptr;
	float CurrentStartTime = 0;
	bool CurrentMirror = false;
	uint32 CurrentCurveOverridesHash = 0;

	float CachedCurrentTime = 0;
	const UUAFAnimChooserTable* Chooser = nullptr;
	EChooserEvaluationFrequency EvaluationFrequency = EChooserEvaluationFrequency::OnBecomeRelevant;
	TSharedPtr<FUAFAnimNodeInstance> ChildInstance;
	TInstancedStruct<FUAFTransitionData> Transition;

	FUAFChooserPlayerNodeSettings Settings;
	FChooserEvaluationContext ChooserContext;
};

USTRUCT(DisplayName="Chooser Player")
struct FUAFChooserPlayerNodeData : public FUAFAnimNodeData
#if CPP
, public IUAFAnimNodeDataHasAsset
#endif
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Chooser")
	TObjectPtr<UUAFAnimChooserTable> Chooser;

	// How often the chooser should be evaluated
	UPROPERTY(EditAnywhere, Category = "Chooser")
	EChooserEvaluationFrequency EvaluationFrequency = EChooserEvaluationFrequency::OnBecomeRelevant;

	// How to transition between animations
	UPROPERTY(EditAnywhere, Category = "Chooser")
	TInstancedStruct<FUAFTransitionData> Transition;

	virtual UObject* GetAsset() const override { return Chooser; }

	virtual TSharedPtr<FUAFAnimNodeInstance> CreateInstance(FUAFAnimNodeUpdateContext& Context) const override;
	virtual void* GetInterface(FAnimNodeInterfaceId InterfaceId) override;
};

USTRUCT()
struct FAnimNodeResult : public FObjectChooserBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "NodeData", meta = (ExcludeBaseStruct))
	TInstancedStruct<FUAFAnimNodeData> NodeData;

	// FObjectChooserBase interface
	virtual UObject* ChooseObject(FChooserEvaluationContext& Context) const final override;
	virtual EIteratorStatus IterateObjects(FChooserEvaluationContext& Context, FObjectChooserIteratorCallback Callback) const final override;

#if WITH_EDITOR
	virtual UObject* GetReferencedObject() const override
	{
		if (NodeData.IsValid())
		{
			if (const IUAFAnimNodeDataHasAsset* HasAsset = NodeData.Get().GetInterface<IUAFAnimNodeDataHasAsset>())
			{
				return HasAsset->GetAsset();
			}
		}
		return nullptr;
	}
#endif
};
	
}