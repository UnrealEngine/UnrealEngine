// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationAsyncResult.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanCalibrationAsyncResult)

// ---- UMetaHumanCalibrateAsyncResult ----

void UMetaHumanCalibrateAsyncResult::Start()
{
	// Nothing else keeps this object alive across the async gap, so root ourselves until completion.
	AddToRoot();
	bRooted = true;
}

bool UMetaHumanCalibrateAsyncResult::SetValue(FMetaHumanCalibrateResult&& InValue)
{
	// The base moves InValue into the reflected Value member on the main thread and guarantees single
	// completion, so this is safe to call from the worker. GetValueAsJson() serializes Value on success.
	return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}

void UMetaHumanCalibrateAsyncResult::Finish()
{
	if (bRooted)
	{
		bRooted = false;
		RemoveFromRoot();
	}
}

// ---- UMetaHumanProposeFramesAsyncResult ----

void UMetaHumanProposeFramesAsyncResult::Start()
{
	AddToRoot();
	bRooted = true;
}

bool UMetaHumanProposeFramesAsyncResult::SetValue(FMetaHumanProposeFramesResult&& InValue)
{
	return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}

void UMetaHumanProposeFramesAsyncResult::Finish()
{
	if (bRooted)
	{
		bRooted = false;
		RemoveFromRoot();
	}
}
