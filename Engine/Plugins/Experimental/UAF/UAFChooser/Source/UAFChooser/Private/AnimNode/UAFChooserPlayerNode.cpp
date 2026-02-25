// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFChooserPlayerNode.h"

#include <UAF/AnimNodeCore/UAFAnimNodeFactory.h>

#include "Module/AnimNextModuleInstance.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/Tasks/PushReferenceKeyframe.h"
#include "TraitInterfaces/IEvaluate.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimNodes/UAFSimpleTransition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFChooserPlayerNode)

namespace UE::UAF::Chooser
{
FUAFChooserPlayerNode::FUAFChooserPlayerNode(const UUAFAnimChooserTable* InChooser, EChooserEvaluationFrequency InEvaluationFrequency)
{
	EvaluationFrequency = InEvaluationFrequency;
	Chooser = InChooser;
}

FUAFChooserPlayerNode::FUAFChooserPlayerNode(const FUAFChooserPlayerNodeData* InData, FUAFAnimGraphUpdateContext& Context)
{
	EvaluationFrequency = InData->EvaluationFrequency;
	Chooser = InData->Chooser;
	Transition = InData->Transition;
}

void FUAFChooserPlayerNode::ChooseNewAnimation(FUAFAnimGraphUpdateContext& Context)
{
	FChooserEvaluationContext ChooserContext;
	ChooserContext.AddStructViewParam(FStructView::Make(*Context.GetVariablesOwner()));

	FUAFChooserPlayerNodeSettings Settings;
	ChooserContext.AddStructViewParam(FStructView::Make(Settings));
	
	// Add outer object, only for Debugging
	ChooserContext.AddObjectParam(const_cast<UObject*>(Context.GetHostObject()));

	if (ChildInstance)
	{
		if (CurrentSelectionObject)
		{
			Settings.PlayingAsset = CurrentSelectionObject;
		}
		else if (CurrentSelectionNodeData)
		{
			if (const IUAFAnimNodeDataHasAsset* HasAsset = CurrentSelectionNodeData->GetInterface<IUAFAnimNodeDataHasAsset>())
			{
				Settings.PlayingAsset = HasAsset->GetAsset();
			}
		}

		if (const IUAFAnimNodeTimeline* Timeline = ChildInstance->GetInterface<IUAFAnimNodeTimeline>())
		{
			// @TODO: This won't work well with blendspaces and Motion Matching.
			Settings.PlayingAssetAccumulatedTime = Timeline->GetCurrentTime();
		}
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
	if (Settings.AnimNodeData || Result)
	{
		// check if this result is different from the most recently selected one
		if (Settings.bForceBlendTo || Result != CurrentSelectionObject || Settings.AnimNodeData != CurrentSelectionNodeData ||
				 CurrentMirror != Settings.bMirror ||
				 (!FMath::IsNearlyEqual(CurrentStartTime, Settings.StartTime, Settings.MinDeltaTimeToForceBlendTo) && Settings.PlaybackRate == 0.0f) ||
				 CurrentCurveOverridesHash != Settings.CurveOverrides.Hash)
		{
			TSharedPtr<FUAFAnimNode> NodeInstance;
			if (Settings.AnimNodeData)
			{
				NodeInstance = Settings.AnimNodeData->CreateInstance(Context);
			}
			else
			{
				NodeInstance = FUAFAnimNodeFactory::CreateUAFAnimNodeFromObject(Result, Context);
			}

			if (ensure(NodeInstance))
			{
				if (IUAFAnimNodeTimeline* Timeline = NodeInstance->GetInterface<IUAFAnimNodeTimeline>())
				{
					// todo: move this to controller creation parameters
					Timeline->SetCurrentTime(Settings.StartTime);
				}	

				if (ChildInstance)
				{
					if (Transition.IsValid())
					{
						ChildInstance = Transition.Get().CreateInstance(Context, ChildInstance, NodeInstance);
					}
					else
					{
						ChildInstance = MakeShared<FUAFSimpleTransitionInstance>(ChildInstance, NodeInstance, 0.1f, EAlphaBlendOption::Linear);
					}
				}
				else
				{
					ChildInstance = NodeInstance;
				}

				CurrentSelectionObject = Result;
				CurrentSelectionNodeData = Settings.AnimNodeData;
				CurrentStartTime = Settings.StartTime;
				CurrentMirror = Settings.bMirror;
				CurrentStartTime = Settings.StartTime;
				CurrentCurveOverridesHash = Settings.CurveOverrides.Hash;
			}
		}
	}
}

void FUAFChooserPlayerNode::Update(FUAFAnimGraphUpdateContext& Context, float DeltaTime)
{
	SCOPED_NAMED_EVENT(AnimNode_ChooserPlayer_Update, FColor::Red);
	if (Chooser)
	{
		if (ChildInstance)
		{
			if(IUAFTransitionNode* TransitionInstance = ChildInstance->GetInterface<IUAFTransitionNode>())
			{
				if (TransitionInstance->IsComplete())
				{
					ChildInstance = TransitionInstance->GetTarget();
				}
			}
		}
	
		if (ChildInstance == nullptr || EvaluationFrequency == EChooserEvaluationFrequency::OnUpdate)
		{
			ChooseNewAnimation(Context);
		}
		else if (EvaluationFrequency == EChooserEvaluationFrequency::OnLoop)
		{
			if (IUAFAnimNodeTimeline* Timeline = ChildInstance->GetInterface<IUAFAnimNodeTimeline>())
			{
				if (Timeline->GetTimeAdvanceResult() == ETypeAdvanceAnim::ETAA_Looped)
				{
					ChooseNewAnimation(Context);
				}
			}
		}
	
		if (ChildInstance)
		{
			ChildInstance->Update(Context, DeltaTime);
		}
		else
		{
			Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
		}
	}
	else
	{
		Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
	}
}

void* FUAFChooserPlayerNode::GetInterface(FUAFAnimNodeInterfaceId Id)
{
	if (ChildInstance)
	{
		return ChildInstance->GetInterface(Id);
	}
	return nullptr;
}

TSharedPtr<FUAFAnimNode> FUAFChooserPlayerNodeData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	if (EvaluationFrequency == EChooserEvaluationFrequency::OnInitialUpdate)
	{
		// evaluate immediately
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

			TSharedPtr<FUAFAnimNode> Instance;
			if (Settings.AnimNodeData)
			{
				Instance = Settings.AnimNodeData->CreateInstance(Context);
			}
			else if (Result)
			{
				Instance = FUAFAnimNodeFactory::CreateUAFAnimNodeFromObject(Result, Context);
			}
			
			if (Instance)
			{
				if (IUAFAnimNodeTimeline* Timeline = Instance->GetInterface<IUAFAnimNodeTimeline>())
				{
					Timeline->SetCurrentTime(Settings.StartTime);
				}
				return Instance;
			}
		}
	}
	
	return MakeShared<FUAFChooserPlayerNode>(this, Context);
}

void* FUAFChooserPlayerNodeData::GetInterface(FUAFAnimNodeDataInterfaceId Id)
{
	if (Id == IUAFAnimNodeDataHasAsset::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDataHasAsset*>(this);
	}
	return nullptr;
}


UObject* FAnimNodeResult::ChooseObject(FChooserEvaluationContext& Context) const
{
	if (const FUAFAnimNodeData* NodeDataPtr = NodeData.GetPtr())
	{
		if (Context.Params.Num() >= 2)
		{
			if (FUAFChooserPlayerNodeSettings* Settings = Context.Params[1].GetPtr<FUAFChooserPlayerNodeSettings>())
			{
				Settings->AnimNodeData = NodeDataPtr;
			}
		}
		
		if (const IUAFAnimNodeDataHasAsset* HasAsset = NodeDataPtr->GetInterface<const IUAFAnimNodeDataHasAsset>())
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
			Settings->AnimNodeData = NodeData.GetPtr();
		}
	}
	if (NodeData.IsValid())
	{
		if (const IUAFAnimNodeDataHasAsset* HasAsset = NodeData.Get().GetInterface<IUAFAnimNodeDataHasAsset>())
		{
			return Callback.Execute(HasAsset->GetAsset());
		}
	}
	return EIteratorStatus::Continue;
}
	
}
