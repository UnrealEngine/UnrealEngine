// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationRuntime.h"
#include "AnimNextExecuteContext.h"
#include "ChooserPlayerTraitData.h"
#include "UAFAnimChooser.h"
#include "ChooserTypes.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "Graph/AnimNext_LODPose.h"
#include "Graph/RigUnit_AnimNextBase.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFTransitionNodeData.h"
#include "UAF/AnimNodes/IUAFAnimNodeDataHasAsset.h"

#include "UAFChooserPlayerNode.generated.h"

namespace UE::UAF::Chooser
{
	
struct FUAFChooserPlayerNodeData;
	
USTRUCT(BlueprintType)
struct FUAFChooserPlayerNodeSettings : public FUAFChooserPlayerSettings
{
	GENERATED_BODY()

	const FUAFAnimNodeData* AnimNodeData = nullptr;
};

struct FUAFChooserPlayerNode : public FUAFAnimNode
{
	UAFCHOOSER_API FUAFChooserPlayerNode(const UUAFAnimChooserTable* Chooser, EChooserEvaluationFrequency EvaluationFrequency = EChooserEvaluationFrequency::OnBecomeRelevant);
	UAFCHOOSER_API FUAFChooserPlayerNode(const FUAFChooserPlayerNodeData* InData, FUAFAnimGraphUpdateContext& Context);

	UAFCHOOSER_API virtual void Update(FUAFAnimGraphUpdateContext& Context, float DeltaTime) override;
	UAFCHOOSER_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id) override;

private:
	void ChooseNewAnimation(FUAFAnimGraphUpdateContext& Context);

	// properties for determining if a new selection is actually new
	const FUAFAnimNodeData* CurrentSelectionNodeData = nullptr;
	const UObject* CurrentSelectionObject = nullptr;
	float CurrentStartTime = 0;
	bool CurrentMirror = false;
	uint32 CurrentCurveOverridesHash = 0;

	float CachedCurrentTime = 0;
	const UUAFAnimChooserTable* Chooser = nullptr;
	EChooserEvaluationFrequency EvaluationFrequency = EChooserEvaluationFrequency::OnBecomeRelevant;
	TSharedPtr<FUAFAnimNode> ChildInstance;
	TInstancedStruct<FUAFTransitionNodeData> Transition;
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
	TInstancedStruct<FUAFTransitionNodeData> Transition;

	UAFCHOOSER_API virtual UObject* GetAsset() const override { return Chooser; }

	UAFCHOOSER_API virtual TSharedPtr<FUAFAnimNode> CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	UAFCHOOSER_API virtual void* GetInterface(FUAFAnimNodeDataInterfaceId InterfaceId) override;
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