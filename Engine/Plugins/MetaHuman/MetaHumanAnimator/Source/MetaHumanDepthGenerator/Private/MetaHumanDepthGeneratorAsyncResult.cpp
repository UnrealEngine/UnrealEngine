// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDepthGeneratorAsyncResult.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanDepthGeneratorAsyncResult)

bool UMetaHumanGenerateDepthAsyncResult::SetValue(FMetaHumanDepthGenerationResult&& InValue)
{
	return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}
