// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCullPointsOutsideActorBounds.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"

/**
 * GPU test: CullPointsOutsideActorBounds produces the same result on GPU as on CPU.
 *
 *   CreatePoints (points spanning inside and outside the actor bounds) -> CullPointsOutsideActorBounds -> Gather
 *
 * The test runner's actor has a 2500-unit half-extent box, so points beyond that on any axis are culled.
 * Input positions are chosen so some survive and some are removed. Both runs cull against the same actor
 * bounds, so a CPU/GPU parity check validates the GPU kernel without hardcoding the exact bounds. Ordered
 * mode keeps the surviving points in input order so the collections line up element-for-element.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCullPointsOutsideActorBoundsGPU_CPUParityTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CullPointsOutsideActorBounds.Parity",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCullPointsOutsideActorBoundsGPU_CPUParityTest::RunTest(const FString& Parameters)
{
	// Half the points sit well inside the 2500-unit bounds, half well outside.
	static const TArray<FVector> InputPositions = {
		FVector(    0.0,     0.0,    0.0),
		FVector( 1000.0,  -500.0,  200.0),
		FVector(10000.0,     0.0,    0.0),
		FVector(    0.0, 50000.0,    0.0),
		FVector( -800.0,   800.0, -400.0),
		FVector(    0.0,     0.0, 99999.0),
	};

	return PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[](UPCGGraph* Graph, UWorld* /*World*/) -> PCGGPUTestCommon::FParityBuildResult
		{
			UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
			UPCGNode* CreateNode = Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
			CreatePointsSettings->PointsToCreate.Empty();
			for (const FVector& Position : InputPositions)
			{
				FPCGPoint& Point = CreatePointsSettings->PointsToCreate.AddDefaulted_GetRef();
				Point.Transform.SetLocation(Position);
			}
			CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;

			UPCGCullPointsOutsideActorBoundsSettings* CullSettings = nullptr;
			UPCGNode* CullNode = Graph->AddNodeOfType<UPCGCullPointsOutsideActorBoundsSettings>(CullSettings);
			CullSettings->Mode = EPCGCullPointsMode::Ordered;
			CullSettings->BoundsExpansion = 0.0f;

			UPCGGatherSettings* GatherSettings = nullptr;
			UPCGNode* GatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

			Graph->AddEdge(CreateNode, PCGPinConstants::DefaultOutputLabel, CullNode, PCGPinConstants::DefaultInputLabel);
			Graph->AddEdge(CullNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

			return { GatherNode, { CullSettings } };
		},
		[](FAutomationTestBase* Test, const FPCGDataCollection& CPUOutput, const FPCGDataCollection& GPUOutput) -> bool
		{
			return PCGTestsCommon::ComparePointDataCollections(Test, CPUOutput, GPUOutput);
		});
}

#endif // WITH_EDITOR
