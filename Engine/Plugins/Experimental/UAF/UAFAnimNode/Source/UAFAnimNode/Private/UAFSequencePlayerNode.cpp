// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFSequencePlayerNode.h"

#include "Module/AnimNextModuleInstance.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "UAF/UAFSkeletonUserData.h"
#include "UAFLogging.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/Tasks/PushAnimSequenceKeyframe.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSequencePlayerNode)

namespace UE::UAF
{

FUAFSequencePlayerNodeInstance::FUAFSequencePlayerNodeInstance(const FUAFSequencePlayerNodeData* InData)
{
	bIsLooping = InData->IsLooping();
	Sequence = InData->Sequence;
}

void FUAFSequencePlayerNodeInstance::Update(FUAFAnimNodeUpdateContext& Context, float DeltaTime)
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

void* FUAFSequencePlayerNodeInstance::GetInterface(FAnimNodeInterfaceId Id)
{
	if (Id == IUAFAnimNodeTimeline::InterfaceId)
	{
		return static_cast<IUAFAnimNodeTimeline*>(this);
	}

	return nullptr;
}

void FUAFSequencePlayerNodeInstance::SetCurrentTime(float InCurrentTime)
{
	CurrentTime = InCurrentTime;
}

ETypeAdvanceAnim FUAFSequencePlayerNodeInstance::GetTimeAdvanceResult() const
{
	return TimeAdvanceResult;
}

bool FUAFSequencePlayerNodeInstance::IsLooping() const
{
	return bIsLooping;
}


float FUAFSequencePlayerNodeInstance::GetCurrentTime() const
{
	return CurrentTime;
}

float FUAFSequencePlayerNodeInstance::GetLength() const
{
	if (Sequence)
	{
		return Sequence->GetPlayLength();
	}
	return 0;
}

TSharedPtr<FUAFAnimNodeInstance> FUAFSequencePlayerNodeData::CreateInstance(FUAFAnimNodeUpdateContext& Context) const
{
	return MakeShared<FUAFSequencePlayerNodeInstance>(this);
}
void* FUAFSequencePlayerNodeData::GetInterface(FAnimNodeInterfaceId Id)
{
	if (Id == IUAFAnimNodeDataHasAsset::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDataHasAsset*>(this);
	}

	return nullptr;
}
	
}