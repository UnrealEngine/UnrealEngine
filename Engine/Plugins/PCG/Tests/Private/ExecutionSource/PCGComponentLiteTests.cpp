// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
// PCG Component Lite Tests
//
// Tests for UPCGComponentLite (Engine/Plugins/PCG/Source/PCG/Public/PCGComponentLite.h).
//
// Covers what the Lite component adds on top of UPCGComponentBase that does not need the editor: the owner-actor
// queries of its execution state and the refusal to generate outside of the editor. The shared mechanics are
// covered by the ComponentBase tests, the editor behaviour by the Plugins.PCG.ComponentLite automation tests.
//
// Test summary:
//
// Queries:
//  - OwnerQueries:               target, original source, debug and log names, bounds, local bounds and self data all describe the owner actor
//
// Graph:
//  - GraphAssignment:            SetGraphInterface assigns and clears the graph without touching the graph asset
//
// Execution:
//  - NoGenerationOutsideEditor:  without the editor, generation is unsupported and every request is refused quietly
//
// Editing mode:
//  - EditingMode:                both editing modes are recorded and the execution state reports the preview one
// =============================================================================

#include "TestHarness.h"

#include "PCGCommon.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGTestsCommon.h"
#include "Data/PCGSpatialData.h"

#include "Components/BoxComponent.h"
#include "GameFramework/Actor.h"

class FPCGComponentLiteTest : public PCGTests::FPCGBaseTestWithBasicContext
{
public:
	inline static const FVector BoxExtent = FVector(100.0);

	FPCGComponentLiteTest()
	{
		Actor = NewObject<AActor>();

		UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
		Box->SetBoxExtent(BoxExtent);
		Actor->AddOwnedComponent(Box);
		Actor->SetRootComponent(Box);
		// Never registered: the bounds the actor reports have to be computed by hand.
		Box->UpdateBounds();

		Lite = NewObject<UPCGComponentLite>(Actor);
	}

	FPCGTaskId Generate(bool bForce = false)
	{
		IPCGGraphExecutionState::FGenerateParams Params;
		Params.bEvenIfAlreadyGenerated = bForce;
		return Lite->GetExecutionState().Generate(Params);
	}

	FPCGTaskId Cleanup()
	{
		return Lite->GetExecutionState().Cleanup(IPCGGraphExecutionState::FCleanupParams());
	}

	static void ExpectNoErrorsOrWarnings(const PCGTests::FPCGTestsLogOutputDevice& LogCapture)
	{
		CHECK_FALSE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Error));
		CHECK_FALSE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Warning));
	}

protected:
	AActor* Actor = nullptr;
	UPCGComponentLite* Lite = nullptr;
};

TEST_CASE_METHOD(FPCGComponentLiteTest, "PCG::ComponentLite::OwnerQueries", "[PCG][ComponentLite][Queries]")
{
	const IPCGGraphExecutionState& State = Lite->GetExecutionState();
	const FBox ExpectedBounds(-BoxExtent, BoxExtent);
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	CHECK(State.GetTarget() == Actor);
	CHECK(State.GetOriginalSource() == Lite);
	CHECK(State.GetDebugName() == Actor->GetName());
	CHECK(PCGLog::GetExecutionSourceName(Lite) == Actor->GetName());
	CHECK(State.GetBounds().Equals(ExpectedBounds));
	CHECK(State.GetLocalSpaceBounds().Equals(ExpectedBounds));

	// Self data is the owner's spatial data, built on demand rather than cached on the component.
	const UPCGSpatialData* SelfData = Cast<UPCGSpatialData>(State.GetSelfData());
	REQUIRE(SelfData != nullptr);
	CHECK(SelfData->GetBounds().Equals(ExpectedBounds));

	ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGComponentLiteTest, "PCG::ComponentLite::GraphAssignment", "[PCG][ComponentLite][Graph]")
{
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	const bool bHadDefaultConstructedInputs = Graph->HasDefaultConstructedInputs();

	Lite->SetGraphInterface(Graph);
	CHECK(Lite->GetGraph() == Graph);
	CHECK(Lite->GetGraphInstance()->GetGraph() == Graph);
	CHECK(Graph->HasDefaultConstructedInputs() == bHadDefaultConstructedInputs);

	Lite->SetGraphInterface(nullptr);
	CHECK(Lite->GetGraph() == nullptr);
}

TEST_CASE_METHOD(FPCGComponentLiteTest, "PCG::ComponentLite::NoGenerationOutsideEditor", "[PCG][ComponentLite][Execution]")
{
	Lite->SetGraphInterface(NewObject<UPCGGraph>());
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);

	// PCGTests runs without the editor: the policy refuses before anything is looked up, forced or not.
	CHECK_FALSE(Lite->IsGenerationSupported());
	CHECK(Generate() == InvalidPCGTaskId);
	CHECK(Generate(/*bForce=*/true) == InvalidPCGTaskId);
	CHECK(Cleanup() == InvalidPCGTaskId);

	CHECK_FALSE(Lite->IsGenerating());
	CHECK_FALSE(Lite->IsCleaningUp());
	CHECK_FALSE(Lite->GetExecutionState().IsGenerated());
	ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(FPCGComponentLiteTest, "PCG::ComponentLite::EditingMode", "[PCG][ComponentLite][EditingMode]")
{
	CHECK(Lite->GetEditingMode() == EPCGEditorDirtyMode::Normal);
	CHECK_FALSE(Lite->IsInPreviewMode());
	CHECK_FALSE(Lite->GetExecutionState().IsInPreviewMode());

	Lite->SetEditingMode(EPCGEditorDirtyMode::Preview, EPCGEditorDirtyMode::LoadAsPreview);
	CHECK(Lite->GetEditingMode() == EPCGEditorDirtyMode::Preview);
	CHECK(Lite->GetSerializedEditingMode() == EPCGEditorDirtyMode::LoadAsPreview);
	CHECK(Lite->IsInPreviewMode());
	CHECK(Lite->GetExecutionState().IsInPreviewMode());
}
