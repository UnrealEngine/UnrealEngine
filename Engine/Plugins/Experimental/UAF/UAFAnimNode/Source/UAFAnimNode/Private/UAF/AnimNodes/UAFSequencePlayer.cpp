// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFSequencePlayer.h"

#include "Module/AnimNextModuleInstance.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "UAF/UAFSkeletonUserData.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAFLogging.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/Tasks/PushReferenceKeyframe.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSequencePlayer)

namespace UE::UAF
{
	// Return if the sequence player should loop, based on the setting on the Sequence itself, and the LoopMode enum
	bool ShouldLoopSequence(const UAnimSequence* Sequence, EAnimAssetLoopMode LoopMode)
	{
		switch (LoopMode)
		{
		case EAnimAssetLoopMode::Auto:
			return Sequence ? Sequence->bLoop : false;
		case EAnimAssetLoopMode::ForceLoop:
			return true;
		case EAnimAssetLoopMode::ForceNonLoop:
			return false;
		default:
			return false;
		}
	}
	
	FUAFSequencePlayer::FUAFSequencePlayer(FUAFAnimGraphUpdateContext& Context, const FUAFSequencePlayerData* InData)
		: FUAFAnimNode(Context)
	{
		InitializeAs<FUAFSequencePlayer>(Context);

		Sequence = InData->Sequence;
		bIsLooping = ShouldLoopSequence(Sequence, InData->LoopMode);

		if (Sequence)
		{
			ExtractAnimOp = MakeShared<FAnimNextAnimSequenceKeyframeTask>();
			SetPostAnimOp(ExtractAnimOp);
		}
		else
		{
			SetPostAnimOp(MakeShared<FAnimNextPushReferenceKeyframeTask>());
		}
	}

	FUAFSequencePlayer::FUAFSequencePlayer(FUAFAnimGraphUpdateContext& Context, const UAnimSequence* InSequence, EAnimAssetLoopMode InLoopMode)
		: FUAFAnimNode(Context)
	{
		InitializeAs<FUAFSequencePlayer>(Context);

		Sequence = InSequence;
		bIsLooping = ShouldLoopSequence(InSequence, InLoopMode);

		if (Sequence)
		{
			ExtractAnimOp = MakeShared<FAnimNextAnimSequenceKeyframeTask>();
			SetPostAnimOp(ExtractAnimOp);
		}
		else
		{
			SetPostAnimOp(MakeShared<FAnimNextPushReferenceKeyframeTask>());
		}
	}

	void FUAFSequencePlayer::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_SequenceController, FColor::Green);

		if (Sequence)
		{
			const float DeltaTime = GraphContext.GetDeltaTime();
			const float SequenceLength = Sequence->GetPlayLength();

			DeltaTimeRecord.Set(CurrentTime, DeltaTime);
			TimeAdvanceResult = FAnimationRuntime::AdvanceTime(bIsLooping, DeltaTime, CurrentTime, SequenceLength);

			ExtractAnimOp->AnimSequence = Sequence;
			ExtractAnimOp->SampleTime = CurrentTime;
			ExtractAnimOp->bInterpolate = true;
			ExtractAnimOp->DeltaTimeRecord = DeltaTimeRecord;
			ExtractAnimOp->bLooping = bIsLooping;
			ExtractAnimOp->bExtractTrajectory = true;
		}
	}

	void* FUAFSequencePlayer::GetInterface(FUAFAnimNodeInterfaceId Id)
	{
		if (Id == IUAFAnimNodeTimeline::InterfaceId)
		{
			return static_cast<IUAFAnimNodeTimeline*>(this);
		}

		return nullptr;
	}

	void FUAFSequencePlayer::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFSequencePlayer* That = static_cast<FUAFSequencePlayer*>(This);
		Collector.AddReferencedObject(That->Sequence);
	}

	void FUAFSequencePlayer::SetCurrentTime(float InCurrentTime)
	{
		CurrentTime = InCurrentTime;
	}

	ETypeAdvanceAnim FUAFSequencePlayer::GetTimeAdvanceResult() const
	{
		return TimeAdvanceResult;
	}

	bool FUAFSequencePlayer::IsLooping() const
	{
		return bIsLooping;
	}

	float FUAFSequencePlayer::GetCurrentTime() const
	{
		return CurrentTime;
	}

	float FUAFSequencePlayer::GetLength() const
	{
		return Sequence ? Sequence->GetPlayLength() : 0.0f;
	}

	FUAFAnimNodePtr FUAFSequencePlayerData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFSequencePlayer>(Context, this);
	}

	void* FUAFSequencePlayerData::GetInterface(FUAFAnimNodeDataInterfaceId Id)
	{
		if (Id == IUAFAnimNodeDataHasAsset::InterfaceId)
		{
			return static_cast<IUAFAnimNodeDataHasAsset*>(this);
		}

		return nullptr;
	}
}
