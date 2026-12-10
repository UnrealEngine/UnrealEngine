// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/Processor.h"
#include "Mass/ObserverProcessor.h"
#include "MassSubsystemBase.h"
#include "Subsystems/EngineSubsystem.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "MassSystem.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingContext.h"
#include "MassProcessingPhaseManager.h"
#include "StructUtils/SharedStruct.h"
#include "MassEntityLLTTypes.h"

#include "TestHarness.h"

#include "MassEntityLLTProcessors.generated.h"

//-----------------------------------------------------------------------------
// UMassLLTProcessorBase - core test processor mirroring UMassTestProcessorBase
//-----------------------------------------------------------------------------
UCLASS()
class UMassLLTProcessorBase : public UMassProcessor
{
	GENERATED_BODY()
public:
	UMassLLTProcessorBase();
	FMassProcessorExecutionOrder& GetMutableExecutionOrder() { return ExecutionOrder; }
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
	virtual bool ShouldAllowQueryBasedPruning(const bool bRuntimeMode = true) const override { return false; }
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>&) override {}

	using FExecutionFunction = TFunction<void(FMassEntityManager& EntityManager, FMassExecutionContext& Context)>;
	FExecutionFunction ExecutionFunction;
	FMassExecuteFunction ForEachEntityChunkExecutionFunction;

	void SetShouldAllowMultipleInstances(const bool bInShouldAllowDuplicated) { bAllowMultipleInstances = bInShouldAllowDuplicated; }
	void SetExecutionFlags(const EProcessorExecutionFlags InExecutionFlags) { ExecutionFlags = static_cast<uint8>(InExecutionFlags); }
	void SetRequiresGameThread(const bool bInRequiresGameThread) { bRequiresGameThreadExecution = bInRequiresGameThread; }
	void SetAggregateRequirements(const bool bInAggregateRequirements) { bAggregateRequirements = bInAggregateRequirements; }
	/** Direct field write: the public setter is CDO-only and, in editor builds, persists the value to DefaultMass.ini. */
	void SetAutoRegisterForTests(const bool bAutoRegister) { bAutoRegisterWithProcessingPhases = bAutoRegister; }
	void SetUseParallelForEachEntityChunk(bool bEnable);
	void TestExecute(TSharedPtr<FMassEntityManager>& EntityManager);

	FMassEntityCreationRequirements& GetEntityCreationRequirements() { return ProcessorEntityCreationRequirements; }

	/** public on purpose, this is a test processor */
	FMassEntityQuery EntityQuery;
};

//-----------------------------------------------------------------------------
// Named processor variants for dependency testing
//-----------------------------------------------------------------------------
UCLASS()
class UMassLLTProcessor_A : public UMassLLTProcessorBase
{
	GENERATED_BODY()
};

UCLASS()
class UMassLLTProcessor_B : public UMassLLTProcessorBase
{
	GENERATED_BODY()
};

UCLASS()
class UMassLLTProcessor_C : public UMassLLTProcessorBase
{
	GENERATED_BODY()
};

UCLASS()
class UMassLLTProcessor_D : public UMassLLTProcessorBase
{
	GENERATED_BODY()
};

UCLASS()
class UMassLLTProcessor_E : public UMassLLTProcessorBase
{
	GENERATED_BODY()
};

UCLASS()
class UMassLLTProcessor_F : public UMassLLTProcessorBase
{
	GENERATED_BODY()
};

//-----------------------------------------------------------------------------
// Typed processors - configure queries for specific fragment types
//-----------------------------------------------------------------------------
UCLASS()
class UMassLLTProcessor_Floats : public UMassLLTProcessorBase
{
	GENERATED_BODY()
public:
	TArrayView<FTestFragment_Float> Floats;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
};

UCLASS()
class UMassLLTProcessor_Ints : public UMassLLTProcessorBase
{
	GENERATED_BODY()
public:
	TArrayView<FTestFragment_Int> Ints;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
};

UCLASS()
class UMassLLTProcessor_FloatsInts : public UMassLLTProcessorBase
{
	GENERATED_BODY()
public:
	TArrayView<FTestFragment_Float> Floats;
	TArrayView<FTestFragment_Int> Ints;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
};

//-----------------------------------------------------------------------------
// Static counter processor
//-----------------------------------------------------------------------------
UCLASS()
class UMassLLTStaticCounterProcessor : public UMassProcessor
{
	GENERATED_BODY()
public:
	UMassLLTStaticCounterProcessor();
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override
	{
		++StaticCounter;
	}
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>&) override {}
	virtual bool ShouldAllowQueryBasedPruning(const bool bRuntimeMode = true) const override { return false; }

	/** Direct field write: the public setter is CDO-only and, in editor builds, persists the value to DefaultMass.ini. */
	void SetAutoRegisterForTests(const bool bAutoRegister) { bAutoRegisterWithProcessingPhases = bAutoRegister; }

	static int32 StaticCounter;
};

/**
 * Fires OnInitializeHook from inside InitializeInternal, which for a phase-seeded processor runs under
 * FPhaseProcessorConfigurationHelper::Configure - the graph-build window. Tests use it to reach that window.
 */
UCLASS()
class UMassLLTInitializeHookProcessor : public UMassLLTProcessorBase
{
	GENERATED_BODY()
public:
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override
	{
		if (OnInitializeHook)
		{
			OnInitializeHook();
		}
		Super::InitializeInternal(Owner, EntityManager);
	}
	virtual void Execute(FMassEntityManager&, FMassExecutionContext&) override
	{
	}

	static TFunction<void()> OnInitializeHook;
};

//-----------------------------------------------------------------------------
// Processor owning two queries: the inherited EntityQuery at index 0 and SecondQuery at index 1
//-----------------------------------------------------------------------------
UCLASS()
class UMassLLTProcessor_TwoQueries : public UMassLLTProcessorBase
{
	GENERATED_BODY()
public:
	FMassEntityQuery SecondQuery{ *this };
};

//-----------------------------------------------------------------------------
// Auto-execute query processors
//-----------------------------------------------------------------------------
UCLASS()
class UMassLLTProcessorAutoExecuteQuery : public UMassProcessor
{
	GENERATED_BODY()
public:
	UMassLLTProcessorAutoExecuteQuery();
	void SetAutoExecuteQuery(TSharedPtr<UE::Mass::FQueryExecutor> InAutoExecuteQuery)
	{
		AutoExecuteQuery = InAutoExecuteQuery;
	}
	FMassEntityQuery EntityQuery{ *this };
};

UCLASS()
class UMassLLTProcessorAutoExecuteQueryComparison : public UMassLLTProcessorBase
{
	GENERATED_BODY()
public:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>&) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
	FMassEntityQuery EntityQuery{ *this };
};

UCLASS()
class UMassLLTProcessorAutoExecuteQueryComparison_Parallel : public UMassLLTProcessorBase
{
	GENERATED_BODY()
public:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>&) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
	FMassEntityQuery EntityQuery{ *this };
};

//-----------------------------------------------------------------------------
// Composite observer processor
//-----------------------------------------------------------------------------
UCLASS()
class UMassLLTCompositeObserverProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()
public:
	UMassLLTCompositeObserverProcessor()
	{
		bAutoRegisterWithObserverRegistry = false;
		QueryBasedPruning = EMassQueryBasedPruning::Never;
	}

	int32 ExecuteCallCount = 0;

	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override
	{
		++ExecuteCallCount;
	}

	void SetObservedTypesForTest(std::initializer_list<const UScriptStruct*> Types)
	{
		ObservedTypes.Reset(static_cast<int32>(Types.size()));
		for (const UScriptStruct* T : Types)
		{
			ObservedTypes.Add(T);
		}
	}

	void SetObservedOperationsForTest(const EMassObservedOperationFlags InFlags)
	{
		ObservedOperations = InFlags;
	}
};

//-----------------------------------------------------------------------------
// Shared struct holder
//-----------------------------------------------------------------------------
/**
 * Minimal reflected owner of shared struct handles. A bare FSharedStruct on a stack frame is invisible to the
 * garbage collector - a shared struct's AddStructReferencedObjects only runs when the struct is reachable as
 * a property of a live UObject, which is what this holder provides.
 */
UCLASS()
class UMassLLTSharedStructHolder : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FSharedStruct SharedStruct;

	UPROPERTY()
	FConstSharedStruct ConstSharedStruct;
};

//-----------------------------------------------------------------------------
// Subsystems
//-----------------------------------------------------------------------------
UCLASS()
class UMassLLTWorldSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	void Write(int32 InNumber);
	int32 Read() const;

private:
	UE_MT_DECLARE_RW_ACCESS_DETECTOR(AccessDetector);
	int32 Number = 0;
};

USTRUCT()
struct FMassSystem_LLTWorldSubsystem : public FMassSystem
{
	GENERATED_BODY()
};

UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(UMassLLTWorldSubsystem, FMassSystem_LLTWorldSubsystem, /*GameThreadOnly=*/false, /*ThreadSafeWrite=*/false);

UCLASS()
class UMassLLTParallelSubsystem : public UMassSubsystemBase
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassSystem_LLTParallelSubsystem : public FMassSystem
{
	GENERATED_BODY()
};

UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(UMassLLTParallelSubsystem, FMassSystem_LLTParallelSubsystem, /*GameThreadOnly=*/false, /*ThreadSafeWrite=*/true);

UCLASS()
class UMassLLTEngineSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassSystem_LLTEngineSubsystem : public FMassSystem
{
	GENERATED_BODY()
};

UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(UMassLLTEngineSubsystem, FMassSystem_LLTEngineSubsystem, /*GameThreadOnly=*/false, /*ThreadSafeWrite=*/false);

UCLASS()
class UMassLLTLocalPlayerSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassSystem_LLTLocalPlayerSubsystem : public FMassSystem
{
	GENERATED_BODY()
};

UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(UMassLLTLocalPlayerSubsystem, FMassSystem_LLTLocalPlayerSubsystem, /*GameThreadOnly=*/false, /*ThreadSafeWrite=*/false);

UCLASS()
class UMassLLTGameInstanceSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassSystem_LLTGameInstanceSubsystem : public FMassSystem
{
	GENERATED_BODY()
};

UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(UMassLLTGameInstanceSubsystem, FMassSystem_LLTGameInstanceSubsystem, /*GameThreadOnly=*/false, /*ThreadSafeWrite=*/false);

//-----------------------------------------------------------------------------
// Phase tick task - mirrors FMassTestPhaseTickTask for LLT
//-----------------------------------------------------------------------------
struct FMassLLTPhaseTickTask
{
	FMassLLTPhaseTickTask(const TSharedRef<FMassProcessingPhaseManager>& InPhaseManager, const EMassProcessingPhase InPhase, const float InDeltaTime
		, const ENamedThreads::Type InDesiredThread = ENamedThreads::GameThread);

	static TStatId GetStatId();
	// Non-static so tests can dispatch phases to the game thread's local queue, mirroring the editor tick.
	ENamedThreads::Type GetDesiredThread() const;
	static ESubsequentsMode::Type GetSubsequentsMode();

	void DoTask(ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent);

private:
	const TSharedRef<FMassProcessingPhaseManager> PhaseManager;
	const EMassProcessingPhase Phase = EMassProcessingPhase::MAX;
	const float DeltaTime = 0.f;
	const ENamedThreads::Type DesiredThread = ENamedThreads::GameThread;
};

//-----------------------------------------------------------------------------
// LLT PhaseManager - mirrors FMassTestProcessingPhaseManager
// Disables tick function registration so phases are driven manually.
//-----------------------------------------------------------------------------
struct FMassLLTProcessingPhaseManager : public FMassProcessingPhaseManager
{
	using FMassProcessingPhaseManager::FMassProcessingPhaseManager;

	void Start(const TSharedPtr<FMassEntityManager>& InEntityManager);
};

//-----------------------------------------------------------------------------
// Helper functions
//-----------------------------------------------------------------------------
template<typename T>
T* NewTestProcessor(TSharedPtr<FMassEntityManager> EntityManager)
{
	REQUIRE(EntityManager);
	T* NewProcessor = NewObject<T>();
	REQUIRE(NewProcessor);
	NewProcessor->CallInitialize(GetTransientPackageAsObject(), EntityManager.ToSharedRef());
	return NewProcessor;
}

template<typename TProcessor>
int32 SimpleProcessorRun(FMassEntityManager& EntityManager)
{
	int32 EntityProcessedCount = 0;
	TProcessor* Processor = NewObject<TProcessor>();
	Processor->CallInitialize(GetTransientPackageAsObject(), EntityManager.AsShared());
	Processor->ForEachEntityChunkExecutionFunction = [&EntityProcessedCount](FMassExecutionContext& Context)
	{
		EntityProcessedCount += Context.GetNumEntities();
	};

	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	UE::Mass::Executor::Run(*Processor, ProcessingContext);

	return EntityProcessedCount;
}
