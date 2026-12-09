// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "PCGInputOutputSettings.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSubgraph.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGGetLoopIndex.h"
#include "Elements/PCGLoopElement.h"
#include "Templates/Casts.h"
#include "UObject/SoftObjectPath.h"

/**
 * GPU test: a static subgraph containing GPU kernels.
 *
 *   Subgraph: Input -> HLSL (X += 100) -> HLSL (Y += 200) -> HLSL (Z += 300) -> Output
 *   Main:     CreatePoints -> Subgraph -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSubgraphGPU_StaticTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.Subgraph.StaticGPU",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSubgraphGPU_StaticTest::RunTest(const FString& Parameters)
{
	const TArray<FVector> InputPositions = {
		FVector(  0.0,   0.0,   0.0),
		FVector(100.0, 200.0, 300.0),
		FVector(-50.0,  75.0, 250.0),
		FVector( 10.0, -30.0, -80.0),
	};

	FPCGGPUGraphTestRunner Runner;

	UPCGGraph* SubGraph = NewObject<UPCGGraph>(Runner.Graph);
	SubGraph->SetFlags(RF_Transient);
	UPCGNode* SubInputNode = SubGraph->GetInputNode();
	UPCGNode* SubOutputNode = SubGraph->GetOutputNode();

	const FName PointInputPinLabel = CastChecked<UPCGGraphInputOutputSettings>(SubInputNode->GetSettings())->AddPin(FPCGPinProperties("Points", EPCGDataType::Point)).Label;
	SubInputNode->UpdateAfterSettingsChangeDuringCreation();

	UPCGCustomHLSLSettings* HLSLSettingsX = nullptr;
	UPCGNode* HLSLNodeX = SubGraph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettingsX);
	HLSLSettingsX->SetKernelType(EPCGKernelType::PointProcessor);
	HLSLSettingsX->SetSourceText(TEXT(
		"float3 Pos = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"Pos.x += 100.0f;\n"
		"Out_SetPosition(Out_DataIndex, ElementIndex, Pos);\n"));

	UPCGCustomHLSLSettings* HLSLSettingsY = nullptr;
	UPCGNode* HLSLNodeY = SubGraph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettingsY);
	HLSLSettingsY->SetKernelType(EPCGKernelType::PointProcessor);
	HLSLSettingsY->SetSourceText(TEXT(
		"float3 Pos = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"Pos.y += 200.0f;\n"
		"Out_SetPosition(Out_DataIndex, ElementIndex, Pos);\n"));

	UPCGCustomHLSLSettings* HLSLSettingsZ = nullptr;
	UPCGNode* HLSLNodeZ = SubGraph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettingsZ);
	HLSLSettingsZ->SetKernelType(EPCGKernelType::PointProcessor);
	HLSLSettingsZ->SetSourceText(TEXT(
		"float3 Pos = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"Pos.z += 300.0f;\n"
		"Out_SetPosition(Out_DataIndex, ElementIndex, Pos);\n"));

	UTEST_TRUE_EXPR(SubGraph->AddEdge(SubInputNode, PointInputPinLabel, HLSLNodeX, PCGPinConstants::DefaultInputLabel) != nullptr);
	UTEST_TRUE_EXPR(SubGraph->AddEdge(HLSLNodeX, PCGPinConstants::DefaultOutputLabel, HLSLNodeY, PCGPinConstants::DefaultInputLabel) != nullptr);
	UTEST_TRUE_EXPR(SubGraph->AddEdge(HLSLNodeY, PCGPinConstants::DefaultOutputLabel, HLSLNodeZ, PCGPinConstants::DefaultInputLabel) != nullptr);
	UTEST_TRUE_EXPR(SubGraph->AddEdge(HLSLNodeZ, PCGPinConstants::DefaultOutputLabel, SubOutputNode, PCGPinConstants::DefaultOutputLabel) != nullptr);

	TArray<FTransform> InputTransforms;
	InputTransforms.Reserve(InputPositions.Num());
	for (const FVector& Position : InputPositions)
	{
		InputTransforms.Emplace(Position);
	}
	UPCGNode* CreatePointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, InputTransforms);

	UPCGSubgraphSettings* SubgraphSettings = nullptr;
	UPCGNode* SubgraphNode = Runner.Graph->AddNodeOfType<UPCGSubgraphSettings>(SubgraphSettings);
	SubgraphSettings->SetSubgraph(SubGraph);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	UTEST_TRUE_EXPR(Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, SubgraphNode, PointInputPinLabel) != nullptr);
	UTEST_TRUE_EXPR(Runner.Graph->AddEdge(SubgraphNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel) != nullptr);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}
		bool bPassed = TestEqual(TEXT("Output point count matches input"), OutPoints->GetNumPoints(), InputPositions.Num());
		if (OutPoints->GetNumPoints() == InputPositions.Num())
		{
			const FConstPCGPointValueRanges Ranges(OutPoints);
			for (int32 i = 0; i < InputPositions.Num(); ++i)
			{
				const FVector Expected = InputPositions[i] + FVector(100.0, 200.0, 300.0);
				const FVector Actual = Ranges.TransformRange[i].GetLocation();
				bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] X"), i), Actual.X, Expected.X, 0.1);
				bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Y"), i), Actual.Y, Expected.Y, 0.1);
				bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Z"), i), Actual.Z, Expected.Z, 0.1);
			}
		}
		return bPassed;
	});
}

/**
 * GPU test: a dynamic subgraph.
 *
 *   Main: CreatePoints -> Subgraph (GPU body: X += 100) -> Gather
 *                              ^ CreateAttributeSet connected to the SubgraphOverride pin
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSubgraphGPU_DynamicTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.Subgraph.DynamicGPU",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSubgraphGPU_DynamicTest::RunTest(const FString& Parameters)
{
	const TArray<FVector> InputPositions = {
		FVector(  0.0,   0.0,   0.0),
		FVector(100.0, 200.0, 300.0),
		FVector(-50.0,  75.0, 250.0),
	};

	FPCGGPUGraphTestRunner Runner;

	// GPU subgraph body, set statically as the SubgraphInstance.
	UPCGGraph* SubGraph = NewObject<UPCGGraph>(Runner.Graph);
	SubGraph->SetFlags(RF_Transient);
	UPCGNode* SubInputNode = SubGraph->GetInputNode();
	UPCGNode* SubOutputNode = SubGraph->GetOutputNode();

	const FName PointInputPinLabel = CastChecked<UPCGGraphInputOutputSettings>(SubInputNode->GetSettings())->AddPin(FPCGPinProperties("Points", EPCGDataType::Point)).Label;
	SubInputNode->UpdateAfterSettingsChangeDuringCreation();

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = SubGraph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);
	HLSLSettings->SetSourceText(TEXT(
		"float3 Pos = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"Pos.x += 100.0f;\n"
		"Out_SetPosition(Out_DataIndex, ElementIndex, Pos);\n"));
	UTEST_TRUE_EXPR(SubGraph->AddEdge(SubInputNode, PointInputPinLabel, HLSLNode, PCGPinConstants::DefaultInputLabel) != nullptr);
	UTEST_TRUE_EXPR(SubGraph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, SubOutputNode, PCGPinConstants::DefaultOutputLabel) != nullptr);

	TArray<FTransform> InputTransforms;
	InputTransforms.Reserve(InputPositions.Num());
	for (const FVector& Position : InputPositions)
	{
		InputTransforms.Emplace(Position);
	}
	UPCGNode* CreatePointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, InputTransforms);

	UPCGSubgraphSettings* SubgraphSettings = nullptr;
	UPCGNode* SubgraphNode = Runner.Graph->AddNodeOfType<UPCGSubgraphSettings>(SubgraphSettings);
	SubgraphSettings->SetSubgraph(SubGraph);

	UPCGNode* OverridePinFeedNode = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName(TEXT("OverridePath")), FSoftObjectPath());

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	UTEST_TRUE_EXPR(Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, SubgraphNode, PointInputPinLabel) != nullptr);
	UTEST_TRUE_EXPR(Runner.Graph->AddEdge(OverridePinFeedNode, PCGPinConstants::DefaultOutputLabel, SubgraphNode, GET_MEMBER_NAME_CHECKED(UPCGSubgraphSettings, SubgraphOverride)) != nullptr);
	UTEST_TRUE_EXPR(Runner.Graph->AddEdge(SubgraphNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel) != nullptr);

	TestTrue(TEXT("Subgraph reports dynamic when the override pin is connected"), SubgraphSettings->IsDynamicGraph());

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}
		bool bPassed = TestEqual(TEXT("Output point count matches input"), OutPoints->GetNumPoints(), InputPositions.Num());
		if (OutPoints->GetNumPoints() == InputPositions.Num())
		{
			const FConstPCGPointValueRanges Ranges(OutPoints);
			for (int32 i = 0; i < InputPositions.Num(); ++i)
			{
				const FVector Expected = InputPositions[i] + FVector(100.0, 0.0, 0.0);
				const FVector Actual = Ranges.TransformRange[i].GetLocation();
				bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] X"), i), Actual.X, Expected.X, 0.1);
				bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Y"), i), Actual.Y, Expected.Y, 0.1);
				bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Z"), i), Actual.Z, Expected.Z, 0.1);
			}
		}
		return bPassed;
	});
}

/**
 * GPU test: a Loop runs a GPU body once per iteration, driven by the loop index.
 *
 *   Loop body: Input ----------------------+
 *              GetLoopIndex -> (LoopIndex)  +--> CustomHLSL (X += 100 * LoopIndex) -> Output
 *   Main:      CreatePoints x3 (one data item each) -> Loop(body) -> Gather
 *
 * A Loop (UPCGLoopSettings) executes its subgraph body once per input data item. Each iteration's GPU kernel
 * reads the current iteration index from a GetLoopIndex node and offsets its point by 100 * index.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSubgraphGPU_LoopTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.Subgraph.LoopGPU",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSubgraphGPU_LoopTest::RunTest(const FString& Parameters)
{
	const FName LoopIndexPinLabel(TEXT("LoopIndex"));
	constexpr int32 NumIterations = 3;

	FPCGGPUGraphTestRunner Runner;

	// Loop body subgraph: a GPU kernel that offsets X by 100 * LoopIndex, where LoopIndex comes from a
	// GetLoopIndex node wired into a dedicated input pin.
	UPCGGraph* BodyGraph = NewObject<UPCGGraph>(Runner.Graph);
	BodyGraph->SetFlags(RF_Transient);
	UPCGNode* BodyInputNode = BodyGraph->GetInputNode();
	UPCGNode* BodyOutputNode = BodyGraph->GetOutputNode();

	FPCGPinProperties PointInputPinProperties("Points", EPCGDataType::Point);
	PointInputPinProperties.Usage = EPCGPinUsage::Loop;
	const FName PointInputPinLabel = CastChecked<UPCGGraphInputOutputSettings>(BodyInputNode->GetSettings())->AddPin(PointInputPinProperties).Label;
	BodyInputNode->UpdateAfterSettingsChangeDuringCreation();

	UPCGGetLoopIndexSettings* GetLoopIndexSettings = nullptr;
	UPCGNode* GetLoopIndexNode = BodyGraph->AddNodeOfType<UPCGGetLoopIndexSettings>(GetLoopIndexSettings);

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = BodyGraph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);
	// Second input pin (Param) carries the loop index attribute set. Added after SetKernelType.
	HLSLSettings->InputPins.Emplace(LoopIndexPinLabel, EPCGDataType::Param);
	HLSLSettings->SetSourceText(
		TEXT("float3 Pos = In_GetPosition(In_DataIndex, ElementIndex);\n")
		TEXT("int Idx = LoopIndex_GetInt(0, 0, 'LoopIndex');\n")
		TEXT("Pos.x += 100.0f * (float)Idx;\n")
		TEXT("Out_SetPosition(Out_DataIndex, ElementIndex, Pos);\n"));

	UTEST_TRUE_EXPR(BodyGraph->AddEdge(BodyInputNode, PointInputPinLabel, HLSLNode, PCGPinConstants::DefaultInputLabel) != nullptr);
	UTEST_TRUE_EXPR(BodyGraph->AddEdge(GetLoopIndexNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, LoopIndexPinLabel) != nullptr);
	UTEST_TRUE_EXPR(BodyGraph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, BodyOutputNode, PCGPinConstants::DefaultOutputLabel) != nullptr);

	// Main graph: produce NumIterations separate point data items (one point each at a known X), so the Loop
	// iterates once per item with loop indices 0..NumIterations-1.
	const TArray<double> BaseX = { 0.0, 1000.0, 2000.0 };

	UPCGLoopSettings* LoopSettings = nullptr;
	UPCGNode* LoopNode = Runner.Graph->AddNodeOfType<UPCGLoopSettings>(LoopSettings);
	LoopSettings->SetSubgraph(BodyGraph);

	for (int32 i = 0; i < NumIterations; ++i)
	{
		const FTransform PointTransform(FVector(BaseX[i], 0.0, 0.0));
		UPCGNode* CreateNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakeArrayView(&PointTransform, 1));
		UTEST_TRUE_EXPR(Runner.Graph->AddEdge(CreateNode, PCGPinConstants::DefaultOutputLabel, LoopNode, PointInputPinLabel) != nullptr);
	}

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	UTEST_TRUE_EXPR(Runner.Graph->AddEdge(LoopNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel) != nullptr);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	// Each iteration emits one data item with one point at BaseX[i] + 100 * i.
	const FPCGDataCollection& Output = OutNodeData[0];
	if (!TestEqual(TEXT("One output data item per loop iteration"), Output.TaggedData.Num(), NumIterations))
	{
		return false;
	}

	// Output order is not assumed: match each output point to the base X it must have come from.
	bool bPassed = true;
	for (const FPCGTaggedData& TaggedData : Output.TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Loop output item is point data"), OutPoints) || OutPoints->GetNumPoints() != 1)
		{
			bPassed = false;
			continue;
		}
		const FConstPCGPointValueRanges Ranges(OutPoints);
		const double ActualX = Ranges.TransformRange[0].GetLocation().X;

		bool bMatched = false;
		for (int32 i = 0; i < NumIterations; ++i)
		{
			if (FMath::IsNearlyEqual(ActualX, BaseX[i] + 100.0 * i, 0.1))
			{
				bMatched = true;
				break;
			}
		}
		bPassed &= TestTrue(*FString::Printf(TEXT("Output X %.1f matches some iteration's BaseX + 100*index"), ActualX), bMatched);
	}

	return bPassed;
}

#endif // WITH_EDITOR
