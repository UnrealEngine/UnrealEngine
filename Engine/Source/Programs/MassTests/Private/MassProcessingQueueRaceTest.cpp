// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTLS.h"
#include "Mass/ProcessingQueue.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Sanitizer/RaceDetector.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

UE_DISABLE_OPTIMIZATION_SHIP

// Needs a build with the race detector compiled in: RunUBT.bat MassTests Win64 Development -EnableInstrumentation
#if MASS_DO_PARALLEL && USING_INSTRUMENTATION

namespace UE::Mass::LLT::ProcessingQueueRace
{

/**
 * Counts the races the race detector reports in the processing queue's own code or on a caller-provided payload range.
 * A race whose innermost frame has no resolved source file can't be classified and is counted separately, so missing
 * symbols fail the test instead of hiding a queue race.
 * The callback runs from instrumentation code, where allocating is not safe, so it only copies the innermost frame of
 * the first counted race into fixed buffers; the report is formatted afterwards.
 */
class FQueueRaceCollector
{
public:
	FQueueRaceCollector(const void* InPayloadBegin, const SIZE_T InPayloadSize)
		: PayloadBegin(reinterpret_cast<UPTRINT>(InPayloadBegin))
		, PayloadEnd(reinterpret_cast<UPTRINT>(InPayloadBegin) + InPayloadSize)
	{
		UE::Sanitizer::RaceDetector::SetRaceCallbackFn(*this);
	}

	~FQueueRaceCollector()
	{
		UE::Sanitizer::RaceDetector::ResetRaceCallbackFn();
	}

	FQueueRaceCollector(const FQueueRaceCollector&) = delete;
	FQueueRaceCollector& operator=(const FQueueRaceCollector&) = delete;

	void operator()(uint64 RaceAddress, uint32 FirstThreadId, uint32 SecondThreadId
		, const UE::Sanitizer::FFullLocation& FirstLocation, const UE::Sanitizer::FFullLocation& SecondLocation)
	{
		const bool bOnPayload = RaceAddress >= PayloadBegin && RaceAddress < PayloadEnd;
		const bool bUnresolved = !HasSourceFile(FirstLocation) || !HasSourceFile(SecondLocation);
		if (!bOnPayload && !bUnresolved && !IsQueueLocation(FirstLocation) && !IsQueueLocation(SecondLocation))
		{
			return;
		}

		FScopeLock Lock(&ReportLock);
		if (bUnresolved && !bOnPayload)
		{
			++UnresolvedRaceCount;
			return;
		}
		if (CountedRaceCount++ == 0)
		{
			FirstRace.Address = RaceAddress;
			FirstRace.Accesses[0].Record(FirstThreadId, FirstLocation);
			FirstRace.Accesses[1].Record(SecondThreadId, SecondLocation);
		}
	}

	/** Races in the queue's code or on the payload. */
	int32 GetCountedRaceCount()
	{
		FScopeLock Lock(&ReportLock);
		return CountedRaceCount;
	}

	int32 GetUnresolvedRaceCount()
	{
		FScopeLock Lock(&ReportLock);
		return UnresolvedRaceCount;
	}

	FString GetFirstReport()
	{
		FScopeLock Lock(&ReportLock);
		if (CountedRaceCount == 0)
		{
			return FString();
		}
		return FString::Printf(TEXT("Race at 0x%llx: thread %u in %s (line %u) vs thread %u in %s (line %u)"), FirstRace.Address
			, FirstRace.Accesses[0].ThreadId, FirstRace.Accesses[0].FunctionName, FirstRace.Accesses[0].Line
			, FirstRace.Accesses[1].ThreadId, FirstRace.Accesses[1].FunctionName, FirstRace.Accesses[1].Line);
	}

private:
	struct FRecordedAccess
	{
		uint32 ThreadId = 0;
		uint32 Line = 0;
		TCHAR FunctionName[256] = {};

		void Record(const uint32 InThreadId, const UE::Sanitizer::FFullLocation& Location)
		{
			ThreadId = InThreadId;
			if (Location.Num() > 0)
			{
				Line = Location.Locations[0].Line;
				FCString::Strncpy(FunctionName, *Location.Locations[0].FunctionName, UE_ARRAY_COUNT(FunctionName));
			}
		}
	};

	struct FRecordedRace
	{
		uint64 Address = 0;
		FRecordedAccess Accesses[2];
	};

	static bool HasSourceFile(const UE::Sanitizer::FFullLocation& Location)
	{
		return Location.Num() > 0 && !Location.Locations[0].Filename.IsEmpty();
	}

	/** The innermost frame is the access itself: in the queue's code means the queue's own state raced. */
	static bool IsQueueLocation(const UE::Sanitizer::FFullLocation& Location)
	{
		return Location.Num() > 0
			&& (Location.Locations[0].Filename.EndsWith(TEXT("ProcessingQueue.cpp"))
				|| Location.Locations[0].Filename.EndsWith(TEXT("ProcessingQueueTypes.cpp")));
	}

	const UPTRINT PayloadBegin;
	const UPTRINT PayloadEnd;
	FCriticalSection ReportLock;
	int32 CountedRaceCount = 0;
	int32 UnresolvedRaceCount = 0;
	FRecordedRace FirstRace;
};

/** Forces a boolean console variable for the scope, so the test doesn't depend on the environment's setting. */
struct FScopedBoolCVar
{
	FScopedBoolCVar(const TCHAR* Name, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
	{
		INFO("The console variable is expected to exist");
		REQUIRE(Variable != nullptr);
		bPreviousValue = Variable->GetBool();
		Variable->Set(bValue);
	}

	~FScopedBoolCVar()
	{
		Variable->Set(bPreviousValue);
	}

private:
	IConsoleVariable* Variable = nullptr;
	bool bPreviousValue = false;
};

/**
 * Explicit dependencies crossing between the game thread and the workers, in both directions:
 * - AsyncSource (worker) -> GameThreadDependent (game thread): a worker completion makes a main-thread-list processor
 *   ready while the main-thread runner scans that list.
 * - GameThreadSource (game thread) -> AsyncDependent (worker): a game-thread completion makes a shared-list processor
 *   ready while the async runner scans that list.
 * Each source writes a plain payload its dependent reads, so the dependency edge is the only thing ordering them.
 * The main-thread runner may also run the async processors, so each execution records the thread every processor ran
 * on, and the test requires both directions to have crossed threads at least once.
 * Every query is read-only on a single fragment, so no processor contends with another and the only thing gating a
 * processor is its explicit dependency.
 */
struct FCrossThreadDependencyFixture : FMassLLTEntityFixture
{
	static constexpr int32 NumPairs = 4;

	enum ERole : int32
	{
		AsyncSource,
		GameThreadDependent,
		GameThreadSource,
		AsyncDependent,
		NumRoles
	};

	enum EDirection : int32
	{
		WorkerToGameThread,
		GameThreadToWorker,
		NumDirections
	};

	UE::Mass::FProcessingQueue Queue;
	std::atomic<int32> ExecutedChunks{ 0 };
	std::atomic<int32> StalePayloadReads{ 0 };
	std::atomic<uint32> ExecutingThreadIds[NumPairs][NumRoles] = {};

	/** Written by each source, read by its dependent: plain on purpose, ordered only by the dependency. */
	int32 Payloads[NumPairs][NumDirections] = {};
	/** Written before each execution on the calling thread; the launch of the queue's tasks orders it before the processors. */
	int32 ExecutionIndex = 0;

	int32 Handoffs[NumDirections] = {};

	FCrossThreadDependencyFixture()
	{
		constexpr int32 EntitiesPerArchetype = 64;
		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerArchetype, Entities);

		TArray<UMassProcessor*> AllProcessors;
		for (int32 PairIndex = 0; PairIndex < NumPairs; ++PairIndex)
		{
			// Instances of one class, each in a group of its own, so the edges below link single processors.
			UMassLLTProcessorBase* Pair[NumRoles];
			for (int32 Role = 0; Role < NumRoles; ++Role)
			{
				Pair[Role] = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
				Pair[Role]->SetShouldAllowMultipleInstances(true);
				Pair[Role]->GetMutableExecutionOrder().ExecuteInGroup = FName(*FString::Printf(TEXT("QueueRace_%d_%d"), PairIndex, Role));
				Pair[Role]->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
				AllProcessors.Add(Pair[Role]);
			}

			Pair[GameThreadDependent]->SetRequiresGameThread(true);
			Pair[GameThreadDependent]->GetMutableExecutionOrder().ExecuteAfter.Add(Pair[AsyncSource]->GetExecutionOrder().ExecuteInGroup);

			Pair[GameThreadSource]->SetRequiresGameThread(true);
			Pair[AsyncDependent]->GetMutableExecutionOrder().ExecuteAfter.Add(Pair[GameThreadSource]->GetExecutionOrder().ExecuteInGroup);

			SetSourceFunction(*Pair[AsyncSource], PairIndex, AsyncSource, WorkerToGameThread);
			SetDependentFunction(*Pair[GameThreadDependent], PairIndex, GameThreadDependent, WorkerToGameThread);
			SetSourceFunction(*Pair[GameThreadSource], PairIndex, GameThreadSource, GameThreadToWorker);
			SetDependentFunction(*Pair[AsyncDependent], PairIndex, AsyncDependent, GameThreadToWorker);
		}

		Queue.SetProcessors(AllProcessors);
	}

	void ExecuteOnce()
	{
		++ExecutionIndex;
		Queue.Execute(FMassProcessingContext(*EntityManager, /*DeltaSeconds=*/0.f), ENamedThreads::GameThread);

		for (const std::atomic<uint32>(&Pair)[NumRoles] : ExecutingThreadIds)
		{
			if (Pair[AsyncSource].load(std::memory_order_relaxed) != Pair[GameThreadDependent].load(std::memory_order_relaxed))
			{
				++Handoffs[WorkerToGameThread];
			}
			if (Pair[GameThreadSource].load(std::memory_order_relaxed) != Pair[AsyncDependent].load(std::memory_order_relaxed))
			{
				++Handoffs[GameThreadToWorker];
			}
		}
	}

private:
	void SetSourceFunction(UMassLLTProcessorBase& Processor, const int32 PairIndex, const ERole Role, const EDirection Direction)
	{
		Processor.ForEachEntityChunkExecutionFunction = [this, PairIndex, Role, Direction](FMassExecutionContext&)
			{
				Payloads[PairIndex][Direction] = ExecutionIndex;
				RecordExecution(PairIndex, Role);
			};
	}

	void SetDependentFunction(UMassLLTProcessorBase& Processor, const int32 PairIndex, const ERole Role, const EDirection Direction)
	{
		Processor.ForEachEntityChunkExecutionFunction = [this, PairIndex, Role, Direction](FMassExecutionContext&)
			{
				if (Payloads[PairIndex][Direction] != ExecutionIndex)
				{
					StalePayloadReads.fetch_add(1, std::memory_order_relaxed);
				}
				RecordExecution(PairIndex, Role);
			};
	}

	void RecordExecution(const int32 PairIndex, const ERole Role)
	{
		ExecutingThreadIds[PairIndex][Role].store(FPlatformTLS::GetCurrentThreadId(), std::memory_order_relaxed);
		ExecutedChunks.fetch_add(1, std::memory_order_relaxed);
	}
};

//----------------------------------------------------------------------//
// UE-395744: FQueuedProcessor::State is handed between the thread finishing a processor (which makes its dependents
// Ready) and the runner claiming them (which reads Ready and stores Running). Repeated executions with the race
// detector on must report no race inside the queue, and every dependent must see its source's write.
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FCrossThreadDependencyFixture, "Mass::ProcessingQueue::RaceDetector::CrossThreadDependencies", "[Mass][ProcessingQueue][RaceDetector]")
{
	REQUIRE(UE::Sanitizer::RaceDetector::Initialize());

	// Installed first: a race reported with no callback goes to the detector's log file, which the program's stubbed
	// platform file can't create.
	FQueueRaceCollector Collector(Payloads, sizeof(Payloads));

	// Kept on the async runner, or the async sources (critical path: a game-thread processor depends on them) would
	// only ever run on the game thread.
	FScopedBoolCVar CriticalPathMainThreadOnly(TEXT("mass.ProcessingQueue.CriticalPathMainThreadOnly"), false);

	// Detection may already be on for the whole run; it is suspended for the warm-up and handed back as found, so this
	// test neither adds nor consumes an activation.
	const bool bWasDetectionActive = UE::Sanitizer::RaceDetector::IsActive();
	if (bWasDetectionActive)
	{
		UE::Sanitizer::RaceDetector::ToggleRaceDetection(false);
	}
	ON_SCOPE_EXIT
	{
		if (bWasDetectionActive)
		{
			UE::Sanitizer::RaceDetector::ToggleRaceDetection(true);
		}
	};

	// Warm up outside detection so one-time initialization in the queue and the task system doesn't count.
	ExecuteOnce();
	Handoffs[WorkerToGameThread] = 0;
	Handoffs[GameThreadToWorker] = 0;

	constexpr int32 NumIterations = 500;
	{
		UE::Sanitizer::RaceDetector::FRaceDetectorScope DetectionScope;
		for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			ExecuteOnce();
		}
	}

	INFO("Every processor is expected to have run once per execution");
	CHECK(ExecutedChunks.load() == (NumIterations + 1) * NumPairs * NumRoles);

	INFO("Both handoff directions are expected to have crossed threads at least once, or the test covers nothing:"
		<< " worker to game thread " << Handoffs[WorkerToGameThread] << ", game thread to worker " << Handoffs[GameThreadToWorker]);
	REQUIRE(Handoffs[WorkerToGameThread] > 0);
	REQUIRE(Handoffs[GameThreadToWorker] > 0);

	INFO("Every dependent is expected to have read the payload its source wrote in the same execution");
	CHECK(StalePayloadReads.load() == 0);

	INFO("Races the collector could not classify, for lack of resolved symbols: " << Collector.GetUnresolvedRaceCount());
	CHECK(Collector.GetUnresolvedRaceCount() == 0);

	INFO(TCHAR_TO_UTF8(*Collector.GetFirstReport()));
	CHECK(Collector.GetCountedRaceCount() == 0);
}

} // namespace UE::Mass::LLT::ProcessingQueueRace

#endif // MASS_DO_PARALLEL && USING_INSTRUMENTATION

UE_ENABLE_OPTIMIZATION_SHIP
