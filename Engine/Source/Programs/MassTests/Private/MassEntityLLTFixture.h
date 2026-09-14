// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityManager.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/TypeManager.h"
#include "Mass/ArchetypeTypes.h"
#include "MassProcessingPhaseManager.h"
#include "MassEntityLLTTypes.h"
#include "MassEntityLLTProcessors.h"
#include "StructUtils/InstancedStruct.h"
#include "Logging/LogScopedVerbosityOverride.h"

#include "TestHarness.h"

namespace UE::Mass::LLT
{

//-----------------------------------------------------------------------------
// Named-intent RAII log clamp for negative-path tests
//-----------------------------------------------------------------------------
/**
 * RAII clamp for negative-path tests whose PASS behavior intentionally drives production log output.
 * The verdict does not depend on it: Gauntlet's LowLevelTestNode derives the result from the Catch2
 * report and the exit code, and neither it nor LowLevelTests.LogParser inspects log severity. What the
 * clamp buys is a run log in which every remaining Warning is unexpected, so triaging a red run does not
 * start by re-deriving which of them a passing test meant to emit.
 * Scope one to the exact triggering statement(s), never to a fixture or a whole test, or it also hides
 * the output of everything else in that scope.
 * (Guarded because the raw FLogScopedVerbosityOverride member form does not compile under NO_LOGGING.)
 * The solver-specific clamps live in MassDependencyTest.cpp (their only user).
 */
#if !NO_LOGGING
struct FExpectMassWarnings   { FLogScopedVerbosityOverride Ovr{&LogMass, ELogVerbosity::Error}; }; // expected output is Warnings only
#else
struct FExpectMassWarnings   { FExpectMassWarnings()   {} };
#endif // !NO_LOGGING

//-----------------------------------------------------------------------------
// FMassLLTFixture - base fixture: EntityManager only
//-----------------------------------------------------------------------------
struct FMassLLTFixture
{
	TSharedPtr<FMassEntityManager> EntityManager;

	FMassLLTFixture()
	{
		EntityManager = MakeShareable(new FMassEntityManager(GetTransientPackageAsObject()));
		EntityManager->SetDebugName(TEXT("MassEntityLLT"));

		FMassEntityManagerStorageInitParams InitializationParams;
#if WITH_MASS_CONCURRENT_RESERVE
		InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
#else
		InitializationParams.Emplace<FMassEntityManager_InitParams_SingleThreaded>();
#endif
		EntityManager->Initialize(InitializationParams);
		EntityManager->PostInitialize();

		// Register test subsystem types with the type manager so FMassSystemBitSet tracking works
		TSharedRef<FMassEntityManager> EntityManagerRef = EntityManager.ToSharedRef();
		UE::Mass::Subsystems::RegisterSubsystemType(EntityManagerRef, UMassLLTWorldSubsystem::StaticClass(), UE::Mass::FSystemTypeTraits::Make<UMassLLTWorldSubsystem>());
		UE::Mass::Subsystems::RegisterSubsystemType(EntityManagerRef, UMassLLTParallelSubsystem::StaticClass(), UE::Mass::FSystemTypeTraits::Make<UMassLLTParallelSubsystem>());
		UE::Mass::Subsystems::RegisterSubsystemType(EntityManagerRef, UMassLLTEngineSubsystem::StaticClass(), UE::Mass::FSystemTypeTraits::Make<UMassLLTEngineSubsystem>());
		UE::Mass::Subsystems::RegisterSubsystemType(EntityManagerRef, UMassLLTLocalPlayerSubsystem::StaticClass(), UE::Mass::FSystemTypeTraits::Make<UMassLLTLocalPlayerSubsystem>());
		UE::Mass::Subsystems::RegisterSubsystemType(EntityManagerRef, UMassLLTGameInstanceSubsystem::StaticClass(), UE::Mass::FSystemTypeTraits::Make<UMassLLTGameInstanceSubsystem>());
	}

	~FMassLLTFixture()
	{
		EntityManager->Deinitialize();
		EntityManager = nullptr;
	}
};

//-----------------------------------------------------------------------------
// FMassLLTEntityFixture - extends base with standard archetypes
//-----------------------------------------------------------------------------
struct FMassLLTEntityFixture : FMassLLTFixture
{
	FMassArchetypeHandle EmptyArchetype;
	FMassArchetypeHandle FloatsArchetype;
	FMassArchetypeHandle IntsArchetype;
	FMassArchetypeHandle FloatsIntsArchetype;
	FMassArchetypeHandle LargeArchetype;

	FInstancedStruct InstanceInt;

	FMassLLTEntityFixture()
	{
		REQUIRE(EntityManager);

		const UScriptStruct* FragmentTypes[] = {
			FTestFragment_Float::StaticStruct(),
			FTestFragment_Int::StaticStruct(),
			FTestFragment_Large::StaticStruct()
		};

		EmptyArchetype = EntityManager->CreateArchetype(MakeArrayView<const UScriptStruct*>(nullptr, 0));
		FloatsArchetype = EntityManager->CreateArchetype(MakeArrayView(&FragmentTypes[0], 1));
		IntsArchetype = EntityManager->CreateArchetype(MakeArrayView(&FragmentTypes[1], 1));
		FloatsIntsArchetype = EntityManager->CreateArchetype(MakeArrayView(FragmentTypes, 2));
		LargeArchetype = EntityManager->CreateArchetype(MakeArrayView(&FragmentTypes[2], 1));

		FTestFragment_Int IntFrag;
		IntFrag.Value = FTestFragment_Int::TestIntValue;
		InstanceInt = FInstancedStruct::Make(IntFrag);
	}
};

//-----------------------------------------------------------------------------
// FMassLLTProcessingPhasesFixture - fixture for latent (multi-frame) tests
// Mirrors FProcessingPhasesTestBase lifecycle but as a Catch2 fixture.
//-----------------------------------------------------------------------------
struct FMassLLTProcessingPhasesFixture : FMassLLTEntityFixture
{
	TSharedPtr<FMassLLTProcessingPhaseManager> PhaseManager;
	FMassProcessingPhaseConfig PhasesConfig[static_cast<int32>(EMassProcessingPhase::MAX)];
	int32 TickIndex = -1;
	FGraphEventRef CompletionEvent;
	float DeltaTime = 1.f / 30.f;

	FMassLLTProcessingPhasesFixture()
	{
		PhaseManager = MakeShareable(new FMassLLTProcessingPhaseManager());
	}

	~FMassLLTProcessingPhasesFixture()
	{
		if (CompletionEvent.IsValid())
		{
			CompletionEvent->Wait();
		}
		PhaseManager->Stop();
		PhaseManager = nullptr;
	}

	void InitializePhaseManager()
	{
		PhaseManager->Initialize(*GetTransientPackageAsObject(), PhasesConfig);
		PhaseManager->Start(EntityManager);
	}

	void Tick()
	{
		if (CompletionEvent.IsValid())
		{
			CompletionEvent->Wait();
		}

		for (int32 PhaseIndex = 0; PhaseIndex < static_cast<int32>(EMassProcessingPhase::MAX); ++PhaseIndex)
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FMassLLTPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase(PhaseIndex), DeltaTime);
		}

		++TickIndex;
	}

	void WaitForCompletion()
	{
		if (CompletionEvent.IsValid())
		{
			CompletionEvent->Wait();
		}
	}
};

} // namespace UE::Mass::LLT
