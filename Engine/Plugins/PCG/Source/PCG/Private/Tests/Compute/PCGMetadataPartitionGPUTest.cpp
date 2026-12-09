// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGMergeAttributes.h"
#include "Elements/PCGMergeElement.h"
#include "Elements/PCGSortAttributes.h"
#include "Elements/Metadata/PCGMetadataPartition.h"
#include "Helpers/PCGHelpers.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

namespace PCGMetadataPartitionGPUTestHelpers
{
    /**
     * Validates that OutputCollection has the expected total number of data items, and that the
     * summed point count per partition value across all items matches ExpectedValueTotals.
     * Each output data item must be uniform in PartitionAttributeName. Order of data items is not assumed.
     */
    static bool ValidatePartitionOutput(
        FAutomationTestBase* Test,
        const FPCGDataCollection& OutputCollection,
        int32 ExpectedDataItemCount,
        TArrayView<const TPair<FString, int32>> ExpectedValueTotals,
        FName PartitionAttributeName = FName(TEXT("Category")))
    {
        if (!Test->TestEqual(TEXT("Output data item count"),
            OutputCollection.TaggedData.Num(), ExpectedDataItemCount))
        {
            return false;
        }

        // Sum observed point counts per partition value across all output data items.
        TMap<FString, int32> ObservedCounts;
        for (const FPCGTaggedData& TaggedData : OutputCollection.TaggedData)
        {
            const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
            if (!Test->TestNotNull(TEXT("Partition output item is point data"), OutPoints))
            {
                return false;
            }

            const FPCGMetadataAttribute<FString>* PartitionAttr =
                OutPoints->ConstMetadata()->GetConstTypedAttribute<FString>(PartitionAttributeName);
            if (!Test->TestNotNull(TEXT("Partition output point data has partition attribute"), PartitionAttr))
            {
                return false;
            }

            // GPU-readback point data uses sequential metadata keys starting at 0.
            const FString PartitionValue = PartitionAttr->GetValueFromItemKey(0);

            // Every element in this partition must carry the same value.
            const int32 NumPoints = OutPoints->GetNumPoints();
            for (int64 Key = 1; Key < NumPoints; ++Key)
            {
                Test->TestEqual(
                    *FString::Printf(TEXT("Partition '%s' element %lld has correct value"), *PartitionValue, Key),
                    PartitionAttr->GetValueFromItemKey(Key), PartitionValue);
            }

            ObservedCounts.FindOrAdd(PartitionValue) += NumPoints;
        }

        bool bTestPassed = true;
        for (const TPair<FString, int32>& Pair : ExpectedValueTotals)
        {
            const int32* Observed = ObservedCounts.Find(Pair.Key);
            bTestPassed &= Test->TestNotNull(
                *FString::Printf(TEXT("Partition '%s' present in output"), *Pair.Key), Observed);
            if (Observed)
            {
                bTestPassed &= Test->TestEqual(
                    *FString::Printf(TEXT("Partition '%s' total point count"), *Pair.Key),
                    *Observed, Pair.Value);
            }
        }
        return bTestPassed;
    }

    /**
     * Builds one input data item for MetadataPartition and wires it into PrePartitionGatherNode: a
     * point generator emits one point per value in GroupValues, copying the value into a 'Category'
     * String Key attribute from a per-value attribute set.
     */
    static void AddPartitionInputData(UPCGGraph* Graph, UPCGNode* PrePartitionGatherNode, TArrayView<const FString> GroupValues)
    {
        UPCGGatherSettings* GroupGatherSettings = nullptr;
        UPCGNode* GroupGatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GroupGatherSettings);

        for (const FString& Value : GroupValues)
        {
            UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
            UPCGNode* CreateAttrNode = Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
            CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
            CreateAttrSettings->AttributeTypes.StringValue = Value;
            CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("Category")));
            Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, GroupGatherNode, PCGPinConstants::DefaultInputLabel);
        }

        UPCGCustomHLSLSettings* HLSLSettings = nullptr;
        UPCGNode* PointGenNode = Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
        HLSLSettings->SetKernelType(EPCGKernelType::PointGenerator);
        HLSLSettings->NumElements = GroupValues.Num();
        // Input pin must be added AFTER SetKernelType, which clears InputPins for generators.
        HLSLSettings->InputPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Param);
        HLSLSettings->SetSourceText(
            TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', In_GetStringKey(ElementIndex, 0, 'Category'));\n")
        );

        Graph->AddEdge(GroupGatherNode, PCGPinConstants::DefaultOutputLabel, PointGenNode,          PCGPinConstants::DefaultInputLabel);
        Graph->AddEdge(PointGenNode,    PCGPinConstants::DefaultOutputLabel, PrePartitionGatherNode, PCGPinConstants::DefaultInputLabel);
    }

    /**
     * Appends a GPU MetadataPartition node (partitioning on PartitionAttributeName) and an output gather
     * after PrePartitionGatherNode, runs the graph, and returns the gathered output collection. Returns
     * false on execution failure. The Runner must outlive any read of OutCollection.
     */
    static bool RunPartition(
        FPCGGPUGraphTestRunner& Runner,
        FAutomationTestBase* Test,
        UPCGNode* PrePartitionGatherNode,
        FName PartitionAttributeName,
        FPCGDataCollection& OutCollection,
        bool bExecuteOnGPU = true)
    {
        UPCGMetadataPartitionSettings* MPSettings = nullptr;
        UPCGNode* PartitionNode = Runner.Graph->AddNodeOfType<UPCGMetadataPartitionSettings>(MPSettings);
        MPSettings->PartitionAttributeSelectors[0].SetAttributeName(PartitionAttributeName);
        MPSettings->bDoNotPartition = false;
        MPSettings->SetExecuteOnGPU(bExecuteOnGPU);

        UPCGGatherSettings* OutputGatherSettings = nullptr;
        UPCGNode* OutputGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(OutputGatherSettings);

        Runner.Graph->AddEdge(PrePartitionGatherNode, PCGPinConstants::DefaultOutputLabel, PartitionNode,    PCGPinConstants::DefaultInputLabel);
        Runner.Graph->AddEdge(PartitionNode,          PCGPinConstants::DefaultOutputLabel, OutputGatherNode, PCGPinConstants::DefaultInputLabel);

        TArray<FPCGDataCollection> OutNodeData;
        if (!Runner.Execute({ .Test = Test, .CollectOutputDataForNodes = { OutputGatherNode } }, OutNodeData))
        {
            return false;
        }

        OutCollection = MoveTemp(OutNodeData[0]);
        return true;
    }
}

/**
 * GPU test: MetadataPartition correctly partitions multiple input data objects, each with interleaved
 * Category values.
 *
 * Two groups feed two PointGenerators, each producing one input data object for MetadataPartition:
 *   Group 0 (4 points): Alpha, Gamma, Beta, Gamma  -->  1 Alpha, 1 Beta, 2 Gamma
 *   Group 1 (5 points): Alpha, Beta, Gamma, Beta, Gamma  -->  1 Alpha, 2 Beta, 2 Gamma
 *
 * MetadataPartition partitions each input data object independently, producing 3 output data items per
 * group = 6 total. Total counts: Alpha=2, Beta=3, Gamma=4.
 *
 * GPU MetadataPartition emits partitions in string-table key order, not input-encounter order, so these
 * assertions are order-independent.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGMetadataPartitionGPU_PartitionTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.MetadataPartition.Partition",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGMetadataPartitionGPU_PartitionTest::RunTest(const FString& Parameters)
{
    using namespace PCGMetadataPartitionGPUTestHelpers;

    FPCGGPUGraphTestRunner Runner;

    const TArray<TArray<FString>> Groups = {
        { TEXT("Alpha"), TEXT("Gamma"), TEXT("Beta"),  TEXT("Gamma") },
        { TEXT("Alpha"), TEXT("Beta"),  TEXT("Gamma"), TEXT("Beta"),  TEXT("Gamma") },
    };

    UPCGGatherSettings* PrePartitionGatherSettings = nullptr;
    UPCGNode* PrePartitionGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(PrePartitionGatherSettings);

    for (const TArray<FString>& GroupValues : Groups)
    {
        AddPartitionInputData(Runner.Graph, PrePartitionGatherNode, GroupValues);
    }

    FPCGDataCollection Output;
    if (!RunPartition(Runner, this, PrePartitionGatherNode, FName(TEXT("Category")), Output))
    {
        return false;
    }

    // 2 input data objects x 3 unique values = 6 output data items. Totals: Alpha=2, Beta=3, Gamma=4.
    const TArray<TPair<FString, int32>> ExpectedValueTotals = {
        { TEXT("Alpha"), 2 },
        { TEXT("Beta"),  3 },
        { TEXT("Gamma"), 4 },
    };
    return ValidatePartitionOutput(this, Output, /*ExpectedDataItemCount=*/6, ExpectedValueTotals);
}

/**
 * GPU test: MetadataPartition splits a single input data object into one data item per distinct Category value.
 *
 * One PointGenerator emits 5 points with Category {Alpha, Beta, Alpha, Gamma, Beta} -> MetadataPartition (GPU)
 * -> Gather. Asserts 3 output items with totals Alpha=2, Beta=2, Gamma=1.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGMetadataPartitionGPU_SingleDataTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.MetadataPartition.SingleData",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGMetadataPartitionGPU_SingleDataTest::RunTest(const FString& Parameters)
{
    using namespace PCGMetadataPartitionGPUTestHelpers;

    FPCGGPUGraphTestRunner Runner;

    UPCGGatherSettings* PrePartitionGatherSettings = nullptr;
    UPCGNode* PrePartitionGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(PrePartitionGatherSettings);

    const TArray<FString> GroupValues = { TEXT("Alpha"), TEXT("Beta"), TEXT("Alpha"), TEXT("Gamma"), TEXT("Beta") };
    AddPartitionInputData(Runner.Graph, PrePartitionGatherNode, GroupValues);

    FPCGDataCollection Output;
    if (!RunPartition(Runner, this, PrePartitionGatherNode, FName(TEXT("Category")), Output))
    {
        return false;
    }

    // 1 input data object x 3 unique values = 3 output data items. Totals: Alpha=2, Beta=2, Gamma=1.
    const TArray<TPair<FString, int32>> ExpectedValueTotals = {
        { TEXT("Alpha"), 2 },
        { TEXT("Beta"),  2 },
        { TEXT("Gamma"), 1 },
    };
    return ValidatePartitionOutput(this, Output, /*ExpectedDataItemCount=*/3, ExpectedValueTotals);
}

/**
 * GPU test: MetadataPartition treats the empty string as its own partition value alongside non-empty values.
 *
 * One PointGenerator emits 5 points with Category {Alpha, "", Beta, "", Alpha} -> MetadataPartition (GPU)
 * -> Gather. Asserts 3 output items with totals Alpha=2, Beta=1, ""=2.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGMetadataPartitionGPU_SingleDataEmptyValueTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.MetadataPartition.SingleDataEmptyValue",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGMetadataPartitionGPU_SingleDataEmptyValueTest::RunTest(const FString& Parameters)
{
    using namespace PCGMetadataPartitionGPUTestHelpers;

    FPCGGPUGraphTestRunner Runner;

    UPCGGatherSettings* PrePartitionGatherSettings = nullptr;
    UPCGNode* PrePartitionGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(PrePartitionGatherSettings);

    const TArray<FString> GroupValues = { TEXT("Alpha"), TEXT(""), TEXT("Beta"), TEXT(""), TEXT("Alpha") };
    AddPartitionInputData(Runner.Graph, PrePartitionGatherNode, GroupValues);

    FPCGDataCollection Output;
    if (!RunPartition(Runner, this, PrePartitionGatherNode, FName(TEXT("Category")), Output))
    {
        return false;
    }

    // 1 input data object x 3 unique values (including "") = 3 output data items. Totals: Alpha=2, Beta=1, ""=2.
    const TArray<TPair<FString, int32>> ExpectedValueTotals = {
        { TEXT("Alpha"), 2 },
        { TEXT("Beta"),  1 },
        { TEXT(""),      2 },
    };
    return ValidatePartitionOutput(this, Output, /*ExpectedDataItemCount=*/3, ExpectedValueTotals);
}

/**
 * GPU test: MetadataPartition of an input whose Category is empty on every point yields a single partition.
 *
 * One PointGenerator emits 3 points all with Category "" -> MetadataPartition (GPU) -> Gather.
 * Asserts 1 output item with total ""=3.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGMetadataPartitionGPU_OnlyEmptyTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.MetadataPartition.OnlyEmpty",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGMetadataPartitionGPU_OnlyEmptyTest::RunTest(const FString& Parameters)
{
    using namespace PCGMetadataPartitionGPUTestHelpers;

    FPCGGPUGraphTestRunner Runner;

    UPCGGatherSettings* PrePartitionGatherSettings = nullptr;
    UPCGNode* PrePartitionGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(PrePartitionGatherSettings);

    const TArray<FString> GroupValues = { TEXT(""), TEXT(""), TEXT("") };
    AddPartitionInputData(Runner.Graph, PrePartitionGatherNode, GroupValues);

    FPCGDataCollection Output;
    if (!RunPartition(Runner, this, PrePartitionGatherNode, FName(TEXT("Category")), Output))
    {
        return false;
    }

    const TArray<TPair<FString, int32>> ExpectedValueTotals = {
        { TEXT(""), 3 },
    };
    return ValidatePartitionOutput(this, Output, /*ExpectedDataItemCount=*/1, ExpectedValueTotals);
}

/**
 * GPU test: MetadataPartition of multiple data items, each uniform in Category and one entirely empty.
 *
 * Three PointGenerators each produce a uniform input data object: [Alpha, Alpha], ["", ""], [Beta, Beta, Beta]
 * -> MetadataPartition (GPU) -> Gather. Each uniform item yields one partition, so 3 output items.
 * Totals: Alpha=2, ""=2, Beta=3.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGMetadataPartitionGPU_MultiDataSomeEmptyUniformTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.MetadataPartition.MultiDataSomeEmptyUniform",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGMetadataPartitionGPU_MultiDataSomeEmptyUniformTest::RunTest(const FString& Parameters)
{
    using namespace PCGMetadataPartitionGPUTestHelpers;

    FPCGGPUGraphTestRunner Runner;

    const TArray<TArray<FString>> Groups = {
        { TEXT("Alpha"), TEXT("Alpha") },
        { TEXT(""),      TEXT("") },
        { TEXT("Beta"),  TEXT("Beta"), TEXT("Beta") },
    };

    UPCGGatherSettings* PrePartitionGatherSettings = nullptr;
    UPCGNode* PrePartitionGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(PrePartitionGatherSettings);

    for (const TArray<FString>& GroupValues : Groups)
    {
        AddPartitionInputData(Runner.Graph, PrePartitionGatherNode, GroupValues);
    }

    FPCGDataCollection Output;
    if (!RunPartition(Runner, this, PrePartitionGatherNode, FName(TEXT("Category")), Output))
    {
        return false;
    }

    // 3 uniform input data objects -> 1 partition each = 3 output data items. Totals: Alpha=2, ""=2, Beta=3.
    const TArray<TPair<FString, int32>> ExpectedValueTotals = {
        { TEXT("Alpha"), 2 },
        { TEXT(""),      2 },
        { TEXT("Beta"),  3 },
    };
    return ValidatePartitionOutput(this, Output, /*ExpectedDataItemCount=*/3, ExpectedValueTotals);
}

/**
 * GPU test: random per-point MeshPath assignment then MetadataPartition on MeshPath.
 *
 * CreatePoints (integer positions) -> CustomHLSL point processor that draws one of two MeshPath values per
 * point via FRand(seed) -> MetadataPartition (GPU) on MeshPath -> Gather. The draw is replicated CPU-side
 * bit-for-bit (seed == ComputeSeedFromPosition(location), then the FRandomStream FRand step) to predict each
 * point's mesh. Asserts the partition totals match the GPU's own per-point assignment, and that the CPU
 * replication of the draw matches that assignment.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGMetadataPartitionGPU_TwoMeshesRandomSelectionTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.MetadataPartition.TwoMeshesRandomSelection",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGMetadataPartitionGPU_TwoMeshesRandomSelectionTest::RunTest(const FString& Parameters)
{
    using namespace PCGMetadataPartitionGPUTestHelpers;

    FPCGGPUGraphTestRunner Runner;

    // Two candidate mesh paths, fed to the kernel's 'Meshes' pin as a 2-entry attribute set.
    const TArray<FString> MeshPaths = { TEXT("MeshPathA"), TEXT("MeshPathB") };

    UPCGNode* MeshSetANode = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName(TEXT("MeshPath")), MeshPaths[0]);
    UPCGNode* MeshSetBNode = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName(TEXT("MeshPath")), MeshPaths[1]);

    UPCGMergeAttributesSettings* MergeSettings = nullptr;
    UPCGNode* MergeNode = Runner.Graph->AddNodeOfType<UPCGMergeAttributesSettings>(MergeSettings);
    Runner.Graph->AddEdge(MeshSetANode, PCGPinConstants::DefaultOutputLabel, MergeNode, PCGPinConstants::DefaultInputLabel);
    Runner.Graph->AddEdge(MeshSetBNode, PCGPinConstants::DefaultOutputLabel, MergeNode, PCGPinConstants::DefaultInputLabel);

    // Integer positions so each created point's seed == ComputeSeedFromPosition(location) exactly.
    TArray<FTransform> Transforms;
    constexpr int32 NumPoints = 16;
    Transforms.Reserve(NumPoints);
    for (int32 Index = 0; Index < NumPoints; ++Index)
    {
        Transforms.Emplace(FVector(Index * 100.0, 0.0, 0.0));
    }
    UPCGNode* CreatePointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);

    const FName MeshesPinLabel(TEXT("Meshes"));
    UPCGCustomHLSLSettings* AssignSettings = nullptr;
    UPCGNode* AssignNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(AssignSettings);
    AssignSettings->SetKernelType(EPCGKernelType::PointProcessor);
    AssignSettings->InputPins.Emplace(MeshesPinLabel, EPCGDataType::Param);
    AssignSettings->SetSourceText(
        TEXT("\nconst int NumMeshes = Meshes_GetNumElements();\nif (NumMeshes == 0) return;\n\nuint Seed = In_GetSeed(In_DataIndex, ElementIndex) + 100 * (uint)In_DataIndex;\nfloat Draw = FRand(Seed);\n\nconst int MeshIndex = min(Draw * NumMeshes, NumMeshes - 1);\n\nconst int MeshStringKey = Meshes_GetStringKey(0, MeshIndex, 'MeshPath');\nOut_SetStringKey(Out_DataIndex, ElementIndex, 'MeshPath', MeshStringKey);\n")
    );

    Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, AssignNode, PCGPinConstants::DefaultInputLabel);
    Runner.Graph->AddEdge(MergeNode,        PCGPinConstants::DefaultOutputLabel, AssignNode, MeshesPinLabel);

    UPCGGatherSettings* PrePartitionGatherSettings = nullptr;
    UPCGNode* PrePartitionGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(PrePartitionGatherSettings);
    Runner.Graph->AddEdge(AssignNode, PCGPinConstants::DefaultOutputLabel, PrePartitionGatherNode, PCGPinConstants::DefaultInputLabel);

    UPCGMetadataPartitionSettings* MPSettings = nullptr;
    UPCGNode* PartitionNode = Runner.Graph->AddNodeOfType<UPCGMetadataPartitionSettings>(MPSettings);
    MPSettings->PartitionAttributeSelectors[0].SetAttributeName(FName(TEXT("MeshPath")));
    MPSettings->bDoNotPartition = false;
    MPSettings->SetExecuteOnGPU(true);

    UPCGGatherSettings* OutputGatherSettings = nullptr;
    UPCGNode* OutputGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(OutputGatherSettings);

    Runner.Graph->AddEdge(PrePartitionGatherNode, PCGPinConstants::DefaultOutputLabel, PartitionNode,    PCGPinConstants::DefaultInputLabel);
    Runner.Graph->AddEdge(PartitionNode,          PCGPinConstants::DefaultOutputLabel, OutputGatherNode, PCGPinConstants::DefaultInputLabel);

    TArray<FPCGDataCollection> OutNodeData;
    if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { OutputGatherNode } }, OutNodeData))
    {
        return false;
    }

    // Predict each point's mesh by replicating the kernel draw CPU-side.
    TMap<FString, int32> PredictedCounts;
    for (const FTransform& Transform : Transforms)
    {
        const uint32 Seed = static_cast<uint32>(PCGHelpers::ComputeSeedFromPosition(Transform.GetLocation()));
        FRandomStream RandomStream(static_cast<int32>(Seed));
        const float Draw = RandomStream.FRand();
        const int32 MeshIndex = static_cast<int32>(FMath::Min(Draw * static_cast<float>(MeshPaths.Num()), static_cast<float>(MeshPaths.Num() - 1)));
        PredictedCounts.FindOrAdd(MeshPaths[MeshIndex]) += 1;
    }

    // The partition output totals must match the CPU-predicted per-point assignment.
    TArray<TPair<FString, int32>> ExpectedValueTotals;
    for (const TPair<FString, int32>& Pair : PredictedCounts)
    {
        ExpectedValueTotals.Emplace(Pair.Key, Pair.Value);
    }
    return ValidatePartitionOutput(this, OutNodeData[0], PredictedCounts.Num(), ExpectedValueTotals, FName(TEXT("MeshPath")));
}

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FPCGMetadataPartitionGPUEncounterOrderTest, FPCGTestBaseClass,
	"Plugins.PCG.Compute.MetadataPartition.EncounterOrder", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

void FPCGMetadataPartitionGPUEncounterOrderTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Case : { TEXT("MultipleInputs"), TEXT("RemovedFirstOccurrences"), TEXT("AcrossThreadGroups"), TEXT("AllRemoved"), TEXT("InvalidStringKeys"), TEXT("AllInvalidStringKeys") })
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FPCGMetadataPartitionGPUEncounterOrderTest::RunTest(const FString& Parameters)
{
	// The candidate table includes an unused value, and its order deliberately differs from the generated point order.
	const TArray<FString> Candidates = { TEXT("Unused"), TEXT("Alpha"), TEXT("Beta"), TEXT("Gamma"), TEXT("") };
	const bool bKeepInvalidStringKeys = Parameters == TEXT("InvalidStringKeys") || Parameters == TEXT("AllInvalidStringKeys");
	TArray<TArray<int32>> Groups;
	if (Parameters == TEXT("MultipleInputs"))
	{
		Groups = { { 3, 2, 3, 1, 4, 2 }, { 2, 4, 1, 3, 2 }, { 1, 1 }, { 4, 4 } };
	}
	else if (Parameters == TEXT("RemovedFirstOccurrences"))
	{
		// A negative index removes that candidate's point on the GPU before partitioning.
		Groups = { { -1, 3, -2, 4, 2, 1, 3 }, { -3, -1 }, { -2, 1, 2, 4, 3 } };
	}
	else if (Parameters == TEXT("InvalidStringKeys"))
	{
		// The invalid key on the second input must not index the first input's final partition.
		Groups = { { 3, 1, 4 }, {}, { -1, -1 }, { 3, 2 } };
		Groups[1].Init(-1, 128);
		Groups[1].Append({ 2, 3, 4 });
	}
	else if (Parameters == TEXT("AllInvalidStringKeys"))
	{
		Groups = { { -1, -1 }, { -1 } };
	}
	else if (Parameters == TEXT("AcrossThreadGroups"))
	{
		TArray<int32>& Group = Groups.AddDefaulted_GetRef();
		for (int32 Index = 0; Index < 1025; ++Index)
		{
			Group.Add(Index < 130 ? 3 : (Index < 260 ? 2 : (Index % 2 == 0 ? 1 : 4)));
		}
	}
	else
	{
		Groups = { { -1, -2, -3 }, { -4 } };
	}

	struct FExpectedPartition
	{
		int32 CandidateIndex;
		TArray<int32> PointSeeds;
	};

	TArray<FExpectedPartition> ExpectedPartitions;
	for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
	{
		TMap<int32, int32> ValueToPartition;
		for (int32 PointIndex = 0; PointIndex < Groups[GroupIndex].Num(); ++PointIndex)
		{
			const int32 CandidateIndex = Groups[GroupIndex][PointIndex];
			if (CandidateIndex < 0)
			{
				continue;
			}

			int32* PartitionIndex = ValueToPartition.Find(CandidateIndex);
			if (PartitionIndex == nullptr)
			{
				PartitionIndex = &ValueToPartition.Add(CandidateIndex, ExpectedPartitions.Num());
				ExpectedPartitions.Add({ CandidateIndex, {} });
			}

			ExpectedPartitions[*PartitionIndex].PointSeeds.Add(GroupIndex * 4096 + PointIndex);
		}
	}

	// Assign all datasets in one GPU buffer so the partition path can consume them without per-point readbacks.
	for (bool bExecuteOnGPU : { false, true })
	{
		// Negative string keys are GPU sentinels; CPU readback turns them into empty strings.
		if (bKeepInvalidStringKeys && !bExecuteOnGPU)
		{
			continue;
		}

		FPCGGPUGraphTestRunner Runner;
		UPCGGatherSettings* CandidateGatherSettings = nullptr;
		UPCGNode* CandidateGather = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(CandidateGatherSettings);
		for (const FString& Candidate : Candidates)
		{
			UPCGNode* CandidateNode = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName("Category"), Candidate);
			Runner.Graph->AddEdge(CandidateNode, PCGPinConstants::DefaultOutputLabel, CandidateGather, PCGPinConstants::DefaultInputLabel);
		}

		UPCGGatherSettings* InputGatherSettings = nullptr;
		UPCGNode* InputGather = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(InputGatherSettings);
		FString AssignmentSource = TEXT("int Value = -1;\nswitch (In_DataIndex)\n{\n");
		for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
		{
			TArray<FTransform> Transforms;
			Transforms.Init(FTransform::Identity, Groups[GroupIndex].Num());
			UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);
			Runner.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, InputGather, PCGPinConstants::DefaultInputLabel);

			TArray<FString> CandidateIndices;
			for (int32 CandidateIndex : Groups[GroupIndex])
			{
				CandidateIndices.Add(FString::FromInt(CandidateIndex));
			}

			AssignmentSource += FString::Printf(TEXT("case %d:\n{\nconst int Values[%d] = { %s };\nValue = Values[ElementIndex];\nbreak;\n}\n"),
				GroupIndex, Groups[GroupIndex].Num(), *FString::Join(CandidateIndices, TEXT(", ")));
		}

		AssignmentSource += TEXT("}\nOut_SetSeed(Out_DataIndex, ElementIndex, In_DataIndex * 4096 + ElementIndex);\n");
		if (bKeepInvalidStringKeys)
		{
			AssignmentSource += TEXT("if (Value < 0) { Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', -1); return; }\n");
		}
		else
		{
			AssignmentSource += TEXT("if (Value < 0) { Out_RemovePoint(Out_DataIndex, ElementIndex); return; }\n");
		}

		AssignmentSource += TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', Candidates_GetStringKey(Value, 0, 'Category'));\n");

		UPCGCustomHLSLSettings* AssignmentSettings = nullptr;
		UPCGNode* AssignmentNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(AssignmentSettings);
		AssignmentSettings->SetKernelType(EPCGKernelType::PointProcessor);
		AssignmentSettings->InputPins.Emplace(FName("Candidates"), EPCGDataType::Param);
		AssignmentSettings->SetSourceText(AssignmentSource);
		Runner.Graph->AddEdge(InputGather, PCGPinConstants::DefaultOutputLabel, AssignmentNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(CandidateGather, PCGPinConstants::DefaultOutputLabel, AssignmentNode, FName("Candidates"));

		FPCGDataCollection Output;
		if (!PCGMetadataPartitionGPUTestHelpers::RunPartition(Runner, this, AssignmentNode, FName("Category"), Output, bExecuteOnGPU))
		{
			return false;
		}

		const FString ExecutionMode = bExecuteOnGPU ? TEXT("GPU") : TEXT("CPU");
		if (!TestEqual(*FString::Printf(TEXT("%s partition count"), *ExecutionMode), Output.TaggedData.Num(), ExpectedPartitions.Num()))
		{
			for (const FPCGTaggedData& TaggedData : Output.TaggedData)
			{
				const UPCGBasePointData* Points = Cast<UPCGBasePointData>(TaggedData.Data);
				if (Points == nullptr)
				{
					AddInfo(TEXT("Output is not point data"));
					continue;
				}

				AddInfo(FString::Printf(TEXT("Output points: %d"), Points->GetNumPoints()));
			}

			return false;
		}

		for (int32 PartitionIndex = 0; PartitionIndex < ExpectedPartitions.Num(); ++PartitionIndex)
		{
			const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Output.TaggedData[PartitionIndex].Data);
			TestNotNull(TEXT("Partition is point data"), Points);
			if (Points == nullptr)
			{
				return false;
			}

			const UPCGMetadata* Metadata = Points->ConstMetadata();
			TestNotNull(TEXT("Partition has metadata"), Metadata);
			if (Metadata == nullptr)
			{
				return false;
			}

			const FPCGMetadataAttribute<FString>* Attribute = Metadata->GetConstTypedAttribute<FString>(FName("Category"));
			TestNotNull(TEXT("Partition has Category"), Attribute);
			if (Attribute == nullptr)
			{
				return false;
			}

			const FExpectedPartition& Expected = ExpectedPartitions[PartitionIndex];
			TArray<int32> PointSeeds;
			const TConstPCGValueRange<int64> MetadataEntries = Points->GetConstMetadataEntryValueRange();
			for (int32 PointIndex = 0; PointIndex < Points->GetNumPoints(); ++PointIndex)
			{
				TestEqual(*FString::Printf(TEXT("%s partition %d value"), *ExecutionMode, PartitionIndex),
					Attribute->GetValueFromItemKey(MetadataEntries[PointIndex]), Candidates[Expected.CandidateIndex]);
				PointSeeds.Add(Points->GetSeed(PointIndex));
			}

			PointSeeds.Sort();
			TestTrue(*FString::Printf(TEXT("%s partition %d contains exactly the expected points"), *ExecutionMode, PartitionIndex),
				PointSeeds == Expected.PointSeeds);
		}
	}

	return !HasAnyErrors();
}

// Joining the GPU branches groups their count kernels into one graph. Each producer stores its used string at key 2,
// but the shared analysis table moves one to key 1, so reading the raw key loses that branch's partition.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataPartitionRemappedStringKeysTest, FPCGTestBaseClass,
	"Plugins.PCG.Compute.MetadataPartition.RemappedStringKeys", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGMetadataPartitionRemappedStringKeysTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;
	TArray<UPCGNode*> Partitions;
	for (int32 Branch = 0; Branch < 2; ++Branch)
	{
		UPCGGatherSettings* InputSettings = nullptr;
		UPCGNode* Input = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(InputSettings);
		UPCGCreateAttributeSetSettings* UnusedSettings = nullptr;
		UPCGNode* Unused = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(UnusedSettings);
		UnusedSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
		UnusedSettings->AttributeTypes.StringValue = Branch == 0 ? TEXT("Beta") : TEXT("Alpha");
		UnusedSettings->OutputTarget.SetAttributeName(FName("Unused"));
		UPCGAddAttributeSettings* CategorySettings = nullptr;
		UPCGNode* Category = Runner.Graph->AddNodeOfType<UPCGAddAttributeSettings>(CategorySettings);
		CategorySettings->AttributeTypes.Type = EPCGMetadataTypes::String;
		CategorySettings->AttributeTypes.StringValue = Branch == 0 ? TEXT("Alpha") : TEXT("Beta");
		CategorySettings->OutputTarget.SetAttributeName(FName("Category"));
		Runner.Graph->AddEdge(Unused, PCGPinConstants::DefaultOutputLabel, Category, PCGPinConstants::DefaultInputLabel);

		UPCGCustomHLSLSettings* GeneratorSettings = nullptr;
		UPCGNode* Generator = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GeneratorSettings);
		GeneratorSettings->SetKernelType(EPCGKernelType::PointGenerator);
		GeneratorSettings->NumElements = Branch == 0 ? 2 : 3;
		GeneratorSettings->InputPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Param);
		GeneratorSettings->SetSourceText(TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', In_GetStringKey(0, 0, 'Category'));"));
		Runner.Graph->AddEdge(Category, PCGPinConstants::DefaultOutputLabel, Generator, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(Generator, PCGPinConstants::DefaultOutputLabel, Input, PCGPinConstants::DefaultInputLabel);

		UPCGMetadataPartitionSettings* Settings = nullptr;
		UPCGNode* Partition = Runner.Graph->AddNodeOfType<UPCGMetadataPartitionSettings>(Settings);
		Settings->PartitionAttributeSelectors[0].SetAttributeName(FName("Category"));
		Settings->bDoNotPartition = false;
		Settings->SetExecuteOnGPU(true);
		Runner.Graph->AddEdge(Input, PCGPinConstants::DefaultOutputLabel, Partition, PCGPinConstants::DefaultInputLabel);
		Partitions.Add(Partition);
	}

	UPCGCustomHLSLSettings* JoinSettings = nullptr;
	UPCGNode* Join = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(JoinSettings);
	JoinSettings->SetKernelType(EPCGKernelType::PointProcessor);
	JoinSettings->InputPins.Emplace(FName("Other"), EPCGDataType::Point);
	JoinSettings->SetSourceText(TEXT("Out_SetDensity(Out_DataIndex, ElementIndex, Other_GetDensity(0, 0));"));
	Join->UpdateAfterSettingsChangeDuringCreation();
	Runner.Graph->AddEdge(Partitions[0], PCGPinConstants::DefaultOutputLabel, Join, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(Partitions[1], PCGPinConstants::DefaultOutputLabel, Join, FName("Other"));
	UPCGGatherSettings* OutputSettings = nullptr;
	UPCGNode* Output = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(OutputSettings);
	Runner.Graph->AddEdge(Join, PCGPinConstants::DefaultOutputLabel, Output, PCGPinConstants::DefaultInputLabel);

	FPCGGPUGraphTestRunnerParams Params;
	Params.Test = this;
	for (UPCGNode* Partition : Partitions)
	{
		UPCGGatherSettings* CaptureSettings = nullptr;
		UPCGNode* Capture = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(CaptureSettings);
		Runner.Graph->AddEdge(Partition, PCGPinConstants::DefaultOutputLabel, Capture, PCGPinConstants::DefaultInputLabel);
		Params.CollectOutputDataForNodes.Add(Capture);
	}

	TArray<FPCGDataCollection> Results;
	if (!Runner.Execute(Params, Results))
	{
		return false;
	}

	if (!TestEqual(TEXT("Two branch outputs"), Results.Num(), 2))
	{
		return false;
	}

	for (int32 Branch = 0; Branch < 2; ++Branch)
	{
		if (!TestEqual(TEXT("One partition per branch"), Results[Branch].TaggedData.Num(), 1))
		{
			return false;
		}

		const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Results[Branch].TaggedData[0].Data);
		TestNotNull(TEXT("Partition point data"), Points);
		if (Points == nullptr)
		{
			return false;
		}

		TestEqual(TEXT("Each branch retains its points"), Points->GetNumPoints(), Branch == 0 ? 2 : 3);
		const UPCGMetadata* Metadata = Points->ConstMetadata();
		TestNotNull(TEXT("Partition metadata"), Metadata);
		if (Metadata == nullptr)
		{
			return false;
		}

		const FPCGMetadataAttribute<FString>* Category = Metadata->GetConstTypedAttribute<FString>(FName("Category"));
		TestNotNull(TEXT("Partition category"), Category);
		if (Category == nullptr)
		{
			return false;
		}

		const TConstPCGValueRange<int64> Keys = Points->GetConstMetadataEntryValueRange();
		for (int32 Index = 0; Index < Points->GetNumPoints(); ++Index)
		{
			TestEqual(TEXT("Each point retains its category"), Category->GetValueFromItemKey(Keys[Index]), FString(Branch == 0 ? TEXT("Alpha") : TEXT("Beta")));
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataPartitionCPUInputEncounterOrderTest, FPCGTestBaseClass,
	"Plugins.PCG.Compute.MetadataPartition.CPUInputEncounterOrder", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGMetadataPartitionCPUInputEncounterOrderTest::RunTest(const FString& Parameters)
{
	const FName CategoryName("Category");
	for (bool bExecuteOnGPU : { false, true })
	{
		FPCGGPUGraphTestRunner Runner;
		auto CreateBranch = [&Runner, CategoryName](const FString& Value, int32 Count, float DensityOffset)
		{
			UPCGCreatePointsSettings* PointsSettings = nullptr;
			UPCGNode* PointsNode = Runner.Graph->AddNodeOfType<UPCGCreatePointsSettings>(PointsSettings);
			PointsSettings->PointsToCreate.Empty();
			PointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				PointsSettings->PointsToCreate.AddDefaulted_GetRef().Density = Index * 0.2f + DensityOffset;
			}

			UPCGAddAttributeSettings* AttributeSettings = nullptr;
			UPCGNode* AttributeNode = Runner.Graph->AddNodeOfType<UPCGAddAttributeSettings>(AttributeSettings);
			AttributeSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
			AttributeSettings->AttributeTypes.StringValue = Value;
			AttributeSettings->OutputTarget.SetAttributeName(CategoryName);
			Runner.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, AttributeNode, PCGPinConstants::DefaultInputLabel);
			return AttributeNode;
		};

		// Metadata stores Alpha before Beta; sorting interleaves the points with Beta encountered first.
		UPCGNode* AlphaNode = CreateBranch(TEXT("Alpha"), 4, 0.1f);
		UPCGNode* BetaNode = CreateBranch(TEXT("Beta"), 3, 0.0f);
		UPCGMergeSettings* MergeSettings = nullptr;
		UPCGNode* MergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(MergeSettings);
		UPCGSortAttributesSettings* SortSettings = nullptr;
		UPCGNode* SortNode = Runner.Graph->AddNodeOfType<UPCGSortAttributesSettings>(SortSettings);
		SortSettings->SortAttributes[0].InputSource.SetPointProperty(EPCGPointProperties::Density);
		SortSettings->SortAttributes[0].SortMethod = EPCGSortMethod::Ascending;
		Runner.Graph->AddEdge(AlphaNode, PCGPinConstants::DefaultOutputLabel, MergeNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(BetaNode, PCGPinConstants::DefaultOutputLabel, MergeNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(MergeNode, PCGPinConstants::DefaultOutputLabel, SortNode, PCGPinConstants::DefaultInputLabel);

		FPCGDataCollection Output;
		if (!PCGMetadataPartitionGPUTestHelpers::RunPartition(Runner, this, SortNode, CategoryName, Output, bExecuteOnGPU))
		{
			return false;
		}

		if (!TestEqual(TEXT("Both execution modes produce two partitions"), Output.TaggedData.Num(), 2))
		{
			return false;
		}

		for (int32 PartitionIndex = 0; PartitionIndex < Output.TaggedData.Num(); ++PartitionIndex)
		{
			const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Output.TaggedData[PartitionIndex].Data);
			TestNotNull(TEXT("Partition is point data"), Points);
			if (Points == nullptr)
			{
				return false;
			}

			const UPCGMetadata* Metadata = Points->ConstMetadata();
			TestNotNull(TEXT("Partition has metadata"), Metadata);
			if (Metadata == nullptr)
			{
				return false;
			}

			const FPCGMetadataAttribute<FString>* Attribute = Metadata->GetConstTypedAttribute<FString>(CategoryName);
			TestNotNull(TEXT("Partition has Category"), Attribute);
			if (Attribute == nullptr)
			{
				return false;
			}

			const FString ExpectedValue = PartitionIndex == 0 ? TEXT("Beta") : TEXT("Alpha");
			TestEqual(TEXT("Partition point count"), Points->GetNumPoints(), PartitionIndex == 0 ? 3 : 4);
			const TConstPCGValueRange<int64> EntryKeys = Points->GetConstMetadataEntryValueRange();
			for (int32 PointIndex = 0; PointIndex < Points->GetNumPoints(); ++PointIndex)
			{
				TestEqual(TEXT("Partition order follows input encounters"), Attribute->GetValueFromItemKey(EntryKeys[PointIndex]), ExpectedValue);
			}
		}
	}

	return !HasAnyErrors();
}

#endif // WITH_EDITOR
