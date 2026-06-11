// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "EntityStreamingFwd.h"

class ULevel;
struct FStreamingCellInstance;
class IEntityStreamingCellInterface;

/**
 * IEntityStreamingStateInterface
 */
class IEntityStreamingStateInterface
{
public:
	IEntityStreamingStateInterface(ULevel* InLevel)
		: Level(InLevel)
	{}

	virtual ~IEntityStreamingStateInterface()
	{}

	virtual void UpdateStreamingState_GameThread(uint32 InUpdateStreamingTaskFrame) = 0;
	virtual void UpdateStreamingState_TaskThread(uint32 InUpdateStreamingTaskFrame, const TSet<FStreamingCellInstance*>& InUnloadedIntersectingSet, const TSet<FStreamingCellInstance*>& InInitializedNonIntersectingSet) = 0;
	
	void SetIsFlushingStreaming_GameThread(bool bInFlushingStreaming);

protected:
	ULevel* Level = nullptr;
	bool bIsFlushingStreaming = false;
};