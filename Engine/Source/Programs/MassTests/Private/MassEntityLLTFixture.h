// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "Tests/EnsureScope.h"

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

//-----------------------------------------------------------------------------
// Ensure counting
//-----------------------------------------------------------------------------
/** Re-arms the process's ensure sites before installing the handler, so a case can assert its ensure fired. */
struct FEnsureSiteReArm
{
	/**
	 * ensureMsgf latches per call site for the process, and Catch2 does not fix the order of the cases reaching a site.
	 * Without the re-arm only whichever case ran first could observe its ensure, and the rest would assert against a count of zero.
	 * ResetEnsureState reaches every site in the process, so a case elsewhere in MassTests that quietly relies on a latch can see its ensure fire.
	 */
	FEnsureSiteReArm()
	{
		ResetEnsureState();
	}
};

/** FEnsureScope that re-arms the ensure sites, so a case can assert its count at a site an earlier case already tripped. */
struct FReArmedEnsureScope : private FEnsureSiteReArm, public FEnsureScope
{
	using FEnsureScope::FEnsureScope;
};

/**
 * Ensure filter for FEnsureScope's predicate constructor, for messages that carry formatted arguments the exact-message constructor cannot match.
 * @param Fragment	Case-insensitive substring the ensure message must contain to be absorbed and counted.
 * @return Predicate absorbing only ensures whose message contains Fragment.
 */
inline TFunction<bool(const FEnsureHandlerArgs&)> EnsureMessageContains(const TCHAR* Fragment)
{
	return [Fragment](const FEnsureHandlerArgs& Args)
		{
			return Args.Message != nullptr && FCString::Stristr(Args.Message, Fragment) != nullptr;
		};
}

/**
 * Per-message ensure tally for scopes that expect several distinct ensures.
 * Feed MakeFilter() to an FEnsureScope.
 * Ensures matching none of the fragments stay unabsorbed and fail the case.
 * Must outlive the scope it filters.
 */
struct FEnsureTally
{
	/** @param InFragments	Case-insensitive message substrings to absorb and count, each required to outlive the tally. */
	explicit FEnsureTally(std::initializer_list<const TCHAR*> InFragments)
	{
		for (const TCHAR* Fragment : InFragments)
		{
			Entries.Add({ Fragment, 0 });
		}
	}

	/** @return Predicate counting each ensure against the first fragment its message contains. */
	TFunction<bool(const FEnsureHandlerArgs&)> MakeFilter()
	{
		return [this](const FEnsureHandlerArgs& Args)
			{
				for (TPair<const TCHAR*, int32>& Entry : Entries)
				{
					if (Args.Message != nullptr && FCString::Stristr(Args.Message, Entry.Key) != nullptr)
					{
						++Entry.Value;
						return true;
					}
				}
				return false;
			};
	}

	/** @return Ensures counted against Fragment, compared by content with the constructor's fragments; INDEX_NONE if it is not one of them. */
	int32 GetCount(const TCHAR* Fragment) const
	{
		const TPair<const TCHAR*, int32>* Entry = Entries.FindByPredicate([Fragment](const TPair<const TCHAR*, int32>& Candidate)
			{
				return FCString::Strcmp(Candidate.Key, Fragment) == 0;
			});
		return Entry ? Entry->Value : INDEX_NONE;
	}

	/** @return Every fragment with its count, in constructor order. */
	TConstArrayView<TPair<const TCHAR*, int32>> GetEntries() const
	{
		return Entries;
	}

private:
	TArray<TPair<const TCHAR*, int32>> Entries;
};

} // namespace UE::Mass::LLT
