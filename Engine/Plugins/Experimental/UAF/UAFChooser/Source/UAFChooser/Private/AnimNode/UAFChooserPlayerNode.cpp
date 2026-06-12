// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFChooserPlayerNode.h"

#include <UAF/AnimNodeCore/UAFAnimNodeFactory.h>
#include <UAF/AnimNodeCore/UAFGraphFactoryAssetAnimNodeFactory.h>

#include "RigUnit_EvaluateChooser.h"
#include "AnimNodes/UAFMirrorNode.h"
#include "Module/AnimNextModuleInstance.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFChooserPlayerNode)

namespace UE::UAF::Chooser
{
FUAFChooserPlayerNode::FUAFChooserPlayerNode(FUAFAnimGraphUpdateContext& Context, const UUAFAnimChooserTable* InChooser, EChooserEvaluationFrequency InEvaluationFrequency, const TInstancedStruct<FUAFTransitionDesc>* TransitionData)
	: FUAFAnimNode(Context), BlendStack(Context)
{
	InitializeAs<FUAFChooserPlayerNode>(Context);

	EvaluationFrequency = InEvaluationFrequency;
	Chooser = InChooser;

	// todo: we should figure out how to not duplicate this data
	if (TransitionData)
	{
		Transition = *TransitionData;
	}

	AddChild(BlendStack.Get());

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	RegisterInterfaceCache(CachedTimelineInterface);
#endif
}

FUAFChooserPlayerNode::FUAFChooserPlayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFChooserPlayerNodeDesc* InData)
	: FUAFAnimNode(Context), BlendStack(Context)
{
	InitializeAs<FUAFChooserPlayerNode>(Context);

	EvaluationFrequency = InData->EvaluationFrequency;
	Chooser = InData->Chooser;
	MirrorTable = InData->MirrorDataTable;
	Transition = InData->Transition;
	
	AddChild(BlendStack.Get());

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	RegisterInterfaceCache(CachedTimelineInterface);
#endif
}

void FUAFChooserPlayerNode::ChooseNewAnimation(FUAFAnimGraphUpdateContext& Context)
{
	FChooserEvaluationContext ChooserContext;
	ChooserContext.AddStructViewParam(FStructView::Make(*Context.GetVariablesOwner()));

	FUAFChooserPlayerNodeSettings Settings;
	ChooserContext.AddStructViewParam(FStructView::Make(Settings));

	// Add outer object, only for Debugging
	ChooserContext.AddObjectParam(const_cast<UObject*>(Context.GetHostObject()));

	if (CurrentSelectionObject)
	{
		Settings.PlayingAsset = CurrentSelectionObject;
	}
	else if (CurrentSelectionNodeData)
	{
		if (const IUAFAnimNodeDescHasAsset* HasAsset = CurrentSelectionNodeData->GetInterface<IUAFAnimNodeDescHasAsset>())
		{
			Settings.PlayingAsset = HasAsset->GetAsset();
		}
	}

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	if (const IUAFAnimNodeTimeline* Timeline = BlendStack->FindInterface<IUAFAnimNodeTimeline>(CachedTimelineInterface))
#else
	if (const IUAFAnimNodeTimeline* Timeline = BlendStack->FindInterface<IUAFAnimNodeTimeline>())
#endif
	{
		// @TODO: This won't work well with blendspaces and Motion Matching.
		FUAFAnimNodeTimelineState TimelineState;
		Timeline->GetTimelineState(TimelineState);
		Settings.PlayingAssetAccumulatedTime = TimelineState.CurrentTime;
	}

	UObject* Result = nullptr;
	UChooserTable::EvaluateChooser(ChooserContext, Chooser, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda([&Result](UObject* InResult)
	{
		if (InResult)
		{
			Result = InResult;
			return FObjectChooserBase::EIteratorStatus::Stop;
		}
		return FObjectChooserBase::EIteratorStatus::Failed;
	}));
	
	// if we have a NodeData to create an instance from, or an Object to call into the Factory to create an instance
	if (Settings.AnimNodeData || Settings.AssetData.IsValid() || Result)
	{
		// check if this result is different from the most recently selected one
		if (Settings.bForceBlendTo || Result != CurrentSelectionObject || Settings.AnimNodeData != CurrentSelectionNodeData || Settings.AssetData.GetPtr() != CurrentSelectionAssetData || 
				 CurrentMirror != Settings.bMirror ||
				 (!FMath::IsNearlyEqual(CurrentStartTime, Settings.StartTime, Settings.MinDeltaTimeToForceBlendTo) && Settings.PlaybackRate == 0.0f) ||
				 CurrentCurveOverridesHash != Settings.CurveOverrides.Hash)
		{
			FUAFAnimNodePtr TargetChild = CreateChildInstance(Context, Result, Settings, MirrorTable);

			if (ensure(TargetChild))
			{
				BlendStack->TransitionTo(Context, TargetChild, Transition.GetPtr());

				CurrentSelectionObject = Result;
				CurrentSelectionNodeData = Settings.AnimNodeData;
				CurrentSelectionAssetData = Settings.AssetData.GetPtr();
				CurrentStartTime = Settings.StartTime;
				CurrentMirror = Settings.bMirror;
				CurrentStartTime = Settings.StartTime;
				CurrentCurveOverridesHash = Settings.CurveOverrides.Hash;
			}
		}
	}
}

void FUAFChooserPlayerNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	SCOPED_NAMED_EVENT(AnimNode_ChooserPlayer_Update, FColor::Red);

	UAF_TRACE_ANIMNODE_VALUE(Context, this, "Asset", Chooser);

	if (Chooser)
	{
		if (!BlendStack->HasValidChild() || EvaluationFrequency == EChooserEvaluationFrequency::OnUpdate)
		{
			ChooseNewAnimation(Context);
		}
		else if (EvaluationFrequency == EChooserEvaluationFrequency::OnLoop)
		{
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
			if (const IUAFAnimNodeTimeline* Timeline = BlendStack->FindInterface<IUAFAnimNodeTimeline>(CachedTimelineInterface))
#else
			if (const IUAFAnimNodeTimeline* Timeline = BlendStack->FindInterface<IUAFAnimNodeTimeline>())
#endif
			{
				FUAFAnimNodeTimelineState TimelineState;
				Timeline->GetTimelineState(TimelineState);
				if (TimelineState.bHasLooped || TimelineState.bHasFinished)
				{
					ChooseNewAnimation(Context);
				}
			}
		}
	}
}

void FUAFChooserPlayerNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
{
	FUAFChooserPlayerNode* That = static_cast<FUAFChooserPlayerNode*>(This);
	if (That->Chooser)
	{
		Collector.AddReferencedObject(That->Chooser);
	}
	if (That->MirrorTable)
	{
		Collector.AddReferencedObject(That->MirrorTable);
	}
}

#if UAF_TRACE_ENABLED
FString FUAFChooserPlayerNode::GetDebugName() const
{
	if (Chooser)
	{
		return Chooser->GetName();
	}
	else
	{
		return "Chooser Player";
	}
}

UStruct* FUAFChooserPlayerNode::GetDebugStruct() const
{
	return FUAFChooserPlayerNodeDesc::StaticStruct();
}
#endif

	
	
FUAFAnimNodePtr FUAFChooserPlayerNode::CreateChildInstance(FUAFAnimGraphUpdateContext& Context, UObject* Result, FUAFChooserPlayerNodeSettings& Settings, TObjectPtr<UMirrorDataTable> MirrorTable)
{
	FUAFAnimNodePtr Instance;
	if (Settings.AnimNodeData)
	{
		Instance = Settings.AnimNodeData->CreateInstance(Context);
	}
	else if (Settings.AssetData.IsValid())
	{
		Instance = FUAFGraphFactoryAssetAnimNodeFactory::CreateUAFAnimNodeFromObject(Settings.AssetData, Context);
	}
	else if (Result)
	{
		Instance = FUAFAnimNodeFactory::CreateUAFAnimNodeFromObject(Result, Context);
	}
		
	if (Instance)
	{
		if (IUAFAnimNodeTimeline* Timeline = Instance->FindInterface<IUAFAnimNodeTimeline>())
		{
			Timeline->SetTimelineInitParams({EUAFAnimNodeTimelineInitType::Time, Settings.StartTime});
		}
			
		if (Settings.PlaybackRate != 1.0)
		{
			FUAFAnimNodePtr ChildInstance = Instance;
			FUAFScalePlayRateNodeDesc PlayRateDesc;
			PlayRateDesc.PlayRateMultiplier = Settings.PlaybackRate;
			Instance = MakeAnimNodeWithDesc<FUAFScalePlayRateNode>(Context, PlayRateDesc);
			CastChecked<FUAFModifierAnimNode>(Instance)->SetChild(Context, ChildInstance);
		}
			
		if (Settings.bMirror && MirrorTable)
		{
			FUAFAnimNodePtr ChildInstance = Instance;
			FUAFMirrorNodeDesc MirrorDesc;
			MirrorDesc.bShouldMirror = Settings.bMirror;
			MirrorDesc.MirrorDataTable = MirrorTable;
			Instance = MakeAnimNodeWithDesc<FUAFMirrorNode>(Context, MirrorDesc);
			CastChecked<FUAFModifierAnimNode>(Instance)->SetChild(Context, ChildInstance);
		}
		
		return Instance;
	}
	return nullptr;
}
	
FUAFAnimNodePtr FUAFChooserPlayerNode::EvaluateChooser(FUAFAnimGraphUpdateContext& Context,
		TObjectPtr<const UUAFAnimChooserTable> Chooser,
		TObjectPtr<UMirrorDataTable> MirrorTable,
		EChooserEvaluationFrequency EvaluationFrequency)
{
	if (Chooser)
	{
		FChooserEvaluationContext ChooserContext;
		ChooserContext.AddStructViewParam(FStructView::Make(*Context.GetVariablesOwner()));
	
		FUAFChooserPlayerNodeSettings Settings;
		ChooserContext.AddStructViewParam(FStructView::Make(Settings));
		
		// Add outer object, only for Debugging
		ChooserContext.AddObjectParam(const_cast<UObject*>(Context.GetHostObject()));

		UObject* Result = nullptr;
		UChooserTable::EvaluateChooser(ChooserContext, Chooser, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda([&Result](UObject* InResult)
		{
			if (InResult)
			{
				Result = InResult;
				return FObjectChooserBase::EIteratorStatus::Stop;
			}
			return FObjectChooserBase::EIteratorStatus::Failed;
		}));

		return CreateChildInstance(Context, Result, Settings, MirrorTable);
	}
	
	return nullptr;
}
	
FUAFAnimNodePtr FUAFChooserPlayerNode::CreateInstance(FUAFAnimGraphUpdateContext& Context,
    		TObjectPtr<const UUAFAnimChooserTable> Chooser,
    		TObjectPtr<UMirrorDataTable> MirrorTable,
    		EChooserEvaluationFrequency EvaluationFrequency,
    		const TInstancedStruct<FUAFTransitionDesc>* Transition)
{
	if (EvaluationFrequency == EChooserEvaluationFrequency::OnInitialUpdate || EvaluationFrequency == EChooserEvaluationFrequency::OnBecomeRelevant )
	{
		// evaluate immediately
		if (Chooser)
		{	
			if (FUAFAnimNodePtr Instance = EvaluateChooser(Context, Chooser, MirrorTable, EvaluationFrequency))
			{
				return Instance;
			}
		}
	}
	
	return MakeAnimNode<FUAFChooserPlayerNode>(Context, Chooser, EvaluationFrequency, Transition);
}

FUAFAnimNodePtr FUAFChooserPlayerNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return FUAFChooserPlayerNode::CreateInstance(Context, Chooser, MirrorDataTable, EvaluationFrequency, &Transition);

}

void* FUAFChooserPlayerNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id)
{
	if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDescHasAsset*>(this);
	}
	return nullptr;
}

UObject* FAnimNodeResult::ChooseObject(FChooserEvaluationContext& Context) const
{
	if (const FUAFAnimNodeDesc* NodeDataPtr = NodeData.Get().GetPtr())
	{
		if (Context.Params.Num() >= 2)
		{
			if (FUAFChooserPlayerNodeSettings* Settings = Context.Params[1].GetPtr<FUAFChooserPlayerNodeSettings>())
			{
				Settings->AnimNodeData = NodeDataPtr;
			}
		}
		
		if (const IUAFAnimNodeDescHasAsset* HasAsset = NodeDataPtr->GetInterface<const IUAFAnimNodeDescHasAsset>())
		{
			return HasAsset->GetAsset();
		}

		// still considered a success since we selected an FAnimNodeData, so we have to return non-null even though we don't have an Object to return
		return UObject::StaticClass();
	}

	return nullptr;
}

FAnimNodeResult::EIteratorStatus FAnimNodeResult::IterateObjects(FChooserEvaluationContext& Context, FObjectChooserIteratorCallback Callback) const
{
	if (Context.Params.Num() >= 2)
	{
		if (FUAFChooserPlayerNodeSettings* Settings = Context.Params[1].GetPtr<FUAFChooserPlayerNodeSettings>())
		{
			Settings->AnimNodeData = NodeData.Get().GetPtr();
		}
	}
	if (NodeData.IsValid())
	{
		if (const IUAFAnimNodeDescHasAsset* HasAsset = NodeData.Get()->GetInterface<IUAFAnimNodeDescHasAsset>())
		{
			return Callback.Execute(HasAsset->GetAsset());
		}
	}
	return EIteratorStatus::Continue;
}
	
}
