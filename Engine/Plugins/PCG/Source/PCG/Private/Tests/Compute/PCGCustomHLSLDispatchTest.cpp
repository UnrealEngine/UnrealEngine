// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"

namespace PCGCustomHLSLDispatchTestHelpers
{
	const FName InputPinA(TEXT("InA"));
	const FName InputPinB(TEXT("InB"));

	/** Add a CreatePoints node producing NumPoints default points. */
	UPCGNode* AddPointsNode(UPCGGraph* Graph, int32 NumPoints)
	{
		UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
		UPCGNode* CreatePointsNode = Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
		CreatePointsSettings->PointsToCreate.Empty();
		for (int32 i = 0; i < NumPoints; ++i)
		{
			CreatePointsSettings->PointsToCreate.AddDefaulted();
		}
		CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;
		return CreatePointsNode;
	}

	/**
	 * Configure a Custom kernel with two point input pins and a single raw buffer output pin sized to
	 * BufferElementCount. Dispatch is driven by the product of the two input pins' element counts.
	 */
	void SetupProductDispatchNode(UPCGCustomHLSLSettings* Settings, int32 BufferElementCount, int32 ThreadCountMultiplier)
	{
		Settings->SetKernelType(EPCGKernelType::Custom);
		Settings->DispatchThreadCount = EPCGDispatchThreadCount::FromProductOfInputPins;
		Settings->ThreadCountMultiplier = ThreadCountMultiplier;
		Settings->ThreadCountInputPinLabels = { InputPinA, InputPinB };
		Settings->InputPins = {
			FPCGPinProperties(InputPinA, FPCGDataTypeIdentifier{EPCGDataType::Point}),
			FPCGPinProperties(InputPinB, FPCGDataTypeIdentifier{EPCGDataType::Point}),
		};
		Settings->OutputPins = { FPCGPinPropertiesGPU(PCGPinConstants::DefaultOutputLabel, FPCGDataTypeInfoRawBuffer::AsId()) };
		Settings->OutputPins[0].PropertiesGPU.InitializationMode = EPCGPinInitMode::Custom;
		Settings->OutputPins[0].PropertiesGPU.ElementCount = BufferElementCount;
	}

	/** Validate the raw buffer readback contains exactly [1, 2, ..., ExpectedThreadCount]. */
	bool ValidateAllThreadsRan(FAutomationTestBase* Test, const FPCGDataCollection& DataCollection, int32 ExpectedThreadCount)
	{
		return PCGTestsCommon::ValidateSingleTaggedData(Test, DataCollection, [&](const FPCGTaggedData& TaggedData)
		{
			const UPCGRawBufferData* RawBuffer = Cast<UPCGRawBufferData>(TaggedData.Data);
			if (!Test->TestNotNull(TEXT("Readback data is raw buffer data"), RawBuffer))
			{
				return false;
			}

			const TArray<uint32>& ActualData = RawBuffer->GetConstData();
			if (!Test->TestEqual(TEXT("Dispatched thread count matches buffer element count"), ActualData.Num(), ExpectedThreadCount))
			{
				return false;
			}

			// Each thread stored ThreadIndex + 1 at its own slot; a missing thread leaves an unwritten slot.
			bool bPassed = true;
			for (int32 i = 0; i < ExpectedThreadCount; ++i)
			{
				bPassed &= Test->TestEqual(
					*FString::Printf(TEXT("Thread %d wrote its slot (expected %u, got %u)"), i, (uint32)(i + 1), ActualData[i]),
					ActualData[i], (uint32)(i + 1));
			}
			return bPassed;
		});
	}
}

/**
 * GPU test: a Custom kernel with FromProductOfInputPins dispatches one thread per element in the product of
 * its input pins.
 *
 *   CreatePoints (4) --\
 *                       CustomHLSL (Custom, FromProductOfInputPins over [InA, InB]) -> Gather
 *   CreatePoints (6) --/
 *
 * Input pin A has 4 elements, input pin B has 6, so 24 threads dispatch. Each thread writes ThreadIndex + 1
 * into its own slot of a 24-element raw buffer. Verifies the buffer is fully written with [1..24], confirming
 * the product-of-input-pins thread count.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLDispatchFromProductOfInputPinsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Dispatch.FromProductOfInputPins",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLDispatchFromProductOfInputPinsTest::RunTest(const FString& Parameters)
{
	using namespace PCGCustomHLSLDispatchTestHelpers;

	constexpr int32 NumPointsA = 4;
	constexpr int32 NumPointsB = 6;
	constexpr int32 ExpectedThreads = NumPointsA * NumPointsB;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* PointsANode = AddPointsNode(Runner.Graph, NumPointsA);
	UPCGNode* PointsBNode = AddPointsNode(Runner.Graph, NumPointsB);

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	SetupProductDispatchNode(HLSLSettings, /*BufferElementCount=*/ExpectedThreads, /*ThreadCountMultiplier=*/1);
	HLSLSettings->SetSourceText(TEXT("Out_Store(ThreadIndex, ThreadIndex + 1u);\n"));

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(PointsANode, PCGPinConstants::DefaultOutputLabel, HLSLNode, InputPinA);
	Runner.Graph->AddEdge(PointsBNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, InputPinB);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidateAllThreadsRan(this, OutNodeData[0], ExpectedThreads);
}

/**
 * GPU test: ThreadCountMultiplier scales a Custom kernel's dispatch thread count.
 *
 *   CreatePoints (4) --\
 *                       CustomHLSL (Custom, FromProductOfInputPins over [InA, InB], multiplier 2) -> Gather
 *   CreatePoints (3) --/
 *
 * Input pins have 4 and 3 elements (product 12); ThreadCountMultiplier=2 raises the dispatch to 24 threads.
 * Each thread writes ThreadIndex + 1 into a 24-element raw buffer. Verifies the buffer is fully written with
 * [1..24], confirming the multiplier is applied on top of the product-of-input-pins count.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLDispatchThreadCountMultiplierTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Dispatch.ThreadCountMultiplier",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLDispatchThreadCountMultiplierTest::RunTest(const FString& Parameters)
{
	using namespace PCGCustomHLSLDispatchTestHelpers;

	constexpr int32 NumPointsA = 4;
	constexpr int32 NumPointsB = 3;
	constexpr int32 Multiplier = 2;
	constexpr int32 ExpectedThreads = NumPointsA * NumPointsB * Multiplier;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* PointsANode = AddPointsNode(Runner.Graph, NumPointsA);
	UPCGNode* PointsBNode = AddPointsNode(Runner.Graph, NumPointsB);

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	SetupProductDispatchNode(HLSLSettings, /*BufferElementCount=*/ExpectedThreads, /*ThreadCountMultiplier=*/Multiplier);
	HLSLSettings->SetSourceText(TEXT("Out_Store(ThreadIndex, ThreadIndex + 1u);\n"));

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(PointsANode, PCGPinConstants::DefaultOutputLabel, HLSLNode, InputPinA);
	Runner.Graph->AddEdge(PointsBNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, InputPinB);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidateAllThreadsRan(this, OutNodeData[0], ExpectedThreads);
}

#endif // WITH_EDITOR
