// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ProcessingContext.h"
#include "Mass/Executor.h"
#include "Tests/EnsureScope.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::Empty", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);
	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	// it should just run, no warnings
	UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::NoWork", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);

	int32 TimesExecuted = 0;
	FMassExecuteFunction QueryExecFunction = [&TimesExecuted](FMassExecutionContext& Context)
	{
		++TimesExecuted;
	};

	{
		TArray<UMassProcessor*> Processors;
		for (int32 ProcessorIndex = 0; ProcessorIndex < 3; ++ProcessorIndex)
		{
			UMassLLTProcessorBase* Processor = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
			Processor->ForEachEntityChunkExecutionFunction = QueryExecFunction;
			// need to set up some requirements to make EntityQuery valid
			Processor->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			Processors.Add(Processor);
		}

		CompositeProcessor->SetChildProcessors(Processors);
	}

	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
	INFO("None of the execution functions should have been executed");
	CHECK(TimesExecuted == 0);

	// now test there being some entities but of different composition. We create Float entities, but processors
	// require Ints.
	constexpr int32 NumberOfEntitieToCreate = 17;
	TArray<FMassEntityHandle> EntitiesCreated;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumberOfEntitieToCreate, EntitiesCreated);

	TimesExecuted = 0;
	{
		TArray<TObjectPtr<UMassProcessor>> Processors;
		for (int32 ProcessorIndex = 0; ProcessorIndex < 3; ++ProcessorIndex)
		{
			UMassLLTProcessorBase* Processor = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
			Processor->ForEachEntityChunkExecutionFunction = QueryExecFunction;
			Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			Processors.Add(Processor);
		}

		CompositeProcessor->SetChildProcessors(MoveTemp(Processors));
	}

	UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
	INFO("None of the execution functions should have been executed");
	CHECK(TimesExecuted == 0);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::MultipleSubProcessors", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);
	// we create a single entity so that the processors' execution functions would get called.
	EntityManager->CreateEntity(IntsArchetype);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);

	int32 ExpectedResult = 0;
	int32 Result = 0;
	{
		TArray<UMassProcessor*> Processors;
		for (int32 ProcessorIndex = 0; ProcessorIndex < 3; ++ProcessorIndex)
		{
			UMassLLTProcessorBase* Processor = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
			Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
			int32 Value = static_cast<int32>(FMath::Pow(10.f, static_cast<float>(ProcessorIndex)));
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
	INFO("All of the child processors should get run");
	CHECK(Result == ExpectedResult);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::MutationDuringWalkIsRefused", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);
	UMassLLTProcessorBase* Walker = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	UMassLLTProcessorBase* Outsider = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);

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
	CHECK(CompositeProcessor->SetChildProcessors(Children));

	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	{
		FEnsureScope EnsureScope;
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
#if DO_ENSURE
		// ensureAlwaysMsgf does not latch, so every refusal reaches the scope
		CHECK(EnsureScope.GetCount() == 3);
#endif // DO_ENSURE
	}

	CHECK(bWasWalking);
	CHECK_FALSE(bSetChildProcessorsAccepted);
	CHECK_FALSE(bAddGroupedAccepted);
	INFO("FindOrAddGroupProcessor refuses to create the missing group, so nothing is appended to the walked ChildPipeline");
	CHECK_FALSE(bAddToNewGroupAccepted);
	CHECK_FALSE(CompositeProcessor->IsWalkingChildPipeline());
	// guards the indexed read below
	REQUIRE(CompositeProcessor->GetChildProcessorsView().Num() == 1);
	CHECK(CompositeProcessor->GetChildProcessorsView()[0] == Walker);

	INFO("Mutations are accepted again once the walk has ended");
	CHECK(CompositeProcessor->AddGroupedProcessor(NAME_None, *Outsider));
	CHECK(CompositeProcessor->GetChildProcessorsView().Num() == 2);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::AddToExistingGroupDuringWalk", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);
	UMassLLTProcessorBase* Walker = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	UMassLLTProcessorBase* Grouped = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
	UMassLLTProcessorBase* Outsider = NewTestProcessor<UMassLLTProcessor_C>(EntityManager);
	const auto NoOp = [](FMassEntityManager&, FMassExecutionContext&) {};
	Grouped->ExecutionFunction = NoOp;
	Outsider->ExecutionFunction = NoOp;

	TArray<UMassProcessor*> Children = { Walker };
	CHECK(CompositeProcessor->SetChildProcessors(Children));
	CHECK(CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup"), *Grouped));
	// guards the indexed read below
	REQUIRE(CompositeProcessor->GetChildProcessorsView().Num() == 2);
	const UMassCompositeProcessor* Group = Cast<UMassCompositeProcessor>(CompositeProcessor->GetChildProcessorsView()[1]);
	// guards the dereferences below
	REQUIRE(Group != nullptr);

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

	CHECK(bParentWasWalking);
	CHECK_FALSE(bGroupWasWalking);
	INFO("Adding to an existing group appends only to that group's ChildPipeline, which is not being walked when Walker runs");
	CHECK(bAddToExistingGroupAccepted);
	CHECK(CompositeProcessor->GetChildProcessorsView().Num() == 2);
	CHECK(Group->GetChildProcessorsView().Num() == 2);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::AddToWalkingGroupIsRefused", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);
	UMassLLTProcessorBase* GroupedWalker = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	UMassLLTProcessorBase* Outsider = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);

	CHECK(CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup"), *GroupedWalker));
	// guards the indexed read below
	REQUIRE(CompositeProcessor->GetChildProcessorsView().Num() == 1);
	const UMassCompositeProcessor* Group = Cast<UMassCompositeProcessor>(CompositeProcessor->GetChildProcessorsView()[0]);
	// guards the dereferences below
	REQUIRE(Group != nullptr);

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
		FEnsureScope EnsureScope;
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
#if DO_ENSURE
		// ensureAlwaysMsgf does not latch, so every refusal reaches the scope
		CHECK(EnsureScope.GetCount() == 1);
#endif // DO_ENSURE
	}

	CHECK(bGroupWasWalking);
	INFO("The parent forwards to the existing group, whose own walk refuses the append");
	CHECK_FALSE(bAddToOwnGroupAccepted);
	CHECK(CompositeProcessor->GetChildProcessorsView().Num() == 1);
	CHECK(Group->GetChildProcessorsView().Num() == 1);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::AddToWalkingSubgroupIsRefused", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);
	UMassLLTProcessorBase* SubgroupWalker = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	UMassLLTProcessorBase* Outsider = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);

	CHECK(CompositeProcessor->AddGroupedProcessor(TEXT("ExistingGroup.Sub"), *SubgroupWalker));
	// guards the indexed read below
	REQUIRE(CompositeProcessor->GetChildProcessorsView().Num() == 1);
	const UMassCompositeProcessor* Group = Cast<UMassCompositeProcessor>(CompositeProcessor->GetChildProcessorsView()[0]);
	// guards the dereference and indexed read below
	REQUIRE(Group != nullptr);
	REQUIRE(Group->GetChildProcessorsView().Num() == 1);
	const UMassCompositeProcessor* Subgroup = Cast<UMassCompositeProcessor>(Group->GetChildProcessorsView()[0]);
	// guards the dereferences below
	REQUIRE(Subgroup != nullptr);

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
		FEnsureScope EnsureScope;
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
#if DO_ENSURE
		// ensureAlwaysMsgf does not latch, so every refusal reaches the scope
		CHECK(EnsureScope.GetCount() == 1);
#endif // DO_ENSURE
	}

	CHECK(bSubgroupWasWalking);
	INFO("The add recurses through both existing groups and the walking subgroup refuses it");
	CHECK_FALSE(bAddToOwnSubgroupAccepted);
	CHECK(Group->GetChildProcessorsView().Num() == 1);
	CHECK(Subgroup->GetChildProcessorsView().Num() == 1);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::ReentrantWalkKeepsGuard", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);
	UMassLLTProcessorBase* Walker = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	UMassLLTProcessorBase* Outsider = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);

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
	CHECK(CompositeProcessor->SetChildProcessors(Children));

	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	{
		FEnsureScope EnsureScope;
		UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);
#if DO_ENSURE
		// ensureAlwaysMsgf does not latch, so every refusal reaches the scope
		CHECK(EnsureScope.GetCount() == 1);
#endif // DO_ENSURE
	}

	CHECK(TimesExecuted == 2);
	INFO("The inner walk's exit must not lift the outer walk's guard");
	CHECK(bWalkingAfterInnerWalk);
	CHECK_FALSE(bAcceptedAfterInnerWalk);
	CHECK_FALSE(CompositeProcessor->IsWalkingChildPipeline());
	CHECK(CompositeProcessor->GetChildProcessorsView().Num() == 1);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Processor::Composite::RemoveDuringWalkClearsSlot", "[Mass][Processor][Composite]")
{
	REQUIRE(EntityManager);

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	REQUIRE(CompositeProcessor != nullptr);
	UMassLLTProcessorBase* Walker = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	UMassLLTProcessorBase* Removed = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);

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
	CHECK(CompositeProcessor->SetChildProcessors(Children));

	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	UE::Mass::Executor::Run(*CompositeProcessor, ProcessingContext);

	INFO("A removal mid-walk clears the slot in place instead of shifting the array");
	CHECK(RemovedTimesExecuted == 0);
	// guards the indexed reads below
	REQUIRE(CompositeProcessor->GetChildProcessorsView().Num() == 2);
	CHECK(CompositeProcessor->GetChildProcessorsView()[0] == Walker);
	CHECK(CompositeProcessor->GetChildProcessorsView()[1] == nullptr);
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
