// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGNormalToDensity.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"

namespace PCGNormalToDensityGPUTestHelpers
{
	// Points with a spread of orientations so the per-point Z axis (the "normal") dots with the target direction across the full [0,1] density range.
	static const TArray<FQuat> InputRotations = {
		FQuat::Identity,
		FQuat(FVector::XAxisVector, FMath::DegreesToRadians(45.0)),
		FQuat(FVector::XAxisVector, FMath::DegreesToRadians(90.0)),
		FQuat(FVector::YAxisVector, FMath::DegreesToRadians(30.0)),
		FQuat(FVector::YAxisVector, FMath::DegreesToRadians(135.0)),
	};

	UPCGNode* AddRotatedPointsNode(UPCGGraph* Graph)
	{
		UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
		UPCGNode* CreateNode = Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
		CreatePointsSettings->PointsToCreate.Empty();
		for (const FQuat& Rotation : InputRotations)
		{
			FPCGPoint& Point = CreatePointsSettings->PointsToCreate.AddDefaulted_GetRef();
			Point.Transform.SetRotation(Rotation);
		}
		CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;
		return CreateNode;
	}
}

/**
 * GPU test: NormalToDensity (Set mode) produces the same density on GPU as on CPU.
 *
 *   CreatePoints (varied rotations) -> NormalToDensity (Set, Offset, Strength) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGNormalToDensityGPU_SetModeCPUParityTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.NormalToDensity.Set",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGNormalToDensityGPU_SetModeCPUParityTest::RunTest(const FString& Parameters)
{
	using namespace PCGNormalToDensityGPUTestHelpers;

	return PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[](UPCGGraph* Graph, UWorld* /*World*/) -> PCGGPUTestCommon::FParityBuildResult
		{
			UPCGNode* CreateNode = AddRotatedPointsNode(Graph);

			UPCGNormalToDensitySettings* N2DSettings = nullptr;
			UPCGNode* N2DNode = Graph->AddNodeOfType<UPCGNormalToDensitySettings>(N2DSettings);
			N2DSettings->Normal = FVector::UpVector;
			N2DSettings->Offset = 0.1;
			N2DSettings->Strength = 2.0;
			N2DSettings->DensityMode = PCGNormalToDensityMode::Set;

			UPCGGatherSettings* GatherSettings = nullptr;
			UPCGNode* GatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

			Graph->AddEdge(CreateNode, PCGPinConstants::DefaultOutputLabel, N2DNode, PCGPinConstants::DefaultInputLabel);
			Graph->AddEdge(N2DNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

			return { GatherNode, { N2DSettings } };
		},
		[](FAutomationTestBase* Test, const FPCGDataCollection& CPUOutput, const FPCGDataCollection& GPUOutput) -> bool
		{
			return PCGTestsCommon::ComparePointDataCollections(Test, CPUOutput, GPUOutput);
		});
}

/** GPU test: NormalToDensity (Maximum mode) produces the same density on GPU as on CPU. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGNormalToDensityGPU_MaximumModeCPUParityTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.NormalToDensity.Maximum",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGNormalToDensityGPU_MaximumModeCPUParityTest::RunTest(const FString& Parameters)
{
	using namespace PCGNormalToDensityGPUTestHelpers;

	return PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[](UPCGGraph* Graph, UWorld* /*World*/) -> PCGGPUTestCommon::FParityBuildResult
		{
			UPCGNode* CreateNode = AddRotatedPointsNode(Graph);

			UPCGNormalToDensitySettings* N2DSettings = nullptr;
			UPCGNode* N2DNode = Graph->AddNodeOfType<UPCGNormalToDensitySettings>(N2DSettings);
			N2DSettings->Normal = FVector::UpVector;
			N2DSettings->Offset = 0.0;
			N2DSettings->Strength = 1.0;
			N2DSettings->DensityMode = PCGNormalToDensityMode::Maximum;

			UPCGGatherSettings* GatherSettings = nullptr;
			UPCGNode* GatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

			Graph->AddEdge(CreateNode, PCGPinConstants::DefaultOutputLabel, N2DNode, PCGPinConstants::DefaultInputLabel);
			Graph->AddEdge(N2DNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

			return { GatherNode, { N2DSettings } };
		},
		[](FAutomationTestBase* Test, const FPCGDataCollection& CPUOutput, const FPCGDataCollection& GPUOutput) -> bool
		{
			return PCGTestsCommon::ComparePointDataCollections(Test, CPUOutput, GPUOutput);
		});
}

#endif // WITH_EDITOR
