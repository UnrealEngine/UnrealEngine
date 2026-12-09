// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGTransformPoints.h"
#include "Graph/PCGGraphCompiler.h"
#include "Graph/PCGStackContext.h"

#include "Misc/AutomationTest.h"

// These tests cover the GPU graph-splitting cases: a CPU node placed mid-chain between GPU kernels forces the
// compiler to split the compute work into separate compute graphs and round-trip data GPU->CPU->GPU.

namespace PCGGraphSplitsGPUTestHelpers
{
	const FName In2PinLabel(TEXT("In2"));

	constexpr int32 NumGeneratedPoints = 8;
	constexpr double PositionTolerance = 0.1;

	/** Point generator: places point i at (i, 0, 0) so every point has a distinct, known position. */
	UPCGNode* AddGenerator(UPCGGraph* Graph)
	{
		UPCGCustomHLSLSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<UPCGCustomHLSLSettings>(Settings);
		Settings->SetKernelType(EPCGKernelType::PointGenerator);
		Settings->NumElements = NumGeneratedPoints;
		Settings->SetSourceText(TEXT("Out_SetPosition(Out_DataIndex, ElementIndex, float3((float)ElementIndex, 0.0f, 0.0f));\n"));
		return Node;
	}

	/** Single-input GPU processor: Position += Offset. */
	UPCGNode* AddTranslateNode(UPCGGraph* Graph, const FVector& Offset)
	{
		UPCGCustomHLSLSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<UPCGCustomHLSLSettings>(Settings);
		Settings->SetKernelType(EPCGKernelType::PointProcessor);
		Settings->SetSourceText(FString::Printf(TEXT(
			"float3 Position = In_GetPosition(In_DataIndex, ElementIndex);\n"
			"Position += float3(%ff, %ff, %ff);\n"
			"Out_SetPosition(Out_DataIndex, ElementIndex, Position);\n"), Offset.X, Offset.Y, Offset.Z));
		return Node;
	}

	/** Two-input GPU processor: Out = 2*In + In2. Non-commutative, so an In/In2 swap or dropped buffer is caught. */
	UPCGNode* AddCombineNode(UPCGGraph* Graph)
	{
		UPCGCustomHLSLSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<UPCGCustomHLSLSettings>(Settings);
		Settings->SetKernelType(EPCGKernelType::PointProcessor);
		Settings->InputPins = {
			FPCGPinProperties(PCGPinConstants::DefaultInputLabel, FPCGDataTypeIdentifier{EPCGDataType::Point}),
			FPCGPinProperties(In2PinLabel, FPCGDataTypeIdentifier{EPCGDataType::Point}),
		};
		Settings->SetSourceText(TEXT(
			"float3 In1 = In_GetPosition(In_DataIndex, ElementIndex);\n"
			"float3 In2 = In2_GetPosition(In_DataIndex, ElementIndex);\n"
			"Out_SetPosition(Out_DataIndex, ElementIndex, 2.0f * In1 + In2);\n"));
		return Node;
	}

	/** CPU node placed between GPU kernels to force a GPU->CPU->GPU split. Translates each point by a fixed offset. */
	UPCGNode* AddCPUSplitNode(UPCGGraph* Graph)
	{
		UPCGTransformPointsSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<UPCGTransformPointsSettings>(Settings);
		// Fixed (min == max) offset so the split node is a deterministic translate distinct from the GPU branch.
		Settings->OffsetMin = FVector(0.0, 0.0, 200.0);
		Settings->OffsetMax = FVector(0.0, 0.0, 200.0);
		return Node;
	}

	/** Append a Gather so a fused GPU node surfaces as a collectable task; the runner reads its output back to CPU. */
	UPCGNode* AddGatherNode(UPCGGraph* Graph, UPCGNode* Source)
	{
		UPCGGatherSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<UPCGGatherSettings>(Settings);
		Graph->AddEdge(Source, PCGPinConstants::DefaultOutputLabel, Node, PCGPinConstants::DefaultInputLabel);
		return Node;
	}

	/**
	 * Assert the collection holds one point data whose positions match the closed-form expectation. ExpectedAt(i)
	 * gives the expected position for the point generated at element index i (the generator places point i at
	 * (i, 0, 0), and every processor is 1:1 and order-preserving, so read-back index == element index).
	 */
	bool ValidatePositions(FAutomationTestBase* Test, const TCHAR* Label, const FPCGDataCollection& Collection, TFunctionRef<FVector(int32)> ExpectedAt)
	{
		return PCGTestsCommon::ValidateSingleTaggedData(Test, Collection, [Test, Label, ExpectedAt](const FPCGTaggedData& TaggedData)
		{
			const UPCGBasePointData* Points = Cast<UPCGBasePointData>(TaggedData.Data);
			if (!Test->TestNotNull(*FString::Printf(TEXT("%s: read-back data is point data"), Label), Points))
			{
				return false;
			}

			bool bPassed = Test->TestEqual(*FString::Printf(TEXT("%s: point count"), Label), Points->GetNumPoints(), NumGeneratedPoints);

			const FConstPCGPointValueRanges Ranges(Points);
			for (int32 i = 0; i < Points->GetNumPoints(); ++i)
			{
				const FVector Expected = ExpectedAt(i);
				const FVector Actual = Ranges.TransformRange[i].GetLocation();
				bPassed &= Test->TestNearlyEqual(*FString::Printf(TEXT("%s: point[%d] X (expected %.2f, got %.2f)"), Label, i, Expected.X, Actual.X), Actual.X, Expected.X, PositionTolerance);
				bPassed &= Test->TestNearlyEqual(*FString::Printf(TEXT("%s: point[%d] Y (expected %.2f, got %.2f)"), Label, i, Expected.Y, Actual.Y), Actual.Y, Expected.Y, PositionTolerance);
				bPassed &= Test->TestNearlyEqual(*FString::Printf(TEXT("%s: point[%d] Z (expected %.2f, got %.2f)"), Label, i, Expected.Z, Actual.Z), Actual.Z, Expected.Z, PositionTolerance);
			}
			return bPassed;
		});
	}

}

/**
 * GPU re-entrancy: a CPU node mid-chain forces a GPU->CPU->GPU round-trip that the final kernel reads back.
 *
 *   Gen -> Translate (GPU, +Y=100) ----+
 *       \-> TransformPoints (CPU, +Z=200) -> Combine (GPU: 2*In + In2, In=Translate, In2=CPU) -> Gather
 *
 * Combine[i] = 2*(i,100,0) + (i,0,200) = (3i, 200, 200), confirming the GPU kernel correctly consumes the buffer
 * that round-tripped through the CPU node.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGGraphSplitsReEntrantTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.GraphSplits.ReEntrant",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGGraphSplitsReEntrantTest::RunTest(const FString& Parameters)
{
	using namespace PCGGraphSplitsGPUTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* Gen = AddGenerator(Runner.Graph);
	UPCGNode* Translate = AddTranslateNode(Runner.Graph, FVector(0.0, 100.0, 0.0));
	UPCGNode* CPUSplit = AddCPUSplitNode(Runner.Graph);
	UPCGNode* Combine = AddCombineNode(Runner.Graph);

	Runner.Graph->AddEdge(Gen, PCGPinConstants::DefaultOutputLabel, Translate, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(Gen, PCGPinConstants::DefaultOutputLabel, CPUSplit, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(Translate, PCGPinConstants::DefaultOutputLabel, Combine, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(CPUSplit, PCGPinConstants::DefaultOutputLabel, Combine, In2PinLabel);

	UPCGNode* CombineGather = AddGatherNode(Runner.Graph, Combine);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { CombineGather } }, OutNodeData))
	{
		return false;
	}

	return ValidatePositions(this, TEXT("Combine"), OutNodeData[0], [](int32 i) { return FVector(3.0 * i, 200.0, 200.0); });
}

/**
 * GPU re-entrancy (co-dependent): one CPU node feeds two separate GPU combine kernels in different compute graphs.
 *
 *   Gen -+-> TranslateA (GPU, +Y=100) ------+
 *        |                                   +-> CombineA (In=TranslateA, In2=CPU) -> Gather
 *        +-> TransformPoints (CPU, +Z=200) --+
 *        |                                   +-> CombineB (In=CPU, In2=TranslateB) -> Gather
 *        +-> TranslateB (GPU, +Z=100) ------+
 *
 * CombineA[i] = 2*(i,100,0) + (i,0,200) = (3i, 200, 200); CombineB[i] = 2*(i,0,200) + (i,0,100) = (3i, 0, 500).
 * Confirms a single CPU buffer is correctly shared across two GPU groups.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGGraphSplitsReEntrantCoDependentTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.GraphSplits.ReEntrantCoDependent",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGGraphSplitsReEntrantCoDependentTest::RunTest(const FString& Parameters)
{
	using namespace PCGGraphSplitsGPUTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* Gen = AddGenerator(Runner.Graph);
	UPCGNode* TranslateA = AddTranslateNode(Runner.Graph, FVector(0.0, 100.0, 0.0));
	UPCGNode* TranslateB = AddTranslateNode(Runner.Graph, FVector(0.0, 0.0, 100.0));
	UPCGNode* CPUSplit = AddCPUSplitNode(Runner.Graph);
	UPCGNode* CombineA = AddCombineNode(Runner.Graph);
	UPCGNode* CombineB = AddCombineNode(Runner.Graph);

	Runner.Graph->AddEdge(Gen, PCGPinConstants::DefaultOutputLabel, TranslateA, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(Gen, PCGPinConstants::DefaultOutputLabel, CPUSplit, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(Gen, PCGPinConstants::DefaultOutputLabel, TranslateB, PCGPinConstants::DefaultInputLabel);

	Runner.Graph->AddEdge(TranslateA, PCGPinConstants::DefaultOutputLabel, CombineA, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(CPUSplit, PCGPinConstants::DefaultOutputLabel, CombineA, In2PinLabel);

	Runner.Graph->AddEdge(CPUSplit, PCGPinConstants::DefaultOutputLabel, CombineB, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(TranslateB, PCGPinConstants::DefaultOutputLabel, CombineB, In2PinLabel);

	UPCGNode* CombineGatherA = AddGatherNode(Runner.Graph, CombineA);
	UPCGNode* CombineGatherB = AddGatherNode(Runner.Graph, CombineB);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { CombineGatherA, CombineGatherB } }, OutNodeData))
	{
		return false;
	}

	bool bPassed = ValidatePositions(this, TEXT("CombineA"), OutNodeData[0], [](int32 i) { return FVector(3.0 * i, 200.0, 200.0); });
	bPassed &= ValidatePositions(this, TEXT("CombineB"), OutNodeData[1], [](int32 i) { return FVector(3.0 * i, 0.0, 500.0); });
	return bPassed;
}

/**
 * GPU multiply-re-entrant: a generator fans out to two CPU splits interleaved with GPU kernels across several
 * round-trips, validating both the data and the dispatch structure.
 *
 *   Gen -> CPUSplitA -+-> CPUSplitB
 *       \-> TranslateA -> Combine0(In=TranslateA, In2=CPUSplitA) -> Leaf0(In=Combine0, In2=CPUSplitB)
 *       \-> TranslateB -> Combine1(In=CPUSplitA, In2=TranslateB) -> Leaf1(In=CPUSplitB, In2=Combine1)
 *
 * With Gen[i]=(i,0,0) and each CPU split adding +Z=200:
 *   Leaf0[i] = 2*Combine0 + CPUSplitB = 2*(3i,200,200) + (i,0,400) = (7i, 400, 800)
 *   Leaf1[i] = 2*CPUSplitB + Combine1 = 2*(i,0,400) + (3i,0,500) = (5i, 0, 1300)
 * The interleaved chain must also coalesce into 3 compute graphs, not 5: independent GPU islands at the same depth
 * are merged into a shared compute graph.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGGraphSplitsMultiplyReEntrantTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.GraphSplits.MultiplyReEntrant",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGGraphSplitsMultiplyReEntrantTest::RunTest(const FString& Parameters)
{
	using namespace PCGGraphSplitsGPUTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* Gen = AddGenerator(Runner.Graph);
	UPCGNode* CPUSplitA = AddCPUSplitNode(Runner.Graph);
	UPCGNode* CPUSplitB = AddCPUSplitNode(Runner.Graph);
	UPCGNode* TranslateA = AddTranslateNode(Runner.Graph, FVector(0.0, 100.0, 0.0));
	UPCGNode* TranslateB = AddTranslateNode(Runner.Graph, FVector(0.0, 0.0, 100.0));
	UPCGNode* Combine0 = AddCombineNode(Runner.Graph);
	UPCGNode* Combine1 = AddCombineNode(Runner.Graph);
	UPCGNode* Leaf0 = AddCombineNode(Runner.Graph);
	UPCGNode* Leaf1 = AddCombineNode(Runner.Graph);

	Runner.Graph->AddEdge(Gen, PCGPinConstants::DefaultOutputLabel, CPUSplitA, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(Gen, PCGPinConstants::DefaultOutputLabel, TranslateA, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(Gen, PCGPinConstants::DefaultOutputLabel, TranslateB, PCGPinConstants::DefaultInputLabel);

	Runner.Graph->AddEdge(CPUSplitA, PCGPinConstants::DefaultOutputLabel, CPUSplitB, PCGPinConstants::DefaultInputLabel);

	Runner.Graph->AddEdge(TranslateA, PCGPinConstants::DefaultOutputLabel, Combine0, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(CPUSplitA, PCGPinConstants::DefaultOutputLabel, Combine0, In2PinLabel);

	Runner.Graph->AddEdge(CPUSplitA, PCGPinConstants::DefaultOutputLabel, Combine1, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(TranslateB, PCGPinConstants::DefaultOutputLabel, Combine1, In2PinLabel);

	Runner.Graph->AddEdge(Combine0, PCGPinConstants::DefaultOutputLabel, Leaf0, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(CPUSplitB, PCGPinConstants::DefaultOutputLabel, Leaf0, In2PinLabel);

	Runner.Graph->AddEdge(CPUSplitB, PCGPinConstants::DefaultOutputLabel, Leaf1, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(Combine1, PCGPinConstants::DefaultOutputLabel, Leaf1, In2PinLabel);

	UPCGNode* Leaf0Gather = AddGatherNode(Runner.Graph, Leaf0);
	UPCGNode* Leaf1Gather = AddGatherNode(Runner.Graph, Leaf1);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { Leaf0Gather, Leaf1Gather } }, OutNodeData))
	{
		return false;
	}

	bool bPassed = ValidatePositions(this, TEXT("Leaf0"), OutNodeData[0], [](int32 i) { return FVector(7.0 * i, 400.0, 800.0); });
	bPassed &= ValidatePositions(this, TEXT("Leaf1"), OutNodeData[1], [](int32 i) { return FVector(5.0 * i, 0.0, 1300.0); });

	// Gather nodes are CPU readback sinks and add no GPU islands, so the count matches the bare pipeline's.
	FPCGGraphCompiler Compiler;
	const uint32 GridSize = PCGHiGenGrid::UnboundedGridSize();
	FPCGStackContext StackContext;
	Compiler.GetCompiledTasks(Runner.Graph, GridSize, StackContext, /*bIsTopGraph=*/true);

	int32 NumComputeGraphs = 0;
	while (Compiler.GetComputeGraph(Runner.Graph, GridSize, NumComputeGraphs) != nullptr)
	{
		++NumComputeGraphs;
	}
	bPassed &= TestEqual(TEXT("Multiply-re-entrant graph coalesces to 3 compute graphs"), NumComputeGraphs, 3);

	return bPassed;
}

#endif // WITH_EDITOR
