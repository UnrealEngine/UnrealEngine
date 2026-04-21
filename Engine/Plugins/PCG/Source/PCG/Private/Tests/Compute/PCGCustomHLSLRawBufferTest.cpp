// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Elements/PCGGather.h"

namespace PCGCustomHLSLRawBufferTestHelpers
{
	/** Configure a CustomHLSL node as a Custom kernel with a single raw buffer output pin and fixed element count. */
	void SetupRawBufferOutputNode(UPCGCustomHLSLSettings* Settings, int32 NumElements)
	{
		Settings->SetKernelType(EPCGKernelType::Custom);
		Settings->DispatchThreadCount = EPCGDispatchThreadCount::Fixed;
		Settings->FixedThreadCount = NumElements;
		Settings->InputPins.Empty();
		Settings->OutputPins = { FPCGPinPropertiesGPU(PCGPinConstants::DefaultOutputLabel, FPCGDataTypeInfoRawBuffer::AsId()) };
		Settings->OutputPins[0].PropertiesGPU.InitializationMode = EPCGPinInitMode::Custom;
		Settings->OutputPins[0].PropertiesGPU.ElementCount = NumElements;
	}

	/** Validate readback data as UPCGRawBufferData with expected uint32 values. */
	bool ValidateRawBufferReadback(FAutomationTestBase* Test, const FPCGDataCollection& DataCollection, const TArray<uint32>& ExpectedValues)
	{
		return PCGTestsCommon::ValidateSingleTaggedData(Test, DataCollection, [&](const FPCGTaggedData& TaggedData)
		{
			const UPCGRawBufferData* RawBuffer = Cast<UPCGRawBufferData>(TaggedData.Data);
			if (!Test->TestNotNull(TEXT("Readback data is raw buffer data"), RawBuffer))
			{
				return false;
			}

			const TArray<uint32>& ActualData = RawBuffer->GetConstData();

			if (!Test->TestEqual(TEXT("Raw buffer element count"), ActualData.Num(), ExpectedValues.Num()))
			{
				return false;
			}

			bool bPassed = true;
			for (int32 i = 0; i < ExpectedValues.Num(); ++i)
			{
				bPassed &= Test->TestEqual(
					*FString::Printf(TEXT("Element[%d] (expected %u, got %u)"), i, ExpectedValues[i], ActualData[i]),
					ActualData[i], ExpectedValues[i]);
			}
			return bPassed;
		});
	}
}

/**
 * GPU test: CustomHLSL Custom kernel writes to a raw buffer via Store and reads back.
 *
 *   CustomHLSL (Store: ThreadIndex * 10 + 1) -> Gather
 *
 * Dispatches 8 threads. Each thread writes a known value at its ThreadIndex.
 * Verifies readback contains [1, 11, 21, 31, 41, 51, 61, 71].
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLRawBufferStoreTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.RawBuffer.Store",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLRawBufferStoreTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	constexpr int32 NumElements = 8;

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	PCGCustomHLSLRawBufferTestHelpers::SetupRawBufferOutputNode(HLSLSettings, NumElements);
	HLSLSettings->SetSourceText(
		TEXT("Out_Store(ThreadIndex, ThreadIndex * 10u + 1u);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	TArray<uint32> ExpectedValues;
	for (int32 i = 0; i < NumElements; ++i)
	{
		ExpectedValues.Add(i * 10 + 1);
	}

	return PCGCustomHLSLRawBufferTestHelpers::ValidateRawBufferReadback(this, OutNodeData[0], ExpectedValues);
}

/**
 * GPU test: CustomHLSL Custom kernel writes via Store4 and reads back.
 *
 *   CustomHLSL (Store4: 4 sequential values per thread) -> Gather
 *
 * Dispatches 2 threads, each writing 4 uint32s via Store4. Thread 0 writes [100,101,102,103]
 * at offset 0; thread 1 writes [200,201,202,203] at offset 4.
 * Verifies readback contains [100, 101, 102, 103, 200, 201, 202, 203].
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLRawBufferStore4Test,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.RawBuffer.Store4",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLRawBufferStore4Test::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// 2 threads, each writes 4 elements = 8 total elements in the buffer.
	constexpr int32 NumThreads = 2;
	constexpr int32 NumElements = NumThreads * 4;

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	PCGCustomHLSLRawBufferTestHelpers::SetupRawBufferOutputNode(HLSLSettings, NumElements);
	HLSLSettings->FixedThreadCount = NumThreads;
	HLSLSettings->SetSourceText(
		TEXT("uint Base = (ThreadIndex + 1u) * 100u;\n")
		TEXT("Out_Store4(ThreadIndex * 4u, uint4(Base, Base + 1u, Base + 2u, Base + 3u));\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	const TArray<uint32> ExpectedValues = { 100, 101, 102, 103, 200, 201, 202, 203 };
	return PCGCustomHLSLRawBufferTestHelpers::ValidateRawBufferReadback(this, OutNodeData[0], ExpectedValues);
}

/**
 * GPU test: Two chained CustomHLSL nodes pass raw buffer data from output to input.
 *
 *   CustomHLSL_A (Store known values) -> CustomHLSL_B (Load, double, Store) -> Gather
 *
 * Node A writes [10, 20, 30, 40] to a raw buffer. Node B reads each value via Load,
 * doubles it, and writes to its own raw buffer output via Store.
 * Verifies readback from node B contains [20, 40, 60, 80].
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLRawBufferChainTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.RawBuffer.Chain",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLRawBufferChainTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	constexpr int32 NumElements = 4;

	// Node A: write known values to raw buffer output.
	UPCGCustomHLSLSettings* SettingsA = nullptr;
	UPCGNode* NodeA = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(SettingsA);
	PCGCustomHLSLRawBufferTestHelpers::SetupRawBufferOutputNode(SettingsA, NumElements);
	SettingsA->SetSourceText(
		TEXT("Out_Store(ThreadIndex, (ThreadIndex + 1u) * 10u);\n")
	);

	// Node B: read from raw buffer input, double the value, write to raw buffer output.
	UPCGCustomHLSLSettings* SettingsB = nullptr;
	UPCGNode* NodeB = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(SettingsB);
	SettingsB->SetKernelType(EPCGKernelType::Custom);
	SettingsB->DispatchThreadCount = EPCGDispatchThreadCount::Fixed;
	SettingsB->FixedThreadCount = NumElements;

	// Input pin: raw buffer.
	SettingsB->InputPins = { FPCGPinProperties(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoRawBuffer::AsId()) };

	// Output pin: raw buffer, initialized from the input pin.
	SettingsB->OutputPins = { FPCGPinPropertiesGPU(PCGPinConstants::DefaultOutputLabel, FPCGDataTypeInfoRawBuffer::AsId()) };
	SettingsB->OutputPins[0].PropertiesGPU.InitializationMode = EPCGPinInitMode::FromInputPins;
	SettingsB->OutputPins[0].PropertiesGPU.PinsToInititalizeFrom = { PCGPinConstants::DefaultInputLabel };

	SettingsB->SetSourceText(
		TEXT("uint Value = In_Load(ThreadIndex);\n")
		TEXT("Out_Store(ThreadIndex, Value * 2u);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(NodeA, PCGPinConstants::DefaultOutputLabel, NodeB, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(NodeB, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	const TArray<uint32> ExpectedValues = { 20, 40, 60, 80 };
	return PCGCustomHLSLRawBufferTestHelpers::ValidateRawBufferReadback(this, OutNodeData[0], ExpectedValues);
}

#endif // WITH_EDITOR
