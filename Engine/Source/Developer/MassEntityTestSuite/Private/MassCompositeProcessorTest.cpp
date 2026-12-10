// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ProcessingContext.h"
#include "MassEntityTestTypes.h"
#include "Mass/Executor.h"
#include "Mass/TestableEnsures.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassCompositeProcessorTest
{

struct FCompositeProcessorTest_Empty : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);
		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		// it should just run, no warnings
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_Empty, "System.Mass.Processor.Composite.Empty");

/** 
 * This test ensures that no processors will do any actual work, if there are no entities matching their requirements. 
 */
struct FCompositeProcessorTest_NoWork : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);

		int TimesExecuted = 0;
		FMassExecuteFunction QueryExecFunction = [&TimesExecuted](FMassExecutionContext& Context)
		{
			++TimesExecuted;
		};
		
		{
			TArray<UMassProcessor*> Processors;
			for (int i = 0; i < 3; ++i)
			{
				UMassTestProcessorBase* Processor = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
				Processor->ForEachEntityChunkExecutionFunction = QueryExecFunction;
				// need to set up some requirements to make EntityQuery valid
				Processor->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
				Processors.Add(Processor);
			}

			CompositeProcessor->SetChildProcessors(Processors);
		}

		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
		AITEST_EQUAL("None of the execution functions should have been executed", TimesExecuted, 0);

		// now test there being some entities but of different composition. We create Float entities, but processors
		// require Ints. 
		constexpr int32 NumberOfEntitieToCreate = 17;
		TArray<FMassEntityHandle> EntitiesCreated;
		EntityManager->BatchCreateEntities(FloatsArchetype, NumberOfEntitieToCreate, EntitiesCreated);

		TimesExecuted = 0;
		{
			TArray<TObjectPtr<UMassProcessor>> Processors;
			for (int i = 0; i < 3; ++i)
			{
				UMassTestProcessorBase* Processor = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
				Processor->ForEachEntityChunkExecutionFunction = QueryExecFunction;
				Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
				Processors.Add(Processor);
			}

			CompositeProcessor->SetChildProcessors(MoveTemp(Processors));
		}

		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
		AITEST_EQUAL("None of the execution functions should have been executed", TimesExecuted, 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_NoWork, "System.Mass.Processor.Composite.NoWork");

struct FCompositeProcessorTest_MultipleSubProcessors : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		// we create a single entity so that the processors' execution functions would get called.
		EntityManager->CreateEntity(IntsArchetype);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);

		int ExpectedResult = 0;
		int Result = 0;
		{
			TArray<UMassProcessor*> Processors;
			for (int i = 0; i < 3; ++i)
			{
				UMassTestProcessorBase* Processor = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
				Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
				int Value = (int)FMath::Pow(10.f, float(i));
				Processor->ForEachEntityChunkExecutionFunction = [&Result, Value](FMassExecutionContext& Context)
				{
					Result += Value;
				};
				ExpectedResult += Value;

				Processors.Add(Processor);
			}

			CompositeProcessor->SetChildProcessors(Processors);
		}

		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
		AITEST_EQUAL("All of the child processors should get run", Result, ExpectedResult);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_MultipleSubProcessors, "System.Mass.Processor.Composite.MultipleSubProcessors");

struct FCompositeProcessorTest_MutationDuringWalkIsRefused : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);
		UMassTestProcessorBase* Walker = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		UMassTestProcessorBase* Outsider = NewTestProcessor<UMassTestProcessor_B>(EntityManager);

		bool bWasWalking = false;
		bool bSetChildProcessorsAccepted = true;
		bool bAddGroupedAccepted = true;
		bool bAddToNewGroupAccepted = true;
		Walker->ExecutionFunction = [&bWasWalking, &bSetChildProcessorsAccepted, &bAddGroupedAccepted, &bAddToNewGroupAccepted
			, CompositeProcessor, Outsider](FMassEntityManager&, FMassExecutionContext&)
		{
			bWasWalking = CompositeProcessor->IsWalkingChildPipeline();
			TArray<UMassProcessor*> Replacement = { Outsider };
			bSetChildProcessorsAccepted = CompositeProcessor->SetChildProcessors(Replacement);
			bAddGroupedAccepted = CompositeProcessor->AddGroupedProcessor(NAME_None, *Outsider);
			bAddToNewGroupAccepted = CompositeProcessor->AddGroupedProcessor(TEXT("NewGroup"), *Outsider);
		};

		TArray<UMassProcessor*> Children = { Walker };
		AITEST_TRUE("SetChildProcessors is accepted outside a walk", CompositeProcessor->SetChildProcessors(Children));

		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		{
			MASS_SCOPED_ENSURE_TEST("SetChildProcessors refused on composite processor None", 1);
			MASS_SCOPED_ENSURE_TEST("AddGroupedProcessor refused on composite processor None", 1);
			MASS_SCOPED_ENSURE_TEST("FindOrAddGroupProcessor refused on composite processor None", 1);
			UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
		}

		AITEST_TRUE("The child observed the walk", bWasWalking);
		AITEST_FALSE("SetChildProcessors is refused mid-walk", bSetChildProcessorsAccepted);
		AITEST_FALSE("A direct AddGroupedProcessor is refused mid-walk", bAddGroupedAccepted);
		AITEST_FALSE("FindOrAddGroupProcessor refuses to create the missing group mid-walk", bAddToNewGroupAccepted);
		AITEST_FALSE("The walk has ended", CompositeProcessor->IsWalkingChildPipeline());
		AITEST_EQUAL("ChildPipeline is unchanged", CompositeProcessor->GetChildProcessorsView().Num(), 1);
		AITEST_TRUE("ChildPipeline still holds the walker", CompositeProcessor->GetChildProcessorsView()[0] == Walker);

		AITEST_TRUE("Mutations are accepted again once the walk has ended", CompositeProcessor->AddGroupedProcessor(NAME_None, *Outsider));
		AITEST_EQUAL("The post-walk add landed", CompositeProcessor->GetChildProcessorsView().Num(), 2);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_MutationDuringWalkIsRefused, "System.Mass.Processor.Composite.MutationDuringWalkIsRefused");

struct FCompositeProcessorTest_AddToExistingGroupDuringWalk : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);
		UMassTestProcessorBase* Walker = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		UMassTestProcessorBase* Grouped = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		UMassTestProcessorBase* Outsider = NewTestProcessor<UMassTestProcessor_C>(EntityManager);
		const auto NoOp = [](FMassEntityManager&, FMassExecutionContext&) {};
		Grouped->ExecutionFunction = NoOp;
		Outsider->ExecutionFunction = NoOp;

		TArray<UMassProcessor*> Children = { Walker };
		AITEST_TRUE("SetChildProcessors is accepted outside a walk", CompositeProcessor->SetChildProcessors(Children));
		AITEST_TRUE("Creating the group is accepted outside a walk", CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup"), *Grouped));
		AITEST_EQUAL("The group was appended", CompositeProcessor->GetChildProcessorsView().Num(), 2);
		const UMassCompositeProcessor* Group = Cast<UMassCompositeProcessor>(CompositeProcessor->GetChildProcessorsView()[1]);
		AITEST_NOT_NULL("The group is a composite", Group);

		bool bParentWasWalking = false;
		bool bGroupWasWalking = true;
		bool bAddToExistingGroupAccepted = false;
		Walker->ExecutionFunction = [&bParentWasWalking, &bGroupWasWalking, &bAddToExistingGroupAccepted
			, CompositeProcessor, Group, Outsider](FMassEntityManager&, FMassExecutionContext&)
		{
			bParentWasWalking = CompositeProcessor->IsWalkingChildPipeline();
			bGroupWasWalking = Group->IsWalkingChildPipeline();
			bAddToExistingGroupAccepted = CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup"), *Outsider);
		};

		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);

		AITEST_TRUE("The parent was walking when Walker ran", bParentWasWalking);
		AITEST_FALSE("The group was not walking when Walker ran", bGroupWasWalking);
		AITEST_TRUE("Adding to an existing group appends only to that group's ChildPipeline", bAddToExistingGroupAccepted);
		AITEST_EQUAL("The parent's ChildPipeline is unchanged", CompositeProcessor->GetChildProcessorsView().Num(), 2);
		AITEST_EQUAL("The group received the processor", Group->GetChildProcessorsView().Num(), 2);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_AddToExistingGroupDuringWalk, "System.Mass.Processor.Composite.AddToExistingGroupDuringWalk");

struct FCompositeProcessorTest_AddToWalkingGroupIsRefused : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);
		UMassTestProcessorBase* GroupedWalker = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		UMassTestProcessorBase* Outsider = NewTestProcessor<UMassTestProcessor_B>(EntityManager);

		AITEST_TRUE("Creating the group is accepted outside a walk", CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup"), *GroupedWalker));
		AITEST_EQUAL("The group was appended", CompositeProcessor->GetChildProcessorsView().Num(), 1);
		const UMassCompositeProcessor* Group = Cast<UMassCompositeProcessor>(CompositeProcessor->GetChildProcessorsView()[0]);
		AITEST_NOT_NULL("The group is a composite", Group);

		bool bGroupWasWalking = false;
		bool bAddToOwnGroupAccepted = true;
		GroupedWalker->ExecutionFunction = [&bGroupWasWalking, &bAddToOwnGroupAccepted
			, CompositeProcessor, Group, Outsider](FMassEntityManager&, FMassExecutionContext&)
		{
			bGroupWasWalking = Group->IsWalkingChildPipeline();
			bAddToOwnGroupAccepted = CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup"), *Outsider);
		};

		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		{
			MASS_SCOPED_ENSURE_TEST("AddGroupedProcessor refused on composite processor ExistingGroup", 1);
			UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
		}

		AITEST_TRUE("The group was walking when its child ran", bGroupWasWalking);
		AITEST_FALSE("The parent forwards to the existing group, whose own walk refuses the append", bAddToOwnGroupAccepted);
		AITEST_EQUAL("The parent's ChildPipeline is unchanged", CompositeProcessor->GetChildProcessorsView().Num(), 1);
		AITEST_EQUAL("The group's ChildPipeline is unchanged", Group->GetChildProcessorsView().Num(), 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_AddToWalkingGroupIsRefused, "System.Mass.Processor.Composite.AddToWalkingGroupIsRefused");

struct FCompositeProcessorTest_AddToWalkingSubgroupIsRefused : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);
		UMassTestProcessorBase* SubgroupWalker = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		UMassTestProcessorBase* Outsider = NewTestProcessor<UMassTestProcessor_B>(EntityManager);

		AITEST_TRUE("Creating the groups is accepted outside a walk"
			, CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup.Sub"), *SubgroupWalker));
		AITEST_EQUAL("The group was appended", CompositeProcessor->GetChildProcessorsView().Num(), 1);
		const UMassCompositeProcessor* Group = Cast<UMassCompositeProcessor>(CompositeProcessor->GetChildProcessorsView()[0]);
		AITEST_NOT_NULL("The group is a composite", Group);
		AITEST_EQUAL("The subgroup was appended to the group", Group->GetChildProcessorsView().Num(), 1);
		const UMassCompositeProcessor* Subgroup = Cast<UMassCompositeProcessor>(Group->GetChildProcessorsView()[0]);
		AITEST_NOT_NULL("The subgroup is a composite", Subgroup);

		bool bSubgroupWasWalking = false;
		bool bAddToOwnSubgroupAccepted = true;
		SubgroupWalker->ExecutionFunction = [&bSubgroupWasWalking, &bAddToOwnSubgroupAccepted
			, CompositeProcessor, Subgroup, Outsider](FMassEntityManager&, FMassExecutionContext&)
		{
			bSubgroupWasWalking = Subgroup->IsWalkingChildPipeline();
			bAddToOwnSubgroupAccepted = CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup.Sub"), *Outsider);
		};

		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		{
			MASS_SCOPED_ENSURE_TEST("AddGroupedProcessor refused on composite processor Sub", 1);
			UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
		}

		AITEST_TRUE("The subgroup was walking when its child ran", bSubgroupWasWalking);
		AITEST_FALSE("The add recurses through both existing groups and the walking subgroup refuses it", bAddToOwnSubgroupAccepted);
		AITEST_EQUAL("The group's ChildPipeline is unchanged", Group->GetChildProcessorsView().Num(), 1);
		AITEST_EQUAL("The subgroup's ChildPipeline is unchanged", Subgroup->GetChildProcessorsView().Num(), 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_AddToWalkingSubgroupIsRefused, "System.Mass.Processor.Composite.AddToWalkingSubgroupIsRefused");

struct FCompositeProcessorTest_ReentrantWalkKeepsGuard : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);
		UMassTestProcessorBase* Walker = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		UMassTestProcessorBase* Outsider = NewTestProcessor<UMassTestProcessor_B>(EntityManager);

		int32 TimesExecuted = 0;
		bool bWalkingAfterInnerWalk = false;
		bool bAcceptedAfterInnerWalk = true;
		Walker->ExecutionFunction = [&TimesExecuted, &bWalkingAfterInnerWalk, &bAcceptedAfterInnerWalk
			, CompositeProcessor, Outsider](FMassEntityManager& InEntityManager, FMassExecutionContext& Context)
		{
			if (TimesExecuted++ == 0)
			{
				CompositeProcessor->CallExecute(InEntityManager, Context);
				bWalkingAfterInnerWalk = CompositeProcessor->IsWalkingChildPipeline();
				bAcceptedAfterInnerWalk = CompositeProcessor->AddGroupedProcessor(NAME_None, *Outsider);
			}
		};

		TArray<UMassProcessor*> Children = { Walker };
		AITEST_TRUE("SetChildProcessors is accepted outside a walk", CompositeProcessor->SetChildProcessors(Children));

		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		{
			MASS_SCOPED_ENSURE_TEST("AddGroupedProcessor refused on composite processor None", 1);
			UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
		}

		AITEST_EQUAL("The walker ran in both the outer and the inner walk", TimesExecuted, 2);
		AITEST_TRUE("The inner walk's exit must not lift the outer walk's guard", bWalkingAfterInnerWalk);
		AITEST_FALSE("The outer walk still refuses after the inner walk returns", bAcceptedAfterInnerWalk);
		AITEST_FALSE("Both walks have ended", CompositeProcessor->IsWalkingChildPipeline());
		AITEST_EQUAL("ChildPipeline is unchanged", CompositeProcessor->GetChildProcessorsView().Num(), 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_ReentrantWalkKeepsGuard, "System.Mass.Processor.Composite.ReentrantWalkKeepsGuard");

struct FCompositeProcessorTest_RemoveDuringWalkClearsSlot : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
		check(CompositeProcessor);
		UMassTestProcessorBase* Walker = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		UMassTestProcessorBase* Removed = NewTestProcessor<UMassTestProcessor_B>(EntityManager);

		int32 RemovedTimesExecuted = 0;
		Walker->ExecutionFunction = [CompositeProcessor, Removed](FMassEntityManager&, FMassExecutionContext&)
		{
			CompositeProcessor->RemoveChildProcessor(Removed);
		};
		Removed->ExecutionFunction = [&RemovedTimesExecuted](FMassEntityManager&, FMassExecutionContext&)
		{
			++RemovedTimesExecuted;
		};

		TArray<UMassProcessor*> Children = { Walker, Removed };
		AITEST_TRUE("SetChildProcessors is accepted outside a walk", CompositeProcessor->SetChildProcessors(Children));

		FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);

		AITEST_EQUAL("The processor removed mid-walk does not execute", RemovedTimesExecuted, 0);
		AITEST_EQUAL("A removal mid-walk keeps ChildPipeline's length", CompositeProcessor->GetChildProcessorsView().Num(), 2);
		AITEST_TRUE("The walker's slot is untouched", CompositeProcessor->GetChildProcessorsView()[0] == Walker);
		AITEST_NULL("The removed processor's slot is cleared in place", CompositeProcessor->GetChildProcessorsView()[1]);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompositeProcessorTest_RemoveDuringWalkClearsSlot, "System.Mass.Processor.Composite.RemoveDuringWalkClearsSlot");

} // FMassCompositeProcessorTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE

