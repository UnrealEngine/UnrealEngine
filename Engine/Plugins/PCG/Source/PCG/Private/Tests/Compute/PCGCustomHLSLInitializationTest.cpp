// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "PCGParamData.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGFilterByIndex.h"
#include "Elements/PCGGather.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

// Tests for Custom HLSL output-pin Initialization modes.
// A Custom kernel's output pin uses EPCGPinInitMode::FromInputPins to derive its
// data-item count and per-data element counts from one or more input pins. The kernel body is a no-op that
// just initializes each output point; the behaviour under test is purely the derived output shape.
namespace PCGInitTestHelpers
{
	static const FName In1Label(TEXT("In1"));
	static const FName In2Label(TEXT("In2"));

	// The no-op Custom kernel body: map each thread to an output point and initialize it.
	static const TCHAR* NoOpKernelSource =
		TEXT("uint DI, EI;\n")
		TEXT("if (!Out_GetThreadData(ThreadIndex, DI, EI)) return;\n")
		TEXT("Out_InitializePoint(DI, EI);\n");

	/**
	 * Add a Gather fed by one CreatePoints per entry in ElementCounts. The gathered output carries one point
	 * data item per entry, the i-th with ElementCounts[i] points (edge-addition order is preserved).
	 */
	static UPCGNode* AddMultiDataPoints(UPCGGraph* Graph, const TArray<int32>& ElementCounts)
	{
		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
		for (int32 Count : ElementCounts)
		{
			UPCGCreatePointsSettings* CreateSettings = nullptr;
			UPCGNode* CreateNode = Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreateSettings);
			CreateSettings->PointsToCreate.Empty();
			for (int32 i = 0; i < Count; ++i)
			{
				CreateSettings->PointsToCreate.AddDefaulted();
			}
			CreateSettings->CoordinateSpace = EPCGCoordinateSpace::World;
			Graph->AddEdge(CreateNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);
		}
		return GatherNode;
	}

	/** Add a source that produces a point data collection with zero data items (1 item filtered out). */
	static UPCGNode* AddEmptyPointInput(UPCGGraph* Graph)
	{
		UPCGCreatePointsSettings* CreateSettings = nullptr;
		UPCGNode* CreateNode = Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreateSettings);
		CreateSettings->PointsToCreate.Empty();
		CreateSettings->PointsToCreate.AddDefaulted();
		CreateSettings->CoordinateSpace = EPCGCoordinateSpace::World;

		// FilterByIndex keeps index 0 on the InsideFilter pin, so the OutsideFilter pin yields zero data items.
		UPCGFilterByIndexSettings* FilterSettings = nullptr;
		UPCGNode* FilterNode = Graph->AddNodeOfType<UPCGFilterByIndexSettings>(FilterSettings);
		FilterSettings->SelectedIndices = TEXT("0");
		FilterSettings->bInvertFilter = false;
		Graph->AddEdge(CreateNode, PCGPinConstants::DefaultOutputLabel, FilterNode, PCGPinConstants::DefaultInputLabel);
		return FilterNode; // caller connects from PCGPinConstants::DefaultOutFilterLabel
	}

	/** Add the standard Custom kernel with In1/In2 point input pins and a single point output pin. */
	static UPCGNode* AddInitKernel(UPCGGraph* Graph, UPCGCustomHLSLSettings*& OutSettings)
	{
		UPCGNode* Node = Graph->AddNodeOfType<UPCGCustomHLSLSettings>(OutSettings);
		OutSettings->SetKernelType(EPCGKernelType::Custom);
		OutSettings->InputPins = {
			FPCGPinProperties(In1Label, FPCGDataTypeIdentifier{ EPCGDataType::Point }),
			FPCGPinProperties(In2Label, FPCGDataTypeIdentifier{ EPCGDataType::Point }),
		};
		OutSettings->OutputPins = { FPCGPinPropertiesGPU(PCGPinConstants::DefaultOutputLabel, FPCGDataTypeIdentifier{ EPCGDataType::Point }) };
		OutSettings->SetSourceText(NoOpKernelSource);
		return Node;
	}

	/** Per-data-item point counts of an output collection. */
	static TArray<int32> ElementCountsOf(const FPCGDataCollection& Output)
	{
		TArray<int32> Counts;
		for (const FPCGTaggedData& TaggedData : Output.TaggedData)
		{
			const UPCGBasePointData* Points = Cast<UPCGBasePointData>(TaggedData.Data);
			Counts.Add(Points ? Points->GetNumPoints() : -1);
		}
		return Counts;
	}

	static bool CheckElementCounts(FAutomationTestBase* Test, const FPCGDataCollection& Output, const TArray<int32>& Expected)
	{
		const TArray<int32> Actual = ElementCountsOf(Output);
		bool bPassed = Test->TestEqual(TEXT("Output data item count"), Actual.Num(), Expected.Num());
		if (Actual.Num() == Expected.Num())
		{
			for (int32 i = 0; i < Expected.Num(); ++i)
			{
				bPassed &= Test->TestEqual(*FString::Printf(TEXT("Data item %d element count"), i), Actual[i], Expected[i]);
			}
		}
		return bPassed;
	}
}

/** Output initialized from In1 only: output data-item count and per-data element counts match In1. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitFromFirstPinTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.FromFirstPin",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitFromFirstPinTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 3, 5 });
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 7 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label };

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	return CheckElementCounts(this, OutNodeData[0], { 3, 5 });
}

/** Output initialized from In2 only: output shape matches In2. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitFromSecondPinTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.FromSecondPin",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitFromSecondPinTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 3 });
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 7, 2 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In2Label };

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	return CheckElementCounts(this, OutNodeData[0], { 7, 2 });
}

/** Two init pins, ElementMultiplicity=Product: per-data element count is the product across pins (Pairwise). */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitElementProductTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.ElementCountProduct",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitElementProductTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 3, 2 });
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 5, 4 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label, In2Label };
	Out.DataMultiplicity = EPCGDataMultiplicity::Pairwise;
	Out.ElementMultiplicity = EPCGElementMultiplicity::Product;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	// Pairwise product: [3*5, 2*4] = [15, 8].
	return CheckElementCounts(this, OutNodeData[0], { 15, 8 });
}

/** Two init pins, ElementMultiplicity=Sum: per-data element count is the sum across pins (Pairwise). */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitElementSumTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.ElementCountSum",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitElementSumTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 3, 1 });
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 5, 2 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label, In2Label };
	Out.DataMultiplicity = EPCGDataMultiplicity::Pairwise;
	Out.ElementMultiplicity = EPCGElementMultiplicity::Sum;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	// Pairwise sum: [3+5, 1+2] = [8, 3].
	return CheckElementCounts(this, OutNodeData[0], { 8, 3 });
}

/** DataMultiplicity=Pairwise with 1:N broadcasting produces N output data items. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitDataPairwiseTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.DataMultiplicityPairwise",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitDataPairwiseTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	// 1:N - In1 has one data item, In2 has three; Pairwise broadcasts In1, yielding 3 output data items.
	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 5 });
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 3, 4, 2 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label, In2Label };
	Out.DataMultiplicity = EPCGDataMultiplicity::Pairwise;
	Out.ElementMultiplicity = EPCGElementMultiplicity::Product;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	return TestEqual(TEXT("Pairwise 1:3 produces 3 output data items"), OutNodeData[0].TaggedData.Num(), 3);
}

/** DataMultiplicity=CartesianProduct produces NxM output data items. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitDataCartesianTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.DataMultiplicityCartesian",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitDataCartesianTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 2, 3 });       // 2 data items
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 1, 1, 1 });    // 3 data items

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label, In2Label };
	Out.DataMultiplicity = EPCGDataMultiplicity::CartesianProduct;
	Out.ElementMultiplicity = EPCGElementMultiplicity::Product;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	return TestEqual(TEXT("Cartesian 2x3 produces 6 output data items"), OutNodeData[0].TaggedData.Num(), 6);
}

/** Pairwise with mismatched data counts (2:3, neither is 1) is a validation error. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitPairwiseMismatchErrorTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.PairwiseMismatchError",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitPairwiseMismatchErrorTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;

	// The kernel validation logs this when Pairwise sees data counts that are not N:N, 1:N or N:1.
	AddExpectedError(TEXT("Pairwise data multiplicity only supports N:N, 1:N and N:1 operation"), EAutomationExpectedErrorFlags::Contains, /*Occurrences=*/0, /*bIsRegex=*/false);

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 2, 2 });       // 2 data items
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 3, 3, 3 });    // 3 data items -> 2:3 mismatch

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label, In2Label };
	Out.DataMultiplicity = EPCGDataMultiplicity::Pairwise;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	// The validation error is asserted via AddExpectedError; completion status is not the assertion here.
	TArray<FPCGDataCollection> OutNodeData;
	Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode }, .bReadbackGPUData = false }, OutNodeData);
	return true;
}

/** An init pin with zero data items produces an empty output collection, with no error. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitEmptyInputEmptyOutputTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.EmptyInputEmptyOutput",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitEmptyInputEmptyOutputTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* EmptyIn1 = AddEmptyPointInput(Runner.Graph); // zero data items, on its OutsideFilter pin
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 5 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label, In2Label };
	Out.DataMultiplicity = EPCGDataMultiplicity::Pairwise;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(EmptyIn1, PCGPinConstants::DefaultOutFilterLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	return TestEqual(TEXT("Empty init pin yields zero output data items"), OutNodeData[0].TaggedData.Num(), 0);
}

/** ElementCountMultiplier scales the input-derived element count. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitElementCountMultiplierTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.ElementCountMultiplier",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitElementCountMultiplierTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 2 });
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 1 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label };
	Out.ElementCountMode = EPCGElementCountMode::FromInputData;
	Out.ElementCountMultiplier = 3;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	// Input element count 2, multiplier 3 -> 6.
	return CheckElementCounts(this, OutNodeData[0], { 6 });
}

/** DataCountMode=Fixed sets the output data-item count to a fixed value while still inheriting structure. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitFixedDataCountTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.FixedDataCount",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitFixedDataCountTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 3 });
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 1 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label };
	Out.DataCountMode = EPCGDataCountMode::Fixed;
	Out.DataCount = 2;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	return TestEqual(TEXT("Fixed data count produces 2 output data items"), OutNodeData[0].TaggedData.Num(), 2);
}

/** ElementCountMode=Fixed sets every output data item's element count to a fixed value. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLInitFixedElementCountTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.Initialization.FixedElementCount",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLInitFixedElementCountTest::RunTest(const FString& Parameters)
{
	using namespace PCGInitTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	// Data count follows In1 (2 data items); element count is fixed at 4 for each.
	UPCGNode* In1 = AddMultiDataPoints(Runner.Graph, { 7, 9 });
	UPCGNode* In2 = AddMultiDataPoints(Runner.Graph, { 1 });

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = AddInitKernel(Runner.Graph, HLSLSettings);
	FPCGPinPropertiesGPUStruct& Out = HLSLSettings->OutputPins[0].PropertiesGPU;
	Out.InitializationMode = EPCGPinInitMode::FromInputPins;
	Out.PinsToInititalizeFrom = { In1Label };
	Out.DataCountMode = EPCGDataCountMode::FromInputData;
	Out.ElementCountMode = EPCGElementCountMode::Fixed;
	Out.ElementCount = 4;

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(In1, PCGPinConstants::DefaultOutputLabel, HLSLNode, In1Label);
	Runner.Graph->AddEdge(In2, PCGPinConstants::DefaultOutputLabel, HLSLNode, In2Label);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
	{
		return false;
	}
	// Data count from In1 (2), each with the fixed 4 elements.
	return CheckElementCounts(this, OutNodeData[0], { 4, 4 });
}

#endif // WITH_EDITOR
