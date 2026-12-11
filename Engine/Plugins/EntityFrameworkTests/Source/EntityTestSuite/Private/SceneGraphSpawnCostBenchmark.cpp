// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER

#include "Algo/MaxElement.h"
#include "Algo/MinElement.h"
#include "Algo/Sort.h"
#include "Containers/ArrayView.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SceneGraphMass/SceneGraphTestFixtures.h"
#include "TransformEntityComponent.h"
#include "UObject/Stack.h"
#include "UObject/UObjectGlobals.h"

/**
 * Two groups of manual benchmarks of the pending operations of an entity:
 * SceneGraph.SpawnCost.Stress times adding a whole structure of pieces from a lifecycle call,
 * SceneGraph.ComponentLookup.Stress times single component lookups against one long queue.
 * They are stress tests, which the default test filter leaves out: select the filter before running them by name,
 * as in "Automation SetFilter Stress; RunTests SceneGraph.SpawnCost.Stress".
 */

DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphSpawnCost, Display, All);

namespace SceneGraphSpawnCostBenchmark
{
/** The world contexts of the fixture, under the stress filter: the benchmarks run only when asked for, never in a routine Engine-filter run. */
constexpr EAutomationTestFlags BenchmarkTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::StressFilter;
}

/**
 * Times adding a structure of pieces under a simulating entity.
 * An entity that adds entities from inside one of its own lifecycle operations queues the adds as pending operations
 * and runs the pieces' lifecycle before it flushes the queue, so every component lookup on it visits the queue meanwhile.
 * A Verse component that places a structure from its OnBeginSimulation does exactly that.
 * Not pass or fail tests of speed: they log the timings of several ways of adding.
 * The editor traces the cpu channel to memory unless told otherwise, and every lifecycle scope then costs time:
 * run "Trace.Stop" and "Trace.Disable" ahead of a test for timings without that cost.
 */
namespace SceneGraphSpawnCostBenchmark
{

using namespace SceneGraphTestFixtures;

enum class EAddMode : uint8
{
	/** The parent adds the pieces outside its lifecycle operations, called from native code: nothing is queued. */
	Direct,
	/** The direct add timed a second time. Two timings of one way of adding differ by the noise of the method alone, which bounds what a difference between two ways can mean. */
	DirectControl,
	/**
	 * The parent adds the pieces outside its lifecycle operations, called from the OnBeginSimulation of a component of another entity.
	 * Nothing is queued, and the add runs inside a lifecycle call as the queued modes do.
	 * This tells the cost of queueing apart from the cost of where the add is called from.
	 */
	DirectFromLifecycleCall,
	/** A component added to the parent adds the pieces from its OnBeginSimulation, with Entity.UseComponentOperationLinks off: the legacy lookup, which tests the class of every queued object. */
	QueuedLegacyLookup,
	/** The same adds with Entity.UseComponentOperationLinks on, the default: the linked lookup follows the links between the component operations of the queue, and does not visit a queue that holds none. */
	QueuedLinkedLookup,
};

const TCHAR* LexToString(const EAddMode Mode)
{
	switch (Mode)
	{
	case EAddMode::Direct:						return TEXT("Direct");
	case EAddMode::DirectControl:				return TEXT("DirectControl");
	case EAddMode::DirectFromLifecycleCall:		return TEXT("DirectFromLifecycleCall");
	case EAddMode::QueuedLegacyLookup:			return TEXT("QueuedLegacyLookup");
	case EAddMode::QueuedLinkedLookup:			return TEXT("QueuedLinkedLookup");
	}

	return TEXT("Unknown");
}

/** Whether a mode adds the pieces from a lifecycle call of the hook component: its OnBeginSimulationInternal. */
bool AddsFromLifecycleCall(const EAddMode Mode)
{
	return Mode != EAddMode::Direct && Mode != EAddMode::DirectControl;
}

/** Whether the parent queues the adds of a mode: it does when the hook component that adds them is one of its own. */
bool QueuesAdds(const EAddMode Mode)
{
	return AddsFromLifecycleCall(Mode) && Mode != EAddMode::DirectFromLifecycleCall;
}

/** The Entity.UseComponentOperationLinks value a mode runs under: the default, on, except where the mode names the legacy lookup. */
bool UsesComponentOperationLinks(const EAddMode Mode)
{
	return Mode != EAddMode::QueuedLegacyLookup;
}

/**
 * Sets Entity.UseComponentOperationLinks for its scope with a temporary entry, as ComponentOperationLinksTests does,
 * and removes the entry when it goes out of scope, which leaves the variable's value and priority as they were.
 * A value set from the console still outranks the entry: IsInEffect then tells that timings would carry the wrong label.
 */
class FScopedComponentOperationLinksSetting
{
public:
	explicit FScopedComponentOperationLinksSetting(const bool bInUseComponentOperationLinks)
		: Variable(IConsoleManager::Get().FindConsoleVariable(TEXT("Entity.UseComponentOperationLinks")))
		, bUseComponentOperationLinks(bInUseComponentOperationLinks)
	{
		if (Variable)
		{
			Variable->Set(bUseComponentOperationLinks, IConsoleVariable::FSetContext(ECVF_SetByTemp, SettingTag));
		}
	}

	~FScopedComponentOperationLinksSetting()
	{
		if (Variable)
		{
			Variable->Unset(ECVF_SetByTemp, SettingTag);
		}
	}

	UE_NONCOPYABLE(FScopedComponentOperationLinksSetting);

	/** Whether the variable exists and holds the value asked for, so the timings taken in this scope are of the lookup they are labelled with. */
	bool IsInEffect() const
	{
		return Variable && Variable->GetBool() == bUseComponentOperationLinks;
	}

private:
	/** Tags the temporary entry, so the destructor removes only this one. */
	const FName SettingTag = TEXT("SceneGraphSpawnCostBenchmark");
	IConsoleVariable* const Variable;
	const bool bUseComponentOperationLinks;
};

struct FSpawnTiming
{
	/** Everything it takes to get the pieces simulating: adding the hook component, adding the pieces, flushing the parent's queue. */
	double TotalSeconds = 0.0;
	/** The AddEntitiesNative call alone. */
	double AddEntitiesSeconds = 0.0;
	/** Entities the parent owns when AddEntitiesNative returns: none when the adds were queued. */
	int32 NumOwnedAfterAdd = 0;
};

/** An entity simulating under the fixture's root. Returns nullptr, after reporting, when it could not be brought there. */
verse::entity* CreateSimulatingEntity(FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture)
{
	verse::entity* Entity = Fixture.CreateDetachedChild(Test);
	if (!Entity || !Fixture.RootEntity->AddEntitiesNative({ Entity }))
	{
		Test.AddError(TEXT("Failed to add an entity to the scene"));
		return nullptr;
	}

	// The fixture's world may not have begun play: the entity then stops at the scene, and its simulation is started by hand as EntityTest does
	if (FEntityAutomationAccess::GetNotificationState(Entity) == EEntityNotificationState::AddedToScene)
	{
		FEntityAutomationAccess::NotifyBeginSimulation(Entity);
	}
	if (FEntityAutomationAccess::GetNotificationState(Entity) != EEntityNotificationState::BeganSimulation)
	{
		Test.AddError(TEXT("The entity is not simulating"));
		return nullptr;
	}
	return Entity;
}

/** A piece of the structure, constructed but not added: an entity with a transform and four components that do nothing. */
verse::entity* ConstructPiece(verse::entity* Parent)
{
	verse::entity* Piece = FEntityAutomationAccess::ConstructEntity(Parent, TSubclassOf<verse::entity>(verse::entity::StaticClass()));
	FEntityAutomationAccess::CreateComponent<verse::transform_component>(Piece);
	FEntityAutomationAccess::CreateComponent<verse::test_component>(Piece);
	FEntityAutomationAccess::CreateComponent<verse::test_component_2>(Piece);
	FEntityAutomationAccess::CreateComponent<verse::test_prefab_component>(Piece);
	FEntityAutomationAccess::CreateComponent<verse::property_component>(Piece);
	return Piece;
}

/**
 * Brings a parent to the simulating state under the fixture's root, adds PieceCount pieces to it the way Mode says, then removes it all.
 * Returns false, after reporting, when the pieces did not end up simulating under the parent, or were queued when the mode says they are not (or the reverse).
 */
bool SpawnStructure(FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, const int32 PieceCount, const EAddMode Mode, FSpawnTiming& OutTiming)
{
	// A whole benchmark runs inside one frame, and the script runaway counter is only reset when a world ticks:
	// the script calls of every structure would add up past its limit and abort whichever call crosses it.
	// One structure of the largest size stays well under the limit on its own, so a reset per structure is enough.
	GInitRunaway();

	const FScopedComponentOperationLinksSetting ComponentOperationLinks(UsesComponentOperationLinks(Mode));
	if (!ComponentOperationLinks.IsInEffect())
	{
		Test.AddError(FString::Printf(TEXT("%s: Entity.UseComponentOperationLinks does not take the value the mode runs under; a value set from the console outranks the benchmark's"), LexToString(Mode)));
		return false;
	}

	verse::entity* Parent = CreateSimulatingEntity(Test, Fixture);
	// The parent queues adds made from the lifecycle of its own components, so a mode that adds directly from a lifecycle call hooks another entity
	verse::entity* HookOwner = Mode == EAddMode::DirectFromLifecycleCall ? CreateSimulatingEntity(Test, Fixture) : Parent;
	if (!Parent || !HookOwner)
	{
		return false;
	}

	TArray<TNotNull<verse::entity*>> Pieces;
	Pieces.Reserve(PieceCount);
	verse::entity* LastPiece = nullptr;
	for (int32 PieceIndex = 0; PieceIndex < PieceCount; ++PieceIndex)
	{
		LastPiece = ConstructPiece(Parent);
		Pieces.Emplace(LastPiece);
	}

	verse::lambda_test_component* Hook = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(HookOwner);

	bool bAdded = false;
	auto AddPieces = [Parent, &Pieces, &OutTiming, &bAdded]()
	{
		const double StartSeconds = FPlatformTime::Seconds();
		bAdded = Parent->AddEntitiesNative(Pieces);
		OutTiming.AddEntitiesSeconds = FPlatformTime::Seconds() - StartSeconds;
		OutTiming.NumOwnedAfterAdd = FEntityAutomationAccess::GetNumOwnedEntities(Parent);
	};

	{
		// The timed part carries the name of its mode in a trace, so the lifecycle scopes of one mode read apart from another's
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("SpawnCost.%s"), LexToString(Mode)));

		const double StartSeconds = FPlatformTime::Seconds();
		if (AddsFromLifecycleCall(Mode))
		{
			Hook->OnBeginSimulationFunc = AddPieces;
			HookOwner->AddComponentsNative({ Hook });
		}
		else
		{
			HookOwner->AddComponentsNative({ Hook });
			AddPieces();
		}
		OutTiming.TotalSeconds = FPlatformTime::Seconds() - StartSeconds;
	}

	const bool bSimulating = bAdded
		&& FEntityAutomationAccess::GetNumOwnedEntities(Parent) == PieceCount
		&& FEntityAutomationAccess::GetNotificationState(LastPiece) == EEntityNotificationState::BeganSimulation;
	if (!bSimulating)
	{
		Test.AddError(FString::Printf(TEXT("%s: the %d pieces are not simulating under the parent"), LexToString(Mode), PieceCount));
	}

	// A mode is only worth timing when the parent did with the adds what the mode is named for
	const bool bQueued = OutTiming.NumOwnedAfterAdd == 0;
	const bool bQueuedAsExpected = bQueued == QueuesAdds(Mode);
	if (!bQueuedAsExpected)
	{
		Test.AddError(FString::Printf(TEXT("%s: the adds were %s"), LexToString(Mode), bQueued ? TEXT("queued") : TEXT("not queued")));
	}

	// The function captured this call's locals
	Hook->OnBeginSimulationFunc = nullptr;
	Parent->RemoveFromParentNative();
	if (HookOwner != Parent)
	{
		HookOwner->RemoveFromParentNative();
	}
	return bSimulating && bQueuedAsExpected;
}

/** The middle value of the sorted values, or the mean of the two middle values when there is an even number of them. */
double GetMedian(TArray<double> Values)
{
	if (Values.IsEmpty())
	{
		return 0.0;
	}

	Algo::Sort(Values);
	const int32 MiddleIndex = Values.Num() / 2;
	return (Values.Num() % 2 == 1) ? Values[MiddleIndex] : (Values[MiddleIndex - 1] + Values[MiddleIndex]) * 0.5;
}

/**
 * Times every mode at every structure size, NumRepeats times each, and logs every run and the median of each mode.
 * Returns false, after reporting, when a structure did not end up simulating.
 */
bool RunBenchmark(FAutomationTestBase& Test, const TConstArrayView<EAddMode> Modes, const TConstArrayView<int32> PieceCounts, const int32 NumRepeats)
{
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(Test))
	{
		return false;
	}

	// First use of the component classes, the registry buckets and the Mass archetypes stays out of the timings
	constexpr int32 NumWarmUpPieces = 200;
	for (const EAddMode Mode : Modes)
	{
		FSpawnTiming Unused;
		if (!SpawnStructure(Test, Fixture, NumWarmUpPieces, Mode, Unused))
		{
			return false;
		}
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	TArray<int32> ModeOrder;
	ModeOrder.Reserve(Modes.Num());
	for (int32 ModeIndex = 0; ModeIndex < Modes.Num(); ++ModeIndex)
	{
		ModeOrder.Add(ModeIndex);
	}
	// A fixed seed, so every run of a test times its modes in the same orders
	constexpr int32 RunOrderSeed = 61196695;
	FRandomStream OrderStream(RunOrderSeed);

	for (const int32 PieceCount : PieceCounts)
	{
		TArray<TArray<double>> TotalSeconds;
		TArray<TArray<double>> AddEntitiesSeconds;
		TotalSeconds.SetNum(Modes.Num());
		AddEntitiesSeconds.SetNum(Modes.Num());

		for (int32 RepeatIndex = 0; RepeatIndex < NumRepeats; ++RepeatIndex)
		{
			// Each repeat times the modes in a shuffled order. A rotation keeps every mode behind the same other one,
			// and whatever a run leaves behind for the next then reads as a difference between the two modes.
			for (int32 LastIndex = ModeOrder.Num() - 1; LastIndex > 0; --LastIndex)
			{
				ModeOrder.Swap(LastIndex, OrderStream.RandRange(0, LastIndex));
			}

			for (const int32 ModeIndex : ModeOrder)
			{
				FSpawnTiming Timing;
				if (!SpawnStructure(Test, Fixture, PieceCount, Modes[ModeIndex], Timing))
				{
					return false;
				}
				// The removed structure is collected before the next one is timed, so the object count stays level
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

				TotalSeconds[ModeIndex].Add(Timing.TotalSeconds);
				AddEntitiesSeconds[ModeIndex].Add(Timing.AddEntitiesSeconds);
				UE_LOGF(LogSceneGraphSpawnCost, Display, "SpawnCost run: pieces=%d mode=%ls repeat=%d total_ms=%.3f add_entities_ms=%.3f owned_after_add=%d",
					PieceCount, LexToString(Modes[ModeIndex]), RepeatIndex, Timing.TotalSeconds * 1000.0, Timing.AddEntitiesSeconds * 1000.0, Timing.NumOwnedAfterAdd);
			}
		}

		for (int32 ModeIndex = 0; ModeIndex < Modes.Num(); ++ModeIndex)
		{
			const double MedianSeconds = GetMedian(TotalSeconds[ModeIndex]);
			const double MinimumSeconds = *Algo::MinElement(TotalSeconds[ModeIndex]);
			const double MaximumSeconds = *Algo::MaxElement(TotalSeconds[ModeIndex]);
			UE_LOGF(LogSceneGraphSpawnCost, Display, "SpawnCost median: pieces=%d mode=%ls total_ms=%.3f per_piece_us=%.2f min_ms=%.3f max_ms=%.3f add_entities_ms=%.3f",
				PieceCount, LexToString(Modes[ModeIndex]), MedianSeconds * 1000.0, MedianSeconds * 1000000.0 / PieceCount,
				MinimumSeconds * 1000.0, MaximumSeconds * 1000.0, GetMedian(AddEntitiesSeconds[ModeIndex]) * 1000.0);
		}
	}

	return true;
}

} // namespace SceneGraphSpawnCostBenchmark

/** The direct add against the queued add under each lookup, at several structure sizes: what queueing costs, and how the cost grows with the size. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphSpawnCostBenchmarkTest, "SceneGraph.SpawnCost.Stress.AddEntitiesFromBeginSimulation", SceneGraphSpawnCostBenchmark::BenchmarkTestFlags)
bool FSceneGraphSpawnCostBenchmarkTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphSpawnCostBenchmark;

	const EAddMode Modes[] = { EAddMode::Direct, EAddMode::QueuedLegacyLookup, EAddMode::QueuedLinkedLookup };
	const int32 PieceCounts[] = { 500, 1000, 2000, 4000 };
	constexpr int32 NumRepeats = 7;
	return RunBenchmark(*this, Modes, PieceCounts, NumRepeats);
}

/**
 * Every way of adding at one structure size, with enough repeats and a control to tell a small difference from noise.
 * The direct add made from a lifecycle call tells what queueing costs from what the caller costs.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphSpawnCostDirectAgainstQueuedTest, "SceneGraph.SpawnCost.Stress.DirectAgainstQueued", SceneGraphSpawnCostBenchmark::BenchmarkTestFlags)
bool FSceneGraphSpawnCostDirectAgainstQueuedTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphSpawnCostBenchmark;

	const EAddMode Modes[] = { EAddMode::Direct, EAddMode::DirectControl, EAddMode::DirectFromLifecycleCall, EAddMode::QueuedLegacyLookup, EAddMode::QueuedLinkedLookup };
	const int32 PieceCounts[] = { 2000 };
	constexpr int32 NumRepeats = 15;
	return RunBenchmark(*this, Modes, PieceCounts, NumRepeats);
}

DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphComponentLookup, Display, All);

/**
 * Times entity::GetComponentByClass under the legacy lookup and the linked lookup, against one long queue of pending operations.
 * A component of a simulating parent queues thousands of entity operations on it from its OnBeginSimulation, with component
 * operations among them, then looks components up on the parent while the whole queue is still pending.
 * The legacy lookup visits every queued operation back to front; the linked lookup follows the links between the component operations only.
 * Both lookups are timed on the same queue, in alternating order, so the cost of building the queue stays out of the comparison.
 * Not pass or fail tests of speed: they log the timings. They do fail when a lookup returns another component than the queue says it should.
 */
namespace SceneGraphComponentLookupBenchmark
{

using namespace SceneGraphTestFixtures;

/** Where the component operations sit in the queue. */
enum class ELayout : uint8
{
	/** Spread evenly over the queue, with entity operations before the first, between every two, and after the last. */
	Spread,
	/** All at the front of the queue, followed by all the entity operations. The most recent component operation is the furthest from the back. */
	Front,
	/** All at the back of the queue, after all the entity operations. */
	Back,
};

const TCHAR* LexToString(const ELayout Layout)
{
	switch (Layout)
	{
	case ELayout::Spread:	return TEXT("Spread");
	case ELayout::Front:	return TEXT("Front");
	case ELayout::Back:		return TEXT("Back");
	}

	return TEXT("Unknown");
}

/** The kinds of lookup timed against a queue. */
enum class ELookup : uint8
{
	/** The class of the queued component operations. The most recent of them adds a component, which the lookup returns. */
	Hit,
	/** A class that nothing queued or added has. The lookup walks the whole queue and falls back to the serialized components. */
	Miss,
	Count,
};

const TCHAR* LexToString(const ELookup Lookup)
{
	switch (Lookup)
	{
	case ELookup::Hit:		return TEXT("Hit");
	case ELookup::Miss:		return TEXT("Miss");
	case ELookup::Count:	break;
	}

	return TEXT("Unknown");
}

/** The lookups compared, by index: the legacy lookup with Entity.UseComponentOperationLinks off, the linked lookup with it on. */
constexpr int32 LegacyLookupImplementation = 0;
constexpr int32 LinkedLookupImplementation = 1;
constexpr int32 NumLookupImplementations = 2;

const TCHAR* GetLookupImplementationName(const int32 LookupImplementation)
{
	return LookupImplementation == LegacyLookupImplementation ? TEXT("Legacy") : TEXT("Linked");
}

struct FScenario
{
	ELayout Layout = ELayout::Spread;
	int32 NumEntityOperations = 0;
	/** Components added to the parent. Every add but the last is followed by the remove of the same component, so the queue holds 2 * NumComponentAdds - 1 component operations and ends on an add. */
	int32 NumComponentAdds = 0;

	int32 GetNumComponentOperations() const
	{
		return NumComponentAdds * 2 - 1;
	}
};

/** Nanoseconds per lookup of every timed block, by lookup implementation and kind of lookup. */
struct FLookupSamples
{
	TArray<double> NanosecondsPerLookup[NumLookupImplementations][static_cast<int32>(ELookup::Count)];
};

/** Keeps the lookups of a timed block from being optimized away. */
static UPTRINT GLookupResultSink = 0;

/** The order the parent queues its operations in: true for a component operation, false for an entity operation. */
TArray<bool> BuildOperationOrder(const FScenario& Scenario)
{
	const int32 NumComponentOperations = Scenario.GetNumComponentOperations();
	TArray<bool> OperationOrder;
	OperationOrder.Reserve(Scenario.NumEntityOperations + NumComponentOperations);

	switch (Scenario.Layout)
	{
	case ELayout::Front:
		OperationOrder.Init(true, NumComponentOperations);
		OperationOrder.AddZeroed(Scenario.NumEntityOperations);
		break;
	case ELayout::Back:
		OperationOrder.AddZeroed(Scenario.NumEntityOperations);
		for (int32 ComponentOperationIndex = 0; ComponentOperationIndex < NumComponentOperations; ++ComponentOperationIndex)
		{
			OperationOrder.Add(true);
		}
		break;
	case ELayout::Spread:
	{
		int32 NumEntityOperationsQueued = 0;
		for (int32 ComponentOperationIndex = 0; ComponentOperationIndex < NumComponentOperations; ++ComponentOperationIndex)
		{
			// Component operation N sits after (N + 1) / (NumComponentOperations + 1) of the entity operations
			const int32 NumEntityOperationsBefore = static_cast<int32>((static_cast<int64>(ComponentOperationIndex) + 1) * Scenario.NumEntityOperations / (NumComponentOperations + 1));
			for (; NumEntityOperationsQueued < NumEntityOperationsBefore; ++NumEntityOperationsQueued)
			{
				OperationOrder.Add(false);
			}
			OperationOrder.Add(true);
		}
		for (; NumEntityOperationsQueued < Scenario.NumEntityOperations; ++NumEntityOperationsQueued)
		{
			OperationOrder.Add(false);
		}
		break;
	}
	}

	return OperationOrder;
}

/**
 * Brings a parent to the simulating state, has a component of it queue the operations of the scenario on it from its OnBeginSimulation,
 * and times NumLookups lookups of every kind under both lookup implementations, NumRounds times each, before the queue is flushed.
 * Returns false, after reporting, when the operations were not queued as planned or a lookup returned another component than expected.
 */
bool TimeLookupsOnQueue(FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, const FScenario& Scenario, const int32 NumRounds, const int32 NumLookups, FLookupSamples& OutSamples)
{
	// The whole test runs inside one frame, and the script runaway counter is only reset when a world ticks
	GInitRunaway();

	verse::entity* Parent = SceneGraphSpawnCostBenchmark::CreateSimulatingEntity(Test, Fixture);
	if (!Parent)
	{
		return false;
	}

	// Everything the parent queues is constructed ahead, so the hook only queues
	const TArray<bool> OperationOrder = BuildOperationOrder(Scenario);
	TArray<verse::entity*> Pieces;
	Pieces.Reserve(Scenario.NumEntityOperations);
	for (int32 PieceIndex = 0; PieceIndex < Scenario.NumEntityOperations; ++PieceIndex)
	{
		Pieces.Add(FEntityAutomationAccess::ConstructEntity(Parent, TSubclassOf<verse::entity>(verse::entity::StaticClass())));
	}
	TArray<verse::test_component*> Components;
	Components.Reserve(Scenario.NumComponentAdds);
	for (int32 ComponentIndex = 0; ComponentIndex < Scenario.NumComponentAdds; ++ComponentIndex)
	{
		Components.Add(FEntityAutomationAccess::ConstructComponent<verse::test_component>(Parent));
	}

	verse::lambda_test_component* Hook = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Parent);
	verse::test_component* LastAddedComponent = nullptr;
	bool bQueuedAsPlanned = true;
	bool bLookupsReturnedExpected = true;
	bool bSettingInEffect = true;

	auto QueueOperationsAndTimeLookups = [&Test, Parent, &Scenario, &OperationOrder, &Pieces, &Components, &LastAddedComponent, &bQueuedAsPlanned, &bLookupsReturnedExpected, &bSettingInEffect, NumRounds, NumLookups, &OutSamples]()
	{
		int32 NextPieceIndex = 0;
		int32 NextComponentIndex = 0;
		for (const bool bIsComponentOperation : OperationOrder)
		{
			if (!bIsComponentOperation)
			{
				bQueuedAsPlanned &= Parent->AddEntitiesNative({ Pieces[NextPieceIndex++] });
			}
			else if (LastAddedComponent)
			{
				bQueuedAsPlanned &= Parent->RemoveComponentsNative({ LastAddedComponent });
				LastAddedComponent = nullptr;
			}
			else
			{
				LastAddedComponent = Components[NextComponentIndex++];
				bQueuedAsPlanned &= Parent->AddComponentsNative({ LastAddedComponent });
			}
		}
		// Nothing was added yet when every add is still queued
		bQueuedAsPlanned &= FEntityAutomationAccess::GetNumOwnedEntities(Parent) == 0;

		const TSubclassOf<verse::component> LookupClasses[] = { verse::test_component::StaticClass(), verse::test_component_2::StaticClass() };
		verse::component* const ExpectedResults[] = { LastAddedComponent, nullptr };
		static_assert(UE_ARRAY_COUNT(LookupClasses) == static_cast<int32>(ELookup::Count));

		for (int32 RoundIndex = 0; RoundIndex < NumRounds; ++RoundIndex)
		{
			// The implementation timed first swaps every round, so neither always runs on a cold cache
			for (int32 OrderIndex = 0; OrderIndex < NumLookupImplementations; ++OrderIndex)
			{
				const int32 LookupImplementation = (RoundIndex % 2 == 0) ? OrderIndex : NumLookupImplementations - 1 - OrderIndex;
				const SceneGraphSpawnCostBenchmark::FScopedComponentOperationLinksSetting ComponentOperationLinks(LookupImplementation == LinkedLookupImplementation);
				if (!ComponentOperationLinks.IsInEffect())
				{
					// Every timing from here on would carry the label of a lookup that did not run
					bSettingInEffect = false;
					return;
				}

				for (int32 LookupIndex = 0; LookupIndex < static_cast<int32>(ELookup::Count); ++LookupIndex)
				{
					const TSubclassOf<verse::component> LookupClass = LookupClasses[LookupIndex];
					if (Parent->GetComponentByType(LookupClass) != ExpectedResults[LookupIndex])
					{
						bLookupsReturnedExpected = false;
						Test.AddError(FString::Printf(TEXT("%s %s lookup (layout %s, %d entity operations, %d component operations) returned another component than the queue holds"),
							GetLookupImplementationName(LookupImplementation), LexToString(static_cast<ELookup>(LookupIndex)), LexToString(Scenario.Layout),
							Scenario.NumEntityOperations, Scenario.GetNumComponentOperations()));
						continue;
					}

					UPTRINT ResultSink = 0;
					const uint64 StartCycles = FPlatformTime::Cycles64();
					for (int32 Repeat = 0; Repeat < NumLookups; ++Repeat)
					{
						ResultSink += reinterpret_cast<UPTRINT>(Parent->GetComponentByType(LookupClass));
					}
					const uint64 EndCycles = FPlatformTime::Cycles64();
					GLookupResultSink += ResultSink;

					const double NanosecondsPerLookup = FPlatformTime::ToSeconds64(EndCycles - StartCycles) * 1.0e9 / NumLookups;
					OutSamples.NanosecondsPerLookup[LookupImplementation][LookupIndex].Add(NanosecondsPerLookup);
				}
			}
		}
	};

	Hook->OnBeginSimulationFunc = QueueOperationsAndTimeLookups;
	Parent->AddComponentsNative({ Hook });

	if (!bSettingInEffect)
	{
		Test.AddError(FString::Printf(TEXT("Layout %s, %d entity operations, %d component operations: Entity.UseComponentOperationLinks does not take the value a lookup runs under; a value set from the console outranks the benchmark's"),
			LexToString(Scenario.Layout), Scenario.NumEntityOperations, Scenario.GetNumComponentOperations()));
	}

	if (!bQueuedAsPlanned)
	{
		Test.AddError(FString::Printf(TEXT("Layout %s, %d entity operations, %d component operations: the parent did not queue every operation"),
			LexToString(Scenario.Layout), Scenario.NumEntityOperations, Scenario.GetNumComponentOperations()));
	}

	// Once the queue is flushed, the parent holds what the queue said it would
	const bool bFlushedAsQueued = FEntityAutomationAccess::GetNumOwnedEntities(Parent) == Scenario.NumEntityOperations
		&& Parent->GetComponentByType<verse::test_component>() == LastAddedComponent
		&& Parent->GetComponentByType<verse::test_component_2>() == nullptr;
	if (!bFlushedAsQueued)
	{
		Test.AddError(FString::Printf(TEXT("Layout %s, %d entity operations, %d component operations: the flushed parent does not hold what was queued"),
			LexToString(Scenario.Layout), Scenario.NumEntityOperations, Scenario.GetNumComponentOperations()));
	}

	// The function captured this call's locals
	Hook->OnBeginSimulationFunc = nullptr;
	Parent->RemoveFromParentNative();
	return bSettingInEffect && bQueuedAsPlanned && bLookupsReturnedExpected && bFlushedAsQueued;
}

/**
 * Times the lookups of every scenario on NumStructures queues of its own, and logs every timed block and the medians of both lookup implementations.
 * Returns false, after reporting, when a queue was not built as planned or a lookup returned another component than expected.
 */
bool RunBenchmark(FAutomationTestBase& Test, const TConstArrayView<FScenario> Scenarios, const int32 NumStructures, const int32 NumRounds, const int32 NumLookups)
{
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(Test))
	{
		return false;
	}

	// First use of the component classes and the registry buckets stays out of the timings
	{
		FLookupSamples Unused;
		if (!TimeLookupsOnQueue(Test, Fixture, FScenario{ ELayout::Spread, 200, 4 }, 1, 10, Unused))
		{
			return false;
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	bool bAllQueuesAsExpected = true;
	for (const FScenario& Scenario : Scenarios)
	{
		FLookupSamples Samples;
		for (int32 StructureIndex = 0; StructureIndex < NumStructures; ++StructureIndex)
		{
			bAllQueuesAsExpected &= TimeLookupsOnQueue(Test, Fixture, Scenario, NumRounds, NumLookups, Samples);
			// The removed parent is collected before the next one is built, so the object count stays level
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}

		for (int32 LookupIndex = 0; LookupIndex < static_cast<int32>(ELookup::Count); ++LookupIndex)
		{
			for (int32 LookupImplementation = 0; LookupImplementation < NumLookupImplementations; ++LookupImplementation)
			{
				const TArray<double>& BlockSamples = Samples.NanosecondsPerLookup[LookupImplementation][LookupIndex];
				for (int32 SampleIndex = 0; SampleIndex < BlockSamples.Num(); ++SampleIndex)
				{
					UE_LOGF(LogSceneGraphComponentLookup, Display, "ComponentLookup run: layout=%ls entity_operations=%d component_operations=%d lookup=%ls implementation=%ls sample=%d ns_per_lookup=%.1f",
						LexToString(Scenario.Layout), Scenario.NumEntityOperations, Scenario.GetNumComponentOperations(), LexToString(static_cast<ELookup>(LookupIndex)),
						GetLookupImplementationName(LookupImplementation), SampleIndex, BlockSamples[SampleIndex]);
				}
			}

			const double LegacyNanoseconds = SceneGraphSpawnCostBenchmark::GetMedian(Samples.NanosecondsPerLookup[LegacyLookupImplementation][LookupIndex]);
			const double LinkedNanoseconds = SceneGraphSpawnCostBenchmark::GetMedian(Samples.NanosecondsPerLookup[LinkedLookupImplementation][LookupIndex]);
			UE_LOGF(LogSceneGraphComponentLookup, Display, "ComponentLookup median: layout=%ls entity_operations=%d component_operations=%d lookup=%ls legacy_ns=%.1f linked_ns=%.1f legacy_over_linked=%.2f",
				LexToString(Scenario.Layout), Scenario.NumEntityOperations, Scenario.GetNumComponentOperations(), LexToString(static_cast<ELookup>(LookupIndex)),
				LegacyNanoseconds, LinkedNanoseconds, LinkedNanoseconds > 0.0 ? LegacyNanoseconds / LinkedNanoseconds : 0.0);
		}
	}

	return bAllQueuesAsExpected;
}

/** 5 queues per scenario, 4 rounds per queue: 20 timed blocks per lookup implementation and kind of lookup, 200 lookups each. */
constexpr int32 NumStructuresPerScenario = 5;
constexpr int32 NumRoundsPerStructure = 4;
constexpr int32 NumLookupsPerBlock = 200;

} // namespace SceneGraphComponentLookupBenchmark

/** Component operations spread over the queue: how the cost of each lookup grows with the entity operations, and with the component operations. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphComponentLookupSpreadTest, "SceneGraph.ComponentLookup.Stress.SpreadOverEntityOperations", SceneGraphSpawnCostBenchmark::BenchmarkTestFlags)
bool FSceneGraphComponentLookupSpreadTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphComponentLookupBenchmark;

	const FScenario Scenarios[] =
	{
		{ ELayout::Spread, 1000, 8 },
		{ ELayout::Spread, 4000, 8 },
		{ ELayout::Spread, 16000, 8 },
		{ ELayout::Spread, 4000, 64 },
		{ ELayout::Spread, 4000, 256 },
	};
	return RunBenchmark(*this, Scenarios, NumStructuresPerScenario, NumRoundsPerStructure, NumLookupsPerBlock);
}

/** Component operations bunched at the front or at the back of the queue, against the same operations spread over it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphComponentLookupClusteredTest, "SceneGraph.ComponentLookup.Stress.ClusteredComponentOperations", SceneGraphSpawnCostBenchmark::BenchmarkTestFlags)
bool FSceneGraphComponentLookupClusteredTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphComponentLookupBenchmark;

	const FScenario Scenarios[] =
	{
		{ ELayout::Spread, 4000, 8 },
		{ ELayout::Front, 4000, 8 },
		{ ELayout::Back, 4000, 8 },
	};
	return RunBenchmark(*this, Scenarios, NumStructuresPerScenario, NumRoundsPerStructure, NumLookupsPerBlock);
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER
