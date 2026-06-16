// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFChooserPlayerNodeBase.h"

#include <UAF/AnimNodeCore/UAFAnimNodeFactory.h>
#include <UAF/AnimNodeCore/UAFGraphFactoryAssetAnimNodeFactory.h>

#include "AnimNodes/UAFMirrorNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescContainer.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "Module/AnimNextModuleInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFChooserPlayerNodeBase)

namespace UE::UAF::Chooser
{
FUAFChooserPlayerNodeBase::FUAFChooserPlayerNodeBase(FUAFAnimGraphUpdateContext& Context, const FUAFChooserPlayerBaseDesc &InDesc)
	: FUAFAnimNode(Context), BlendStack(Context)
	, Desc(InDesc)
{
	InitializeAs<FUAFChooserPlayerNodeBase>(Context);
	AddChild(BlendStack.Get());

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	RegisterInterfaceCache(CachedTimelineInterface);
#endif
}


void FUAFChooserPlayerNodeBase::ChooseNewAnimation(FUAFAnimGraphUpdateContext& Context)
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
	if (ChooseNewObject(Context, ChooserContext, Result))
	{
		// if we have a NodeData to create an instance from, or an Object to call into the Factory to create an instance
		if (Settings.AnimNodeData || Settings.AssetData.IsValid() || Result)
		{
			// check if this result is different from the most recently selected one
			if (Settings.bForceBlendTo || Result != CurrentSelectionObject || Settings.AnimNodeData != CurrentSelectionNodeData || Settings.AssetData.GetPtr() != CurrentSelectionAssetData ||
					 CurrentMirror != Settings.bMirror ||
					 (!FMath::IsNearlyEqual(CurrentStartTime, Settings.StartTime, Settings.MinDeltaTimeToForceBlendTo) && Settings.PlaybackRate == 0.0f) ||
					 CurrentCurveOverridesHash != Settings.CurveOverrides.Hash)
			{
				FUAFAnimNodePtr TargetChild = CreateChildInstance(Context, Result, Settings, Desc.MirrorDataTable);

				if (ensure(TargetChild))
				{
					BlendStack->TransitionTo(Context, TargetChild, Desc.Transition.GetPtr());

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
}	
	
	
void FUAFChooserPlayerNodeBase::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	SCOPED_NAMED_EVENT(AnimNode_ChooserPlayer_Update, FColor::Red);

	if (!BlendStack->HasValidChild() || Desc.EvaluationFrequency == EChooserEvaluationFrequency::OnUpdate)
	{
		ChooseNewAnimation(Context);
	}
	else if (Desc.EvaluationFrequency == EChooserEvaluationFrequency::OnLoop)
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

#if UAF_TRACE_ENABLED
UStruct* FUAFChooserPlayerNodeBase::GetDebugStruct() const
{
	return FUAFChooserPlayerBaseDesc::StaticStruct();
}
#endif

FUAFAnimNodePtr FUAFChooserPlayerNodeBase::CreateChildInstance(FUAFAnimGraphUpdateContext& Context, UObject* Result, FUAFChooserPlayerNodeSettings& Settings, TObjectPtr<UMirrorDataTable> MirrorTable)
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

}
