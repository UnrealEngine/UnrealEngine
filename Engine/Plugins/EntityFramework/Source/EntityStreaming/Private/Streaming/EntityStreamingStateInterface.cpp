// Copyright Epic Games, Inc. All Rights Reserved.
#include "Streaming/EntityStreamingStateInterface.h"

void IEntityStreamingStateInterface::SetIsFlushingStreaming_GameThread(bool bInIsFlushingStreaming)
{
	check(bIsFlushingStreaming != bInIsFlushingStreaming);
	bIsFlushingStreaming = bInIsFlushingStreaming;
}