// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ArrayView.h"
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
	
	/**
	 * Makes the state machine and the async loader forget cells that are about to be destroyed. Each one ends up unloaded or initialized:
	 * a load in flight is abandoned, a loaded cell is unloaded, and an initialization or uninitialization in progress is run to its end.
	 * Must not be called from the closed code of a transaction, and no streaming update task can be running.
	 */
	virtual void DiscardCells_GameThread(TConstArrayView<FStreamingCellInstance*> InCells) = 0;

	void SetIsFlushingStreaming_GameThread(bool bInFlushingStreaming);

protected:
	ULevel* Level = nullptr;
	bool bIsFlushingStreaming = false;
};