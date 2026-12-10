// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ProcessorDependencySolver.h"
#include "Mass/EntityLinkFragments.h"
#include "Mass/TypeManager.h"
#include "Logging/LogScopedVerbosityOverride.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

//-----------------------------------------------------------------------------
// Named-intent RAII log clamps for the dependency-solver negative-path tests
//-----------------------------------------------------------------------------
/**
 * RAII clamps for negative-path tests whose PASS behavior intentionally drives production log output
 * (which would otherwise flip the Horde step outcome on log severity alone).
 * Scope one to the exact triggering statement(s) - never to a fixture or a whole test - so that
 * unexpected Errors/Warnings outside these scopes still fail the step.
 * (Guarded because the raw FLogScopedVerbosityOverride member form does not compile under NO_LOGGING.)
 * These are only used here; the shared LogMass clamp lives in MassEntityLLTFixture.h.
 */
#if !NO_LOGGING
struct FExpectSolverErrors   { FLogScopedVerbosityOverride Ovr{&LogMassDependencies, ELogVerbosity::Fatal}; }; // expected output includes Errors (cycle detection)
struct FExpectSolverWarnings { FLogScopedVerbosityOverride Ovr{&LogMassDependencies, ELogVerbosity::Error}; }; // expected output is Warnings only
#else
struct FExpectSolverErrors   { FExpectSolverErrors()   {} };
struct FExpectSolverWarnings { FExpectSolverWarnings() {} };
#endif // !NO_LOGGING

template<typename T>
static FName GetProcessorName()
{
	return T::StaticClass()->GetFName();
}

//-----------------------------------------------------------------------------
// FDependencySolverFixture - extends FMassLLTFixture with dependency solver helpers
//-----------------------------------------------------------------------------
struct FDependencySolverFixture : FMassLLTFixture
{
	TArray<UMassLLTProcessorBase*> Processors;
	TArray<FMassProcessorOrderInfo> Result;
	/**
	 * Base-typed copies of Processors, one per GetSolverProcessors call. Held as members because
	 * FMassProcessorDependencySolver stores the view it is handed, so each array has to outlive its solver, and
	 * kept per-call rather than as a single reused buffer so that any number of views can be live at once.
	 */
	TArray<TUniquePtr<TArray<UMassProcessor*>>> SolverProcessorArrays;

	FDependencySolverFixture()
	{
		EntityManager->GetTypeManager().RegisterType<FTestSharedFragment_Int>();
		EntityManager->GetTypeManager().RegisterType<UMassLLTWorldSubsystem>();
		EntityManager->GetTypeManager().RegisterType<UMassLLTParallelSubsystem>();
	}

	/** @return Processors as the base-pointer array the solver API expects, without casting between pointer types */
	TConstArrayView<UMassProcessor*> GetSolverProcessors()
	{
		TArray<UMassProcessor*>& BaseTyped = *SolverProcessorArrays.Add_GetRef(MakeUnique<TArray<UMassProcessor*>>());
		BaseTyped.Reserve(Processors.Num());
		for (UMassLLTProcessorBase* Processor : Processors)
		{
			BaseTyped.Add(Processor);
		}
		return BaseTyped;
	}

	void Solve()
	{
		Result.Reset();
		FMassProcessorDependencySolver Solver(GetSolverProcessors());
		Solver.ResolveDependencies(Result, EntityManager);
	}
};

//-----------------------------------------------------------------------------
// Tests
//-----------------------------------------------------------------------------

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::Trivial", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));

	Solve();

	INFO("The results should contain only a single processor");
	REQUIRE(Result.Num() == 1);
	INFO("The sole processor should be the one we've added");
	CHECK(Result[0].Processor == Proc);
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::Simple", "[Mass][Dependency]")
{
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_C>());
	}

	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_A>());
	}

	Processors.Add(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));

	Solve();

	INFO("C is expected to be first");
	CHECK(Result[0].Name == GetProcessorName<UMassLLTProcessor_C>());
	INFO("A is expected to be second");
	CHECK(Result[1].Name == GetProcessorName<UMassLLTProcessor_A>());
	INFO("B is expected to be third");
	CHECK(Result[2].Name == GetProcessorName<UMassLLTProcessor_B>());
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::MissingDependencies", "[Mass][Dependency]")
{
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(TEXT("NonExistingDependency"));
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteBefore.Add(TEXT("NonExistingDependency2"));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_C>());
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));
		(void)Proc;
	}

	Solve();

	// even though there's no direct dependency between A and B due to declared dependencies on "NonExistingDependency"
	// B should come before A

	INFO("C is expected to be the first one");
	CHECK(Result[0].Name == GetProcessorName<UMassLLTProcessor_C>());
	INFO("Then B");
	CHECK(Result[1].Name == GetProcessorName<UMassLLTProcessor_B>());
	INFO("With A being last");
	CHECK(Result[2].Name == GetProcessorName<UMassLLTProcessor_A>());
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::DeepGroup", "[Mass][Dependency]")
{
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(TEXT("W.X.Y.Z"));
		Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("P.Q.R");
	}

	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("W.X.Y.Z");
	}

	Solve();

	// dump all the group information from the Result collection for easier ordering testing
	for (int32 ResultIndex = 0; ResultIndex < Result.Num(); ++ResultIndex)
	{
		if (Result[ResultIndex].NodeType != FMassProcessorOrderInfo::EDependencyNodeType::Processor)
		{
			Result.RemoveAt(ResultIndex--, EAllowShrinking::No);
		}
	}

	INFO("B is expected to be first");
	CHECK(Result[0].Name == GetProcessorName<UMassLLTProcessor_B>());
	INFO("A is expected to be second");
	CHECK(Result[1].Name == GetProcessorName<UMassLLTProcessor_A>());
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::Complex", "[Mass][Dependency]")
{
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("X.Z");
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(TEXT("X.Y"));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(UMassLLTProcessor_E::StaticClass()->GetFName());
	}

	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("X.Y");
	}

	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("X.Y");
	}

	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_D>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteBefore.Add(UMassLLTProcessor_A::StaticClass()->GetFName());
		Proc->GetMutableExecutionOrder().ExecuteBefore.Add(TEXT("X.Y"));
	}

	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_E>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("X.Z");
	}

	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_F>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(UMassLLTProcessor_A::StaticClass()->GetFName());
	}

	Solve();

	INFO("None of the processors should have been pruned");
	REQUIRE(Result.Num() == Processors.Num());

	for (int32 ResultIndex = 0; ResultIndex < Result.Num(); ++ResultIndex)
	{
		INFO("We expect only processor nodes in the results");
		CHECK(Result[ResultIndex].NodeType == FMassProcessorOrderInfo::EDependencyNodeType::Processor);
	}

	INFO("D is the only fully dependency-less processor so should be first");
	CHECK(Result[0].Name == GetProcessorName<UMassLLTProcessor_D>());
	INFO("B and C come next");
	{
		const bool bBInExpectedSlot = (Result[1].Name == GetProcessorName<UMassLLTProcessor_B>() || Result[2].Name == GetProcessorName<UMassLLTProcessor_B>());
		const bool bCInExpectedSlot = (Result[1].Name == GetProcessorName<UMassLLTProcessor_C>() || Result[2].Name == GetProcessorName<UMassLLTProcessor_C>());
		CHECK(bBInExpectedSlot);
		CHECK(bCInExpectedSlot);
	}
	INFO("Following by E");
	CHECK(Result[3].Name == GetProcessorName<UMassLLTProcessor_E>());
	INFO("Then A");
	CHECK(Result[4].Name == GetProcessorName<UMassLLTProcessor_A>());
	INFO("F is last");
	CHECK(Result[5].Name == GetProcessorName<UMassLLTProcessor_F>());
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::ThreadUnsafeWriteLinkedEntityFragment", "[Mass][Dependency]")
{
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		// This creates the indirect fragment requirement but an indirect requirement alone is not valid
		// The query requirements are valid because it also adds a requirement for the link type (const shared fragment)
		Proc->EntityQuery.AddLinkedEntityRequirement<FTestFragment_Int, FMassEntityLinkFragment>(EMassFragmentAccess::ReadWrite);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_E>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->EntityQuery.AddLinkedEntityRequirement<FTestFragment_Int, FMassEntityLinkFragment>(EMassFragmentAccess::ReadWrite);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));
		Proc->EntityQuery.AddLinkedEntityRequirement<FTestFragment_Int, FMassEntityLinkFragment>(EMassFragmentAccess::ReadWrite);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_D>(EntityManager));
		Proc->EntityQuery.AddLinkedEntityRequirement<FTestFragment_Int, FMassEntityLinkFragment>(EMassFragmentAccess::ReadWrite);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_F>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	}

	Solve();

	int32 EmptyCount = 0;
	for (const FMassProcessorOrderInfo& OrderInfo : Result)
	{
		if (OrderInfo.Dependencies.IsEmpty())
		{
			EmptyCount++;
		}
	}

	INFO("Dependent processor chain should have exactly one independent processor");
	CHECK(EmptyCount == 1);
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::ThreadUnsafeWriteIndirectFragment", "[Mass][Dependency]")
{
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_E>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		// This creates ONLY the indirect fragment requirement but an indirect requirement alone is not valid
		Proc->EntityQuery.AddIndirectFragmentRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		// we must have another requirement of some sort, in practice we would want to access something with the entity handle for indirect access
		// making this read-only ensures that the solver is only resolving indirect contention on FTestFragment_Int
		Proc->EntityQuery.AddRequirement<FTestFragment_EntityHandle>(EMassFragmentAccess::ReadOnly);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->EntityQuery.AddIndirectFragmentRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		Proc->EntityQuery.AddRequirement<FTestFragment_EntityHandle>(EMassFragmentAccess::ReadOnly);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	}

	Solve();

	int32 EmptyCount = 0;
	for (const FMassProcessorOrderInfo& OrderInfo : Result)
	{
		if (OrderInfo.Dependencies.IsEmpty())
		{
			EmptyCount++;
		}
	}

	INFO("Dependent processor chain should have exactly one independent processor");
	CHECK(EmptyCount == 1);
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::ThreadUnsafeWriteSubsystem", "[Mass][Dependency]")
{
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->EntityQuery.AddSubsystemRequirement<UMassLLTWorldSubsystem>(EMassFragmentAccess::ReadWrite);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->EntityQuery.AddSubsystemRequirement<UMassLLTWorldSubsystem>(EMassFragmentAccess::ReadWrite);
	}

	Solve();

	INFO("Dependency between processors is expected");
	CHECK(Result[0].Dependencies.IsEmpty() != Result[1].Dependencies.IsEmpty());
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::ThreadSafeWriteSubsystem", "[Mass][Dependency]")
{
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->EntityQuery.AddSubsystemRequirement<UMassLLTParallelSubsystem>(EMassFragmentAccess::ReadWrite);
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->EntityQuery.AddSubsystemRequirement<UMassLLTParallelSubsystem>(EMassFragmentAccess::ReadWrite);
	}

	Solve();

	INFO("No dependency between processors is expected");
	CHECK((Result[0].Dependencies.IsEmpty() && Result[1].Dependencies.IsEmpty()));
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::BadInput::Empty", "[Mass][Dependency]")
{
	Solve();
	INFO("Empty input should be handled gracefully");
	CHECK(Result.Num() == 0);
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::BadInput::SingleNull", "[Mass][Dependency]")
{
	Processors.Reset();
	Processors.Add(nullptr);
	// Production code logs UE_LOGF(Warning) and skips nullptr entries - no check/ensure fires
	{
		FExpectSolverWarnings ExpectedNullWarnings;
		Solve();
	}
	INFO("Single nullptr input should be handled gracefully");
	CHECK(Result.Num() == 0);
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::BadInput::MultipleNulls", "[Mass][Dependency]")
{
	Processors.Reset();
	Processors.Add(nullptr);
	Processors.Add(nullptr);
	Processors.Add(nullptr);
	// Production code logs UE_LOGF(Warning) and skips nullptr entries - no check/ensure fires
	{
		FExpectSolverWarnings ExpectedNullWarnings;
		Solve();
	}
	INFO("Multiple nullptr inputs should be handled gracefully");
	CHECK(Result.Num() == 0);
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::BadInput::NullsMixedIn", "[Mass][Dependency]")
{
	Processors.Reset();
	Processors.Add(nullptr);
	Processors.Add(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	Processors.Add(nullptr);
	Processors.Add(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	// Production code logs UE_LOGF(Warning) and skips nullptr entries - no check/ensure fires
	{
		FExpectSolverWarnings ExpectedNullWarnings;
		Solve();
	}
	INFO("Mixed nullptr and proper inputs should be handled gracefully");
	CHECK(Result.Num() == 2);
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::BadInput::Duplicates", "[Mass][Dependency]")
{
	Processors.Reset();
	Processors.Add(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	Processors.Add(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	Processors.Add(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	// Production code logs UE_LOGF(Warning) for duplicates - no check/ensure fires
	{
		FExpectSolverWarnings ExpectedDuplicateWarnings;
		Solve();
	}
	INFO("Duplicates in input should be handled gracefully");
	CHECK(Result.Num() == 1);
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::SubgroupNames", "[Mass][Dependency]")
{
	TArray<FString> SubGroupNames;
	FName EmptyName;
	FMassProcessorDependencySolver::CreateSubGroupNames(EmptyName, SubGroupNames);

	INFO("Empty group name is supported");
	REQUIRE(SubGroupNames.Num() > 0);
	INFO("Empty group name handled like any other name");
	CHECK(SubGroupNames[0] == EmptyName.ToString());

	FMassProcessorDependencySolver::CreateSubGroupNames(TEXT("X"), SubGroupNames);
	INFO("Trivial group name is supported");
	REQUIRE(SubGroupNames.Num() > 0);
	INFO("Trivial group name shouldn't get decorated");
	CHECK(SubGroupNames[0] == TEXT("X"));

	FMassProcessorDependencySolver::CreateSubGroupNames(TEXT("W.X.Y.Z"), SubGroupNames);
	INFO("Complex group name should result in a number of group names equal to group name's depth");
	REQUIRE(SubGroupNames.Num() == 4);
	INFO("Group name W.X.Y.Z should contain subgroup W");
	CHECK(SubGroupNames.Find(TEXT("W")) != INDEX_NONE);
	INFO("Group name W.X.Y.Z should contain subgroup W.X");
	CHECK(SubGroupNames.Find(TEXT("W.X")) != INDEX_NONE);
	INFO("Group name W.X.Y.Z should contain subgroup W.X.Y");
	CHECK(SubGroupNames.Find(TEXT("W.X.Y")) != INDEX_NONE);
	INFO("Group name W.X.Y.Z should contain subgroup W.X.Y.Z");
	CHECK(SubGroupNames.Find(TEXT("W.X.Y.Z")) != INDEX_NONE);
	INFO("Split up of group name W.X.Y.Z should result in a given order");
	CHECK((SubGroupNames[0] == TEXT("W") && SubGroupNames[1] == TEXT("W.X") && SubGroupNames[2] == TEXT("W.X.Y") && SubGroupNames[3] == TEXT("W.X.Y.Z")));
}

TEST_CASE_METHOD(FDependencySolverFixture, "Mass::Dependency::Circular", "[Mass][Dependency]")
{
	TSharedRef<FMassEntityManager> EntityManagerRef = EntityManager.ToSharedRef();

	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->EntityQuery.Initialize(EntityManagerRef);
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_D>());
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->EntityQuery.Initialize(EntityManagerRef);
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_A>());
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));
		Proc->EntityQuery.Initialize(EntityManagerRef);
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_B>());
	}
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_D>(EntityManager));
		Proc->EntityQuery.Initialize(EntityManagerRef);
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_C>());
	}

	// Solve() logs UE_LOGF(Error) for circular dependencies (cycle detection is the behavior under test,
	// asserted on Result below) plus Warning member-dump lines - no check/ensure fires
	{
		FExpectSolverErrors ExpectedCycleErrors;
		Solve();
	}

	// every subsequent processor is expected to depend only on the previous one since all the processors use exactly the same resources
	INFO("The first processor has no dependencies");
	CHECK(Result[0].Dependencies.IsEmpty());
	for (int32 ResultIndex = 1; ResultIndex < Result.Num(); ++ResultIndex)
	{
		const FMassProcessorOrderInfo& ResultNode = Result[ResultIndex];
		INFO("The subsequent processors has only one dependency");
		REQUIRE(ResultNode.Dependencies.Num() == 1);
		INFO("The subsequent processors depend only on the previous one");
		CHECK(ResultNode.Dependencies[0] == Result[ResultIndex - 1].Name);
	}
}

//-----------------------------------------------------------------------------
// incremental graph invalidation (FMassProcessorDependencySolver::IsResultUpToDateIncremental)
//-----------------------------------------------------------------------------
struct FIncrementalInvalidationFixture : FDependencySolverFixture
{
	FMassProcessorDependencySolver::FResult SolveResult;

	void SolveWithResult()
	{
		Result.Reset();
		SolveResult.Reset();
		FMassProcessorDependencySolver Solver(GetSolverProcessors());
		Solver.ResolveDependencies(Result, EntityManager, &SolveResult);
	}

	bool IsUpToDate()
	{
		return FMassProcessorDependencySolver::IsResultUpToDateIncremental(SolveResult
			, GetSolverProcessors()
			, EntityManager.ToSharedRef());
	}
};

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::NoChanges", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	// a processor with conflicting access whose query will match none of the archetypes created below - a pair
	// gains a new overlap only when both sides match the new archetype, so this one never forms a candidate pair
	UMassLLTProcessorBase* NonMatchingProc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	NonMatchingProc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	NonMatchingProc->EntityQuery.AddRequirement<FTestFragment_Bool>(EMassFragmentAccess::ReadWrite);
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	INFO("With no archetype changes the result is expected to be up to date");
	CHECK(IsUpToDate());

	// a new archetype matched by only one side of a conflicting pair introduces no new pair overlap
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
	const uint32 StoredVersionBeforeCheck = SolveResult.ArchetypeDataVersion;
	INFO("A new archetype matched by only one side of a conflicting pair is expected to not invalidate");
	CHECK(IsUpToDate());
	INFO("The up-to-date verdict is expected to advance the stored version");
	CHECK(SolveResult.ArchetypeDataVersion != StoredVersionBeforeCheck);
	INFO("The stored version is expected to match the entity manager's");
	CHECK(SolveResult.ArchetypeDataVersion == EntityManager->GetArchetypeDataVersion());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::ForeignManager", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	// a processor bound to a different entity manager makes the version-based matching unreliable - the check
	// is expected to conservatively declare the result out of date. The processor takes part in the solve so
	// that the check reaches the per-processor matching (rather than bailing on a processor-set mismatch).
	// The manager is built the way FMassLLTFixture builds its own (no UWorld, transient package as owner); its
	// destructor deinitializes it once the last reference goes away.
	TSharedPtr<FMassEntityManager> OtherEntityManager = MakeShareable(new FMassEntityManager(GetTransientPackageAsObject()));
	{
		FMassEntityManagerStorageInitParams InitializationParams;
#if WITH_MASS_CONCURRENT_RESERVE
		InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
#else
		InitializationParams.Emplace<FMassEntityManager_InitParams_SingleThreaded>();
#endif
		OtherEntityManager->Initialize(InitializationParams);
		OtherEntityManager->PostInitialize();
	}

	UMassLLTProcessorBase* ForeignProc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(OtherEntityManager));
	ForeignProc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	EntityManager->CreateArchetype({ FTestFragment_Bool::StaticStruct() });
	INFO("A foreign-manager-bound processor is expected to conservatively invalidate");
	CHECK_FALSE(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::PrunedCreationRevival", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* ActiveProc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ActiveProc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	// emulating a pruned processor, like in Mass::Dependency::Incremental::PrunedRevival
	UMassLLTProcessorBase* PrunedProc = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
	PrunedProc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
	PrunedProc->EntityQuery.CacheArchetypes();

	SolveWithResult();
	SolveResult.PrunedProcessors.Add(PrunedProc);

	// the pruned processor acquiring created archetypes is a state change that can revive it - the result
	// is expected to be declared out of date even though no new archetype matches its queries.
	// ClearArchetypesCreatedHandles is needed since processor initialization already resolved the (empty)
	// creation requirements and marked them as such.
	FMassElementBitSet CreatedComposition;
	CreatedComposition.Add(FTestFragment_Bool::StaticStruct());
	PrunedProc->GetEntityCreationRequirements().AddCreatedArchetype(CreatedComposition);
	PrunedProc->ClearArchetypesCreatedHandles();
	PrunedProc->ResolveRequestedArchetypes(*EntityManager);

	INFO("A pruned processor reporting created archetypes is expected to invalidate");
	CHECK_FALSE(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::CreationOverlap", "[Mass][Dependency]")
{
	// A matches nothing at solve time, but will match the archetype C creates later
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddRequirement<FTestFragment_Bool>(EMassFragmentAccess::ReadWrite);

	UMassLLTProcessorBase* ProcC = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));
	ProcC->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	// C acquiring a created archetype that A's query matches introduces the pair's first overlap, with
	// the conflict coming from the creation requirements' implied write access.
	// ClearArchetypesCreatedHandles is needed since processor initialization already resolved the (empty)
	// creation requirements and marked them as such.
	FMassElementBitSet CreatedComposition;
	CreatedComposition.Add(FTestFragment_Bool::StaticStruct());
	ProcC->GetEntityCreationRequirements().AddCreatedArchetype(CreatedComposition);
	ProcC->ClearArchetypesCreatedHandles();
	ProcC->ResolveRequestedArchetypes(*EntityManager);

	INFO("A created archetype introducing the first overlap of a conflicting pair is expected to invalidate");
	CHECK_FALSE(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::MidCheckRequirementsChange", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	// the requirements change stays pending here (no explicit cache refresh), so the check's entry serial
	// comparison passes and the change only gets consumed by the check's own cache updates - the closing
	// serial re-verification is what's expected to catch it
	Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
	EntityManager->CreateArchetype({ FTestFragment_Bool::StaticStruct() });

	INFO("A requirements change consumed mid-check is expected to invalidate");
	CHECK_FALSE(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::PrunedRevival", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* ActiveProc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ActiveProc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	// emulating a pruned processor - one whose queries matched no archetypes at solve time. Test processors
	// don't allow query-based pruning, so it's being added to the result directly. The cache gets prewarmed
	// to mirror the state a genuinely pruned processor's queries would be in after a solve.
	UMassLLTProcessorBase* PrunedProc = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
	PrunedProc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
	PrunedProc->EntityQuery.CacheArchetypes();

	SolveWithResult();
	SolveResult.PrunedProcessors.Add(PrunedProc);

	// an archetype not matching the pruned processor's queries is expected to not invalidate the result
	EntityManager->CreateArchetype({ FTestFragment_Bool::StaticStruct() });
	INFO("An archetype not matching the pruned processor is expected to not invalidate");
	CHECK(IsUpToDate());

	// an archetype matching the pruned processor's queries requires reviving it - the result is out of date
	EntityManager->CreateArchetype({ FTestFragment_Float::StaticStruct() });
	INFO("An archetype matching the pruned processor is expected to invalidate");
	CHECK_FALSE(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::FirstOverlap", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);

	UMassLLTProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);

	// at solve time only A matches anything - the processors' archetype sets are disjoint
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	// the new archetype gets matched by both processors, and with their conflicting access to FTestFragment_Int
	// and no archetype overlap at solve time, the check is expected to report stale. Note that for direct
	// fragments the edge is in practice already present (see ArchetypeGatedElementAccess on the shared indirect
	// bucket), so what this pins is the check's conservative contract, not a genuinely missing edge.
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
	INFO("An archetype introducing the first overlap of a conflicting pair is expected to invalidate");
	CHECK_FALSE(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::OverlapExisted", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);

	UMassLLTProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);

	// both processors match the {Int, Float} archetype at solve time, so their conflict is already handled
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });

	SolveWithResult();

	// a new archetype matched by both processors doesn't change anything - the pair already overlapped at solve time
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct(), FTestFragment_Bool::StaticStruct() });
	INFO("A new archetype matched by an already-overlapping pair is expected to not invalidate");
	CHECK(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::NoConflict", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);

	UMassLLTProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	// the new archetype gets matched by both processors and introduces their first overlap, but read-only
	// access never produces dependency edges, so the cached result remains valid
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
	INFO("A first overlap of a conflict-free pair is expected to not invalidate");
	CHECK(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::RequirementsChange", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });

	SolveWithResult();

	// changing the query's requirements invalidates the correspondence between the query's matched archetypes
	// and the solve-time state. Crucially, the requirements change gets consumed by the very next cached
	// archetype data update, so the test explicitly refreshes the cache before checking the result's
	// up-to-date state to ensure the change is detectable even after being consumed.
	Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
	Proc->EntityQuery.CacheArchetypes();

	INFO("A requirements change since the last solve is expected to invalidate");
	CHECK_FALSE(IsUpToDate());

	// re-solving is expected to bring the result up to date again
	SolveWithResult();
	INFO("A freshly solved result is expected to be up to date");
	CHECK(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::QueryClear", "[Mass][Dependency]")
{
	UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();
	INFO("A freshly solved result is expected to be up to date");
	CHECK(IsUpToDate());

	// explicitly clearing a query invalidates its cached archetype data via DirtyCachedData, which is expected
	// to sever the result's validity on its own - no archetype creation or cache refresh needed for detection
	Proc->EntityQuery.Clear();
	Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	INFO("Clearing a processor-owned query is expected to invalidate");
	CHECK_FALSE(IsUpToDate());

	// re-solving is expected to bring the result up to date again
	SolveWithResult();
	INFO("A result solved after the clear is expected to be up to date");
	CHECK(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::FirstOverlapChunk", "[Mass][Dependency]")
{
	// the only conflicting access between the processors is the chunk fragment - the direct fragments are
	// read-only, so the invalidation verdict hinges on the ChunkFragments conflict term
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcA->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);

	UMassLLTProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
	ProcB->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);

	// at solve time only A matches anything - the processors' archetype sets are disjoint
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestChunkFragment_Int::StaticStruct() });

	SolveWithResult();

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct(), FTestChunkFragment_Int::StaticStruct() });
	INFO("A first overlap of a pair conflicting only via chunk fragments is expected to invalidate");
	CHECK_FALSE(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::FirstOverlapShared", "[Mass][Dependency]")
{
	// the only conflicting access between the processors is the mutable shared fragment (optional, so the
	// archetype matching is driven purely by the read-only direct fragments) - the invalidation verdict
	// hinges on the SharedFragments conflict term
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcA->EntityQuery.AddSharedRequirement<FTestSharedFragment_Int>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);

	UMassLLTProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
	ProcB->EntityQuery.AddSharedRequirement<FTestSharedFragment_Int>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
	INFO("A first overlap of a pair conflicting only via shared fragments is expected to invalidate");
	CHECK_FALSE(IsUpToDate());
}

struct FIncrementalIndirectConflictFixture : FIncrementalInvalidationFixture
{
	bool AreProcessorsOrdered(const UMassProcessor& ProcA, const UMassProcessor& ProcB) const
	{
		auto DependsOn = [this](const FName From, const FName To)
		{
			for (const FMassProcessorOrderInfo& Info : Result)
			{
				if (Info.Name == From)
				{
					return Info.Dependencies.Contains(To);
				}
			}
			return false;
		};
		// mirroring the solver's node naming (see FMassProcessorDependencySolver::CreateNodes)
		auto NodeName = [](const UMassProcessor& Processor)
		{
			return Processor.ShouldAllowMultipleInstances() ? Processor.GetFName() : Processor.GetClass()->GetFName();
		};
		const FName NameA = NodeName(ProcA);
		const FName NameB = NodeName(ProcB);
		return DependsOn(NameA, NameB) || DependsOn(NameB, NameA);
	}
};

TEST_CASE_METHOD(FIncrementalIndirectConflictFixture, "Mass::Dependency::Incremental::IndirectConflictNoInvalidation", "[Mass][Dependency]")
{
	// the only conflicting access is the indirect fragment. Indirect access produces dependency edges
	// regardless of archetype overlap, so the pair is expected to be ordered already at solve time - and,
	// by the same token, a new archetype creating the pair's first overlap changes nothing
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddIndirectFragmentRequirement<FTestFragment_Bool>(EMassFragmentAccess::ReadWrite);
	ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);

	UMassLLTProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	ProcB->EntityQuery.AddIndirectFragmentRequirement<FTestFragment_Bool>(EMassFragmentAccess::ReadWrite);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	// the load-bearing half of the test: skipping the invalidation is only sound because the edge exists
	// without any archetype overlap
	INFO("Processors conflicting via indirect fragments are expected to be ordered at solve time");
	CHECK(AreProcessorsOrdered(*ProcA, *ProcB));

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
	INFO("A first overlap of a pair conflicting only via indirect fragments is expected to not invalidate");
	CHECK(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalIndirectConflictFixture, "Mass::Dependency::Incremental::SparseConflictNoInvalidation", "[Mass][Dependency]")
{
	// same shape as the indirect-fragment case: sparse element access is archetype-agnostic (and always
	// treated as write access), so the edge exists at solve time and new overlaps change nothing
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddSparseRequirement<FTestFragment_SparseInt>(EMassFragmentPresence::Optional);
	ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);

	UMassLLTProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	ProcB->EntityQuery.AddSparseRequirement<FTestFragment_SparseInt>(EMassFragmentPresence::Optional);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	INFO("Processors conflicting via sparse elements are expected to be ordered at solve time");
	CHECK(AreProcessorsOrdered(*ProcA, *ProcB));

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
	INFO("A first overlap of a pair conflicting only via sparse elements is expected to not invalidate");
	CHECK(IsUpToDate());
}

TEST_CASE_METHOD(FIncrementalInvalidationFixture, "Mass::Dependency::Incremental::KnownSetReuse", "[Mass][Dependency]")
{
	// three mutually conflicting processors, all overlapping at solve time - the pair loop tests all three
	// pairs, exercising the lazily-built known-archetypes set's reuse (the third pair hits a set built for
	// the second one)
	UMassLLTProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
	ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	UMassLLTProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
	ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	UMassLLTProcessorBase* ProcC = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));
	ProcC->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

	SolveWithResult();

	// all three processors match the new archetype, but every pair already overlapped at solve time
	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
	INFO("A new archetype matched by already-overlapping processors is expected to not invalidate");
	CHECK(IsUpToDate());
}

//-----------------------------------------------------------------------------
// Partially-overlapping writer chains
//-----------------------------------------------------------------------------
/**
 * Exposes the solver's node set and lets a test replay resource submission in an explicitly chosen order.
 * Submission order is normally decided by PerformSolverStep's pick heuristics, which depend on execution
 * priorities and two CVars - pinning the order here keeps the tests below about the dependency rules rather
 * than about the heuristics.
 */
struct FOrderedSolver : FMassProcessorDependencySolver
{
	using FMassProcessorDependencySolver::FMassProcessorDependencySolver;

	/**
	 * Discards the dependency edges of a previous solve and rebuilds them by submitting the given nodes in
	 * the given order. Only valid for a flat set of processors declaring no execution order, since group-parent
	 * and ExecuteAfter edges are produced by CreateNodes and BuildDependencies rather than by resource
	 * submission, and would be lost by the reset. Note that ExecuteBefore needs no checking: BuildDependencies
	 * transposes those into the target node's ExecuteAfter and resets them, so they are always empty by now.
	 * NodeIndices has to map one-to-one onto the solved processor nodes.
	 */
	void SubmitInOrder(TConstArrayView<int32> NodeIndices)
	{
		// the reset below clears every node, so a processor node missing from NodeIndices would keep no edges of
		// its own while the submitted ones get theirs, and would then satisfy the callers' edge assertions for
		// the wrong reason. The three checks together pin a one-to-one mapping: the entries are
		// unique, each one addresses a processor node, and there are as many of them as there are processor
		// nodes - so every processor node is submitted exactly once.
		TSet<int32> SubmittedIndices(NodeIndices);
		REQUIRE(SubmittedIndices.Num() == NodeIndices.Num());
		for (const int32 NodeIndex : NodeIndices)
		{
			REQUIRE((AllNodes.IsValidIndex(NodeIndex) && AllNodes[NodeIndex].IsGroup() == false));
		}

		// node 0 is the always-present root group and every other node has to be a processor node: a further group
		// node would mean the set is not flat, and a pruned processor reads as a group as well (pruning clears
		// FNode::Processor), which would leave it unsubmitted and holding the empty set the reset gives it
		REQUIRE((AllNodes.Num() > 0 && AllNodes[0].IsGroup()));
		for (FNode& Node : AllNodes)
		{
			REQUIRE((Node.NodeIndex == 0 || Node.IsGroup() == false));
			REQUIRE(Node.ExecuteAfter.IsEmpty());
			Node.OriginalDependencies.Reset();
		}
		REQUIRE(NodeIndices.Num() == AllNodes.Num() - 1);

		FResourceUsage ResourceUsage(AllNodes);
		for (const int32 NodeIndex : NodeIndices)
		{
			ResourceUsage.SubmitNode(NodeIndex, AllNodes[NodeIndex]);
		}
	}

	int32 FindNodeIndex(const FName NodeName) const
	{
		const int32* FoundIndex = NodeIndexMap.Find(NodeName);
		return FoundIndex ? *FoundIndex : INDEX_NONE;
	}

	/**
	 * @return the distinct archetypes the node matches. Note FNode::ValidArchetypes can hold the same handle more
	 *	than once, so its length does not answer the question.
	 */
	TSet<FMassArchetypeHandle> GetMatchedArchetypes(const int32 NodeIndex) const
	{
		return TSet<FMassArchetypeHandle>(AllNodes[NodeIndex].ValidArchetypes);
	}

	/** @return true when the node matches exactly the given archetypes, no more and no fewer */
	bool MatchesArchetypesExactly(const int32 NodeIndex, const TSet<FMassArchetypeHandle>& Expected) const
	{
		const TSet<FMassArchetypeHandle> Matched = GetMatchedArchetypes(NodeIndex);
		return Matched.Num() == Expected.Num() && Matched.Includes(Expected);
	}

	/** @return the dependency edges recorded directly on a node, i.e. excluding anything reached transitively */
	TConstArrayView<int32> GetDependencies(const int32 NodeIndex) const
	{
		return AllNodes[NodeIndex].OriginalDependencies;
	}

	/**
	 * @return true when a path exists from FromNodeIndex to ToNodeIndex by following dependency edges. Note a node
	 *	is considered to reach itself, so passing the same index twice returns true without following any edge.
	 */
	bool HasDependencyPath(const int32 FromNodeIndex, const int32 ToNodeIndex) const
	{
		TArray<int32> Pending({ FromNodeIndex });
		TSet<int32> Visited;
		while (Pending.Num())
		{
			const int32 NodeIndex = Pending.Pop(EAllowShrinking::No);
			if (NodeIndex == ToNodeIndex)
			{
				return true;
			}
			if (Visited.Contains(NodeIndex) == false)
			{
				Visited.Add(NodeIndex);
				Pending.Append(AllNodes[NodeIndex].OriginalDependencies);
			}
		}
		return false;
	}
};

/** Names the fixtures' local A/B/C ordinals for failure messages, since those are not solver node indices */
static const TCHAR* ToName(const int32 Ordinal)
{
	static const TCHAR* Names[] = { TEXT("A"), TEXT("B"), TEXT("C") };
	REQUIRE((Ordinal >= 0 && Ordinal < int32(UE_ARRAY_COUNT(Names))));
	return Names[Ordinal];
}

/**
 * Three processors writing one chunk fragment, with pairwise-different archetype overlap. A chunk fragment is
 * used rather than a plain fragment because direct fragments get an unconditional dependency edge via the
 * ungated indirect bucket (see the Indirect-Direct call in FResourceUsage::SubmitNode), which would make this
 * scenario pass regardless of the archetype-gated behaviour under test.
 */
struct FPartialOverlapWriterChainFixture : FDependencySolverFixture
{
	// A matches both archetypes, C only the Bool one, B only the Float one
	static constexpr int32 NodeA = 0;
	static constexpr int32 NodeB = 1;
	static constexpr int32 NodeC = 2;

	TArray<int32> NodeIndices;
	FMassArchetypeHandle ArchetypeX;
	FMassArchetypeHandle ArchetypeY;

	FPartialOverlapWriterChainFixture()
	{
		auto MakeProcessor = [](UMassLLTProcessorBase* Processor, const UScriptStruct* DistinguishingFragment)
		{
			// read-only direct requirements: they steer archetype matching without contributing any
			// dependency edges of their own, leaving the chunk fragment as the sole source of conflicts
			Processor->EntityQuery.AddRequirement(DistinguishingFragment, EMassFragmentAccess::ReadOnly);
			Processor->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);
		};

		MakeProcessor(Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager)), FTestFragment_Int::StaticStruct());
		MakeProcessor(Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager)), FTestFragment_Float::StaticStruct());
		MakeProcessor(Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager)), FTestFragment_Bool::StaticStruct());

		// X, matched by A and C
		ArchetypeX = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Bool::StaticStruct()
			, FTestChunkFragment_Int::StaticStruct() });
		// Y, matched by A and B
		ArchetypeY = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct()
			, FTestChunkFragment_Int::StaticStruct() });
	}

	void BuildSolver(FOrderedSolver& OutSolver)
	{
		TArray<FMassProcessorOrderInfo> UnusedResult;
		OutSolver.ResolveDependencies(UnusedResult, EntityManager);

		NodeIndices = {
			OutSolver.FindNodeIndex(GetProcessorName<UMassLLTProcessor_A>()),
			OutSolver.FindNodeIndex(GetProcessorName<UMassLLTProcessor_B>()),
			OutSolver.FindNodeIndex(GetProcessorName<UMassLLTProcessor_C>())
		};

		INFO("All three processors are expected to have a node");
		REQUIRE(NodeIndices.Contains(INDEX_NONE) == false);
		// pins the archetype geometry the tests below turn on, rather than just its size: A overlaps both B and C
		// while neither covers A, and B and C are disjoint. Guards against the archetypes and the queries drifting
		// apart, which would make the overlap tests trivially false and the tests vacuous
		INFO("A is expected to match archetypes X and Y");
		CHECK(OutSolver.MatchesArchetypesExactly(NodeIndices[NodeA], { ArchetypeX, ArchetypeY }));
		INFO("B is expected to match archetype Y only");
		CHECK(OutSolver.MatchesArchetypesExactly(NodeIndices[NodeB], { ArchetypeY }));
		INFO("C is expected to match archetype X only");
		CHECK(OutSolver.MatchesArchetypesExactly(NodeIndices[NodeC], { ArchetypeX }));
	}
};

TEST_CASE_METHOD(FPartialOverlapWriterChainFixture, "Mass::Dependency::PartialOverlapWriterChain", "[Mass][Dependency]")
{
	FOrderedSolver Solver(GetSolverProcessors());
	BuildSolver(Solver);

	// A claims the chunk fragment over {X, Y}, then C claims it over {X}. C only partially covers A, so
	// dropping A from the resource's user list would leave Y unguarded for B, which follows with {Y}.
	Solver.SubmitInOrder({ NodeIndices[NodeA], NodeIndices[NodeC], NodeIndices[NodeB] });

	INFO("B is expected to depend on A - both write the same chunk fragment over archetype Y");
	CHECK(Solver.HasDependencyPath(NodeIndices[NodeB], NodeIndices[NodeA]));
}

/**
 * The same three processors, but asserting the ordering invariant for every submission order rather than for the
 * one order that happens to expose the partial-overlap hole. Pins the rule - conflicting access over overlapping
 * archetypes always produces an ordering - instead of a single scenario.
 */
TEST_CASE_METHOD(FPartialOverlapWriterChainFixture, "Mass::Dependency::PartialOverlapWriterChainAllOrders", "[Mass][Dependency]")
{
	FOrderedSolver Solver(GetSolverProcessors());
	BuildSolver(Solver);

	// the B-C pair is deliberately absent: their archetype sets are disjoint, so they have no conflict to order
	const TArray<TPair<int32, int32>> OverlappingPairs = { { NodeA, NodeB }, { NodeA, NodeC } };

	static const int32 Permutations[6][3] = {
		{ NodeA, NodeB, NodeC }, { NodeA, NodeC, NodeB }, { NodeB, NodeA, NodeC },
		{ NodeB, NodeC, NodeA }, { NodeC, NodeA, NodeB }, { NodeC, NodeB, NodeA }
	};

	for (int32 PermutationIndex = 0; PermutationIndex < int32(UE_ARRAY_COUNT(Permutations)); ++PermutationIndex)
	{
		const int32 FirstSubmitted = Permutations[PermutationIndex][0];
		const int32 SecondSubmitted = Permutations[PermutationIndex][1];
		const int32 ThirdSubmitted = Permutations[PermutationIndex][2];

		Solver.SubmitInOrder({ NodeIndices[FirstSubmitted], NodeIndices[SecondSubmitted], NodeIndices[ThirdSubmitted] });

		for (const TPair<int32, int32>& Pair : OverlappingPairs)
		{
			const int32 FirstNodeIndex = NodeIndices[Pair.Key];
			const int32 SecondNodeIndex = NodeIndices[Pair.Value];
			const FString Message = FString::Printf(
				TEXT("%s and %s write the same chunk fragment over a shared archetype, so one is expected")
				TEXT(" to be ordered against the other (submission order %s, %s, %s)")
				, ToName(Pair.Key), ToName(Pair.Value)
				, ToName(FirstSubmitted), ToName(SecondSubmitted), ToName(ThirdSubmitted));

			INFO(*Message);
			CHECK((Solver.HasDependencyPath(FirstNodeIndex, SecondNodeIndex)
				|| Solver.HasDependencyPath(SecondNodeIndex, FirstNodeIndex)));
		}
	}
}

/**
 * The other half of the eviction rule: a claimant that fully covers the stored user is expected to take that user's
 * place, so a third writer depends on the second directly and on the first only transitively. Asserting the absence
 * of the direct first-writer edge is what distinguishes covering eviction from not evicting at all - the
 * ordering-exists assertions in the tests above hold either way, since retaining a user only ever adds edges.
 */
struct FCoveringClaimantEvictionFixture : FDependencySolverFixture
{
	FMassArchetypeHandle ArchetypeX;
	FMassArchetypeHandle ArchetypeY;

	FCoveringClaimantEvictionFixture()
	{
		// identical requirements, so all three match both archetypes and every claim covers its predecessor
		Processors.Add(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Processors.Add(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Processors.Add(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));

		for (UMassLLTProcessorBase* Processor : Processors)
		{
			Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
			Processor->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);
		}

		ArchetypeX = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestChunkFragment_Int::StaticStruct() });
		ArchetypeY = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct()
			, FTestChunkFragment_Int::StaticStruct() });
	}
};

TEST_CASE_METHOD(FCoveringClaimantEvictionFixture, "Mass::Dependency::CoveringClaimantEviction", "[Mass][Dependency]")
{
	FOrderedSolver Solver(GetSolverProcessors());
	TArray<FMassProcessorOrderInfo> UnusedResult;
	Solver.ResolveDependencies(UnusedResult, EntityManager);

	const int32 FirstIndex = Solver.FindNodeIndex(GetProcessorName<UMassLLTProcessor_A>());
	const int32 SecondIndex = Solver.FindNodeIndex(GetProcessorName<UMassLLTProcessor_B>());
	const int32 ThirdIndex = Solver.FindNodeIndex(GetProcessorName<UMassLLTProcessor_C>());
	INFO("All three processors are expected to have a node");
	REQUIRE((FirstIndex != INDEX_NONE && SecondIndex != INDEX_NONE && ThirdIndex != INDEX_NONE));
	// identical matched sets are what makes every claim cover its predecessor, which is the premise the expected
	// eviction depends on - equal set sizes would not establish it
	INFO("The first processor is expected to match archetypes X and Y");
	CHECK(Solver.MatchesArchetypesExactly(FirstIndex, { ArchetypeX, ArchetypeY }));
	INFO("The second processor is expected to match archetypes X and Y");
	CHECK(Solver.MatchesArchetypesExactly(SecondIndex, { ArchetypeX, ArchetypeY }));
	INFO("The third processor is expected to match archetypes X and Y");
	CHECK(Solver.MatchesArchetypesExactly(ThirdIndex, { ArchetypeX, ArchetypeY }));

	Solver.SubmitInOrder({ FirstIndex, SecondIndex, ThirdIndex });

	INFO("The third writer is expected to depend on the second directly");
	CHECK(Solver.GetDependencies(ThirdIndex).Contains(SecondIndex));
	INFO("The first writer is expected to have been dropped from the resource's users by the second, leaving no direct third-to-first edge");
	CHECK_FALSE(Solver.GetDependencies(ThirdIndex).Contains(FirstIndex));
	INFO("The third writer is still expected to be ordered against the first, transitively");
	CHECK(Solver.HasDependencyPath(ThirdIndex, FirstIndex));
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
