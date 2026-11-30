// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Streaming/EntityStreamingStateInterface.h"

#include "CoreMinimal.h"
#include "EngineDefines.h"
#include "EntityStreamingFwd.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Streaming/EntityInitializer.h"

#include "Containers/SpscQueue.h"

/**
 * Streaming cells state machine:
 * 
 *  G = GameThread
 *  L = LoadingThread
 *  T = TaskThread
 * 
 *         +-----------------------G------------------------+-------------------G-------------------+
 *         |  +-------------T-------------+ +-----G------+--|-------------------G-----------------+ |
 *         |  |             |             | |            |  |                                     | |
 *         v  v             ^             ^ v            ^  ^                                     t ^
 *     +==========+    +---------+    +--------+    +-------------+   +---------------+    +--------------+
 *     | Unloaded |-T->| Loading |-G->| Loaded |-T->| PendingInit |   | PendingUninit |-G->| Uninitialize |
 *     +==========+    +---------+    +--------+    +-------------+   +---------------+    +--------------+
 *                         v ^                             v                 ^ v                  v ^
 *                         | |                             |                 | |                  | |
 *                         v ^                             G                 | G                  | |
 *     + - - - - - - - - - - - - - - - - - - - -+          |                 T |                  | |
 *     '             Loading State              '          v                 ^ v                  | |
 *     '         +-------------------+          '    +------------+    +=============+            | |
 *     '----T--->| AsyncLoadRequests |----G---->'    | Initialize |-G->| Initialized |            | |
 *     '         +-------------------+          '    +------------+    +=============+            | |
 *     '            ^             v             '         v ^                                     | |
 *     '            +------L------+             '         | |                                     | |
 *     +- - - - - - - - - - - - - - - - - - - - +         | |                                     | |
 *                                                        v ^                                     v ^
 *                    + - - - - - - - - - - - - - - - - - - - -+ + - - - - - - - - - - - - - - - - - - - -+
 *                    '            Initialize Steps            ' '           Uninitialize Steps           '
 *                    '                                        ' '                                        '
 *                    '----------> AddEntitiesNative --------->' '--------> RemoveEntitiesNative -------->'
 *                    '                                        ' '                                        '
 *                    +- - - - - - - - - - - - - - - - - - - - + +- - - - - - - - - - - - - - - - - - - - +
 */
class FEntityStreamingStateMachine : public IEntityStreamingStateInterface
{
public:
	friend struct FEntityStreamingStateMachineTestAccess;

	FEntityStreamingStateMachine(ULevel* InLevel);

	virtual void UpdateStreamingState_GameThread(uint32 InUpdateStreamingTaskFrame) override;
	virtual void UpdateStreamingState_TaskThread(uint32 InUpdateStreamingTaskFrame, const TSet<FStreamingCellInstance*>& InUnloadedIntersectingSet, const TSet<FStreamingCellInstance*>& InInitializedNonIntersectingSet) override;
	virtual void DiscardCells_GameThread(TConstArrayView<FStreamingCellInstance*> InCells) override;

private:
	void SetStreamingCellState(TNotNull<FStreamingCellInstance*> InStreamingCell, FStreamingCellInstance::EState InTargetState);

	/**
	 * Called once the uninitializer of UninitializeCell is done: destroys it and moves the cell to Loaded or Unloaded.
	 * @param InKeepLoadedFrame	The cell stays loaded when this is the frame it was last asked to load at. Unset to unload it.
	 */
	void OnCellUninitialized(TOptional<uint32> InKeepLoadedFrame);

	// Streaming cells state flow queues
	TSpscQueue<FStreamingCellInstance*> LoadedQueue;
	TSpscQueue<FStreamingCellInstance*> PendingInitQueue;
	TSpscQueue<FStreamingCellInstance*> PendingUninitQueue;
	TSpscQueue<FStreamingCellInstance*> InitializedQueue;

	// Game thread initialization logic
	FStreamingCellInstance* InitializeCell = nullptr;
	TUniquePtr<IEntityInitializer> EntityInitializer;
	FStreamingCellInstance* UninitializeCell = nullptr;
	TUniquePtr<IEntityInitializer> EntityUninitializer;

	// Incremented in task thread, decremented in loading thread
	std::atomic<int32> NumConcurrentEntityAsyncLoadRequests = 0;
};