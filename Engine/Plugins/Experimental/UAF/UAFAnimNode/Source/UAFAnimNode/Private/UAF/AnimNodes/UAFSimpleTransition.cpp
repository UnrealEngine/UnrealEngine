// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFSimpleTransition.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "EvaluationVM/Tasks/BlendKeyframes.h"
#include "EvaluationVM/Tasks/PushReferenceKeyframe.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSimpleTransition)

namespace UE::UAF
{
	
	void FUAFSimpleTransitionInstance::Update(FUAFAnimGraphUpdateContext& Context, float DeltaTime)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_UAFBasocTransitionNode, FColor::Blue);

		TimeRemaining -= DeltaTime;

		if (TimeRemaining <= 0.0f)
		{
			// if we had a special kind of shared ptr, in place of the normal TSharedPtr, we could actually prune ourselves automagically.
			// AnimNodes would have to keep a list of Pointers to themselves (similar to the target of a weak pointer)
			// and then when the transition completes we could set all the pointers to this transition to now point to the target controller instead.
			Source = nullptr;

			if (Target)
			{
				Target->Update(Context, DeltaTime);
				return;
			}
		}
		else
		{
			if (Source)
			{
				// manual pruning of nested transitions that are complete
    			if (IUAFTransitionNode* NestedTransition = Source->GetInterface<IUAFTransitionNode>())
    			{
    				if (NestedTransition->IsComplete())
    				{
    					Source = NestedTransition->GetTarget();
    				}
    			}
    		
				if (Source && Target)
				{
					Source->Update(Context, DeltaTime);
					Target->Update(Context, DeltaTime);

					float BlendWeight = 1.0 - TimeRemaining/Duration;
					Context.AppendTask(FAnimNextBlendTwoKeyframesTask::Make(BlendWeight));
					return;
				}
			}
		}
	
		Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
	}

	void* FUAFSimpleTransitionInstance::GetInterface(FUAFAnimNodeInterfaceId Id)
	{
		if (Id == IUAFTransitionNode::InterfaceId)
		{
			return static_cast<IUAFTransitionNode*>(this);
		}

		if (Target)
		{
			return Target->GetInterface(Id);
		}

		return nullptr;
	}
}
