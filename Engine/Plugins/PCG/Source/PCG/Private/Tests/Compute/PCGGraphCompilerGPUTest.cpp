// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/BuiltInKernels/PCGAttributeAnalysisKernelBase.h"
#include "Compute/BuiltInKernels/PCGMeshSpawnerAnalysisKernel.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGMeshSpawnerKernel.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Elements/Metadata/PCGMetadataPartition.h"
#include "Graph/PCGGraphCompiler.h"
#include "Graph/PCGGraphCompilerGPU.h"
#include "Graph/PCGGraphTask.h"
#include "Graph/PCGStackContext.h"
#include "Helpers/PCGHelpers.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

// Grants the GPU compiler tests in this file access to FPCGGraphCompilerGPU's private helpers (friended in the header).
struct FPCGGraphCompilerGPUTestAccessor
{
    static TArray<TSet<int32>> ComputeIslandDependencies(const TArray<FPCGGraphTask>& InCompiledTasks, const TArray<TSet<FPCGTaskId>>& InIslands)
    {
        return FPCGGraphCompilerGPU::ComputeIslandDependencies(InCompiledTasks, InIslands);
    }

    static void MakeGPUNodeIslandsAcyclic(const TArray<FPCGGraphTask>& InCompiledTasks, const TMap<FPCGTaskId, TArray<FPCGTaskId>>& InTaskSuccessors, TArray<TSet<FPCGTaskId>>& InOutNodeIslands)
    {
        FPCGGraphCompilerGPU::MakeGPUNodeIslandsAcyclic(InCompiledTasks, InTaskSuccessors, InOutNodeIslands);
    }
};

/**
 * GPU Compiler ordering test: two PointGenerator GPU nodes (separate islands) feeding one CPU
 * Gather must arrive in edge-addition order.
 *
 * Graph:
 *   PointGenerator A (1 point, X=100) --+
 *                                        +--> CPU Gather (collect here)
 *   PointGenerator B (1 point, X=200) --+
 *
 * GenA's edge to Gather is added BEFORE GenB's, so edge-addition order is [A, B].
 * The expected output is therefore:
 *   TaggedData[0] -> from GenA, point.X == 100
 *   TaggedData[1] -> from GenB, point.X == 200
 *
 * Root cause of the current failure: WireComputeGraphTask() APPENDS the compute-graph-task
 * edge for each GPU island to the downstream CPU node's Inputs array, rather than replacing
 * the existing kernel-task edge in-place. The append order follows island/task-ID order (which
 * reverses edge-addition order here), so GenB ends up at index 0 after the original kernel-task
 * edges are culled.
 *
 * Fix: replace in-place at Inputs[SuccessorInputIndex] instead of Inputs.Add(), so the entry
 * stays at the same position it held when the edge was first added.
 *
 * This test is expected to FAIL until that fix is applied.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGGPUCompilerInputOrderTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.GraphCompilerGPU.InputOrderMatchesEdgeAdditionOrder",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGGPUCompilerInputOrderTest::RunTest(const FString& Parameters)
{
    FPCGGPUGraphTestRunner Runner;

    // Generator A: one point at X=100. Added to Gather first.
    UPCGCustomHLSLSettings* GenASettings = nullptr;
    UPCGNode* GenANode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenASettings);
    GenASettings->SetKernelType(EPCGKernelType::PointGenerator);
    GenASettings->NumElements = 1;
    GenASettings->SetSourceText(TEXT("Out_SetPosition(Out_DataIndex, ElementIndex, float3(100.0, 0.0, 0.0));\n"));

    // Generator B: one point at X=200. Added to Gather second.
    UPCGCustomHLSLSettings* GenBSettings = nullptr;
    UPCGNode* GenBNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenBSettings);
    GenBSettings->SetKernelType(EPCGKernelType::PointGenerator);
    GenBSettings->NumElements = 1;
    GenBSettings->SetSourceText(TEXT("Out_SetPosition(Out_DataIndex, ElementIndex, float3(200.0, 0.0, 0.0));\n"));

    UPCGGatherSettings* GatherSettings = nullptr;
    UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

    // Edge-addition order determines expected data ordering.
    Runner.Graph->AddEdge(GenANode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);
    Runner.Graph->AddEdge(GenBNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

    TArray<FPCGDataCollection> OutNodeData;
    if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, OutNodeData))
    {
        return false;
    }

    const FPCGDataCollection& GatherOutput = OutNodeData[0];

    if (!TestEqual(TEXT("Gather has exactly 2 tagged data items"), GatherOutput.TaggedData.Num(), 2))
    {
        return false;
    }

    // Expected: TaggedData[0] = GenA (X=100), TaggedData[1] = GenB (X=200).
    // With the WireComputeGraphTask ordering bug: TaggedData[0] = GenB (X=200), TaggedData[1] = GenA (X=100).
    bool bPassed = true;

    const float ExpectedX[2] = { 100.f, 200.f };
    const TCHAR* const DataLabel[2] = { TEXT("GenA"), TEXT("GenB") };

    for (int32 DataIdx = 0; DataIdx < 2; ++DataIdx)
    {
        const UPCGBasePointData* PointData = Cast<UPCGBasePointData>(GatherOutput.TaggedData[DataIdx].Data);
        if (!TestNotNull(*FString::Printf(TEXT("TaggedData[%d] is point data"), DataIdx), PointData))
        {
            bPassed = false;
            continue;
        }

        if (!TestEqual(*FString::Printf(TEXT("TaggedData[%d] has 1 point"), DataIdx), PointData->GetNumPoints(), 1))
        {
            bPassed = false;
            continue;
        }

        const FConstPCGPointValueRanges Ranges(PointData);
        const float ActualX = static_cast<float>(Ranges.TransformRange[0].GetLocation().X);
        bPassed &= TestNearlyEqual(
            *FString::Printf(TEXT("TaggedData[%d] (%s) position.X == %.0f"), DataIdx, DataLabel[DataIdx], (double)ExpectedX[DataIdx]),
            (double)ActualX,
            (double)ExpectedX[DataIdx],
            0.1);
    }

    return bPassed;
}

/**
 * GPU compiler test: ExternalBufferReuse header uses the producer's attribute layout, not the consumer's remapped view.
 *
 * When a consumer kernel reuses an upstream GPU buffer (ExternalBufferReuse path), the header written in
 * GetHeaderBuffer_RenderThread must be based on ExternalBufferDesc (the producer's actual attribute layout).
 * If it uses TargetDataCollectionDesc instead, the FirstElementAddress values are scattered into the wrong
 * slots, and the shader reads one attribute's data as if it were another after the ID remap.
 *
 * The test forces this mismatch by declaring 'Value' before 'Category' in the PointGenerator HLSL, which
 * gives Value the lower attribute ID (NUM_RESERVED+0) in the producer graph. MetadataPartition's static
 * table only contains Category, so in the consumer graph Category gets NUM_RESERVED+0 - a different mapping.
 * Without the fix, Category is read as Value's data (all zeros), partitioning fails silently, and both
 * Alpha and Beta partitions contain 0 points. With the fix, Alpha and Beta each contain 2 points.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGGPUCompilerExternalBufferReuseHeaderTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.GraphCompilerGPU.ExternalBufferReuseHeader",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGGPUCompilerExternalBufferReuseHeaderTest::RunTest(const FString& Parameters)
{
    FPCGGPUGraphTestRunner Runner;

    // 4 CreateAttributeSet nodes produce [Alpha, Alpha, Beta, Beta] in the 'Category' string attribute.
    const TArray<FString> CategoryValues = { TEXT("Alpha"), TEXT("Alpha"), TEXT("Beta"), TEXT("Beta") };

    UPCGGatherSettings* GatherSettings = nullptr;
    UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

    for (const FString& Value : CategoryValues)
    {
        UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
        UPCGNode* CreateAttrNode = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
        CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
        CreateAttrSettings->AttributeTypes.StringValue = Value;
        CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("Category")));
        Runner.Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);
    }

    // PointGenerator that copies Category from input AND sets an unused 'Value' int attribute. 'Value' appears BEFORE 'Category' in the HLSL source so that ParseShaderSource
    // assigns Value the lower attribute ID (NUM_RESERVED+0) in the producer graph. Category then gets NUM_RESERVED+1. MetadataPartition's consumer graph has Category at NUM_RESERVED+0,
    // resulting in the ID mismatch that exposes the header bug.
    UPCGCustomHLSLSettings* HLSLSettings = nullptr;
    UPCGNode* PointGenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
    HLSLSettings->SetKernelType(EPCGKernelType::PointGenerator);
    HLSLSettings->NumElements = CategoryValues.Num();
    // Input pin must be added AFTER SetKernelType, which clears InputPins for generators.
    HLSLSettings->InputPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Param);
    HLSLSettings->SetSourceText(
        TEXT("Out_SetInt(Out_DataIndex, ElementIndex, 'Value', 0);\n")
        TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', In_GetStringKey(ElementIndex, 0, 'Category'));\n")
    );

    UPCGMetadataPartitionSettings* MPSettings = nullptr;
    UPCGNode* PartitionNode = Runner.Graph->AddNodeOfType<UPCGMetadataPartitionSettings>(MPSettings);
    MPSettings->PartitionAttributeSelectors[0].SetAttributeName(FName(TEXT("Category")));
    MPSettings->bDoNotPartition = false;
    MPSettings->SetExecuteOnGPU(true);

    UPCGGatherSettings* OutputGatherSettings = nullptr;
    UPCGNode* OutputGatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(OutputGatherSettings);

    Runner.Graph->AddEdge(GatherNode,    PCGPinConstants::DefaultOutputLabel, PointGenNode,     PCGPinConstants::DefaultInputLabel);
    Runner.Graph->AddEdge(PointGenNode,  PCGPinConstants::DefaultOutputLabel, PartitionNode,    PCGPinConstants::DefaultInputLabel);
    Runner.Graph->AddEdge(PartitionNode, PCGPinConstants::DefaultOutputLabel, OutputGatherNode, PCGPinConstants::DefaultInputLabel);

    TArray<FPCGDataCollection> OutNodeData;
    if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { OutputGatherNode } }, OutNodeData))
    {
        return false;
    }

    const FPCGDataCollection& OutputCollection = OutNodeData[0];

    // Expect 2 output partitions: Alpha (2 points) and Beta (2 points).
    if (!TestEqual(TEXT("Output data item count"), OutputCollection.TaggedData.Num(), 2))
    {
        return false;
    }

    TMap<FString, int32> ObservedCounts;
    for (const FPCGTaggedData& TaggedData : OutputCollection.TaggedData)
    {
        const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
        if (!TestNotNull(TEXT("Partition output item is point data"), OutPoints))
        {
            return false;
        }

        const FPCGMetadataAttribute<FString>* CategoryAttr =
            OutPoints->ConstMetadata()->GetConstTypedAttribute<FString>(FName(TEXT("Category")));
        if (!TestNotNull(TEXT("Partition output has 'Category' attribute"), CategoryAttr))
        {
            return false;
        }

        // GPU-readback point data uses sequential metadata keys starting at 0.
        const FString CategoryValue = CategoryAttr->GetValueFromItemKey(0);
        ObservedCounts.FindOrAdd(CategoryValue) += OutPoints->GetNumPoints();
    }

    bool bPassed = true;
    const TArray<TPair<FString, int32>> Expected = { { TEXT("Alpha"), 2 }, { TEXT("Beta"), 2 } };
    for (const TPair<FString, int32>& Pair : Expected)
    {
        const int32* Observed = ObservedCounts.Find(Pair.Key);
        bPassed &= TestNotNull(*FString::Printf(TEXT("Partition '%s' present in output"), *Pair.Key), Observed);
        if (Observed)
        {
            bPassed &= TestEqual(*FString::Printf(TEXT("Partition '%s' point count"), *Pair.Key), *Observed, Pair.Value);
        }
    }
    return bPassed;
}

/**
 * MakeGPUNodeIslandsAcyclic must break island cycles. Here D is welded to W (in-graph edge) but also consumes G, while
 * W feeds G - so D's island is both upstream and downstream of G's, a cycle that would schedule D before G.
 *
 * Task graph, annotated with the buggy island each task was welded into:
 *
 *   [Island 0]        [Island 1]      [Island 2]
 *      W ---------------> M ------------> G
 *       \                                 |
 *        \-----------> D <----------------/
 *          (weld)   [Island 0]
 *
 * Built directly as islands { W, D } / { M } / { G }; the fix must split D out.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGGPUCompilerMakeIslandsAcyclicTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.GraphCompilerGPU.MakeIslandsAcyclic",
    PCGTestsCommon::TestFlags)

bool FPCGGPUCompilerMakeIslandsAcyclicTest::RunTest(const FString& Parameters)
{
    // Returns true if the island dependency graph contains a cycle.
    auto HasCyclicIslandPair = [](const TArray<TSet<int32>>& InIslandDependencies) -> bool
    {
        for (int32 IslandA = 0; IslandA < InIslandDependencies.Num(); ++IslandA)
        {
            for (int32 IslandB : InIslandDependencies[IslandA])
            {
                if (InIslandDependencies.IsValidIndex(IslandB) && InIslandDependencies[IslandB].Contains(IslandA))
                {
                    return true;
                }
            }
        }

        return false;
    };

    // Returns the index of the island that contains InTaskId, or INDEX_NONE.
    auto IslandContainingTask = [](const TArray<TSet<FPCGTaskId>>& InIslands, FPCGTaskId InTaskId) -> int32
    {
        for (int32 IslandIndex = 0; IslandIndex < InIslands.Num(); ++IslandIndex)
        {
            if (InIslands[IslandIndex].Contains(InTaskId))
            {
                return IslandIndex;
            }
        }

        return INDEX_NONE;
    };

    constexpr FPCGTaskId TaskW = 0;
    constexpr FPCGTaskId TaskM = 1;
    constexpr FPCGTaskId TaskG = 2;
    constexpr FPCGTaskId TaskD = 3;

    // Build the task graph (each task's Inputs reference its upstream producers).
    TArray<FPCGGraphTask> Tasks;
    Tasks.SetNum(4);
    Tasks[TaskM].Inputs.Add(FPCGGraphTaskInput(TaskW));                 // M <- W
    Tasks[TaskG].Inputs.Add(FPCGGraphTaskInput(TaskM));                 // G <- M
    Tasks[TaskD].Inputs.Add(FPCGGraphTaskInput(TaskW));                 // D <- W (in-graph weld)
    Tasks[TaskD].Inputs.Add(FPCGGraphTaskInput(TaskG));                 // D <- G (closes the cycle)

    const TMap<FPCGTaskId, TArray<FPCGTaskId>> TaskSuccessors = {
        { TaskW, { TaskM, TaskD } },
        { TaskM, { TaskG } },
        { TaskG, { TaskD } },
    };

    // The buggy islands: W and D welded together, M and G in their own islands.
    TArray<TSet<FPCGTaskId>> Islands = {
        { TaskW, TaskD },
        { TaskM },
        { TaskG },
    };

    // Precondition: these islands really are cyclic (otherwise the test proves nothing).
    if (!TestTrue(TEXT("Constructed islands are cyclic before the fix"), HasCyclicIslandPair(FPCGGraphCompilerGPUTestAccessor::ComputeIslandDependencies(Tasks, Islands))))
    {
        return false;
    }

    FPCGGraphCompilerGPUTestAccessor::MakeGPUNodeIslandsAcyclic(Tasks, TaskSuccessors, Islands);

    // The islands must now be acyclic.
    TestFalse(TEXT("Islands are acyclic after MakeGPUNodeIslandsAcyclic"), HasCyclicIslandPair(FPCGGraphCompilerGPUTestAccessor::ComputeIslandDependencies(Tasks, Islands)));

    // The consumer must have been split out of the feeder island it was welded into.
    TestNotEqual(TEXT("Consumer D no longer shares an island with feeder W"), IslandContainingTask(Islands, TaskD), IslandContainingTask(Islands, TaskW));

    // Every task must still belong to exactly one island (nothing dropped or duplicated).
    int32 TotalTasksInIslands = 0;
    for (const TSet<FPCGTaskId>& Island : Islands)
    {
        TotalTasksInIslands += Island.Num();
    }
    TestEqual(TEXT("All tasks preserved across the split"), TotalTasksInIslands, Tasks.Num());

    return true;
}

/**
 * GPU compiler test: virtual input pins record whether their consuming kernel uploads the data to the GPU.
 *
 * Graph:
 *   CPU CreatePoints -------> GPU StaticMeshSpawner (PrimitiveData) In
 *   CPU CreateAttributeSet -> GPU StaticMeshSpawner (PrimitiveData) PrimitiveTable
 *
 * The spawner node expands to a spawner kernel and an analysis kernel, and the node's PrimitiveTable pin is wired to both.
 * The spawner kernel only reads the table on the CPU, so its virtual pin must be CPU-only. The analysis kernel reads the
 * same data on the GPU, so its virtual pin must not be. Inputs on CPU-only pins are exempt from the GPU data type check
 * at execution time, so getting this wrong either strips data the kernel needs or lets unsupported data reach the GPU.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FPCGGPUCompilerVirtualInputPinCPUOnlyTest,
    FPCGTestBaseClass,
    "Plugins.PCG.Compute.GraphCompilerGPU.VirtualInputPinCPUOnly",
    PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGGPUCompilerVirtualInputPinCPUOnlyTest::RunTest(const FString& Parameters)
{
    TStrongObjectPtr<UPCGGraph> Graph(NewObject<UPCGGraph>());

    const FTransform Transform = FTransform::Identity;
    UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph.Get(), MakeArrayView(&Transform, 1));
    UPCGNode* TableNode = PCGTestsCommon::AddCreateAttributeSetNode(Graph.Get(), FName(TEXT("Mesh")), FSoftObjectPath());

    UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
    UPCGNode* SpawnerNode = Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
    FPCGMeshSelectorPrimitiveDataStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorPrimitiveDataStruct>();
    Selector.PrimitiveIndexAttribute = FName(TEXT("PrimitiveIndex"));
    Selector.MeshAttribute = FName(TEXT("Mesh"));
    SpawnerSettings->SetExecuteOnGPU(true);

    // The PrimitiveTable input pin only exists for the primitive-data selector, so rebuild the node's pins after switching the selector type.
    SpawnerNode->UpdateAfterSettingsChangeDuringCreation();

    Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
    Graph->AddEdge(TableNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGMeshSpawner::PrimitiveTablePinLabel);

    FPCGGraphCompiler Compiler;
    const uint32 GridSize = PCGHiGenGrid::UnboundedGridSize();
    FPCGStackContext StackContext;
    Compiler.GetCompiledTasks(Graph.Get(), GridSize, StackContext, /*bIsTopGraph=*/true);

    // The analysis kernel splits the compute graph at its output to read back instance counts, so the two kernels
    // land in different compute graphs and each kernel's virtual pins must be looked up in its own graph.
    const UPCGComputeGraph* SpawnerComputeGraph = nullptr;
    const UPCGComputeGraph* AnalysisComputeGraph = nullptr;
    const UPCGMeshSpawnerKernel* SpawnerKernel = nullptr;
    const UPCGMeshSpawnerAnalysisKernel* AnalysisKernel = nullptr;

    uint32 ComputeGraphIndex = 0;
    while (const UPCGComputeGraph* ComputeGraph = Compiler.GetComputeGraph(Graph.Get(), GridSize, ComputeGraphIndex++))
    {
        for (int32 KernelIndex = 0; KernelIndex < ComputeGraph->GetNumKernels(); ++KernelIndex)
        {
            const UComputeKernel* Kernel = ComputeGraph->GetKernel(KernelIndex);

            if (const UPCGMeshSpawnerKernel* CandidateSpawnerKernel = Cast<UPCGMeshSpawnerKernel>(Kernel); CandidateSpawnerKernel && !SpawnerKernel)
            {
                SpawnerKernel = CandidateSpawnerKernel;
                SpawnerComputeGraph = ComputeGraph;
            }
            else if (const UPCGMeshSpawnerAnalysisKernel* CandidateAnalysisKernel = Cast<UPCGMeshSpawnerAnalysisKernel>(Kernel); CandidateAnalysisKernel && !AnalysisKernel)
            {
                AnalysisKernel = CandidateAnalysisKernel;
                AnalysisComputeGraph = ComputeGraph;
            }
        }
    }

    UTEST_NOT_NULL("Spawner kernel", SpawnerKernel);
    UTEST_NOT_NULL("Analysis kernel", AnalysisKernel);

    auto FindVirtualInputPinInfo = [](const UPCGComputeGraph* InComputeGraph, const UPCGComputeKernel* InKernel, FName InPinLabel) -> const FPCGVirtualInputPinInfo*
    {
        const FName* VirtualLabel = InComputeGraph->GetVirtualPinLabelFromKernelInputPin(FPCGKernelPin(InKernel->GetKernelIndex(), InPinLabel, /*bIsInput=*/true));
        return VirtualLabel ? InComputeGraph->GetVirtualInputPinInfo(*VirtualLabel) : nullptr;
    };

    const FPCGVirtualInputPinInfo* SpawnerTablePinInfo = FindVirtualInputPinInfo(SpawnerComputeGraph, SpawnerKernel, PCGMeshSpawnerKernelConstants::PrimitiveTablePinLabel);
    UTEST_NOT_NULL("Spawner kernel PrimitiveTable virtual pin", SpawnerTablePinInfo);
    UTEST_TRUE("Spawner kernel PrimitiveTable is CPU-only", SpawnerTablePinInfo->bIsCPUOnly);

    const FPCGVirtualInputPinInfo* AnalysisTablePinInfo = FindVirtualInputPinInfo(AnalysisComputeGraph, AnalysisKernel, PCGAttributeAnalysisKernelConstants::UniqueValueTablePinLabel);
    UTEST_NOT_NULL("Analysis kernel UniqueValueTable virtual pin", AnalysisTablePinInfo);
    UTEST_FALSE("Analysis kernel UniqueValueTable is uploaded", AnalysisTablePinInfo->bIsCPUOnly);

    const FPCGVirtualInputPinInfo* SpawnerPointsPinInfo = FindVirtualInputPinInfo(SpawnerComputeGraph, SpawnerKernel, PCGPinConstants::DefaultInputLabel);
    UTEST_NOT_NULL("Spawner kernel In virtual pin", SpawnerPointsPinInfo);
    UTEST_FALSE("Spawner kernel In is uploaded", SpawnerPointsPinInfo->bIsCPUOnly);

    return true;
}

#endif // WITH_EDITOR
