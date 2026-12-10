// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/ProcessorDependencySolver.h"
#include "MassEntityTestTypes.h"
#include "Mass/TypeManager.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassDependencySolverTest
{

template<typename T>
static FName GetProcessorName()
{
	return T::StaticClass()->GetFName();
}

struct FDependencySolverBase : FAITestBase
{
	TArray<UMassTestProcessorBase*> Processors;
	TArray<FMassProcessorOrderInfo> Result;
	TSharedPtr<FMassEntityManager> EntityManager;
	/**
	 * Base-typed copies of Processors, one per GetSolverProcessors call. Held as members because
	 * FMassProcessorDependencySolver stores the view it is handed, so each array has to outlive its solver, and
	 * kept per-call rather than as a single reused buffer so that any number of views can be live at once.
	 */
	TArray<TUniquePtr<TArray<UMassProcessor*>>> SolverProcessorArrays;

	/** @return Processors as the base-pointer array the solver API expects, without casting between pointer types */
	TConstArrayView<UMassProcessor*> GetSolverProcessors()
	{
		TArray<UMassProcessor*>& BaseTyped = *SolverProcessorArrays.Add_GetRef(MakeUnique<TArray<UMassProcessor*>>());
		BaseTyped.Reserve(Processors.Num());
		for (UMassTestProcessorBase* Processor : Processors)
		{
			BaseTyped.Add(Processor);
		}
		return BaseTyped;
	}

	virtual bool SetUp() override
	{
		EntityManager = MakeShareable(new FMassEntityManager());
		Processors.Reset();

		EntityManager->GetTypeManager().RegisterType<FTestSharedFragment_Int>();
		EntityManager->GetTypeManager().RegisterType<UMassTestWorldSubsystem>();
		EntityManager->GetTypeManager().RegisterType<UMassTestParallelSubsystem>();

		return true;
	}

	void Solve()
	{
		Result.Reset();
		FMassProcessorDependencySolver Solver(GetSolverProcessors());
		Solver.ResolveDependencies(Result, EntityManager);
	}
};	

struct FTrivialDependency : FDependencySolverBase
{
	UMassTestProcessorBase* Proc = nullptr;

	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		AITEST_EQUAL("The results should contain only a single processor", Result.Num(), 1);
		AITEST_EQUAL("The sole processor should be the one we've added", Result[0].Processor, Proc);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FTrivialDependency, "System.Mass.Dependencies.Trivial");

struct FSimpleDependency : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_C>());
		}

		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_A>());
		}

		Processors.Add(NewTestProcessor<UMassTestProcessor_C>(EntityManager));

		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		AITEST_TRUE("C is expected to be first", Result[0].Name == GetProcessorName<UMassTestProcessor_C>());
		AITEST_TRUE("A is expected to be second", Result[1].Name == GetProcessorName<UMassTestProcessor_A>());
		AITEST_TRUE("B is expected to be third", Result[2].Name == GetProcessorName<UMassTestProcessor_B>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSimpleDependency, "System.Mass.Dependencies.Simple");

struct FMissingDependency : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(TEXT("NonExistingDependency"));
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteBefore.Add(TEXT("NonExistingDependency2"));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_C>());
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
		}
		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		// event though there's no direct dependency between A and B due to declared dependencies on "NonExistingDependency"
		// B should come before A

		AITEST_TRUE("C is expected to be the first one", Result[0].Name == GetProcessorName<UMassTestProcessor_C>());
		AITEST_TRUE("Then B", Result[1].Name == GetProcessorName<UMassTestProcessor_B>());
		AITEST_TRUE("With A being last", Result[2].Name == GetProcessorName<UMassTestProcessor_A>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FMissingDependency, "System.Mass.Dependencies.MissingDependencies");

struct FDeepGroup : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(TEXT("W.X.Y.Z"));
			Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("P.Q.R");
		}

		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("W.X.Y.Z");
		}

		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		// dump all the group information from the Result collection for easier ordering testing
		for (int32 i = 0; i < Result.Num(); ++i)
		{
			if (Result[i].NodeType != FMassProcessorOrderInfo::EDependencyNodeType::Processor)
			{
				Result.RemoveAt(i--, EAllowShrinking::No);
			}
		}

		AITEST_TRUE("B is expected to be first", Result[0].Name == GetProcessorName<UMassTestProcessor_B>());
		AITEST_TRUE("A is expected to be second", Result[1].Name == GetProcessorName<UMassTestProcessor_A>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDeepGroup, "System.Mass.Dependencies.DeepGroup");

struct FComplexScenario : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("X.Z");
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(TEXT("X.Y"));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(UMassTestProcessor_E::StaticClass()->GetFName());
		}

		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("X.Y");
		}

		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("X.Y");
		}

		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_D>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteBefore.Add(UMassTestProcessor_A::StaticClass()->GetFName());
			Proc->GetMutableExecutionOrder().ExecuteBefore.Add(TEXT("X.Y"));
		}

		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_E>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteInGroup = TEXT("X.Z");
		}

		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_F>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(UMassTestProcessor_A::StaticClass()->GetFName());
		}
		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		AITEST_TRUE("None of the processors should have been pruned", Result.Num() == Processors.Num());

		for (int32 i = 0; i < Result.Num(); ++i)
		{
			AITEST_EQUAL("We expect only processor nodes in the results", Result[i].NodeType, FMassProcessorOrderInfo::EDependencyNodeType::Processor);
		}

		AITEST_TRUE("D is the only fully dependency-less processor so should be first", Result[0].Name == GetProcessorName<UMassTestProcessor_D>());		
		AITEST_TRUE("B and C come next", (Result[1].Name == GetProcessorName<UMassTestProcessor_B>() || Result[2].Name == GetProcessorName<UMassTestProcessor_B>()) && (Result[1].Name == GetProcessorName<UMassTestProcessor_C>() || Result[2].Name == GetProcessorName<UMassTestProcessor_C>()));
		AITEST_TRUE("Following by E", Result[3].Name == GetProcessorName<UMassTestProcessor_E>());
		AITEST_TRUE("Then A", Result[4].Name == GetProcessorName<UMassTestProcessor_A>());
		AITEST_TRUE("F is last", Result[5].Name == GetProcessorName<UMassTestProcessor_F>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FComplexScenario, "System.Mass.Dependencies.Complex");

struct FThreadUnsafeWriteLinkedEntityFragment : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			// This creates the indirect fragment requirement but an indirect requirement alone is not valid
			// The query requirements are valid because it also adds a requirement for the link type (const shared fragment)
			Proc->EntityQuery.AddLinkedEntityRequirement<FTestFragment_Int, FMassEntityLinkFragment>(EMassFragmentAccess::ReadWrite);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_E>(EntityManager));
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->EntityQuery.AddLinkedEntityRequirement<FTestFragment_Int, FMassEntityLinkFragment>(EMassFragmentAccess::ReadWrite);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
			Proc->EntityQuery.AddLinkedEntityRequirement<FTestFragment_Int, FMassEntityLinkFragment>(EMassFragmentAccess::ReadWrite);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_D>(EntityManager));
			Proc->EntityQuery.AddLinkedEntityRequirement<FTestFragment_Int, FMassEntityLinkFragment>(EMassFragmentAccess::ReadWrite);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_F>(EntityManager));
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		}

		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		int32 EmptyCount = 0;
		for (const FMassProcessorOrderInfo& OrderInfo : Result)
		{
			if (OrderInfo.Dependencies.IsEmpty())
			{
				EmptyCount++;
			}
		}

		AITEST_TRUE("Dependent processor chain should have exactly one independent processor", EmptyCount == 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FThreadUnsafeWriteLinkedEntityFragment, "System.Mass.Dependencies.ThreadUnsafeWriteLinkedEntityFragment");

struct FThreadUnsafeWriteIndirectFragment : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_E>(EntityManager));
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			// This creates ONLY the indirect fragment requirement but an indirect requirement alone is not valid
			Proc->EntityQuery.AddIndirectFragmentRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			// we must have another requirement of some sort, in practice we would want to access something with the entity handle for indirect access
			// making this read-only ensures that the solver is only resolving indirect contention on FTestFragment_Int
			Proc->EntityQuery.AddRequirement<FTestFragment_EntityHandle>(EMassFragmentAccess::ReadOnly);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->EntityQuery.AddIndirectFragmentRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			Proc->EntityQuery.AddRequirement<FTestFragment_EntityHandle>(EMassFragmentAccess::ReadOnly);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		}

		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		int32 EmptyCount = 0;
		for (const FMassProcessorOrderInfo& OrderInfo : Result)
		{
			if (OrderInfo.Dependencies.IsEmpty())
			{
				EmptyCount++;
			}
		}

		AITEST_TRUE("Dependent processor chain should have exactly one independent processor", EmptyCount == 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FThreadUnsafeWriteIndirectFragment, "System.Mass.Dependencies.ThreadUnsafeWriteIndirectFragment");

struct FThreadUnsafeWriteSubsystem : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->EntityQuery.AddSubsystemRequirement<UMassTestWorldSubsystem>(EMassFragmentAccess::ReadWrite);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->EntityQuery.AddSubsystemRequirement<UMassTestWorldSubsystem>(EMassFragmentAccess::ReadWrite);
		}

		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		AITEST_TRUE("Dependency between processors is expected", Result[0].Dependencies.IsEmpty() != Result[1].Dependencies.IsEmpty());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FThreadUnsafeWriteSubsystem, "System.Mass.Dependencies.ThreadUnsafeWriteSubsystem");

struct FThreadSafeWriteSubsystem : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->EntityQuery.AddSubsystemRequirement<UMassTestParallelSubsystem>(EMassFragmentAccess::ReadWrite);
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->EntityQuery.AddSubsystemRequirement<UMassTestParallelSubsystem>(EMassFragmentAccess::ReadWrite);
		}

		return true;
	}

	virtual bool InstantTest() override
	{
		Solve();

		AITEST_TRUE("No dependency between processors is expected", Result[0].Dependencies.IsEmpty() && Result[1].Dependencies.IsEmpty());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FThreadSafeWriteSubsystem, "System.Mass.Dependencies.ThreadSafeWriteSubsystem");

struct FBadInput_Empty : FDependencySolverBase
{
	virtual bool InstantTest() override
	{
		Solve();
		AITEST_TRUE("Empty input should be handled gracefully", Result.Num() == 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBadInput_Empty, "System.Mass.Dependencies.BadInput.Empty");

struct FBadInput_Null : FDependencySolverBase
{
	virtual bool InstantTest() override
	{
		Processors.Reset();
		Processors.Add(nullptr);
		{
			MASS_SCOPED_ENSURE_TEST(TEXT("nullptr found in Processors"), 1);
			Solve();
		}
		AITEST_TRUE("Single nullptr input should be handled gracefully", Result.Num() == 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBadInput_Null, "System.Mass.Dependencies.BadInput.SingleNull");

struct FBadInput_MultipleNulls : FDependencySolverBase
{
	virtual bool InstantTest() override
	{
		Processors.Reset();
		Processors.Add(nullptr);
		Processors.Add(nullptr);
		Processors.Add(nullptr);
		{
			MASS_SCOPED_ENSURE_TEST(TEXT("nullptr found in Processors"), 3);
			Solve();
		}
		AITEST_TRUE("Multiple nullptr inputs should be handled gracefully", Result.Num() == 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBadInput_MultipleNulls, "System.Mass.Dependencies.BadInput.MultipleNulls");

struct FBadInput_MixedNulls : FDependencySolverBase
{
	virtual bool InstantTest() override
	{
		Processors.Reset();
		Processors.Add(nullptr);
		Processors.Add(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Processors.Add(nullptr);
		Processors.Add(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		{
			MASS_SCOPED_ENSURE_TEST(TEXT("nullptr found in Processors"), 2);
			Solve();
		}
		AITEST_TRUE("Mixed nullptr and proper inputs should be handled gracefully", Result.Num() == 2);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBadInput_MixedNulls, "System.Mass.Dependencies.BadInput.NullsMixedIn");

struct FBadInput_Duplicates : FDependencySolverBase
{
	virtual bool InstantTest() override
	{
		Processors.Reset();
		Processors.Add(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Processors.Add(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Processors.Add(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		{
			MASS_SCOPED_ENSURE_TEST(TEXT("already registered. Duplicates are not supported"), 2);
			Solve();
		}
		AITEST_TRUE("Duplicates in input should be handled gracefully", Result.Num() == 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBadInput_Duplicates, "System.Mass.Dependencies.BadInput.Duplicates");

struct FGroupNamesGeneration : FAITestBase
{
	virtual bool InstantTest() override
	{
		TArray<FString> SubGroupNames;
		FName EmptyName;
		FMassProcessorDependencySolver::CreateSubGroupNames(EmptyName, SubGroupNames);

		AITEST_TRUE("Empty group name is supported", SubGroupNames.Num() > 0);
		AITEST_TRUE("Empty group name handled like any other name", SubGroupNames[0] == EmptyName.ToString());
		
		FMassProcessorDependencySolver::CreateSubGroupNames(TEXT("X"), SubGroupNames);
		AITEST_TRUE("Trivial group name is supported", SubGroupNames.Num() > 0);
		AITEST_TRUE("Trivial group name shouldn\'t get decorated", SubGroupNames[0] == TEXT("X"));

		FMassProcessorDependencySolver::CreateSubGroupNames(TEXT("W.X.Y.Z"), SubGroupNames);
		AITEST_TRUE("Complex group name should be result in a number of group names equal to group name\'s depth", SubGroupNames.Num() == 4);
		AITEST_TRUE("Group name W.X.Y.Z should contain subgroup W", SubGroupNames.Find(TEXT("W")) != INDEX_NONE);
		AITEST_TRUE("Group name W.X.Y.Z should contain subgroup W.X", SubGroupNames.Find(TEXT("W.X")) != INDEX_NONE);
		AITEST_TRUE("Group name W.X.Y.Z should contain subgroup W.X.Y", SubGroupNames.Find(TEXT("W.X.Y")) != INDEX_NONE);
		AITEST_TRUE("Group name W.X.Y.Z should contain subgroup W.X.Y.Z", SubGroupNames.Find(TEXT("W.X.Y.Z")) != INDEX_NONE);
		AITEST_TRUE("Split up of group name W.X.Y.Z should result in a given order"
			, SubGroupNames[0] == TEXT("W") && SubGroupNames[1] == TEXT("W.X") && SubGroupNames[2] == TEXT("W.X.Y") && SubGroupNames[3] == TEXT("W.X.Y.Z"));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FGroupNamesGeneration, "System.Mass.Dependencies.SubgroupNames");

struct FCircularDependency : FDependencySolverBase
{
	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();
		TSharedRef<FMassEntityManager> EntityManagerRef = EntityManager.ToSharedRef();

		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->EntityQuery.Initialize(EntityManagerRef);
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_D>());
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->EntityQuery.Initialize(EntityManagerRef);
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_A>());
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
			Proc->EntityQuery.Initialize(EntityManagerRef);
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_B>());
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_D>(EntityManager));
			Proc->EntityQuery.Initialize(EntityManagerRef);
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_C>());
		}

		return true;
	}

	virtual bool InstantTest() override
	{
		{
			MASS_SCOPED_ENSURE_TEST(TEXT("Detected processing dependency cycle"), 1);
			MASS_SCOPED_ENSURE_TEST(TEXT("Encountered processing dependency cycle"), 1);
			// this one's added since we know we log these, and don't want to trip the detectors
			MASS_SCOPED_ENSURE_TEST(TEXT("group: None"), 4);
			Solve();
		}
		// every subsequent processor is expected to depend only on the previous one since all the processors use exactly the same resources
		AITEST_TRUE("The first processor has no dependencies", Result[0].Dependencies.IsEmpty());
		for (int i = 1; i < Result.Num(); ++i)
		{
			const auto& ResultNode = Result[i];
			AITEST_EQUAL("The subsequent processors has only one dependency", ResultNode.Dependencies.Num(), 1);
			AITEST_EQUAL("The subsequent processors depend only on the previous one", ResultNode.Dependencies[0], Result[i - 1].Name);
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCircularDependency, "System.Mass.Dependencies.Circular");

//-----------------------------------------------------------------------------
// incremental graph invalidation (FMassProcessorDependencySolver::IsResultUpToDateIncremental)
//-----------------------------------------------------------------------------
struct FIncrementalInvalidationBase : FDependencySolverBase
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

struct FIncrementalNoChanges : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		// a processor with conflicting access whose query will match none of the archetypes created below - a pair
		// gains a new overlap only when both sides match the new archetype, so this one never forms a candidate pair
		UMassTestProcessorBase* NonMatchingProc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		NonMatchingProc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		NonMatchingProc->EntityQuery.AddRequirement<FTestFragment_Bool>(EMassFragmentAccess::ReadWrite);
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		AITEST_TRUE("With no archetype changes the result is expected to be up to date", IsUpToDate());

		// a new archetype matched by only one side of a conflicting pair introduces no new pair overlap
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
		const uint32 StoredVersionBeforeCheck = SolveResult.ArchetypeDataVersion;
		AITEST_TRUE("A new archetype matched by only one side of a conflicting pair is expected to not invalidate", IsUpToDate());
		AITEST_NOT_EQUAL("The up-to-date verdict is expected to advance the stored version", SolveResult.ArchetypeDataVersion, StoredVersionBeforeCheck);
		AITEST_EQUAL("The stored version is expected to match the entity manager's"
			, SolveResult.ArchetypeDataVersion, EntityManager->GetArchetypeDataVersion());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalNoChanges, "System.Mass.Dependencies.Incremental.NoChanges");

struct FIncrementalForeignManager : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		// a processor bound to a different entity manager makes the version-based matching unreliable - the check
		// is expected to conservatively declare the result out of date. The processor takes part in the solve so
		// that the check reaches the per-processor matching (rather than bailing on a processor-set mismatch).
		TSharedPtr<FMassEntityManager> OtherEntityManager = MakeShareable(new FMassEntityManager());
		UMassTestProcessorBase* ForeignProc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(OtherEntityManager));
		ForeignProc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		EntityManager->CreateArchetype({ FTestFragment_Bool::StaticStruct() });
		AITEST_FALSE("A foreign-manager-bound processor is expected to conservatively invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalForeignManager, "System.Mass.Dependencies.Incremental.ForeignManager");

#if WITH_ARCHETYPE_MATCH_OVERRIDE
struct FIncrementalMatchOverride : FIncrementalInvalidationBase
{
	struct FMatchEverythingOverride
	{
		bool Match(const FMassArchetypeCompositionDescriptor&) const
		{
			return true;
		}
	};

	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		// a query using an archetype match override makes the version-based matching unreliable
		// - the check is expected to conservatively declare the result out of date
		Proc->EntityQuery.SetArchetypeMatchOverride(FMatchEverythingOverride());

		EntityManager->CreateArchetype({ FTestFragment_Bool::StaticStruct() });
		AITEST_FALSE("An archetype match override is expected to conservatively invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalMatchOverride, "System.Mass.Dependencies.Incremental.MatchOverride");
#endif // WITH_ARCHETYPE_MATCH_OVERRIDE

struct FIncrementalPrunedCreationRevival : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* ActiveProc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ActiveProc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		// emulating a pruned processor, like in FIncrementalPrunedRevival
		UMassTestProcessorBase* PrunedProc = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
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

		AITEST_FALSE("A pruned processor reporting created archetypes is expected to invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalPrunedCreationRevival, "System.Mass.Dependencies.Incremental.PrunedCreationRevival");

struct FIncrementalCreationOverlap : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		// A matches nothing at solve time, but will match the archetype C creates later
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddRequirement<FTestFragment_Bool>(EMassFragmentAccess::ReadWrite);

		UMassTestProcessorBase* ProcC = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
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

		AITEST_FALSE("A created archetype introducing the first overlap of a conflicting pair is expected to invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalCreationOverlap, "System.Mass.Dependencies.Incremental.CreationOverlap");

struct FIncrementalMidCheckRequirementsChange : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		// the requirements change stays pending here (no explicit cache refresh), so the check's entry serial
		// comparison passes and the change only gets consumed by the check's own cache updates - the closing
		// serial re-verification is what's expected to catch it
		Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
		EntityManager->CreateArchetype({ FTestFragment_Bool::StaticStruct() });

		AITEST_FALSE("A requirements change consumed mid-check is expected to invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalMidCheckRequirementsChange, "System.Mass.Dependencies.Incremental.MidCheckRequirementsChange");

struct FIncrementalPrunedRevival : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* ActiveProc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ActiveProc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		// emulating a pruned processor - one whose queries matched no archetypes at solve time. Test processors
		// don't allow query-based pruning, so it's being added to the result directly. The cache gets prewarmed
		// to mirror the state a genuinely pruned processor's queries would be in after a solve.
		UMassTestProcessorBase* PrunedProc = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		PrunedProc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
		PrunedProc->EntityQuery.CacheArchetypes();

		SolveWithResult();
		SolveResult.PrunedProcessors.Add(PrunedProc);

		// an archetype not matching the pruned processor's queries is expected to not invalidate the result
		EntityManager->CreateArchetype({ FTestFragment_Bool::StaticStruct() });
		AITEST_TRUE("An archetype not matching the pruned processor is expected to not invalidate", IsUpToDate());

		// an archetype matching the pruned processor's queries requires reviving it - the result is out of date
		EntityManager->CreateArchetype({ FTestFragment_Float::StaticStruct() });
		AITEST_FALSE("An archetype matching the pruned processor is expected to invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalPrunedRevival, "System.Mass.Dependencies.Incremental.PrunedRevival");

struct FIncrementalFirstOverlap : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);

		UMassTestProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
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
		AITEST_FALSE("An archetype introducing the first overlap of a conflicting pair is expected to invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalFirstOverlap, "System.Mass.Dependencies.Incremental.FirstOverlap");

struct FIncrementalOverlapExisted : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);

		UMassTestProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);

		// both processors match the {Int, Float} archetype at solve time, so their conflict is already handled
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });

		SolveWithResult();

		// a new archetype matched by both processors doesn't change anything - the pair already overlapped at solve time
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct(), FTestFragment_Bool::StaticStruct() });
		AITEST_TRUE("A new archetype matched by an already-overlapping pair is expected to not invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalOverlapExisted, "System.Mass.Dependencies.Incremental.OverlapExisted");

struct FIncrementalNoConflict : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);

		UMassTestProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		// the new archetype gets matched by both processors and introduces their first overlap, but read-only
		// access never produces dependency edges, so the cached result remains valid
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
		AITEST_TRUE("A first overlap of a conflict-free pair is expected to not invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalNoConflict, "System.Mass.Dependencies.Incremental.NoConflict");

struct FIncrementalRequirementsChange : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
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

		AITEST_FALSE("A requirements change since the last solve is expected to invalidate", IsUpToDate());

		// re-solving is expected to bring the result up to date again
		SolveWithResult();
		AITEST_TRUE("A freshly solved result is expected to be up to date", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalRequirementsChange, "System.Mass.Dependencies.Incremental.RequirementsChange");

struct FIncrementalQueryClear : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();
		AITEST_TRUE("A freshly solved result is expected to be up to date", IsUpToDate());

		// explicitly clearing a query invalidates its cached archetype data via DirtyCachedData, which is expected
		// to sever the result's validity on its own - no archetype creation or cache refresh needed for detection
		Proc->EntityQuery.Clear();
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		AITEST_FALSE("Clearing a processor-owned query is expected to invalidate", IsUpToDate());

		// re-solving is expected to bring the result up to date again
		SolveWithResult();
		AITEST_TRUE("A result solved after the clear is expected to be up to date", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalQueryClear, "System.Mass.Dependencies.Incremental.QueryClear");

struct FIncrementalFirstOverlapChunk : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		// the only conflicting access between the processors is the chunk fragment - the direct fragments are
		// read-only, so the invalidation verdict hinges on the ChunkFragments conflict term
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcA->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);

		UMassTestProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		ProcB->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);

		// at solve time only A matches anything - the processors' archetype sets are disjoint
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestChunkFragment_Int::StaticStruct() });

		SolveWithResult();

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct(), FTestChunkFragment_Int::StaticStruct() });
		AITEST_FALSE("A first overlap of a pair conflicting only via chunk fragments is expected to invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalFirstOverlapChunk, "System.Mass.Dependencies.Incremental.FirstOverlapChunk");

struct FIncrementalFirstOverlapShared : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		// the only conflicting access between the processors is the mutable shared fragment (optional, so the
		// archetype matching is driven purely by the read-only direct fragments) - the invalidation verdict
		// hinges on the SharedFragments conflict term
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcA->EntityQuery.AddSharedRequirement<FTestSharedFragment_Int>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);

		UMassTestProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		ProcB->EntityQuery.AddSharedRequirement<FTestSharedFragment_Int>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
		AITEST_FALSE("A first overlap of a pair conflicting only via shared fragments is expected to invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalFirstOverlapShared, "System.Mass.Dependencies.Incremental.FirstOverlapShared");

struct FIncrementalIndirectConflictBase : FIncrementalInvalidationBase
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

struct FIncrementalIndirectConflictNoInvalidation : FIncrementalIndirectConflictBase
{
	virtual bool InstantTest() override
	{
		// the only conflicting access is the indirect fragment. Indirect access produces dependency edges
		// regardless of archetype overlap, so the pair is expected to be ordered already at solve time - and,
		// by the same token, a new archetype creating the pair's first overlap changes nothing
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddIndirectFragmentRequirement<FTestFragment_Bool>(EMassFragmentAccess::ReadWrite);
		ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);

		UMassTestProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		ProcB->EntityQuery.AddIndirectFragmentRequirement<FTestFragment_Bool>(EMassFragmentAccess::ReadWrite);
		ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		// the load-bearing half of the test: skipping the invalidation is only sound because the edge exists
		// without any archetype overlap
		AITEST_TRUE("Processors conflicting via indirect fragments are expected to be ordered at solve time", AreProcessorsOrdered(*ProcA, *ProcB));

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
		AITEST_TRUE("A first overlap of a pair conflicting only via indirect fragments is expected to not invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalIndirectConflictNoInvalidation, "System.Mass.Dependencies.Incremental.IndirectConflictNoInvalidation");

struct FIncrementalSparseConflictNoInvalidation : FIncrementalIndirectConflictBase
{
	virtual bool InstantTest() override
	{
		// same shape as the indirect-fragment case: sparse element access is archetype-agnostic (and always
		// treated as write access), so the edge exists at solve time and new overlaps change nothing
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddSparseRequirement<FTestFragment_SparseInt>(EMassFragmentPresence::Optional);
		ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);

		UMassTestProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		ProcB->EntityQuery.AddSparseRequirement<FTestFragment_SparseInt>(EMassFragmentPresence::Optional);
		ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		AITEST_TRUE("Processors conflicting via sparse elements are expected to be ordered at solve time", AreProcessorsOrdered(*ProcA, *ProcB));

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
		AITEST_TRUE("A first overlap of a pair conflicting only via sparse elements is expected to not invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalSparseConflictNoInvalidation, "System.Mass.Dependencies.Incremental.SparseConflictNoInvalidation");

struct FIncrementalKnownSetReuse : FIncrementalInvalidationBase
{
	virtual bool InstantTest() override
	{
		// three mutually conflicting processors, all overlapping at solve time - the pair loop tests all three
		// pairs, exercising the lazily-built known-archetypes set's reuse (the third pair hits a set built for
		// the second one)
		UMassTestProcessorBase* ProcA = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		ProcA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		UMassTestProcessorBase* ProcB = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		ProcB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		UMassTestProcessorBase* ProcC = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
		ProcC->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);

		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });

		SolveWithResult();

		// all three processors match the new archetype, but every pair already overlapped at solve time
		EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct() });
		AITEST_TRUE("A new archetype matched by already-overlapping processors is expected to not invalidate", IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FIncrementalKnownSetReuse, "System.Mass.Dependencies.Incremental.KnownSetReuse");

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
		check(SubmittedIndices.Num() == NodeIndices.Num());
		for (const int32 NodeIndex : NodeIndices)
		{
			check(AllNodes.IsValidIndex(NodeIndex) && AllNodes[NodeIndex].IsGroup() == false);
		}

		// node 0 is the always-present root group and every other node has to be a processor node: a further group
		// node would mean the set is not flat, and a pruned processor reads as a group as well (pruning clears
		// FNode::Processor), which would leave it unsubmitted and holding the empty set the reset gives it
		check(AllNodes.Num() > 0 && AllNodes[0].IsGroup());
		for (FNode& Node : AllNodes)
		{
			check(Node.NodeIndex == 0 || Node.IsGroup() == false);
			check(Node.ExecuteAfter.IsEmpty());
			Node.OriginalDependencies.Reset();
		}
		check(NodeIndices.Num() == AllNodes.Num() - 1);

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
	check(Ordinal >= 0 && Ordinal < UE_ARRAY_COUNT(Names));
	return Names[Ordinal];
}

/**
 * Three processors writing one chunk fragment, with pairwise-different archetype overlap. A chunk fragment is
 * used rather than a plain fragment because direct fragments get an unconditional dependency edge via the
 * ungated indirect bucket (see the Indirect-Direct call in FResourceUsage::SubmitNode), which would make this
 * scenario pass regardless of the archetype-gated behaviour under test.
 */
struct FPartialOverlapWriterChainBase : FDependencySolverBase
{
	// A matches both archetypes, C only the Bool one, B only the Float one
	static constexpr int32 NodeA = 0;
	static constexpr int32 NodeB = 1;
	static constexpr int32 NodeC = 2;

	TArray<int32> NodeIndices;
	FMassArchetypeHandle ArchetypeX;
	FMassArchetypeHandle ArchetypeY;

	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();

		auto MakeProcessor = [this](UMassTestProcessorBase* Processor, const UScriptStruct* DistinguishingFragment)
		{
			// read-only direct requirements: they steer archetype matching without contributing any
			// dependency edges of their own, leaving the chunk fragment as the sole source of conflicts
			Processor->EntityQuery.AddRequirement(DistinguishingFragment, EMassFragmentAccess::ReadOnly);
			Processor->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);
		};

		MakeProcessor(Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager)), FTestFragment_Int::StaticStruct());
		MakeProcessor(Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager)), FTestFragment_Float::StaticStruct());
		MakeProcessor(Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager)), FTestFragment_Bool::StaticStruct());

		// X, matched by A and C
		ArchetypeX = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Bool::StaticStruct()
			, FTestChunkFragment_Int::StaticStruct() });
		// Y, matched by A and B
		ArchetypeY = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct()
			, FTestChunkFragment_Int::StaticStruct() });

		return true;
	}

	bool BuildSolver(FOrderedSolver& OutSolver)
	{
		TArray<FMassProcessorOrderInfo> UnusedResult;
		OutSolver.ResolveDependencies(UnusedResult, EntityManager);

		NodeIndices = {
			OutSolver.FindNodeIndex(GetProcessorName<UMassTestProcessor_A>()),
			OutSolver.FindNodeIndex(GetProcessorName<UMassTestProcessor_B>()),
			OutSolver.FindNodeIndex(GetProcessorName<UMassTestProcessor_C>())
		};

		AITEST_TRUE("All three processors are expected to have a node", NodeIndices.Contains(INDEX_NONE) == false);
		// pins the archetype geometry the tests below turn on, rather than just its size: A overlaps both B and C
		// while neither covers A, and B and C are disjoint. Guards against the archetypes and the queries drifting
		// apart, which would make the overlap tests trivially false and the tests vacuous
		AITEST_TRUE("A is expected to match archetypes X and Y"
			, OutSolver.MatchesArchetypesExactly(NodeIndices[NodeA], { ArchetypeX, ArchetypeY }));
		AITEST_TRUE("B is expected to match archetype Y only"
			, OutSolver.MatchesArchetypesExactly(NodeIndices[NodeB], { ArchetypeY }));
		AITEST_TRUE("C is expected to match archetype X only"
			, OutSolver.MatchesArchetypesExactly(NodeIndices[NodeC], { ArchetypeX }));

		return true;
	}
};

struct FPartialOverlapWriterChain : FPartialOverlapWriterChainBase
{
	virtual bool InstantTest() override
	{
		FOrderedSolver Solver(GetSolverProcessors());
		if (BuildSolver(Solver) == false)
		{
			return false;
		}

		// A claims the chunk fragment over {X, Y}, then C claims it over {X}. C only partially covers A, so
		// dropping A from the resource's user list would leave Y unguarded for B, which follows with {Y}.
		Solver.SubmitInOrder({ NodeIndices[NodeA], NodeIndices[NodeC], NodeIndices[NodeB] });

		AITEST_TRUE("B is expected to depend on A - both write the same chunk fragment over archetype Y"
			, Solver.HasDependencyPath(NodeIndices[NodeB], NodeIndices[NodeA]));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPartialOverlapWriterChain, "System.Mass.Dependencies.PartialOverlapWriterChain");

/**
 * The same three processors, but asserting the ordering invariant for every submission order rather than for the
 * one order that happens to expose the partial-overlap hole. Pins the rule - conflicting access over overlapping
 * archetypes always produces an ordering - instead of a single scenario.
 */
struct FPartialOverlapWriterChainAllOrders : FPartialOverlapWriterChainBase
{
	virtual bool InstantTest() override
	{
		FOrderedSolver Solver(GetSolverProcessors());
		if (BuildSolver(Solver) == false)
		{
			return false;
		}

		// the B-C pair is deliberately absent: their archetype sets are disjoint, so they have no conflict to order
		const TArray<TPair<int32, int32>> OverlappingPairs = { { NodeA, NodeB }, { NodeA, NodeC } };

		static const int32 Permutations[6][3] = {
			{ NodeA, NodeB, NodeC }, { NodeA, NodeC, NodeB }, { NodeB, NodeA, NodeC },
			{ NodeB, NodeC, NodeA }, { NodeC, NodeA, NodeB }, { NodeC, NodeB, NodeA }
		};

		for (int32 PermutationIndex = 0; PermutationIndex < UE_ARRAY_COUNT(Permutations); ++PermutationIndex)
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

				AITEST_TRUE(Message, Solver.HasDependencyPath(FirstNodeIndex, SecondNodeIndex)
					|| Solver.HasDependencyPath(SecondNodeIndex, FirstNodeIndex));
			}
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPartialOverlapWriterChainAllOrders, "System.Mass.Dependencies.PartialOverlapWriterChainAllOrders");

/**
 * The other half of the eviction rule: a claimant that fully covers the stored user is expected to take that user's
 * place, so a third writer depends on the second directly and on the first only transitively. Asserting the absence
 * of the direct first-writer edge is what distinguishes covering eviction from not evicting at all - the
 * ordering-exists assertions in the tests above hold either way, since retaining a user only ever adds edges.
 */
struct FCoveringClaimantEviction : FDependencySolverBase
{
	FMassArchetypeHandle ArchetypeX;
	FMassArchetypeHandle ArchetypeY;

	virtual bool SetUp() override
	{
		FDependencySolverBase::SetUp();

		// identical requirements, so all three match both archetypes and every claim covers its predecessor
		Processors.Add(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
		Processors.Add(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
		Processors.Add(NewTestProcessor<UMassTestProcessor_C>(EntityManager));

		for (UMassTestProcessorBase* Processor : Processors)
		{
			Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
			Processor->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);
		}

		ArchetypeX = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestChunkFragment_Int::StaticStruct() });
		ArchetypeY = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct()
			, FTestChunkFragment_Int::StaticStruct() });

		return true;
	}

	virtual bool InstantTest() override
	{
		FOrderedSolver Solver(GetSolverProcessors());
		TArray<FMassProcessorOrderInfo> UnusedResult;
		Solver.ResolveDependencies(UnusedResult, EntityManager);

		const int32 FirstIndex = Solver.FindNodeIndex(GetProcessorName<UMassTestProcessor_A>());
		const int32 SecondIndex = Solver.FindNodeIndex(GetProcessorName<UMassTestProcessor_B>());
		const int32 ThirdIndex = Solver.FindNodeIndex(GetProcessorName<UMassTestProcessor_C>());
		AITEST_TRUE("All three processors are expected to have a node"
			, FirstIndex != INDEX_NONE && SecondIndex != INDEX_NONE && ThirdIndex != INDEX_NONE);
		// identical matched sets are what makes every claim cover its predecessor, which is the premise the expected
		// eviction depends on - equal set sizes would not establish it
		AITEST_TRUE("The first processor is expected to match archetypes X and Y"
			, Solver.MatchesArchetypesExactly(FirstIndex, { ArchetypeX, ArchetypeY }));
		AITEST_TRUE("The second processor is expected to match archetypes X and Y"
			, Solver.MatchesArchetypesExactly(SecondIndex, { ArchetypeX, ArchetypeY }));
		AITEST_TRUE("The third processor is expected to match archetypes X and Y"
			, Solver.MatchesArchetypesExactly(ThirdIndex, { ArchetypeX, ArchetypeY }));

		Solver.SubmitInOrder({ FirstIndex, SecondIndex, ThirdIndex });

		AITEST_TRUE("The third writer is expected to depend on the second directly"
			, Solver.GetDependencies(ThirdIndex).Contains(SecondIndex));
		AITEST_FALSE("The first writer is expected to have been dropped from the resource's users by the second"
			", leaving no direct third-to-first edge"
			, Solver.GetDependencies(ThirdIndex).Contains(FirstIndex));
		AITEST_TRUE("The third writer is still expected to be ordered against the first, transitively"
			, Solver.HasDependencyPath(ThirdIndex, FirstIndex));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCoveringClaimantEviction, "System.Mass.Dependencies.CoveringClaimantEviction");

} // FMassDependencySolverTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
