// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
// PCG Blueprint Helpers Tests
//
// Tests for UPCGBlueprintHelpers (Engine/Plugins/PCG/Source/PCG/Public/Helpers/PCGBlueprintHelpers.h).
//
// Covers the component accessors of the helper library across execution source types, through the Blueprint context
// handle they take: the legacy accessors keep answering for the legacy component only, the base accessors answer for
// every PCG actor component, and the actor data is the component's self data whatever the component type.
//
// Test summary:
//
// Component accessors:
//  - ComponentAccessors:  GetComponent answers for the legacy component only, GetComponentBase for both actor components, none for other sources
//  - StaleHandle:         a handle that no longer points to a context answers null with an error
//
// Actor data:
//  - ActorData:           GetActorData is the owner actor's spatial data for both actor components, null for other sources
// =============================================================================

#include "TestHarness.h"

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGContext.h"
#include "PCGDefaultExecutionSource.h"
#include "PCGTestsCommon.h"
#include "Data/PCGSpatialData.h"
#include "Helpers/PCGBlueprintHelpers.h"
#include "Tests/PCGComponentTestCommon.h"

class FPCGBlueprintHelpersTest : public PCGTests::FPCGBaseTest, public PCGComponentTestCommon::FActorHarness
{
public:
	FPCGBlueprintHelpersTest()
		: Context(new FPCGContext())
	{
		Legacy = AddComponent<UPCGComponent>();
		Lite = AddComponent<UPCGComponentLite>();
		Standalone = NewObject<UPCGDefaultExecutionSource>();
		ContextHandle.Handle = Context->GetOrCreateHandle();
	}

	virtual ~FPCGBlueprintHelpersTest() override
	{
		FPCGContext::Release(Context);
	}

	void SetSource(IPCGGraphExecutionSource* InSource)
	{
		Context->ExecutionSource = InSource;
	}

protected:
	/** Heap allocated: the handle the helpers take owns the context it points to. */
	FPCGContext* Context = nullptr;
	FPCGBlueprintContextHandle ContextHandle;

	UPCGComponent* Legacy = nullptr;
	UPCGComponentLite* Lite = nullptr;
	UPCGDefaultExecutionSource* Standalone = nullptr;
};

TEST_CASE_METHOD(FPCGBlueprintHelpersTest, "PCG::BlueprintHelpers::ComponentAccessors", "[PCG][BlueprintHelpers][Component]")
{
	SECTION("Legacy component")
	{
		SetSource(Legacy);
		CHECK(UPCGBlueprintHelpers::GetComponentWithContext(ContextHandle) == Legacy);
		CHECK(UPCGBlueprintHelpers::GetOriginalComponentWithContext(ContextHandle) == Legacy);
		CHECK(UPCGBlueprintHelpers::GetComponentBaseWithContext(ContextHandle) == Legacy);
		CHECK(UPCGBlueprintHelpers::GetOriginalComponentBaseWithContext(ContextHandle) == Legacy);
	}

	SECTION("Lite component")
	{
		SetSource(Lite);
		// The legacy-typed accessors never hand out another component type.
		CHECK(UPCGBlueprintHelpers::GetComponentWithContext(ContextHandle) == nullptr);
		CHECK(UPCGBlueprintHelpers::GetOriginalComponentWithContext(ContextHandle) == nullptr);
		CHECK(UPCGBlueprintHelpers::GetComponentBaseWithContext(ContextHandle) == Lite);
		CHECK(UPCGBlueprintHelpers::GetOriginalComponentBaseWithContext(ContextHandle) == Lite);
	}

	SECTION("Standalone source")
	{
		SetSource(Standalone);
		CHECK(UPCGBlueprintHelpers::GetComponentWithContext(ContextHandle) == nullptr);
		CHECK(UPCGBlueprintHelpers::GetOriginalComponentWithContext(ContextHandle) == nullptr);
		CHECK(UPCGBlueprintHelpers::GetComponentBaseWithContext(ContextHandle) == nullptr);
		CHECK(UPCGBlueprintHelpers::GetOriginalComponentBaseWithContext(ContextHandle) == nullptr);
	}

	SECTION("No source")
	{
		SetSource(nullptr);
		CHECK(UPCGBlueprintHelpers::GetComponentBaseWithContext(ContextHandle) == nullptr);
		CHECK(UPCGBlueprintHelpers::GetOriginalComponentBaseWithContext(ContextHandle) == nullptr);
	}
}

TEST_CASE_METHOD(FPCGBlueprintHelpersTest, "PCG::BlueprintHelpers::StaleHandle", "[PCG][BlueprintHelpers][Component]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);

	CHECK(UPCGBlueprintHelpers::GetComponentBaseWithContext(FPCGBlueprintContextHandle()) == nullptr);
	CHECK(UPCGBlueprintHelpers::GetOriginalComponentBaseWithContext(FPCGBlueprintContextHandle()) == nullptr);
	CHECK(LogCapture.NbMessageReceived.FindRef(ELogVerbosity::Error) == 2);
}

TEST_CASE_METHOD(FPCGBlueprintHelpersTest, "PCG::BlueprintHelpers::ActorData", "[PCG][BlueprintHelpers][ActorData]")
{
	const FBox ExpectedBounds(-DefaultBoundsExtent, DefaultBoundsExtent);

	SECTION("Legacy component")
	{
		SetSource(Legacy);
		const UPCGSpatialData* ActorData = Cast<UPCGSpatialData>(UPCGBlueprintHelpers::GetActorDataWithContext(ContextHandle));
		REQUIRE(ActorData != nullptr);
		CHECK(ActorData->GetBounds().Equals(ExpectedBounds));
	}

	SECTION("Lite component")
	{
		SetSource(Lite);
		const UPCGSpatialData* ActorData = Cast<UPCGSpatialData>(UPCGBlueprintHelpers::GetActorDataWithContext(ContextHandle));
		REQUIRE(ActorData != nullptr);
		CHECK(ActorData->GetBounds().Equals(ExpectedBounds));
	}

	SECTION("Standalone source")
	{
		SetSource(Standalone);
		CHECK(UPCGBlueprintHelpers::GetActorDataWithContext(ContextHandle) == nullptr);
	}
}
