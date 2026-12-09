// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "PCGPoint.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCullPointsOutsideActorBounds.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"

/**
 * GPU tests: CullPointsOutsideActorBounds produces the same result on GPU as on CPU.
 *
 *   CreatePoints -> CullPointsOutsideActorBounds -> Gather
 */
namespace PCGCullPointsOutsideActorBoundsGPUTest
{
	/** Half extent of the box on the runner's actor, which is what the node culls against. */
	constexpr double ActorBoundsExtent = 2500.0;

	/** Distance either side of a bounds face that the offset points straddle. */
	constexpr double Margin = 100.0;

	FPCGGPUGraphTestRunnerConfig MakeRunnerConfig()
	{
		FPCGGPUGraphTestRunnerConfig Config;
		Config.BoundsExtent = FVector(ActorBoundsExtent);

		return Config;
	}

	PCGGPUTestCommon::FParityBuildResult BuildGraph(UPCGGraph* Graph, const TArray<FPCGPoint>& InPoints)
	{
		UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
		UPCGNode* CreateNode = Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
		CreatePointsSettings->PointsToCreate = InPoints;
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
	}

	int32 CountPoints(const FPCGDataCollection& InCollection)
	{
		int32 NumPoints = 0;

		for (const FPCGTaggedData& TaggedData : InCollection.TaggedData)
		{
			if (const UPCGBasePointData* PointData = Cast<UPCGBasePointData>(TaggedData.Data))
			{
				NumPoints += PointData->GetNumPoints();
			}
		}

		return NumPoints;
	}

	bool Validate(FAutomationTestBase* Test, const FPCGDataCollection& CPUOutput, const FPCGDataCollection& GPUOutput, int32 NumInputPoints)
	{
		const int32 NumKept = CountPoints(CPUOutput);

		bool bPassed = Test->TestTrue(TEXT("At least one point survived culling"), NumKept > 0);
		bPassed &= Test->TestTrue(TEXT("At least one point was culled"), NumKept < NumInputPoints);

		bPassed &= PCGTestsCommon::ComparePointDataCollections(Test, CPUOutput, GPUOutput);

		return bPassed;
	}

	/** A point at InPosition whose local bounds are a 100-unit cube centered on InLocalCenter rather than on the point origin. */
	FPCGPoint MakeOffsetBoundsPoint(const FVector& InPosition, const FRotator& InRotation, const FVector& InScale, const FVector& InLocalCenter)
	{
		FPCGPoint Point;
		Point.Transform = FTransform(InRotation, InPosition, InScale);
		Point.BoundsMin = InLocalCenter - FVector(50.0);
		Point.BoundsMax = InLocalCenter + FVector(50.0);

		return Point;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCullPointsOutsideActorBoundsGPU_CPUParityTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CullPointsOutsideActorBounds.Parity",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCullPointsOutsideActorBoundsGPU_CPUParityTest::RunTest(const FString& Parameters)
{
	using namespace PCGCullPointsOutsideActorBoundsGPUTest;

	// Default point bounds are centered on the point origin, so position and bounds center coincide here.
	constexpr double Inside = ActorBoundsExtent * 0.5;
	constexpr double Outside = ActorBoundsExtent * 2.0;

	const TArray<FVector> InputPositions = {
		FVector(0.0, 0.0, 0.0),
		FVector(Inside, -Inside, Inside),
		FVector(Outside, 0.0, 0.0),
		FVector(0.0, Outside, 0.0),
		FVector(-Inside, Inside, -Inside),
		FVector(0.0, 0.0, Outside),
	};

	TArray<FPCGPoint> InputPoints;
	InputPoints.Reserve(InputPositions.Num());
	for (const FVector& Position : InputPositions)
	{
		InputPoints.AddDefaulted_GetRef().Transform.SetLocation(Position);
	}

	const int32 NumInputPoints = InputPoints.Num();

	return PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[&InputPoints](UPCGGraph* Graph, UWorld* /*World*/) -> PCGGPUTestCommon::FParityBuildResult
		{
			return BuildGraph(Graph, InputPoints);
		},
		[NumInputPoints](FAutomationTestBase* Test, const FPCGDataCollection& CPUOutput, const FPCGDataCollection& GPUOutput) -> bool
		{
			return Validate(Test, CPUOutput, GPUOutput, NumInputPoints);
		},
		MakeRunnerConfig());
}

/** Validate culling when the local bounds cause the point center to be offset from the point position. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCullPointsOutsideActorBoundsGPU_OffsetBoundsParityTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CullPointsOutsideActorBounds.OffsetBoundsParity",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCullPointsOutsideActorBoundsGPU_OffsetBoundsParityTest::RunTest(const FString& Parameters)
{
	using namespace PCGCullPointsOutsideActorBoundsGPUTest;

	// Each offset moves a bounds center across the nearest bounds face, from JustInside to JustOutside or the reverse.
	constexpr double JustInside = ActorBoundsExtent - Margin;
	constexpr double JustOutside = ActorBoundsExtent + Margin;
	constexpr double CrossingOffset = 2.0 * Margin;
	constexpr double ScaleZ = 4.0;
	constexpr double ScaleY = 2.0;

	const TArray<FPCGPoint> InputPoints = {
		// Position inside, bounds center outside.
		MakeOffsetBoundsPoint(FVector(JustInside, 0.0, 0.0), FRotator::ZeroRotator, FVector::One(), FVector(CrossingOffset, 0.0, 0.0)),

		// Position outside, bounds center inside.
		MakeOffsetBoundsPoint(FVector(JustOutside, 0.0, 0.0), FRotator::ZeroRotator, FVector::One(), FVector(-CrossingOffset, 0.0, 0.0)),

		// Yaw 90 turns the local +X offset into a world +Y offset.
		MakeOffsetBoundsPoint(FVector(0.0, JustInside, 0.0), FRotator(0.0, 90.0, 0.0), FVector::One(), FVector(CrossingOffset, 0.0, 0.0)),

		// The Z scale stretches the local offset into a longer world offset.
		MakeOffsetBoundsPoint(FVector(0.0, 0.0, JustOutside - ScaleZ * CrossingOffset), FRotator::ZeroRotator, FVector(1.0, 1.0, ScaleZ), FVector(0.0, 0.0, CrossingOffset)),

		// Rotation and non-uniform scale together, bringing an outside position back to a center inside.
		MakeOffsetBoundsPoint(FVector(-JustOutside, Margin, 0.0), FRotator(0.0, 90.0, 0.0), FVector(1.0, ScaleY, 1.0), FVector(0.0, -CrossingOffset / ScaleY, 0.0)),

		// Controls: centered bounds at the origin, and a point too far out for any offset to reach back in.
		MakeOffsetBoundsPoint(FVector::ZeroVector, FRotator::ZeroRotator, FVector::One(), FVector::ZeroVector),
		MakeOffsetBoundsPoint(FVector(ActorBoundsExtent * 4.0, 0.0, 0.0), FRotator(10.0, 20.0, 30.0), FVector(2.0, 0.5, 1.5), FVector(100.0, -200.0, 300.0)),
	};

	const int32 NumInputPoints = InputPoints.Num();

	return PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[&InputPoints](UPCGGraph* Graph, UWorld* /*World*/) -> PCGGPUTestCommon::FParityBuildResult
		{
			return BuildGraph(Graph, InputPoints);
		},
		[NumInputPoints](FAutomationTestBase* Test, const FPCGDataCollection& CPUOutput, const FPCGDataCollection& GPUOutput) -> bool
		{
			return Validate(Test, CPUOutput, GPUOutput, NumInputPoints);
		},
		MakeRunnerConfig());
}

#endif // WITH_EDITOR
