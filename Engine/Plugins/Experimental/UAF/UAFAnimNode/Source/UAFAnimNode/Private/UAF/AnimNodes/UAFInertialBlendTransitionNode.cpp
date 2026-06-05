// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFInertialBlendTransitionNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFInertialBlendTransitionNode)

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFInertialBlendTransitionDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const
	{
		if (Duration <= 0.0f)
		{
			return Target;
		}

		return MakeAnimNode<FUAFInertialBlendTransitionNode>(Context, Source, Target, Duration, PhaseSync);
	}

	FUAFInertialBlendTransitionNode::FUAFInertialBlendTransitionNode(
		FUAFAnimGraphUpdateContext& Context, 
		FUAFAnimNodePtr InSource, 
		FUAFAnimNodePtr InTarget, 
		float InDuration, 
		EUAFTimedTransitionPhaseSync PhaseSync)
		: FUAFTimedTransitionNode(Context, InSource, InTarget, InDuration, UE::Anim::DefaultBlendOption, PhaseSync)
	{
		InitializeAs<FUAFInertialBlendTransitionNode>(Context);

		PrevSource = MakeShared<FPoseValueBundleHeap>();
		CurrSource = MakeShared<FPoseValueBundleHeap>();
		PrevTarget = MakeShared<FPoseValueBundleHeap>();
		CurrTarget = MakeShared<FPoseValueBundleHeap>();

		if (InSource && InTarget && InDuration > 0.0f)
		{
			PoseRecordOps.SetDebugOwner(this);
			PoseRecordOps.Get<0>().SetPoseValueBundlePtr(PrevTarget); // Pop & Store Target
			PoseRecordOps.Get<1>().SetPoseValueBundlePtr(PrevSource); // Pop & Store Source
			PoseRecordOps.Get<2>().SetPoseValueBundlePtr(PrevSource); // Push Source

			PoseRecordAndInertializeOps.SetDebugOwner(this);
			PoseRecordAndInertializeOps.Get<0>().SetPoseValueBundlePtr(CurrTarget); // Pop & Store Target
			PoseRecordAndInertializeOps.Get<1>().SetPoseValueBundlePtr(CurrSource); // Pop & Store Source
			PoseRecordAndInertializeOps.Get<2>().SetPoseValueBundlePtr(CurrTarget); // Push Target
			PoseRecordAndInertializeOps.Get<3>().SetPoseValueBundlePtr(PrevSource); // Push for Inertialization PrevSource
			PoseRecordAndInertializeOps.Get<4>().SetPoseValueBundlePtr(CurrSource); // Push for Inertialization CurrSource
			PoseRecordAndInertializeOps.Get<5>().SetPoseValueBundlePtr(PrevTarget); // Push for Inertialization PrevTarget
			PoseRecordAndInertializeOps.Get<6>().SetPoseValueBundlePtr(CurrTarget); // Push for Inertialization CurrTarget

			PoseInertializeOps.SetDebugOwner(this);
			PoseInertializeOps.Get<0>().SetPoseValueBundlePtr(PrevSource); // Push for Inertialization PrevSource
			PoseInertializeOps.Get<1>().SetPoseValueBundlePtr(CurrSource); // Push for Inertialization CurrSource
			PoseInertializeOps.Get<2>().SetPoseValueBundlePtr(PrevTarget); // Push for Inertialization PrevTarget
			PoseInertializeOps.Get<3>().SetPoseValueBundlePtr(CurrTarget); // Push for Inertialization CurrTarget

			SetPostAnimOp(&PoseRecordOps);

			UpdateStage = 0;
		}
	}

	void FUAFInertialBlendTransitionNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_UAFInertialBlendTransitionNode, FColor::Blue);

		FUAFTimedTransitionNode::PreUpdate(Context);

		if (UpdateStage == 0)
		{
			PrevDeltaTime = Context.GetDeltaTime();

			UpdateStage++;
		}
		else if (UpdateStage == 1)
		{
			CurrDeltaTime = Context.GetDeltaTime();

			// Set the Duration and time elapsed accouting for the missed frame
			const float InertializationDuration = FMath::Max(Duration - PrevDeltaTime, 0.0f);
			const float InertializationTimeElapsed = !IsComplete() ? FMath::Max(InertializationDuration - TimeRemaining, 0.0) : InertializationDuration;
			PoseRecordAndInertializeOps.Get<7>().SetDuration(InertializationDuration);
			PoseRecordAndInertializeOps.Get<7>().SetTimeElapsed(InertializationTimeElapsed);
			PoseRecordAndInertializeOps.Get<7>().SetPoseDeltaTime(CurrDeltaTime);

			// Switch the Op to Record and Inertialization
			SetPostAnimOp(&PoseRecordAndInertializeOps);

			UpdateStage++;
		}
		else if (UpdateStage == 2)
		{
			// Remove "Source" from blend since we don't require it anymore
			SetChildAt(SourceChildIndex, nullptr);

			// Set the Duration and time elapsed accouting for the missed frame
			const float InertializationDuration = FMath::Max(Duration - PrevDeltaTime, 0.0f);
			const float InertializationTimeElapsed = !IsComplete() ? FMath::Max(InertializationDuration - TimeRemaining, 0.0f) : InertializationDuration;
			PoseInertializeOps.Get<4>().SetDuration(InertializationDuration);
			PoseInertializeOps.Get<4>().SetTimeElapsed(InertializationTimeElapsed);
			PoseInertializeOps.Get<4>().SetPoseDeltaTime(CurrDeltaTime);

			// Switch the Op to Inertialization
			SetPostAnimOp(&PoseInertializeOps);
		}
		else
		{
			checkNoEntry();
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFInertialBlendTransitionNode::GetDebugName() const
	{
		static FString InertialBlendTransitionName("Inertial Blend Transition");
		return InertialBlendTransitionName;
	}

	UStruct* FUAFInertialBlendTransitionNode::GetDebugStruct() const
	{
		return FUAFInertialBlendTransitionDesc::StaticStruct();
	}
#endif

}
