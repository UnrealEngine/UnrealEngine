// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationRuntime.h"
#include "AnimNextExecuteContext.h"
#include "ChooserPlayerTraitData.h"
#include "UAFAnimChooser.h"
#include "ChooserTypes.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "Graph/RigUnit_AnimNextBase.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFInlineAnimNode.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimNodes/UAFBlendStackNode.h"

#include "UAFChooserPlayerNode.generated.h"

namespace UE::UAF::Chooser
{
	
struct FUAFChooserPlayerNodeDesc;
	
USTRUCT(BlueprintType)
struct FUAFChooserPlayerNodeSettings : public FUAFChooserPlayerSettings
{
	GENERATED_BODY()

	const FUAFAnimNodeDesc* AnimNodeData = nullptr;
};

class FUAFChooserPlayerNode : public FUAFAnimNode
{
public:
	UAFCHOOSER_API FUAFChooserPlayerNode(FUAFAnimGraphUpdateContext& Context, const UUAFAnimChooserTable* Chooser, EChooserEvaluationFrequency EvaluationFrequency = EChooserEvaluationFrequency::OnBecomeRelevant, const TInstancedStruct<FUAFTransitionDesc>* TransitionData = nullptr);
	UAFCHOOSER_API FUAFChooserPlayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFChooserPlayerNodeDesc* InData);

	UAFCHOOSER_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
	UAFCHOOSER_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

	// helper function for creating an instance from a Chooser.
	// if EvaluationFrequency is not set to OnLoop or OnUpdate, this function will evaluate the chooser immediately, and create an instance for the selected result
	UAFCHOOSER_API static FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context,
		TObjectPtr<const UUAFAnimChooserTable> Chooser,
		TObjectPtr<UMirrorDataTable> MirrorTable,
		EChooserEvaluationFrequency EvaluationFrequency = EChooserEvaluationFrequency::OnInitialUpdate,
		const TInstancedStruct<FUAFTransitionDesc>* Transition = nullptr);
		
#if UAF_TRACE_ENABLED
	virtual FString GetDebugName() const override;
	virtual UStruct* GetDebugStruct() const override;
#endif

private:
	static FUAFAnimNodePtr CreateChildInstance(FUAFAnimGraphUpdateContext& Context, UObject* Result,
										FUAFChooserPlayerNodeSettings& Settings, TObjectPtr<UMirrorDataTable> MirrorTable);
	static FUAFAnimNodePtr EvaluateChooser(FUAFAnimGraphUpdateContext& Context, TObjectPtr<const UUAFAnimChooserTable> Chooser,
									TObjectPtr<UMirrorDataTable> MirrorTable,
									EChooserEvaluationFrequency EvaluationFrequency);
	
	void ChooseNewAnimation(FUAFAnimGraphUpdateContext& Context);

	// properties for determining if a new selection is actually new
	const FUAFAnimNodeDesc* CurrentSelectionNodeData = nullptr;
	const FUAFGraphFactoryAsset* CurrentSelectionAssetData = nullptr;
	const UObject* CurrentSelectionObject = nullptr;
	float CurrentStartTime = 0;
	bool CurrentMirror = false;
	uint32 CurrentCurveOverridesHash = 0;

	float CachedCurrentTime = 0;
	TObjectPtr<const UUAFAnimChooserTable> Chooser;
	TObjectPtr<UMirrorDataTable> MirrorTable;
	EChooserEvaluationFrequency EvaluationFrequency = EChooserEvaluationFrequency::OnBecomeRelevant;
	TInstancedStruct<FUAFTransitionDesc> Transition;

	TUAFInlineAnimNode<FUAFBlendStackNode> BlendStack;

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	TUAFAnimNodeInterfaceCache<IUAFAnimNodeTimeline> CachedTimelineInterface;
#endif
};

USTRUCT(DisplayName="Chooser Player")
struct FUAFChooserPlayerNodeDesc : public FUAFAnimNodeDesc
#if CPP
, public IUAFAnimNodeDescHasAsset
#endif
{
	GENERATED_BODY()

	
	// Chooser to play. Edited via the FUAFAnimNodeDescEx asset selector, which hides this property in-place
	// (see GetAssetPropertyName).
	UPROPERTY(EditAnywhere, Category = Properties)
	TObjectPtr<UUAFAnimChooserTable> Chooser;
	
	// Mirror Data Table to use when mirrored playback is requested by Settings.Mirror
	UPROPERTY(EditAnywhere, Category = Properties)
	TObjectPtr<UMirrorDataTable> MirrorDataTable;

	// How often the chooser should be evaluated
	UPROPERTY(EditAnywhere, Category = Properties)
	EChooserEvaluationFrequency EvaluationFrequency = EChooserEvaluationFrequency::OnBecomeRelevant;

	// How to transition between animations
	UPROPERTY(EditAnywhere, Category = Properties)
	TInstancedStruct<FUAFTransitionDesc> Transition;

	virtual UObject* GetAsset() const override { return Chooser; }
	virtual FName GetAssetPropertyName() const override { return GET_MEMBER_NAME_CHECKED(FUAFChooserPlayerNodeDesc, Chooser); }

	UAFCHOOSER_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	UAFCHOOSER_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId InterfaceId) override;
};

USTRUCT()
struct FAnimNodeResult : public FObjectChooserBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "NodeData", meta = (ExcludeBaseStruct))
	FUAFAnimNodeDescEx NodeData;

	// FObjectChooserBase interface
	virtual UObject* ChooseObject(FChooserEvaluationContext& Context) const final override;
	virtual EIteratorStatus IterateObjects(FChooserEvaluationContext& Context, FObjectChooserIteratorCallback Callback) const final override;

#if WITH_EDITOR
	virtual UObject* GetReferencedObject() const override
	{
		if (NodeData.IsValid())
		{
			if (const IUAFAnimNodeDescHasAsset* HasAsset = NodeData.Get()->GetInterface<IUAFAnimNodeDescHasAsset>())
			{
				return HasAsset->GetAsset();
			}
		}
		return nullptr;
	}
#endif
};
	
}