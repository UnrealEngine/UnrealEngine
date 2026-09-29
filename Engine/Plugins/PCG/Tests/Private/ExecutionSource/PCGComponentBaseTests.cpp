// Copyright Epic Games, Inc. All Rights Reserved.

// =============================================================================
// PCG Component Base Tests
//
// Tests for UPCGComponentBase (Engine/Plugins/PCG/Source/PCG/Public/PCGComponentBase.h).
//
// Exercises the operations the base implements for every PCG actor component, run on a minimal leaf
// (UPCGComponentBaseTestLeaf, PCG/Private/Tests) that carries none of the legacy component's policy.
// Storage layout and reflection are not tested: they are the engine's job.
//
// Test summary:
//
// Managed resources:
//  - ManagedResources:          actors are tagged and wrapped in one resource; components share one default list
//  - ManagedComponentImport:    a pasted component list finds its actor through the base component and forgets foreign components
//
// Retained output:
//  - RetainedOutput::Steal:     transient data is taken over in place, flattened and re-outered, then released to transient on clear
//  - RetainedOutput::Duplicate: data used multiple times or owned elsewhere is duplicated (reason axis)
//
// Lifecycle:
//  - Reconstruction:            the replacing component inherits duplicated resources and bounds
//
// Execution (the leaf runs through the shared adapter on a bare executor hosted by a subsystem double):
//  - Execution::Generate:           an accepted request is notified once, refuses re-entry, completes with the output retained and bounds recorded
//  - Execution::Regenerate:         only a forced request regenerates; it soft-cleans first, chains after it and swaps the retained output
//  - Execution::CancelAndRecover:   cancelling aborts exactly once, leaves the component clean and a later request generates again
//  - Execution::Cleanup:            scheduled and immediate cleanup drop the generated state and release the output; nothing to clean is refused
//  - Execution::Chaining:           cleanup requested during generation runs after it; generation requested during cleanup runs after it
//  - Execution::AbortWithoutBounds: invalid bounds abort before any task is accepted and never notify a start
//  - Execution::NotOperational:     no subsystem or no graph refuses both generation and cleanup silently
//
// Graph changes:
//  - GraphChange::RuntimeFilter:    trivial changes and changes of another graph instance are dropped; the rest reaches the runtime reaction
//                                   with the graph presence
//
// PCGTests builds without the editor. The editor behaviour of the base is covered by the
// automation tests in Source/PCG/Private/Tests/ExecutionSource/PCGComponentBaseEditorTest.cpp.
// =============================================================================

#include "TestHarness.h"

#include <catch2/generators/catch_generators.hpp>

#include "PCGCommon.h"
#include "PCGComponentBase.h"
#include "PCGContext.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "PCGNode.h"
#include "PCGParamData.h"
#include "PCGTestsCommon.h"
#include "Helpers/PCGHelpers.h"
#include "Tests/PCGComponentBaseTestLeaf.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"

class FPCGComponentBaseTest : public PCGTests::FPCGBaseTestWithBasicContext
{
public:
	inline static const FString GeneratedTag = TEXT("Generated");

	FPCGComponentBaseTest()
	{
		Actor = NewObject<AActor>();
		Leaf = NewObject<UPCGComponentBaseTestLeaf>(Actor);
	}

	virtual ~FPCGComponentBaseTest() override
	{
		if (Subsystem)
		{
			Subsystem->Shutdown();
		}
	}

	// ------------------------------------------------------------------
	// Factories
	// ------------------------------------------------------------------

	/** One output item as the executor hands it to the component. Transient outer unless DataOuter is given. */
	FPCGTaggedData MakeOutputData(bool bIsUsedMultipleTimes = false, UObject* DataOuter = nullptr)
	{
		FPCGTaggedData TaggedData;
		TaggedData.Data = DataOuter ? NewObject<UPCGParamData>(DataOuter) : NewObject<UPCGParamData>();
		TaggedData.Pin = PCGPinConstants::DefaultOutputLabel;
		TaggedData.bIsUsedMultipleTimes = bIsUsedMultipleTimes;
		return TaggedData;
	}

	/** Gives the leaf an executor and a graph whose single node outputs one attribute set tagged GeneratedTag. */
	void MakeExecutable()
	{
		Subsystem = NewObject<UPCGComponentBaseTestSubsystem>();
		Subsystem->Initialize();
		Leaf->ExecutionSubsystem = Subsystem;

		UPCGGraph* Graph = NewObject<UPCGGraph>();
		PCGTests::UPCGTestExecutionSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<PCGTests::UPCGTestExecutionSettings>(Settings);
		Settings->TagToAppend = GeneratedTag;
		Graph->AddEdge(Graph->GetInputNode(), PCGPinConstants::DefaultInputLabel, Node, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(Node, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);

		Leaf->GetGraphInstance()->SetGraph(Graph);
	}

	// ------------------------------------------------------------------
	// Requests, as any caller of the execution source would issue them
	// ------------------------------------------------------------------

	FPCGTaskId Generate(bool bForce = false)
	{
		IPCGGraphExecutionState::FGenerateParams Params;
		Params.bEvenIfAlreadyGenerated = bForce;
		return Leaf->GetExecutionState().Generate(Params);
	}

	FPCGTaskId Cleanup(bool bImmediate = false)
	{
		IPCGGraphExecutionState::FCleanupParams Params;
		Params.bImmediate = bImmediate;
		return Leaf->GetExecutionState().Cleanup(Params);
	}

	// ------------------------------------------------------------------
	// Readback
	// ------------------------------------------------------------------

	static int32 CountManagedResources(const UPCGComponentBase* InComponent)
	{
		int32 Count = 0;
		InComponent->ForEachConstManagedResource([&Count](const UPCGManagedResource*) { ++Count; });
		return Count;
	}

	template <typename T>
	static T* FindManagedResource(UPCGComponentBase* InComponent)
	{
		T* Found = nullptr;
		InComponent->ForEachManagedResource([&Found](UPCGManagedResource* Resource)
		{
			if (!Found)
			{
				Found = Cast<T>(Resource);
			}
		});

		return Found;
	}

	/** The single retained output, null when there is none or more than one. */
	const UPCGData* GetRetainedOutput() const
	{
		const FPCGDataCollection& Output = Leaf->GetGeneratedGraphOutput();
		return Output.TaggedData.Num() == 1 ? Output.TaggedData[0].Data.Get() : nullptr;
	}

	void ExpectGenerationStatuses(std::initializer_list<EPCGGenerationStatus> InExpected) const
	{
		REQUIRE(Subsystem != nullptr);
		REQUIRE(Subsystem->GenerationStatuses.Num() == static_cast<int32>(InExpected.size()));

		int32 Index = 0;
		for (EPCGGenerationStatus Expected : InExpected)
		{
			CHECK(Subsystem->GenerationStatuses[Index++] == Expected);
		}
	}

	static void ExpectNoErrorsOrWarnings(const PCGTests::FPCGTestsLogOutputDevice& LogCapture)
	{
		CHECK_FALSE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Error));
		CHECK_FALSE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Warning));
	}

protected:
	AActor* Actor = nullptr;
	UPCGComponentBaseTestLeaf* Leaf = nullptr;
	UPCGComponentBaseTestSubsystem* Subsystem = nullptr;
};

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::ManagedResources", "[PCG][ComponentBase][Resources]")
{
	REQUIRE(CountManagedResources(Leaf) == 0);

	SECTION("Actors are tagged and wrapped in one resource owned by the component")
	{
		AActor* GeneratedActor = NewObject<AActor>();

		{
			PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
			Leaf->AddActorsToManagedResources({ GeneratedActor, nullptr, GeneratedActor });
			ExpectNoErrorsOrWarnings(LogCapture);
		}

		CHECK(GeneratedActor->Tags.Contains(PCGHelpers::DefaultPCGActorTag));
		REQUIRE(CountManagedResources(Leaf) == 1);

		const UPCGManagedActors* ActorsResource = FindManagedResource<UPCGManagedActors>(Leaf);
		REQUIRE(ActorsResource != nullptr);
		CHECK(ActorsResource->GetOuter() == Leaf);
		CHECK(ActorsResource->GetConstGeneratedActors().Num() == 1);

		TArray<const UObject*> ManagedCandidates{ GeneratedActor };
		TArray<const UObject*> UnmanagedCandidates{ Actor };
		CHECK(Leaf->IsAnyObjectManagedByResource(ManagedCandidates));
		CHECK_FALSE(Leaf->IsAnyObjectManagedByResource(UnmanagedCandidates));
	}

	SECTION("Components added in separate calls share one default list")
	{
		UActorComponent* GeneratedComponentA = NewObject<USceneComponent>(Actor);
		UActorComponent* GeneratedComponentB = NewObject<USceneComponent>(Actor);

		{
			PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
			Leaf->AddComponentsToManagedResources({ GeneratedComponentA });
			Leaf->AddComponentsToManagedResources({ GeneratedComponentB });
			ExpectNoErrorsOrWarnings(LogCapture);
		}

		CHECK(GeneratedComponentA->ComponentHasTag(PCGHelpers::DefaultPCGTag));
		CHECK(GeneratedComponentB->ComponentHasTag(PCGHelpers::DefaultPCGTag));
		CHECK(CountManagedResources(Leaf) == 1);

		const UPCGManagedComponentList* ComponentList = FindManagedResource<UPCGManagedComponentList>(Leaf);
		REQUIRE(ComponentList != nullptr);
		CHECK(ComponentList->GetOuter() == Leaf);
		CHECK(ComponentList->GeneratedComponents.Num() == 2);

		TArray<const UObject*> Candidates{ GeneratedComponentB };
		CHECK(Leaf->IsAnyObjectManagedByResource(Candidates));
	}
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::RetainedOutput::Steal", "[PCG][ComponentBase][RetainedOutput]")
{
	FPCGTaggedData TaggedData = MakeOutputData();
	TaggedData.Tags.Add(TEXT("Retained"));
	const UPCGData* Data = TaggedData.Data;

	{
		PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
		REQUIRE(Leaf->RetainGeneratedOutputData(TaggedData, &Context));
		ExpectNoErrorsOrWarnings(LogCapture);
	}

	// Transient data is taken over in place: same object, now owned by the component, tags and pin untouched.
	CHECK(TaggedData.Data == Data);
	CHECK(Data->GetOuter() == Leaf);
	CHECK(TaggedData.Tags.Contains(TEXT("Retained")));
	CHECK(TaggedData.Pin == PCGPinConstants::DefaultOutputLabel);

	Leaf->GetMutableGeneratedGraphOutput().TaggedData.Add(TaggedData);
	Leaf->ClearGraphGeneratedOutput();

	CHECK(Leaf->GetGeneratedGraphOutput().TaggedData.IsEmpty());
	CHECK(Data->GetOuter() == GetTransientPackage());
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::RetainedOutput::Duplicate", "[PCG][ComponentBase][RetainedOutput]")
{
	auto [Reason, bIsUsedMultipleTimes, bOwnedByActor] = GENERATE(
		table<const char*, bool, bool>({
			{"used multiple times", true, false},
			{"owned by another object", false, true}
		}));

	DYNAMIC_SECTION("Data " << Reason)
	{
		FPCGTaggedData TaggedData = MakeOutputData(bIsUsedMultipleTimes, bOwnedByActor ? Actor : nullptr);
		const UPCGData* Data = TaggedData.Data;
		const UObject* OriginalOuter = Data->GetOuter();

		{
			PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
			REQUIRE(Leaf->RetainGeneratedOutputData(TaggedData, &Context));
			ExpectNoErrorsOrWarnings(LogCapture);
		}

		// The component must not take over data it does not exclusively own; it retains a copy instead.
		REQUIRE(TaggedData.Data != nullptr);
		CHECK(TaggedData.Data != Data);
		CHECK(TaggedData.Data->GetOuter() == Leaf);
		CHECK(Data->GetOuter() == OriginalOuter);
	}
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::ManagedComponentImport", "[PCG][ComponentBase][Resources]")
{
	UActorComponent* OwnedComponent = NewObject<USceneComponent>(Actor);
	Actor->AddOwnedComponent(OwnedComponent);
	UActorComponent* ForeignComponent = NewObject<USceneComponent>(NewObject<AActor>());

	UPCGManagedComponentList* ComponentList = NewObject<UPCGManagedComponentList>(Leaf);
	ComponentList->GeneratedComponents = { OwnedComponent, ForeignComponent };

	// Paste/duplicate import resolves the owning actor through the PCG component and keeps only that actor's components.
	ComponentList->PostEditImport();

	REQUIRE(ComponentList->GeneratedComponents.Num() == 1);
	CHECK(ComponentList->GeneratedComponents[0].Get() == OwnedComponent);
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Reconstruction", "[PCG][ComponentBase][Lifecycle]")
{
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	Leaf->GetGraphInstance()->SetGraph(Graph);

	Leaf->AddActorsToManagedResources({ NewObject<AActor>() });
	Leaf->AddComponentsToManagedResources({ NewObject<USceneComponent>(Actor) });
	UPCGManagedActors* SourceActorsResource = FindManagedResource<UPCGManagedActors>(Leaf);
	REQUIRE(SourceActorsResource != nullptr);

	Leaf->LastGeneratedBounds = FBox(FVector(-10.0), FVector(10.0));

	UPCGComponentBaseTestLeaf* Replacement = NewObject<UPCGComponentBaseTestLeaf>(Actor);
	Replacement->GetGraphInstance()->SetGraph(Graph);

	{
		PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
		Replacement->CompleteReconstruction(Leaf);
		ExpectNoErrorsOrWarnings(LogCapture);
	}

	CHECK(Replacement->LastGeneratedBounds == Leaf->LastGeneratedBounds);

	// Resources are re-created under the replacement and keep pointing at the generated objects.
	CHECK(CountManagedResources(Replacement) == 2);
	const UPCGManagedActors* ActorsResource = FindManagedResource<UPCGManagedActors>(Replacement);
	REQUIRE(ActorsResource != nullptr);
	CHECK(ActorsResource != SourceActorsResource);
	CHECK(ActorsResource->GetOuter() == Replacement);
	CHECK(ActorsResource->GetConstGeneratedActors() == SourceActorsResource->GetConstGeneratedActors());
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Execution::Generate", "[PCG][ComponentBase][Execution]")
{
	MakeExecutable();
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	const FPCGTaskId GenerationTask = Generate();
	REQUIRE(GenerationTask != InvalidPCGTaskId);
	CHECK(Leaf->IsGenerating());
	CHECK(Leaf->GetGenerationTaskId() == GenerationTask);
	CHECK(Leaf->NumGenerationStartedNotifications == 1);

	// A request made while generating is refused, without a second start notification.
	CHECK(Generate() == InvalidPCGTaskId);
	CHECK(Leaf->NumGenerationStartedNotifications == 1);

	Subsystem->TickUntilIdle();

	CHECK_FALSE(Leaf->IsGenerating());
	CHECK(Leaf->GetExecutionState().IsGenerated());
	CHECK(Leaf->LastGeneratedBounds == Leaf->Bounds);
	ExpectGenerationStatuses({ EPCGGenerationStatus::Completed });

	// The graph output is retained by the component, tags included.
	REQUIRE(Leaf->GetGeneratedGraphOutput().TaggedData.Num() == 1);
	const FPCGTaggedData& Retained = Leaf->GetGeneratedGraphOutput().TaggedData[0];
	REQUIRE(Retained.Data != nullptr);
	CHECK(Retained.Data->GetOuter() == Leaf);
	CHECK(Retained.Tags.Contains(GeneratedTag));

	ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Execution::Regenerate", "[PCG][ComponentBase][Execution]")
{
	MakeExecutable();
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	REQUIRE(Generate() != InvalidPCGTaskId);
	Subsystem->TickUntilIdle();
	const UPCGData* FirstOutput = GetRetainedOutput();
	REQUIRE(FirstOutput != nullptr);

	// Already generated: only a forced request goes through.
	CHECK(Generate() == InvalidPCGTaskId);
	ExpectGenerationStatuses({ EPCGGenerationStatus::Completed });

	REQUIRE(Generate(/*bForce=*/true) != InvalidPCGTaskId);

	// The previous generation is soft-cleaned first so its resources can be reused; the new generation waits for that cleanup.
	CHECK(Leaf->IsCleaningUp());
	CHECK(Leaf->IsGenerating());
	CHECK(Leaf->GetExecutionState().IsGenerated());

	Subsystem->TickUntilIdle();

	CHECK_FALSE(Leaf->IsCleaningUp());
	CHECK_FALSE(Leaf->IsGenerating());
	CHECK(Leaf->GetExecutionState().IsGenerated());
	ExpectGenerationStatuses({ EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });

	// The retained output was replaced and the previous one released to the transient package.
	const UPCGData* SecondOutput = GetRetainedOutput();
	REQUIRE(SecondOutput != nullptr);
	CHECK(SecondOutput != FirstOutput);
	CHECK(SecondOutput->GetOuter() == Leaf);
	CHECK(FirstOutput->GetOuter() == GetTransientPackage());

	ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Execution::CancelAndRecover", "[PCG][ComponentBase][Execution]")
{
	MakeExecutable();
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	// Cancelling an idle component does nothing.
	Leaf->GetExecutionState().Cancel();
	CHECK(Subsystem->GenerationStatuses.IsEmpty());

	REQUIRE(Generate() != InvalidPCGTaskId);
	Leaf->GetExecutionState().Cancel();

	CHECK_FALSE(Leaf->IsGenerating());
	CHECK_FALSE(Leaf->GetExecutionState().IsGenerated());
	CHECK(Leaf->GetGeneratedGraphOutput().TaggedData.IsEmpty());
	ExpectGenerationStatuses({ EPCGGenerationStatus::Aborted });

	// Nothing of the cancelled generation is left to run.
	Subsystem->TickUntilIdle();
	ExpectGenerationStatuses({ EPCGGenerationStatus::Aborted });

	// The component recovers: a new request generates normally.
	REQUIRE(Generate() != InvalidPCGTaskId);
	Subsystem->TickUntilIdle();

	CHECK(Leaf->GetExecutionState().IsGenerated());
	CHECK(GetRetainedOutput() != nullptr);
	ExpectGenerationStatuses({ EPCGGenerationStatus::Aborted, EPCGGenerationStatus::Completed });

	ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Execution::Cleanup", "[PCG][ComponentBase][Execution]")
{
	MakeExecutable();
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	// Nothing generated: nothing to clean up.
	CHECK(Cleanup() == InvalidPCGTaskId);
	CHECK_FALSE(Leaf->IsCleaningUp());

	REQUIRE(Generate() != InvalidPCGTaskId);
	Subsystem->TickUntilIdle();
	const UPCGData* Output = GetRetainedOutput();
	REQUIRE(Output != nullptr);

	SECTION("Scheduled")
	{
		REQUIRE(Cleanup() != InvalidPCGTaskId);
		CHECK(Leaf->IsCleaningUp());
		CHECK(Leaf->GetExecutionState().IsGenerated());

		Subsystem->TickUntilIdle();
	}

	SECTION("Immediate")
	{
		CHECK(Cleanup(/*bImmediate=*/true) == InvalidPCGTaskId);
	}

	CHECK_FALSE(Leaf->IsCleaningUp());
	CHECK_FALSE(Leaf->GetExecutionState().IsGenerated());
	CHECK(Leaf->GetGeneratedGraphOutput().TaggedData.IsEmpty());
	CHECK(Output->GetOuter() == GetTransientPackage());
	ExpectGenerationStatuses({ EPCGGenerationStatus::Completed });

	ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Execution::Chaining", "[PCG][ComponentBase][Execution]")
{
	MakeExecutable();
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	SECTION("Cleanup requested during generation runs after it")
	{
		REQUIRE(Generate() != InvalidPCGTaskId);
		REQUIRE(Cleanup() != InvalidPCGTaskId);
		CHECK(Leaf->IsGenerating());
		CHECK(Leaf->IsCleaningUp());

		Subsystem->TickUntilIdle();

		CHECK_FALSE(Leaf->GetExecutionState().IsGenerated());
		CHECK(Leaf->GetGeneratedGraphOutput().TaggedData.IsEmpty());
		ExpectGenerationStatuses({ EPCGGenerationStatus::Completed });
	}

	SECTION("Generation requested during cleanup runs after it")
	{
		REQUIRE(Generate() != InvalidPCGTaskId);
		Subsystem->TickUntilIdle();
		REQUIRE(Cleanup() != InvalidPCGTaskId);

		// Not forced, yet accepted: the pending cleanup is about to drop the generated state.
		REQUIRE(Generate() != InvalidPCGTaskId);
		CHECK(Leaf->IsCleaningUp());

		Subsystem->TickUntilIdle();

		CHECK(Leaf->GetExecutionState().IsGenerated());
		CHECK(GetRetainedOutput() != nullptr);
		ExpectGenerationStatuses({ EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });
	}

	CHECK_FALSE(Leaf->IsGenerating());
	CHECK_FALSE(Leaf->IsCleaningUp());
	ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Execution::AbortWithoutBounds", "[PCG][ComponentBase][Execution]")
{
	MakeExecutable();
	Leaf->Bounds = FBox(EForceInit::ForceInit);

	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	CHECK(Generate() == InvalidPCGTaskId);

	// Nothing could be scheduled: the request ends aborted and the start is never notified.
	CHECK_FALSE(Leaf->IsGenerating());
	CHECK_FALSE(Leaf->GetExecutionState().IsGenerated());
	CHECK(Leaf->NumGenerationStartedNotifications == 0);
	CHECK_FALSE(Subsystem->IsAnyGraphCurrentlyExecuting());
	REQUIRE_FALSE(Subsystem->GenerationStatuses.IsEmpty());
	CHECK_FALSE(Subsystem->GenerationStatuses.Contains(EPCGGenerationStatus::Completed));
	CHECK(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Warning));
	CHECK(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Error));
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Execution::NotOperational", "[PCG][ComponentBase][Execution]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	SECTION("Without a subsystem")
	{
		Leaf->GetGraphInstance()->SetGraph(NewObject<UPCGGraph>());
	}

	SECTION("Without a graph")
	{
		MakeExecutable();
		Leaf->GetGraphInstance()->SetGraph(nullptr);
	}

	CHECK(Generate() == InvalidPCGTaskId);
	CHECK(Cleanup() == InvalidPCGTaskId);
	CHECK_FALSE(Leaf->IsGenerating());
	CHECK_FALSE(Leaf->IsCleaningUp());
	CHECK(Leaf->NumGenerationStartedNotifications == 0);

	if (Subsystem)
	{
		CHECK(Subsystem->GenerationStatuses.IsEmpty());
	}

	ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::GraphChange::RuntimeFilter", "[PCG][ComponentBase][Tracking]")
{
	UPCGGraphInstance* GraphInstance = Leaf->GetGraphInstance();
	GraphInstance->SetGraph(NewObject<UPCGGraph>());

	SECTION("Trivial changes are dropped")
	{
		Leaf->OnGraphChanged(GraphInstance, EPCGChangeType::Cosmetic | EPCGChangeType::GraphCustomization);
	}

	SECTION("Changes of another graph instance are dropped")
	{
		Leaf->OnGraphChanged(NewObject<UPCGGraphInstance>(), EPCGChangeType::Structural);
	}

	CHECK(Leaf->RuntimeGraphChanges.IsEmpty());

	SECTION("The rest is reported with the graph presence")
	{
		Leaf->OnGraphChanged(GraphInstance, EPCGChangeType::Settings);
		GraphInstance->SetGraph(nullptr);
		Leaf->OnGraphChanged(GraphInstance, EPCGChangeType::Structural);

		REQUIRE(Leaf->RuntimeGraphChanges.Num() == 2);
		CHECK(Leaf->RuntimeGraphChanges[0].Key);
		CHECK(Leaf->RuntimeGraphChanges[0].Value == EPCGChangeType::Settings);
		CHECK_FALSE(Leaf->RuntimeGraphChanges[1].Key);
		CHECK(Leaf->RuntimeGraphChanges[1].Value == EPCGChangeType::Structural);
	}
}
