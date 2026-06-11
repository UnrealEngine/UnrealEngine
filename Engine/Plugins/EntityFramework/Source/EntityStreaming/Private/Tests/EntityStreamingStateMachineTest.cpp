// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Streaming/EntityStreamingStateMachine.h"
#include "Streaming/EntityStreamingAssetUserData.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Streaming/EntityStreamingContext.h"

#include "Engine/Level.h"
#include "Engine/World.h"

#define TEST_NAME_ROOT "System.Engine.EntityStreaming"

/**
 * Test access helper for FEntityStreamingStateMachine.
 * Provides access to the private SetStreamingCellState method and queue state.
 * Declared at global scope to match the friend declaration in EntityStreamingStateMachine.h.
 */
struct FEntityStreamingStateMachineTestAccess
{
	using EState = FStreamingCellInstance::EState;

	static void SetStreamingCellState(FEntityStreamingStateMachine& StateMachine, TNotNull<FStreamingCellInstance*> Cell, EState TargetState)
	{
		StateMachine.SetStreamingCellState(Cell, TargetState);
	}

	static int32 GetLoadedQueueNum(const FEntityStreamingStateMachine& StateMachine)
	{
		return StateMachine.LoadedQueue.Num();
	}

	static bool DequeueLoaded(FEntityStreamingStateMachine& StateMachine, FStreamingCellInstance*& OutCell)
	{
		return StateMachine.LoadedQueue.Dequeue(OutCell);
	}

	static bool DequeuePendingInit(FEntityStreamingStateMachine& StateMachine, FStreamingCellInstance*& OutCell)
	{
		return StateMachine.PendingInitQueue.Dequeue(OutCell);
	}

	static bool DequeuePendingUninit(FEntityStreamingStateMachine& StateMachine, FStreamingCellInstance*& OutCell)
	{
		return StateMachine.PendingUninitQueue.Dequeue(OutCell);
	}

	static void SetInitializeCell(FEntityStreamingStateMachine& StateMachine, FStreamingCellInstance* Cell)
	{
		StateMachine.InitializeCell = Cell;
	}

	static void SetUninitializeCell(FEntityStreamingStateMachine& StateMachine, FStreamingCellInstance* Cell)
	{
		StateMachine.UninitializeCell = Cell;
	}
};

namespace EntityStreamingTests
{

using EState = FStreamingCellInstance::EState;

/** Helper to set up a FStreamingCellInstance with the given initial state and a valid streaming context. */
static void InitCellInstance(FStreamingCellInstance& Cell, UEntityStreamingAssetUserData* AssetUserData, EState InitialState)
{
	static const TArray<FEntityStreamingContext::FAsyncLoadRequest> EmptyRequests;
	Cell.State = InitialState;
	Cell.AssetUserData = AssetUserData;
	Cell.StreamingContext = MakeUnique<FEntityStreamingContext>(EmptyRequests, TEXT("Test"));
}

/**
 * Tests that the NumTransitioningCells bookkeeping is correctly maintained across
 * all state transitions in FEntityStreamingStateMachine::SetStreamingCellState.
 *
 * Validates:
 * - Entering transitory states increments NumTransitioningCells
 * - Entering stable states decrements NumTransitioningCells
 * - The LoadedQueue deferred cleanup pattern works correctly
 * - Full lifecycle transitions result in a balanced counter (returns to 0)
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingStateMachineTransitionBookkeepingTest, TEST_NAME_ROOT ".StateMachine.TransitionBookkeeping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingStateMachineTransitionBookkeepingTest::RunTest(const FString& Parameters)
{
	// Create a minimal test world and level for the state machine
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestWorld)
	{
		AddError(TEXT("Failed to create test world"));
		return false;
	}

	ULevel* TestLevel = TestWorld->PersistentLevel;

	// Create the state machine. Set flushing mode so all thread checks pass on game thread.
	FEntityStreamingStateMachine StateMachine(TestLevel);
	StateMachine.SetIsFlushingStreaming_GameThread(true);

	// Create a minimal UEntityStreamingAssetUserData to hold NumTransitioningCells
	UEntityStreamingAssetUserData* AssetUserData = NewObject<UEntityStreamingAssetUserData>();
	FEntityStreamingCell StreamingCellData;
	StreamingCellData.Guid = FGuid::NewGuid();
	StreamingCellData.Bounds = FBox(FVector::ZeroVector, FVector::OneVector);
	AssetUserData->StreamingCells.Add(StreamingCellData);

	// ============================================================================
	// Test 1: Unloaded → Loading (transitory entry: should increment)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);

		TestEqual(TEXT("1. Initial NumTransitioningCells"), AssetUserData->NumTransitioningCells.load(), 0);
		TestFalse(TEXT("1. Initial bIsTransitioning"), Cell.bIsTransitioning);

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);

		TestEqual(TEXT("1. State after transition"), Cell.State, EState::Loading);
		TestTrue(TEXT("1. bIsTransitioning after Unloaded->Loading"), Cell.bIsTransitioning);
		TestEqual(TEXT("1. NumTransitioningCells after Unloaded->Loading"), AssetUserData->NumTransitioningCells.load(), 1);

		// Cleanup: Loading → Unloaded
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Unloaded);
		TestEqual(TEXT("1. NumTransitioningCells after cleanup"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 2: Loading → Loaded (enqueues to LoadedQueue, bookkeeping deferred)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		TestEqual(TEXT("2. NumTransitioningCells after Loading"), AssetUserData->NumTransitioningCells.load(), 1);
		TestTrue(TEXT("2. bIsTransitioning after Loading"), Cell.bIsTransitioning);

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		TestEqual(TEXT("2. State after Loading->Loaded"), Cell.State, EState::Loaded);
		// Bookkeeping is deferred — bIsTransitioning and NumTransitioningCells are NOT yet cleared
		TestTrue(TEXT("2. bIsTransitioning still set (deferred cleanup)"), Cell.bIsTransitioning);
		TestEqual(TEXT("2. NumTransitioningCells still elevated (deferred)"), AssetUserData->NumTransitioningCells.load(), 1);

		// Verify cell was enqueued to LoadedQueue
		TestEqual(TEXT("2. LoadedQueue should have 1 cell"), FEntityStreamingStateMachineTestAccess::GetLoadedQueueNum(StateMachine), 1);

		// Simulate the LoadedQueue processing: cell stays Loaded (no InitFrame/LoadFrame match)
		FStreamingCellInstance* DequeuedCell = nullptr;
		TestTrue(TEXT("2. Dequeue from LoadedQueue"), FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell));
		TestTrue(TEXT("2. Dequeued correct cell"), DequeuedCell == &Cell);

		// Manually do the "stay Loaded" cleanup (matches UpdateStreamingState_TaskThread logic)
		if (DequeuedCell->bIsTransitioning)
		{
			DequeuedCell->bIsTransitioning = false;
			DequeuedCell->AssetUserData->NumTransitioningCells--;
		}
		TestFalse(TEXT("2. bIsTransitioning after LoadedQueue cleanup"), Cell.bIsTransitioning);
		TestEqual(TEXT("2. NumTransitioningCells after LoadedQueue cleanup"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 3: Full forward lifecycle: Unloaded → Loading → Loaded → PendingInit → Initialize → Initialized
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		// Unloaded → Loading
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		TestEqual(TEXT("3. NumTransitioningCells after Loading"), AssetUserData->NumTransitioningCells.load(), 1);

		// Loading → Loaded
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);

		// Loaded → PendingInit (via dequeue)
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);
		// Loaded → PendingInit: should keep transitioning (already set)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingInit);
		TestTrue(TEXT("3. bIsTransitioning after Loaded->PendingInit"), Cell.bIsTransitioning);
		TestEqual(TEXT("3. NumTransitioningCells after PendingInit"), AssetUserData->NumTransitioningCells.load(), 1);

		// PendingInit → Initialize (requires InitializeCell to be set)
		FEntityStreamingStateMachineTestAccess::SetInitializeCell(StateMachine, &Cell);
		FEntityStreamingStateMachineTestAccess::DequeuePendingInit(StateMachine, DequeuedCell);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Initialize);
		TestTrue(TEXT("3. bIsTransitioning after Initialize"), Cell.bIsTransitioning);
		TestEqual(TEXT("3. NumTransitioningCells after Initialize"), AssetUserData->NumTransitioningCells.load(), 1);

		// Initialize → Initialized (stable: should decrement)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Initialized);
		TestFalse(TEXT("3. bIsTransitioning after Initialized"), Cell.bIsTransitioning);
		TestEqual(TEXT("3. NumTransitioningCells after Initialized"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 4: Full reverse lifecycle: Initialized → PendingUninit → Uninitialize → Unloaded
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Initialized);
		// Sentinel value: SetStreamingCellState checks !LoadedEntities.IsEmpty() in the Uninitialize state.
		// TArray::Empty() only resets the count without dereferencing stored pointers.
		Cell.LoadedEntities.Add(reinterpret_cast<verse::entity*>(1));
		AssetUserData->NumTransitioningCells = 0;

		// Initialized → PendingUninit
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingUninit);
		TestTrue(TEXT("4. bIsTransitioning after PendingUninit"), Cell.bIsTransitioning);
		TestEqual(TEXT("4. NumTransitioningCells after PendingUninit"), AssetUserData->NumTransitioningCells.load(), 1);

		// PendingUninit → Uninitialize (requires UninitializeCell to be set)
		FEntityStreamingStateMachineTestAccess::SetUninitializeCell(StateMachine, &Cell);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeuePendingUninit(StateMachine, DequeuedCell);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Uninitialize);
		TestTrue(TEXT("4. bIsTransitioning after Uninitialize"), Cell.bIsTransitioning);
		TestEqual(TEXT("4. NumTransitioningCells after Uninitialize"), AssetUserData->NumTransitioningCells.load(), 1);

		// Uninitialize → Unloaded (stable: should decrement)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Unloaded);
		TestFalse(TEXT("4. bIsTransitioning after Unloaded"), Cell.bIsTransitioning);
		TestEqual(TEXT("4. NumTransitioningCells after Unloaded"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 5: Uninitialize → Loaded (BugHawk claim #2: bookkeeping via LoadedQueue)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Initialized);
		Cell.LoadedEntities.Add(reinterpret_cast<verse::entity*>(1)); // Sentinel (see Test 4 comment)
		AssetUserData->NumTransitioningCells = 0;

		// Get to Uninitialize state
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingUninit);
		FEntityStreamingStateMachineTestAccess::SetUninitializeCell(StateMachine, &Cell);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeuePendingUninit(StateMachine, DequeuedCell);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Uninitialize);
		TestEqual(TEXT("5. NumTransitioningCells at Uninitialize"), AssetUserData->NumTransitioningCells.load(), 1);
		TestTrue(TEXT("5. bIsTransitioning at Uninitialize"), Cell.bIsTransitioning);

		// Uninitialize → Loaded (deferred cleanup via LoadedQueue)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		TestEqual(TEXT("5. State after Uninitialize->Loaded"), Cell.State, EState::Loaded);
		// Bookkeeping is deferred — still transitioning
		TestTrue(TEXT("5. bIsTransitioning still set (deferred via LoadedQueue)"), Cell.bIsTransitioning);
		TestEqual(TEXT("5. NumTransitioningCells still elevated (deferred)"), AssetUserData->NumTransitioningCells.load(), 1);

		// Process LoadedQueue: simulate "stay Loaded" path
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);
		if (DequeuedCell->bIsTransitioning)
		{
			DequeuedCell->bIsTransitioning = false;
			DequeuedCell->AssetUserData->NumTransitioningCells--;
		}
		TestFalse(TEXT("5. bIsTransitioning after LoadedQueue cleanup"), Cell.bIsTransitioning);
		TestEqual(TEXT("5. NumTransitioningCells after LoadedQueue cleanup"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 6: PendingInit → Loaded (BugHawk claim #1: bookkeeping via LoadedQueue)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		// Get to PendingInit
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingInit);
		FEntityStreamingStateMachineTestAccess::SetInitializeCell(StateMachine, &Cell);
		FEntityStreamingStateMachineTestAccess::DequeuePendingInit(StateMachine, DequeuedCell);

		TestEqual(TEXT("6. NumTransitioningCells at PendingInit"), AssetUserData->NumTransitioningCells.load(), 1);
		TestTrue(TEXT("6. bIsTransitioning at PendingInit"), Cell.bIsTransitioning);

		// PendingInit → Loaded (deferred cleanup via LoadedQueue)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		TestEqual(TEXT("6. State after PendingInit->Loaded"), Cell.State, EState::Loaded);
		// Bookkeeping is deferred
		TestTrue(TEXT("6. bIsTransitioning still set (deferred via LoadedQueue)"), Cell.bIsTransitioning);
		TestEqual(TEXT("6. NumTransitioningCells still elevated (deferred)"), AssetUserData->NumTransitioningCells.load(), 1);

		// Process LoadedQueue: simulate "stay Loaded" path
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);
		if (DequeuedCell->bIsTransitioning)
		{
			DequeuedCell->bIsTransitioning = false;
			DequeuedCell->AssetUserData->NumTransitioningCells--;
		}
		TestFalse(TEXT("6. bIsTransitioning after LoadedQueue cleanup"), Cell.bIsTransitioning);
		TestEqual(TEXT("6. NumTransitioningCells after LoadedQueue cleanup"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 7: Loading → Unloaded (cancel/fail: should decrement)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		TestEqual(TEXT("7. NumTransitioningCells after Loading"), AssetUserData->NumTransitioningCells.load(), 1);

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Unloaded);
		TestFalse(TEXT("7. bIsTransitioning after Loading->Unloaded"), Cell.bIsTransitioning);
		TestEqual(TEXT("7. NumTransitioningCells after Loading->Unloaded"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 8: Loaded → Unloaded (direct unload from Loaded: conditional cleanup)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		// Go through Loading → Loaded to get bIsTransitioning=true
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);

		TestTrue(TEXT("8. bIsTransitioning before Loaded->Unloaded"), Cell.bIsTransitioning);
		TestEqual(TEXT("8. NumTransitioningCells before Loaded->Unloaded"), AssetUserData->NumTransitioningCells.load(), 1);

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Unloaded);
		TestFalse(TEXT("8. bIsTransitioning after Loaded->Unloaded"), Cell.bIsTransitioning);
		TestEqual(TEXT("8. NumTransitioningCells after Loaded->Unloaded"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 9: PendingInit → Unloaded (direct: should decrement)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingInit);
		FEntityStreamingStateMachineTestAccess::SetInitializeCell(StateMachine, &Cell);
		FEntityStreamingStateMachineTestAccess::DequeuePendingInit(StateMachine, DequeuedCell);

		TestEqual(TEXT("9. NumTransitioningCells at PendingInit"), AssetUserData->NumTransitioningCells.load(), 1);

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Unloaded);
		TestFalse(TEXT("9. bIsTransitioning after PendingInit->Unloaded"), Cell.bIsTransitioning);
		TestEqual(TEXT("9. NumTransitioningCells after PendingInit->Unloaded"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 10: PendingUninit → Initialized (cancel uninit: should decrement)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Initialized);
		// LoadedEntities only needs to be non-empty for checks in the Uninitialize state;
		// PendingUninit->Initialized does not touch LoadedEntities. Use a sentinel value
		// since TArray::Empty() does not dereference the pointers.
		Cell.LoadedEntities.Add(reinterpret_cast<verse::entity*>(1));
		AssetUserData->NumTransitioningCells = 0;

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingUninit);
		FEntityStreamingStateMachineTestAccess::SetUninitializeCell(StateMachine, &Cell);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeuePendingUninit(StateMachine, DequeuedCell);

		TestEqual(TEXT("10. NumTransitioningCells at PendingUninit"), AssetUserData->NumTransitioningCells.load(), 1);
		TestTrue(TEXT("10. bIsTransitioning at PendingUninit"), Cell.bIsTransitioning);

		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Initialized);
		TestFalse(TEXT("10. bIsTransitioning after PendingUninit->Initialized"), Cell.bIsTransitioning);
		TestEqual(TEXT("10. NumTransitioningCells after cancel uninit"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 11: Loaded → PendingInit with bIsTransitioning=false (re-request from stable Loaded)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		// Drive to Loaded and clear transitioning via LoadedQueue (simulate "stay Loaded" path)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);
		// Manually clear transitioning (matches UpdateStreamingState_TaskThread "stay Loaded" branch)
		DequeuedCell->bIsTransitioning = false;
		DequeuedCell->AssetUserData->NumTransitioningCells--;

		TestFalse(TEXT("11. bIsTransitioning is false at Loaded"), Cell.bIsTransitioning);
		TestEqual(TEXT("11. NumTransitioningCells is 0 at stable Loaded"), AssetUserData->NumTransitioningCells.load(), 0);

		// Loaded → PendingInit with bIsTransitioning=false should increment
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingInit);
		TestTrue(TEXT("11. bIsTransitioning after Loaded->PendingInit"), Cell.bIsTransitioning);
		TestEqual(TEXT("11. NumTransitioningCells after Loaded->PendingInit"), AssetUserData->NumTransitioningCells.load(), 1);

		// Cleanup
		FEntityStreamingStateMachineTestAccess::SetInitializeCell(StateMachine, &Cell);
		FEntityStreamingStateMachineTestAccess::DequeuePendingInit(StateMachine, DequeuedCell);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Unloaded);
	}

	// ============================================================================
	// Test 12: Loaded → Unloaded with bIsTransitioning=false (no decrement needed)
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		// Drive to Loaded and clear transitioning via LoadedQueue
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);
		DequeuedCell->bIsTransitioning = false;
		DequeuedCell->AssetUserData->NumTransitioningCells--;

		TestFalse(TEXT("12. bIsTransitioning is false at Loaded"), Cell.bIsTransitioning);
		TestEqual(TEXT("12. NumTransitioningCells is 0 at stable Loaded"), AssetUserData->NumTransitioningCells.load(), 0);

		// Loaded → Unloaded should NOT decrement (already 0)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Unloaded);
		TestFalse(TEXT("12. bIsTransitioning after Loaded->Unloaded"), Cell.bIsTransitioning);
		TestEqual(TEXT("12. NumTransitioningCells stays 0"), AssetUserData->NumTransitioningCells.load(), 0);
	}

	// ============================================================================
	// Test 13: PendingInit → Initialize in isolation
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Unloaded);
		AssetUserData->NumTransitioningCells = 0;

		// Drive to PendingInit
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loading);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Loaded);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeueLoaded(StateMachine, DequeuedCell);
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingInit);
		FEntityStreamingStateMachineTestAccess::SetInitializeCell(StateMachine, &Cell);
		FEntityStreamingStateMachineTestAccess::DequeuePendingInit(StateMachine, DequeuedCell);

		TestTrue(TEXT("13. bIsTransitioning at PendingInit"), Cell.bIsTransitioning);
		TestEqual(TEXT("13. NumTransitioningCells at PendingInit"), AssetUserData->NumTransitioningCells.load(), 1);

		// PendingInit → Initialize: no bookkeeping change (stays transitioning)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Initialize);
		TestTrue(TEXT("13. bIsTransitioning unchanged after PendingInit->Initialize"), Cell.bIsTransitioning);
		TestEqual(TEXT("13. NumTransitioningCells unchanged after PendingInit->Initialize"), AssetUserData->NumTransitioningCells.load(), 1);

		// Cleanup
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Initialized);
	}

	// ============================================================================
	// Test 14: PendingUninit → Uninitialize in isolation
	// ============================================================================
	{
		FStreamingCellInstance Cell(AssetUserData->StreamingCells[0]);
		InitCellInstance(Cell, AssetUserData, EState::Initialized);
		Cell.LoadedEntities.Add(reinterpret_cast<verse::entity*>(1)); // Sentinel (see Test 4 comment)
		AssetUserData->NumTransitioningCells = 0;

		// Drive to PendingUninit
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::PendingUninit);
		FEntityStreamingStateMachineTestAccess::SetUninitializeCell(StateMachine, &Cell);
		FStreamingCellInstance* DequeuedCell = nullptr;
		FEntityStreamingStateMachineTestAccess::DequeuePendingUninit(StateMachine, DequeuedCell);

		TestTrue(TEXT("14. bIsTransitioning at PendingUninit"), Cell.bIsTransitioning);
		TestEqual(TEXT("14. NumTransitioningCells at PendingUninit"), AssetUserData->NumTransitioningCells.load(), 1);

		// PendingUninit → Uninitialize: no bookkeeping change (stays transitioning)
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Uninitialize);
		TestTrue(TEXT("14. bIsTransitioning unchanged after PendingUninit->Uninitialize"), Cell.bIsTransitioning);
		TestEqual(TEXT("14. NumTransitioningCells unchanged after PendingUninit->Uninitialize"), AssetUserData->NumTransitioningCells.load(), 1);

		// Cleanup
		FEntityStreamingStateMachineTestAccess::SetStreamingCellState(StateMachine, &Cell, EState::Unloaded);
	}

	// ============================================================================
	// Test 15: IsActive() integration — should return false when counter is 0
	// ============================================================================
	{
		AssetUserData->NumTransitioningCells = 0;
		TestFalse(TEXT("15. IsActive() when NumTransitioningCells==0"), AssetUserData->IsActive());

		AssetUserData->NumTransitioningCells = 1;
		TestTrue(TEXT("15. IsActive() when NumTransitioningCells==1"), AssetUserData->IsActive());

		AssetUserData->NumTransitioningCells = 0;
	}

	// Cleanup
	StateMachine.SetIsFlushingStreaming_GameThread(false);
	TestWorld->DestroyWorld(false);

	return true;
}

} // namespace EntityStreamingTests

#endif // WITH_DEV_AUTOMATION_TESTS
