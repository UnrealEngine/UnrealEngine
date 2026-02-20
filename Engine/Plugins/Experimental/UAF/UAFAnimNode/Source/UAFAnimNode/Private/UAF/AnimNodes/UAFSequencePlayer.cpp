// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFSequencePlayer.h"

#include "Module/AnimNextModuleInstance.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "UAF/UAFSkeletonUserData.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAFLogging.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/Tasks/PushAnimSequenceKeyframe.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSequencePlayer)

namespace UE::UAF
{
	FUAFSequencePlayer::FUAFSequencePlayer(const FUAFSequencePlayerData* InData)
	{
		bIsLooping = InData->IsLooping();
		Sequence = InData->Sequence;
	}

	void FUAFSequencePlayer::Update(FUAFAnimGraphUpdateContext& Context, float DeltaTime)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_SequenceController, FColor::Green);

		if (Sequence)
		{
			const float SequenceLength = Sequence->GetPlayLength();

			DeltaTimeRecord.Set(CurrentTime, DeltaTime);
			TimeAdvanceResult = FAnimationRuntime::AdvanceTime(bIsLooping, DeltaTime, CurrentTime, SequenceLength);
	
			FAnimNextAnimSequenceKeyframeTask Task;
			Task.AnimSequence = Sequence;
			Task.SampleTime = CurrentTime;
			Task.bInterpolate = true;
			Task.DeltaTimeRecord = DeltaTimeRecord;
			Task.bLooping = bIsLooping;
			Task.bExtractTrajectory = true;

			Context.AppendTask(Task);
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

	TSharedPtr<FUAFAnimNode> FUAFSequencePlayerData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeShared<FUAFSequencePlayer>(this);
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
