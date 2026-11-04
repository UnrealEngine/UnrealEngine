// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDepthGeneratorAsyncResult.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanDepthGeneratorAsyncResult)

void UMetaHumanGenerateDepthAsyncResult::Start()
{
	// Nothing else keeps this object alive across the async gap, so root ourselves until completion.
	AddToRoot();
	bRooted = true;
}

bool UMetaHumanGenerateDepthAsyncResult::SetValue(FMetaHumanDepthGenerationResult&& InValue)
{
	// The base moves InValue into the reflected Value member on the main thread and guarantees single
	// completion, so this is safe to call from off the game thread.
	return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}

void UMetaHumanGenerateDepthAsyncResult::Finish()
{
	if (bRooted)
	{
		bRooted = false;
		RemoveFromRoot();
	}
}

void UMetaHumanGenerateDepthAsyncResult::RequestCancel()
{
	bCanceled = true;
}

bool UMetaHumanGenerateDepthAsyncResult::IsCancelRequested() const
{
	return bCanceled;
}
