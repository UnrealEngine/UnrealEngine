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
//  - Reconstruction:            the replacing component inherits duplicated resources, deduplicated loaded preview resources, duplicated
//                               preview output, bounds and session flag; graph notifications move to it and fire exactly once
//  - Undo:                      pre-undo bounds win and dead or foreign resources brought back by the undo are dropped before the leaf reacts
//  - PreviewSave:               saving in preview mode writes the loaded content and leaves the live preview content untouched
//
// Undo, PreviewSave and the preview/callback half of Reconstruction need WITH_EDITOR; PCGTests builds without it, so they only run in an
// editor-enabled test build.
// =============================================================================

#include "TestHarness.h"

#include <catch2/generators/catch_generators.hpp>

#include "PCGCommon.h"
#include "PCGComponentBase.h"
#include "PCGContext.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "PCGParamData.h"
#include "PCGTestsCommon.h"
#include "Helpers/PCGHelpers.h"
#include "Tests/PCGComponentBaseTestLeaf.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"

class FPCGComponentBaseTest : public PCGTests::FPCGBaseTestWithBasicContext
{
public:
	FPCGComponentBaseTest()
	{
		Actor = NewObject<AActor>();
		Leaf = NewObject<UPCGComponentBaseTestLeaf>(Actor);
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

	static void ExpectNoErrorsOrWarnings(const PCGTests::FPCGTestsLogOutputDevice& LogCapture)
	{
		CHECK_FALSE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Error));
		CHECK_FALSE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Warning));
	}

protected:
	AActor* Actor = nullptr;
	UPCGComponentBaseTestLeaf* Leaf = nullptr;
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

#if WITH_EDITOR
	Leaf->bWasGeneratedThisSession = true;
	FPCGManagedResourceContainerHelper(Leaf).SetLoadedPreviewResourcesNoLock({ SourceActorsResource });
	const FPCGTaggedData SourcePreviewOutput = MakeOutputData(/*bIsUsedMultipleTimes=*/false, Leaf);
	Leaf->LoadedPreviewGeneratedGraphOutput.TaggedData.Add(SourcePreviewOutput);
#endif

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

#if WITH_EDITOR
	// A loaded preview resource that is also generated maps onto the same duplicate instead of a second copy.
	const TArray<TObjectPtr<UPCGManagedResource>>& LoadedPreviewResources = FPCGManagedResourceConstContainerHelper(Replacement).GetConstLoadedPreviewResourcesNoLock();
	REQUIRE(LoadedPreviewResources.Num() == 1);
	CHECK(LoadedPreviewResources[0].Get() == ActorsResource);

	REQUIRE(Replacement->LoadedPreviewGeneratedGraphOutput.TaggedData.Num() == 1);
	const UPCGData* PreviewOutput = Replacement->LoadedPreviewGeneratedGraphOutput.TaggedData[0].Data;
	REQUIRE(PreviewOutput != nullptr);
	CHECK(PreviewOutput != SourcePreviewOutput.Data);
	CHECK(PreviewOutput->GetOuter() == Replacement);

	CHECK(Replacement->GetExecutionState().WasGeneratedThisSession());

	// Graph notifications now reach the replacement, exactly once despite the rebinding, and no longer reach the replaced instance.
	CHECK(Graph->OnGraphChangedDelegate.IsBoundToObject(Replacement->GetGraphInstance()));
	CHECK_FALSE(Graph->OnGraphChangedDelegate.IsBoundToObject(Leaf->GetGraphInstance()));

	Replacement->NumGraphChangedNotifications = 0;
	Replacement->GetGraphInstance()->OnGraphChangedDelegate.Broadcast(Replacement->GetGraphInstance(), EPCGChangeType::Structural);
	CHECK(Replacement->NumGraphChangedNotifications == 1);
#endif
}

#if WITH_EDITOR
TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::Undo", "[PCG][ComponentBase][Lifecycle]")
{
	const FBox BoundsBeforeUndo(FVector(-5.0), FVector(5.0));
	Leaf->LastGeneratedBounds = BoundsBeforeUndo;

	Leaf->PreEditUndo();

	// Stand in for the transaction buffer restoring an older snapshot: stale bounds, plus resources that died or belong to another component.
	UPCGManagedActors* KeptResource = NewObject<UPCGManagedActors>(Leaf);
	UPCGManagedActors* ForeignResource = NewObject<UPCGManagedActors>(NewObject<UPCGComponentBaseTestLeaf>(Actor));
	UPCGManagedActors* DeadResource = NewObject<UPCGManagedActors>(Leaf);
	DeadResource->MarkAsGarbage();
	Leaf->SetManagedResources({ KeptResource, ForeignResource, DeadResource });
	Leaf->LastGeneratedBounds = FBox(FVector(-100.0), FVector(100.0));

	Leaf->PostEditUndo();

	CHECK(Leaf->LastGeneratedBounds == BoundsBeforeUndo);
	CHECK(Leaf->BoundsAtRefreshAfterUndo == BoundsBeforeUndo);
	CHECK(CountManagedResources(Leaf) == 1);
	CHECK(FindManagedResource<UPCGManagedActors>(Leaf) == KeptResource);
}

TEST_CASE_METHOD(FPCGComponentBaseTest, "PCG::ComponentBase::PreviewSave", "[PCG][ComponentBase][Lifecycle]")
{
	// Loaded content: one resource and one output. Preview generation added a second resource and replaced the output.
	UPCGManagedActors* PersistentResource = NewObject<UPCGManagedActors>(Leaf);
	UPCGManagedActors* PreviewResource = NewObject<UPCGManagedActors>(Leaf);
	Leaf->AddToManagedResources(PersistentResource);
	Leaf->AddToManagedResources(PreviewResource);
	FPCGManagedResourceContainerHelper(Leaf).SetLoadedPreviewResourcesNoLock({ PersistentResource });

	const FPCGTaggedData PersistentOutput = MakeOutputData(/*bIsUsedMultipleTimes=*/false, Leaf);
	const FPCGTaggedData PreviewOutput = MakeOutputData(/*bIsUsedMultipleTimes=*/false, Leaf);
	Leaf->LoadedPreviewGeneratedGraphOutput.TaggedData.Add(PersistentOutput);
	Leaf->GetMutableGeneratedGraphOutput().TaggedData.Add(PreviewOutput);
	Leaf->bIsInPreviewMode = true;

	TArray<uint8> Bytes;
	FObjectWriter Writer(Leaf, Bytes);

	// The live component keeps its preview content.
	CHECK(CountManagedResources(Leaf) == 2);
	REQUIRE(Leaf->GetGeneratedGraphOutput().TaggedData.Num() == 1);
	CHECK(Leaf->GetGeneratedGraphOutput().TaggedData[0].Data == PreviewOutput.Data);

	// What was written is the loaded content.
	UPCGComponentBaseTestLeaf* Loaded = NewObject<UPCGComponentBaseTestLeaf>(Actor);
	FObjectReader Reader(Loaded, Bytes);

	CHECK(CountManagedResources(Loaded) == 1);
	CHECK(FindManagedResource<UPCGManagedActors>(Loaded) == PersistentResource);
	REQUIRE(Loaded->GetGeneratedGraphOutput().TaggedData.Num() == 1);
	CHECK(Loaded->GetGeneratedGraphOutput().TaggedData[0].Data == PersistentOutput.Data);
}
#endif // WITH_EDITOR
