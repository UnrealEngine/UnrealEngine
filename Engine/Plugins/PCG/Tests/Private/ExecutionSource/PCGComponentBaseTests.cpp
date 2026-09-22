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
//
// Retained output:
//  - RetainedOutput::Steal:     transient data is taken over in place, flattened and re-outered, then released to transient on clear
//  - RetainedOutput::Duplicate: data used multiple times or owned elsewhere is duplicated (reason axis)
// =============================================================================

#include "TestHarness.h"

#include <catch2/generators/catch_generators.hpp>

#include "PCGCommon.h"
#include "PCGComponentBase.h"
#include "PCGContext.h"
#include "PCGManagedResource.h"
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

	int32 CountManagedResources() const
	{
		int32 Count = 0;
		Leaf->ForEachConstManagedResource([&Count](const UPCGManagedResource*) { ++Count; });
		return Count;
	}

	template <typename T>
	const T* FindManagedResource() const
	{
		const T* Found = nullptr;
		Leaf->ForEachConstManagedResource([&Found](const UPCGManagedResource* Resource)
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
	REQUIRE(CountManagedResources() == 0);

	SECTION("Actors are tagged and wrapped in one resource owned by the component")
	{
		AActor* GeneratedActor = NewObject<AActor>();

		{
			PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
			Leaf->AddActorsToManagedResources({ GeneratedActor, nullptr, GeneratedActor });
			ExpectNoErrorsOrWarnings(LogCapture);
		}

		CHECK(GeneratedActor->Tags.Contains(PCGHelpers::DefaultPCGActorTag));
		REQUIRE(CountManagedResources() == 1);

		const UPCGManagedActors* ActorsResource = FindManagedResource<UPCGManagedActors>();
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
		CHECK(CountManagedResources() == 1);

		const UPCGManagedComponentList* ComponentList = FindManagedResource<UPCGManagedComponentList>();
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
