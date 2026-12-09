// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
// PCG Managed Actors Tests
//
// Tests for UPCGManagedActors (Engine/Plugins/PCG/Source/PCG/Public/PCGManagedResource.h).
//
// Releasing a managed actors resource cleans up the PCG components of the generated actors recursively, through their
// execution state, so that nested legacy and Lite components release their own content before their actor goes away.
//
// Test summary:
//
// Release:
//  - HardReleaseCleansNestedComponents:            nested legacy and Lite components lose their resources, the actors are queued for deletion
//  - SoftReleaseKeepsNestedComponents:             a resettable resource only marks its actors for cleanup, the nested components are untouched
//  - SoftReleaseWithoutResetKeepsNestedForReuse:   without reset support the actors go, the nested resources stay marked unused for reuse
// =============================================================================

#include "TestHarness.h"

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGManagedResource.h"
#include "PCGManagedActors.h"
#include "PCGTestsCommon.h"
#include "Helpers/PCGHelpers.h"
#include "Tests/PCGComponentTestCommon.h"

#include "GameFramework/Actor.h"

class FPCGManagedActorsTest : public PCGTests::FPCGBaseTest
{
public:
	FPCGManagedActorsTest()
	{
		Parent = ParentHarness.AddComponent<UPCGComponentLite>();
		ManagedActors = NewObject<UPCGManagedActors>(Parent);
		Parent->AddToManagedResources(ManagedActors);

		NestedLite = AddGeneratedActorWithNestedComponent<UPCGComponentLite>(LiteHarness);
		NestedLegacy = AddGeneratedActorWithNestedComponent<UPCGComponent>(LegacyHarness);
	}

	/** Records the harness actor as generated, with a PCG component holding one resource of its own. */
	template <typename ComponentType>
	ComponentType* AddGeneratedActorWithNestedComponent(PCGComponentTestCommon::FActorHarness& InHarness)
	{
		ComponentType* Component = InHarness.AddComponent<ComponentType>();
		Component->AddToManagedResources(NewObject<UPCGManagedActors>(Component));
		ManagedActors->GetMutableGeneratedActors().Add(InHarness.Actor);
		return Component;
	}

	static bool IsNestedResourceMarkedUnused(UPCGComponentBase* InComponent)
	{
		const UPCGManagedResource* Resource = PCGComponentTestCommon::FindManagedResource<UPCGManagedActors>(InComponent);
		return Resource && Resource->IsMarkedUnused();
	}

	PCGComponentTestCommon::FActorHarness ParentHarness;
	PCGComponentTestCommon::FActorHarness LiteHarness;
	PCGComponentTestCommon::FActorHarness LegacyHarness;

	UPCGComponentLite* Parent = nullptr;
	UPCGManagedActors* ManagedActors = nullptr;
	UPCGComponentLite* NestedLite = nullptr;
	UPCGComponent* NestedLegacy = nullptr;
};

TEST_CASE_METHOD(FPCGManagedActorsTest, "PCG::ManagedActors::HardReleaseCleansNestedComponents", "[PCG][ManagedResource][ManagedActors]")
{
	using namespace PCGComponentTestCommon;
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
	REQUIRE(CountManagedResources(NestedLite) == 1);
	REQUIRE(CountManagedResources(NestedLegacy) == 1);

	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	CHECK(ManagedActors->Release(/*bHardRelease=*/true, ActorsToDelete));

	CHECK(ActorsToDelete.Num() == 2);
	CHECK(ActorsToDelete.Contains(LiteHarness.Actor));
	CHECK(ActorsToDelete.Contains(LegacyHarness.Actor));
	CHECK(ManagedActors->GetConstGeneratedActors().IsEmpty());
	CHECK(CountManagedResources(NestedLite) == 0);
	CHECK(CountManagedResources(NestedLegacy) == 0);
	PCGTests::ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGManagedActorsTest, "PCG::ManagedActors::SoftReleaseKeepsNestedComponents", "[PCG][ManagedResource][ManagedActors]")
{
	using namespace PCGComponentTestCommon;
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	CHECK_FALSE(ManagedActors->Release(/*bHardRelease=*/false, ActorsToDelete));

	CHECK(ActorsToDelete.IsEmpty());
	CHECK(ManagedActors->GetConstGeneratedActors().Num() == 2);
	CHECK(LiteHarness.Actor->Tags.Contains(PCGHelpers::MarkedForCleanupPCGTag));
	CHECK(LegacyHarness.Actor->Tags.Contains(PCGHelpers::MarkedForCleanupPCGTag));
	CHECK(CountManagedResources(NestedLite) == 1);
	CHECK(CountManagedResources(NestedLegacy) == 1);
	CHECK_FALSE(IsNestedResourceMarkedUnused(NestedLite));
	CHECK_FALSE(IsNestedResourceMarkedUnused(NestedLegacy));
	PCGTests::ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGManagedActorsTest, "PCG::ManagedActors::SoftReleaseWithoutResetKeepsNestedForReuse", "[PCG][ManagedResource][ManagedActors]")
{
	using namespace PCGComponentTestCommon;
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
	ManagedActors->bSupportsReset = false;

	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	CHECK(ManagedActors->Release(/*bHardRelease=*/false, ActorsToDelete));

	// The actors are deleted, but the nested components were cleaned up softly: their resources wait for reuse.
	CHECK(ActorsToDelete.Num() == 2);
	CHECK(ManagedActors->GetConstGeneratedActors().IsEmpty());
	CHECK(CountManagedResources(NestedLite) == 1);
	CHECK(CountManagedResources(NestedLegacy) == 1);
	CHECK(IsNestedResourceMarkedUnused(NestedLite));
	CHECK(IsNestedResourceMarkedUnused(NestedLegacy));
	PCGTests::ExpectNoErrorsOrWarnings(LogCapture);
}
