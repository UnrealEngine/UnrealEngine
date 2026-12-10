// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EntityStreamingSubsystem.h"
#include "Streaming/EntityStreamingAssetUserData.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Streaming/EntityStreamingContainerSpatialIndex.h"
#include "Streaming/EntityStreamingContext.h"
#include "Streaming/Entity/EntityStreamingCellEntity.h"

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Subsystems/SubsystemCollection.h"
#include "UObject/UObjectGlobals.h"

#include <atomic>

#define TEST_NAME_ROOT "System.Engine.EntityStreaming"

/**
 * Test access helper for UEntityStreamingSubsystem.
 * Declared at global scope to match the friend declaration in EntityStreamingSubsystem.h.
 */
struct FEntityStreamingSubsystemTestAccess
{
	static void SetDeltaSeconds(UEntityStreamingSubsystem& Subsystem, double DeltaSeconds)
	{
		Subsystem.DeltaSeconds = DeltaSeconds;
	}

	static void UpdateStreamingState(UEntityStreamingSubsystem& Subsystem)
	{
		Subsystem.OnUpdateStreamingState();
		Subsystem.UpdateStreamingTask.Wait();
	}

	static void FlushStreaming(UEntityStreamingSubsystem& Subsystem)
	{
		Subsystem.OnFlushStreaming();
	}

	/** Returns how many times the subsystem looked for cells to load or unload. */
	static uint32 GetNumStreamingUpdates(const UEntityStreamingSubsystem& Subsystem)
	{
		return Subsystem.UpdateStreamingTaskFrame;
	}

	/** Registers a container for a level, as the add notification of its level entity does. */
	static void AddContainer(UEntityStreamingSubsystem& Subsystem, ULevel* Level, TUniquePtr<IEntityStreamingContainerInterface> ContainerInterface)
	{
		UEntityStreamingSubsystem::FContainerInstance ContainerInstance;
		ContainerInstance.ContainerInterface = MoveTemp(ContainerInterface);
		ContainerInstance.CellInterface = MakeUnique<FEntityStreamingCellEntity>(Level);
		Subsystem.EntityContainersStreamingData.Emplace(Level) = MoveTemp(ContainerInstance);
	}

	static void RemoveContainer(UEntityStreamingSubsystem& Subsystem, ULevel* Level)
	{
		Subsystem.RemoveContainer(Level);
	}

	static void NotifyLevelRemovedFromWorld(UEntityStreamingSubsystem& Subsystem, ULevel* Level, UWorld* World)
	{
		Subsystem.OnLevelRemovedFromWorld(Level, World);
	}

	static bool HasContainer(const UEntityStreamingSubsystem& Subsystem, const ULevel* Level)
	{
		return Subsystem.EntityContainersStreamingData.Contains(Level);
	}

	static void DiscardCellsInTransit(UEntityStreamingSubsystem& Subsystem, const ULevel* Level)
	{
		Subsystem.DiscardCellsInTransit(Level);
	}

	static void SetStreamingStateInterface(UEntityStreamingSubsystem& Subsystem, TUniquePtr<IEntityStreamingStateInterface> StateInterface)
	{
		Subsystem.StreamingStateInterface = MoveTemp(StateInterface);
	}

	/**
	 * Deinitializes the subsystem as its world does when it goes away without flushing streaming first.
	 * The subsystem is left in a state its world can deinitialize again.
	 */
	static void Deinitialize(UEntityStreamingSubsystem& Subsystem)
	{
		Subsystem.Deinitialize();

		FObjectSubsystemCollection<UWorldSubsystem> Collection;
		Subsystem.Initialize(Collection);
	}
};

namespace EntityStreamingTests
{

/** Creates a game world with a world context, and destroys both when it goes out of scope. */
struct FScopedGameWorld
{
	FScopedGameWorld()
	{
		FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
		World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
		WorldContext.SetCurrentWorld(World);
	}

	~FScopedGameWorld()
	{
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		GEngine->DestroyWorldContext(World);
	}

	UWorld* World = nullptr;
};

/**
 * A UEFN island is not the persistent level of its game world. It is streamed into a host map, after the world and
 * its subsystems are created. The subsystem has to be there by then, or nothing loads the entities of that island.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingSubsystemGameWorldTest, TEST_NAME_ROOT ".Subsystem.GameWorldWithoutStreamingDataOnItsPersistentLevel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingSubsystemGameWorldTest::RunTest(const FString& Parameters)
{
	FScopedGameWorld GameWorld;

	TestFalse(TEXT("The persistent level has entity streaming data"), GameWorld.World->PersistentLevel->HasAssetUserData<UEntityStreamingAssetUserData>());
	TestNotNull(TEXT("Entity streaming subsystem of the game world"), GameWorld.World->GetSubsystem<UEntityStreamingSubsystem>());

	return true;
}

/**
 * Every game world has the subsystem, and most of them never stream an entity. For those, a streaming update or flush
 * must do nothing. A flush can be reached from a Verse transaction, where streaming work is not allowed.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingSubsystemIdleTest, TEST_NAME_ROOT ".Subsystem.IdleWithoutStreamingData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingSubsystemIdleTest::RunTest(const FString& Parameters)
{
	FScopedGameWorld GameWorld;

	UEntityStreamingSubsystem* Subsystem = GameWorld.World->GetSubsystem<UEntityStreamingSubsystem>();
	if (!TestNotNull(TEXT("Entity streaming subsystem of the game world"), Subsystem))
	{
		return false;
	}

	FEntityStreamingSubsystemTestAccess::FlushStreaming(*Subsystem);
	TestEqual(TEXT("Streaming updates after a flush"), FEntityStreamingSubsystemTestAccess::GetNumStreamingUpdates(*Subsystem), 0u);

	// The subsystem keeps the delta time of its last tick. Set one, as if it had streamed a level that is gone now.
	FEntityStreamingSubsystemTestAccess::SetDeltaSeconds(*Subsystem, 0.1);
	FEntityStreamingSubsystemTestAccess::UpdateStreamingState(*Subsystem);
	TestEqual(TEXT("Streaming updates after an update"), FEntityStreamingSubsystemTestAccess::GetNumStreamingUpdates(*Subsystem), 0u);

	return true;
}

#if WITH_EDITOR

/** Asset user data with the always loaded container cell and one spatial cell that depends on it. */
static UEntityStreamingAssetUserData* MakeSubsystemTestAssetUserData(ULevel* Level)
{
	UEntityStreamingAssetUserData* AssetUserData = NewObject<UEntityStreamingAssetUserData>(Level);

	FEntityStreamingCell ContainerCell;
	ContainerCell.Guid = FGuid::NewGuid();
	ContainerCell.Bounds = FBox(FVector::ZeroVector, FVector(100.0));
	ContainerCell.bIsSpatial = false;
	ContainerCell.Dependents = { 1 };
	AssetUserData->StreamingCells.Add(ContainerCell);

	FEntityStreamingCell SpatialCell;
	SpatialCell.Guid = FGuid::NewGuid();
	SpatialCell.Bounds = FBox(FVector::ZeroVector, FVector(100.0));
	SpatialCell.bIsSpatial = true;
	SpatialCell.StreamingDistance = 1000.0;
	SpatialCell.Prerequisites = { 0 };
	AssetUserData->StreamingCells.Add(SpatialCell);

	return AssetUserData;
}

/** Creates a container for the asset user data, and returns its spatial cell in OutSpatialCell. */
static TUniquePtr<IEntityStreamingContainerInterface> MakeSubsystemTestContainer(UEntityStreamingAssetUserData* AssetUserData, FStreamingCellInstance*& OutSpatialCell)
{
	TUniquePtr<FEntityStreamingContainerSpatialIndex> Container = MakeUnique<FEntityStreamingContainerSpatialIndex>(AssetUserData);
	Container->InitStreaming(EStreamingGenerationType::PlayInEditor);

	// The unloaded cell a source needs is the spatial cell.
	TArray<IEntityStreamingContainerInterface::FStreamContext> StreamContexts;
	StreamContexts.Add({ .Location = FVector::ZeroVector, .Rotation = FRotator::ZeroRotator, .Velocity = FVector::ZeroVector, .Radius = 50000.0, .bInit = true });
	Container->UpdateStreaming({ .NetMode = NM_Standalone, .DeltaSeconds = 1.0, .StreamContexts = StreamContexts });

	TSet<FStreamingCellInstance*> UnloadedIntersectingSet;
	TSet<FStreamingCellInstance*> InitializedNonIntersectingSet;
	Container->GatherIntersectingCells(0, UnloadedIntersectingSet, InitializedNonIntersectingSet);

	OutSpatialCell = nullptr;
	if (UnloadedIntersectingSet.Num() == 1)
	{
		OutSpatialCell = *UnloadedIntersectingSet.CreateIterator();
	}

	return Container;
}

/** State interface that only reports the cells it is asked to discard. */
class FRecordingStateInterface : public IEntityStreamingStateInterface
{
public:
	FRecordingStateInterface(ULevel* InLevel, TFunction<void(TConstArrayView<FStreamingCellInstance*>)> InOnDiscardCells)
		: IEntityStreamingStateInterface(InLevel)
		, OnDiscardCells(MoveTemp(InOnDiscardCells))
	{}

	virtual void UpdateStreamingState_GameThread(uint32 InUpdateStreamingTaskFrame) override
	{}

	virtual void UpdateStreamingState_TaskThread(uint32 InUpdateStreamingTaskFrame, const TSet<FStreamingCellInstance*>& InUnloadedIntersectingSet, const TSet<FStreamingCellInstance*>& InInitializedNonIntersectingSet) override
	{}

	virtual void DiscardCells_GameThread(TConstArrayView<FStreamingCellInstance*> InCells) override
	{
		OnDiscardCells(InCells);
	}

private:
	TFunction<void(TConstArrayView<FStreamingCellInstance*>)> OnDiscardCells;
};

/**
 * The state machine queues and the async loader refer to the cells that are loading, loaded, or being initialized or uninitialized.
 * They have to forget those cells before the container that owns them is destroyed.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingSubsystemRemoveContainerTest, TEST_NAME_ROOT ".Subsystem.RemoveContainerWithCellsInTransit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingSubsystemRemoveContainerTest::RunTest(const FString& Parameters)
{
	FScopedGameWorld GameWorld;
	ULevel* Level = GameWorld.World->PersistentLevel;

	UEntityStreamingSubsystem* Subsystem = GameWorld.World->GetSubsystem<UEntityStreamingSubsystem>();
	if (!TestNotNull(TEXT("Entity streaming subsystem of the game world"), Subsystem))
	{
		return false;
	}

	UEntityStreamingAssetUserData* AssetUserData = MakeSubsystemTestAssetUserData(Level);
	const TArray<FEntityStreamingContext::FAsyncLoadRequest> NoRequests;

	// The cells in transit are discarded: a loaded cell is unloaded, and the container stays until it is removed.
	{
		FStreamingCellInstance* SpatialCell = nullptr;
		FEntityStreamingSubsystemTestAccess::AddContainer(*Subsystem, Level, MakeSubsystemTestContainer(AssetUserData, SpatialCell));
		if (!TestNotNull(TEXT("Spatial cell of the container"), SpatialCell))
		{
			return false;
		}

		SpatialCell->StreamingContext = MakeUnique<FEntityStreamingContext>(NoRequests, TEXT("FEntityStreamingSubsystemRemoveContainerTest"));
		SpatialCell->State = FStreamingCellInstance::EState::Loaded;

		FEntityStreamingSubsystemTestAccess::DiscardCellsInTransit(*Subsystem, Level);

		// The container owns the cell.
		if (!TestTrue(TEXT("Container registered after its cells were discarded"), FEntityStreamingSubsystemTestAccess::HasContainer(*Subsystem, Level)))
		{
			return false;
		}

		// The subsystem changes the state of the cell through its container, which static analysis does not see.
		TestTrue(TEXT("The loaded cell is unloaded"), SpatialCell->State == FStreamingCellInstance::EState::Unloaded); //-V547
		TestFalse(TEXT("The unloaded cell has a streaming context"), SpatialCell->StreamingContext.IsValid());

		FEntityStreamingSubsystemTestAccess::RemoveContainer(*Subsystem, Level);
		TestFalse(TEXT("Container registered after its removal"), FEntityStreamingSubsystemTestAccess::HasContainer(*Subsystem, Level));
	}

	// Removing the container discards its cells in transit first, while the container still owns them.
	{
		FStreamingCellInstance* SpatialCell = nullptr;
		FEntityStreamingSubsystemTestAccess::AddContainer(*Subsystem, Level, MakeSubsystemTestContainer(AssetUserData, SpatialCell));
		if (!TestNotNull(TEXT("Spatial cell of the container"), SpatialCell))
		{
			return false;
		}

		SpatialCell->StreamingContext = MakeUnique<FEntityStreamingContext>(NoRequests, TEXT("FEntityStreamingSubsystemRemoveContainerTest"));
		SpatialCell->State = FStreamingCellInstance::EState::Loaded;

		int32 NumDiscards = 0;
		bool bDiscardedTheSpatialCell = false;
		bool bContainerRegisteredWhenDiscarding = false;
		FEntityStreamingSubsystemTestAccess::SetStreamingStateInterface(*Subsystem, MakeUnique<FRecordingStateInterface>(Level,
			[&NumDiscards, &bDiscardedTheSpatialCell, &bContainerRegisteredWhenDiscarding, Subsystem, Level, SpatialCell](TConstArrayView<FStreamingCellInstance*> DiscardedCells)
			{
				NumDiscards++;
				bDiscardedTheSpatialCell = (DiscardedCells.Num() == 1) && (DiscardedCells[0] == SpatialCell);
				bContainerRegisteredWhenDiscarding = FEntityStreamingSubsystemTestAccess::HasContainer(*Subsystem, Level);
			}));

		FEntityStreamingSubsystemTestAccess::RemoveContainer(*Subsystem, Level);

		TestEqual(TEXT("Discards of cells in transit when the container is removed"), NumDiscards, 1);
		TestTrue(TEXT("The cell in transit is the one discarded"), bDiscardedTheSpatialCell);
		TestTrue(TEXT("The container is registered while its cells are discarded"), bContainerRegisteredWhenDiscarding);
		TestFalse(TEXT("Container registered after its removal"), FEntityStreamingSubsystemTestAccess::HasContainer(*Subsystem, Level));

		// With nothing left to stream, the subsystem is idle again.
		const uint32 IdleFrame = FEntityStreamingSubsystemTestAccess::GetNumStreamingUpdates(*Subsystem);
		FEntityStreamingSubsystemTestAccess::SetDeltaSeconds(*Subsystem, 0.1);
		FEntityStreamingSubsystemTestAccess::UpdateStreamingState(*Subsystem);
		TestEqual(TEXT("Streaming updates once the container is removed"), FEntityStreamingSubsystemTestAccess::GetNumStreamingUpdates(*Subsystem), IdleFrame);
	}

	return true;
}

/**
 * A level entity whose scene add was deferred sends the add notification, but no remove notification if its level leaves the world before the add
 * happens. The container of that level must not stay behind: it points to the level and its asset user data.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingSubsystemLevelRemovedTest, TEST_NAME_ROOT ".Subsystem.LevelRemovedWithoutRemoveNotification", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingSubsystemLevelRemovedTest::RunTest(const FString& Parameters)
{
	FScopedGameWorld GameWorld;
	FScopedGameWorld OtherGameWorld;
	ULevel* Level = GameWorld.World->PersistentLevel;

	UEntityStreamingSubsystem* Subsystem = GameWorld.World->GetSubsystem<UEntityStreamingSubsystem>();
	if (!TestNotNull(TEXT("Entity streaming subsystem of the game world"), Subsystem))
	{
		return false;
	}

	FStreamingCellInstance* SpatialCell = nullptr;
	FEntityStreamingSubsystemTestAccess::AddContainer(*Subsystem, Level, MakeSubsystemTestContainer(MakeSubsystemTestAssetUserData(Level), SpatialCell));

	FEntityStreamingSubsystemTestAccess::NotifyLevelRemovedFromWorld(*Subsystem, Level, OtherGameWorld.World);
	TestTrue(TEXT("Container registered after a level left another world"), FEntityStreamingSubsystemTestAccess::HasContainer(*Subsystem, Level));

	FEntityStreamingSubsystemTestAccess::NotifyLevelRemovedFromWorld(*Subsystem, Level, GameWorld.World);
	TestFalse(TEXT("Container registered after its level left the world"), FEntityStreamingSubsystemTestAccess::HasContainer(*Subsystem, Level));

	return true;
}

/** State interface that reports its destruction. */
class FDestructionNotifyingStateInterface : public IEntityStreamingStateInterface
{
public:
	FDestructionNotifyingStateInterface(ULevel* InLevel, TFunction<void()> InOnDestroyed)
		: IEntityStreamingStateInterface(InLevel)
		, OnDestroyed(MoveTemp(InOnDestroyed))
	{}

	virtual ~FDestructionNotifyingStateInterface() override
	{
		OnDestroyed();
	}

	virtual void UpdateStreamingState_GameThread(uint32 InUpdateStreamingTaskFrame) override
	{}

	virtual void UpdateStreamingState_TaskThread(uint32 InUpdateStreamingTaskFrame, const TSet<FStreamingCellInstance*>& InUnloadedIntersectingSet, const TSet<FStreamingCellInstance*>& InInitializedNonIntersectingSet) override
	{}

	virtual void DiscardCells_GameThread(TConstArrayView<FStreamingCellInstance*> InCells) override
	{}

private:
	TFunction<void()> OnDestroyed;
};

/**
 * The delegates of a load in flight use the state machine, and the context of that load belongs to its cell. When the subsystem is
 * deinitialized, the state machine is destroyed before the cells: the load must not report to it anymore by then.
 * UWorld::DestroyWorld() flushes streaming first, so the test deinitializes the subsystem itself, as a world that is only cleaned up does.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingSubsystemDeinitializeWhileLoadingTest, TEST_NAME_ROOT ".Subsystem.DeinitializeWhileLoading", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingSubsystemDeinitializeWhileLoadingTest::RunTest(const FString& Parameters)
{
	// The loader may warn about the missing package.
	AddExpectedMessagePlain(TEXT("EntityStreamingTestMissingPackage"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	TArray<FEntityStreamingContext::FAsyncLoadRequest> Requests;
	// A new name on every run: the loader warns only once per missing package name.
	Requests.Add({ .PackageToLoad = FName(*(TEXT("/Engine/EntityStreamingTestMissingPackage_") + FGuid::NewGuid().ToString())) });

	// The serialized delegate can be invoked from the loading thread.
	std::atomic<int32> NumSerialized = 0;
	std::atomic<int32> NumCompleted = 0;
	bool bStateInterfaceDestroyed = false;

	bool bLoadingSuspended = false;

	ON_SCOPE_EXIT
	{
		if (bLoadingSuspended)
		{
			ResumeAsyncLoading();
		}
	};

	{
		FScopedGameWorld GameWorld;
		ULevel* Level = GameWorld.World->PersistentLevel;

		UEntityStreamingSubsystem* Subsystem = GameWorld.World->GetSubsystem<UEntityStreamingSubsystem>();
		if (!TestNotNull(TEXT("Entity streaming subsystem of the game world"), Subsystem))
		{
			return false;
		}

		FStreamingCellInstance* SpatialCell = nullptr;
		FEntityStreamingSubsystemTestAccess::AddContainer(*Subsystem, Level, MakeSubsystemTestContainer(MakeSubsystemTestAssetUserData(Level), SpatialCell));
		if (!TestNotNull(TEXT("Spatial cell of the container"), SpatialCell))
		{
			return false;
		}

		// The loader does not look at the request while it is suspended: the request is in flight when the subsystem is deinitialized.
		SuspendAsyncLoading();
		bLoadingSuspended = true;

		SpatialCell->StreamingContext = MakeUnique<FEntityStreamingContext>(Requests, TEXT("FEntityStreamingSubsystemDeinitializeWhileLoadingTest"));
		SpatialCell->State = FStreamingCellInstance::EState::Loading;
		SpatialCell->StreamingContext->AsyncLoad(
			FEntityStreamingContext::FAsyncLoadCompletionDelegate().SetDelegate(FEntityStreamingContext::FAsyncLoadCompletionDelegate::DelegateType::CreateLambda(
				[&NumCompleted](FEntityStreamingContext::EResult Result)
				{
					NumCompleted++;
				})),
			FEntityStreamingContext::FAsyncLoadSerializedDelegate().SetDelegate(FEntityStreamingContext::FAsyncLoadSerializedDelegate::DelegateType::CreateLambda(
				[&NumSerialized](FEntityStreamingContext::EResult Result)
				{
					NumSerialized++;
				})));

		// The loader reports the failure of the request at the worst moment: when the state machine is destroyed, while the cell still has its context.
		FEntityStreamingSubsystemTestAccess::SetStreamingStateInterface(*Subsystem, MakeUnique<FDestructionNotifyingStateInterface>(Level,
			[&bStateInterfaceDestroyed, &bLoadingSuspended]()
			{
				bStateInterfaceDestroyed = true;

				if (bLoadingSuspended)
				{
					bLoadingSuspended = false;
					ResumeAsyncLoading();
					FlushAsyncLoading();
				}
			}));

		FEntityStreamingSubsystemTestAccess::Deinitialize(*Subsystem);
	}

	FTSTicker::GetCoreTicker().Tick(0.0f);

	TestTrue(TEXT("The state interface is destroyed when the subsystem is deinitialized"), bStateInterfaceDestroyed);
	TestEqual(TEXT("Serialized delegate calls"), NumSerialized.load(), 0);
	TestEqual(TEXT("Completion delegate calls"), NumCompleted.load(), 0);

	return true;
}

#endif // WITH_EDITOR

} // namespace EntityStreamingTests

#endif // WITH_DEV_AUTOMATION_TESTS
