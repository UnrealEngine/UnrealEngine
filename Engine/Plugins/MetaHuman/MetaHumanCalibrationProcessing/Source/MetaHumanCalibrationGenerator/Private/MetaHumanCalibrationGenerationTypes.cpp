// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationGenerationTypes.h"

#include "Async/Async.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanCalibrationGenerationTypes)

void UMetaHumanCalibrationAsyncResultBase::Cancel()
{
	bCancelRequested = true;
}

float UMetaHumanCalibrationAsyncResultBase::GetProgress() const
{
	const int32 Total = TotalFrames.load();
	return Total > 0 ? FMath::Clamp(static_cast<float>(CompletedFrames.load()) / static_cast<float>(Total), 0.0f, 1.0f) : -1.0f;
}

bool UMetaHumanCalibrationAsyncResultBase::ShouldCancel() const
{
	return bCancelRequested || IsCanceled();
}

void UMetaHumanCalibrationAsyncResultBase::SetTotalFrames(int32 InTotalFrames)
{
	CompletedFrames = 0;
	TotalFrames = InTotalFrames;
}

void UMetaHumanCalibrationAsyncResultBase::SetCompletedFrames(int32 InCompletedFrames)
{
	CompletedFrames = InCompletedFrames;
}

void UMetaHumanCalibrationAsyncResultBase::Start()
{
	AddToRoot();
	bRooted = true;
}

void UMetaHumanCalibrationAsyncResultBase::Finish()
{
	if (!IsInGameThread())
	{
		// Still rooted until this runs, so the raw capture is safe.
		AsyncTask(ENamedThreads::GameThread, [this]()
		{
			Finish();
		});
		return;
	}

	if (bRooted)
	{
		bRooted = false;
		RemoveFromRoot();
	}
}

bool UMetaHumanCalibrateAsyncResult::SetValue(FMetaHumanCalibrateResult&& InValue)
{
	return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}

bool UMetaHumanProposeFramesAsyncResult::SetValue(FMetaHumanProposeFramesResult&& InValue)
{
	return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}
