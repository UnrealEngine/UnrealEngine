// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "PCGParamData.h"
#include "Elements/PCGDataNum.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

/**
 * GPU test: DataNum counts the number of data items in its input collection on the GPU.
 *
 *   CreatePoints x3 (one data item each) -> DataNum (GPU) -> Gather
 *
 * Three separate point data items feed DataNum's input pin. DataNum outputs an attribute set with a single
 * int attribute holding the data-item count. Verifies the count equals 3, confirming the GPU kernel counts
 * input data items the same way the CPU path does.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGDataNumGPU_CountTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.DataNum.Count",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGDataNumGPU_CountTest::RunTest(const FString& Parameters)
{
	const FName CountAttributeName(TEXT("Count"));
	constexpr int32 NumDataItems = 3;

	FPCGGPUGraphTestRunner Runner;

	UPCGDataNumSettings* DataNumSettings = nullptr;
	UPCGNode* DataNumNode = Runner.Graph->AddNodeOfType<UPCGDataNumSettings>(DataNumSettings);
	DataNumSettings->OutputAttributeName = CountAttributeName;
	DataNumSettings->SetExecuteOnGPU(true);

	// Each CreatePoints node produces one data item on the DataNum input pin.
	for (int32 i = 0; i < NumDataItems; ++i)
	{
		UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
		UPCGNode* CreateNode = Runner.Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
		CreatePointsSettings->PointsToCreate.Empty();
		CreatePointsSettings->PointsToCreate.AddDefaulted();
		CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;
		Runner.Graph->AddEdge(CreateNode, PCGPinConstants::DefaultOutputLabel, DataNumNode, PCGPinConstants::DefaultInputLabel);
	}

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(DataNumNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGParamData* OutParams = Cast<UPCGParamData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is attribute set data"), OutParams))
		{
			return false;
		}
		const UPCGMetadata* Metadata = OutParams->ConstMetadata();
		if (!TestNotNull(TEXT("Output has metadata"), Metadata))
		{
			return false;
		}
		const FPCGMetadataAttribute<int32>* CountAttr = Metadata->GetConstTypedAttribute<int32>(CountAttributeName);
		if (!TestNotNull(TEXT("Output has 'Count' int attribute"), CountAttr))
		{
			return false;
		}
		return TestEqual(TEXT("Data count equals number of input data items"), CountAttr->GetValueFromItemKey(0), NumDataItems);
	});
}

#endif // WITH_EDITOR
