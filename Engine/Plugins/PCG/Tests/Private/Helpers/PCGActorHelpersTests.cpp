// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
// PCG Actor Helpers Tests
//
// Tests for UPCGActorHelpers (Engine/Plugins/PCG/Source/PCG/Public/Helpers/PCGActorHelpers.h).
//
// Covers the execution source discovery on actors: every PCG actor component on the selected actor is an execution
// source, legacy or Lite alike.
//
// Test summary:
//
// Discovery:
//  - ExecutionSourcesFromSelectionKey:  the Self and Original selections return every PCG component of the actor, nothing for other objects
// =============================================================================

#include "TestHarness.h"

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGTestsCommon.h"
#include "ChangeTracking/PCGChangeTrackingRegistry.h"
#include "Elements/PCGActorSelector.h"
#include "Helpers/PCGActorHelpers.h"
#include "Tests/PCGComponentTestCommon.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"

class FPCGActorHelpersTest : public PCGTests::FPCGBaseTest, public PCGComponentTestCommon::FActorHarness
{
public:
	FPCGActorHelpersTest()
	{
		Legacy = AddComponent<UPCGComponent>();
		Lite = AddComponent<UPCGComponentLite>();
	}

	static TArray<IPCGGraphExecutionSource*> FindSources(const UObject* InObject, EPCGActorFilter InFilter)
	{
		const FPCGSelectionKey Key = FPCGSelectionKey::CreateFromObjectPtr(InObject);
		return UPCGActorHelpers::GetExecutionSourcesFromSelectionKey(FPCGGetExecutionSourcesFromSelectionKeyParams(Key, InFilter));
	}

protected:
	UPCGComponent* Legacy = nullptr;
	UPCGComponentLite* Lite = nullptr;
};

TEST_CASE_METHOD(FPCGActorHelpersTest, "PCG::ActorHelpers::ExecutionSourcesFromSelectionKey", "[PCG][ActorHelpers][Discovery]")
{
	SECTION("Self")
	{
		const TArray<IPCGGraphExecutionSource*> Sources = FindSources(Actor, EPCGActorFilter::Self);
		REQUIRE(Sources.Num() == 2);
		CHECK(Sources.Contains(Legacy));
		CHECK(Sources.Contains(Lite));
	}

	SECTION("Original")
	{
		const TArray<IPCGGraphExecutionSource*> Sources = FindSources(Actor, EPCGActorFilter::Original);
		REQUIRE(Sources.Num() == 2);
		CHECK(Sources.Contains(Legacy));
		CHECK(Sources.Contains(Lite));
	}

	SECTION("Actor without PCG components")
	{
		AActor* OtherActor = NewObject<AActor>();
		OtherActor->AddOwnedComponent(NewObject<USceneComponent>(OtherActor));
		CHECK(FindSources(OtherActor, EPCGActorFilter::Self).IsEmpty());
	}

	SECTION("Not an actor")
	{
		CHECK(FindSources(Lite, EPCGActorFilter::Self).IsEmpty());
	}
}
