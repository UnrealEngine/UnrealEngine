// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
 *  T1 to T4 = TaskThread transitions that also depend on the other cells: load, init, uninit and unload (see "What moves a cell")
 *
 *         +-----------------------G------------------------+-------------------G-------------------+
 *         |  +-------------T4------------+ +-----G------+--|-------------------G-----------------+ |
 *         |  |             |             | |            |  |                                     | |
 *         v  v             ^             ^ v            ^  ^                                     t ^
 *     +==========+    +---------+    +--------+    +-------------+   +---------------+    +--------------+
 *     | Unloaded |-T1>| Loading |-G->| Loaded |-T2>| PendingInit |   | PendingUninit |-G->| Uninitialize |
 *     +==========+    +---------+    +--------+    +-------------+   +---------------+    +--------------+
 *                         v ^                             v                 ^ v                  v ^
 *                         | |                             |                 | |                  | |
 *                         v ^                             G                 | G                  | |
 *     + - - - - - - - - - - - - - - - - - - - -+          |                T3 |                  | |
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
 *
 * What moves a cell:
 *
 *  A cell is wanted loaded, or wanted in the scene, when the last gather of its container stamped its LoadFrame, or its
 *  InitFrame, with the frame of the update (FStreamingCellInstance). The state machine only reads these two stamps and
 *  the two sets the gather gives it: it does not look at the other cells. The container applies the rules between a cell,
 *  its prerequisites (the cells of the parents of its entities) and its dependents, by what it stamps and what it puts in
 *  the sets (FEntityStreamingContainerSpatialIndex::GatherIntersectingCells):
 *
 *   - T1, load (Unloaded -> Loading): every prerequisite is Loaded, Initialize or Initialized. A prerequisite does not have
 *     to be in the scene, so the cells below a cell that is only kept loaded are loaded too.
 *   - T2, init (Loaded -> PendingInit): every prerequisite is Initialized, as the entities of the cell are added to entities
 *     of its prerequisites. Until then the cell is not stamped for init, and stays Loaded.
 *   - T3, uninit (Initialized -> PendingUninit): every dependent is Unloaded, Loading or Loaded, and none is wanted in the
 *     scene. A dependent that is only loaded does not keep its prerequisites in the scene.
 *   - T4, unload (Loaded -> Unloaded, and the end of PendingInit and Uninitialize): every dependent is Unloaded. While one
 *     is not, or is about to be loaded, the cell is stamped for load and stays Loaded.
 *
 *  So a cell that is wanted loaded but not in the scene (a streaming filter in the LoadOnly state, or a streaming source
 *  that does not initialize) rests in Loaded with the cells below it, and a cell never rests in a state further than
 *  its prerequisites: Initialized under Initialized, Loaded under Loaded or Initialized.
 *
 *  The game thread reads the stamps while the task writes them. When it ends a PendingInit or an Uninitialize on a
 *  stamp that is one update old, a cell can be unloaded while a dependent is still Loaded: the dependent then waits in
 *  Loaded, as the init rule holds it until the cell is back in the scene.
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