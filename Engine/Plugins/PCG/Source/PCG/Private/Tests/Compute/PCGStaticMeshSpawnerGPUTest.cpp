// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGConvertToAttributeSet.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGMergeElement.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "InstanceDataPackers/PCGInstanceDataPackerByAttribute.h"
#include "MeshSelectors/PCGMeshSelectorByAttribute.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveData.h"
#include "MeshSelectors/PCGMeshSelectorWeighted.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "StaticMeshCompiler.h"
#include "Engine/StaticMesh.h"
#include "UObject/StrongObjectPtr.h"

namespace PCGStaticMeshSpawnerGPUTest
{
	const FString CubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	const FString CylinderPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	const FString PlanePath = TEXT("/Engine/BasicShapes/Plane.Plane");

	const FName SelectedMeshAttribute = TEXT("SelectedMesh");

	/** Add an Add Attribute node that stamps a constant value onto every point flowing through, and wire it downstream of Upstream. */
	template <typename T>
	UPCGNode* AddConstantPointAttribute(UPCGGraph* Graph, UPCGNode* Upstream, FName AttributeName, const T& Value)
	{
		UPCGAddAttributeSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<UPCGAddAttributeSettings>(Settings);
		Settings->OutputTarget.SetAttributeName(AttributeName);

		FPCGMetadataTypesConstantStruct& Attr = Settings->AttributeTypes;
		if constexpr (std::is_same_v<T, int32>)                { Attr.Type = EPCGMetadataTypes::Integer32;      Attr.Int32Value = Value; }
		else if constexpr (std::is_same_v<T, float>)           { Attr.Type = EPCGMetadataTypes::Float;          Attr.FloatValue = Value; }
		else if constexpr (std::is_same_v<T, FVector4>)        { Attr.Type = EPCGMetadataTypes::Vector4;        Attr.Vector4Value = Value; }
		else if constexpr (std::is_same_v<T, FSoftObjectPath>) { Attr.Type = EPCGMetadataTypes::SoftObjectPath; Attr.SoftObjectPathValue = Value; }
		else { static_assert(sizeof(T) == 0, "Unsupported type for AddConstantPointAttribute"); }

		Graph->AddEdge(Upstream, PCGPinConstants::DefaultOutputLabel, Node, PCGPinConstants::DefaultInputLabel);
		return Node;
	}

	/**
	 * Synchronously load the given meshes and finish their async compilation, returning strong references that keep them
	 * resident for the caller's scope. The GPU spawner async-loads meshes during graph execution and defers its kernel
	 * until they finish loading and compiling; the test harness pumps neither, so meshes are made ready up front instead.
	 * Empty or unloadable paths are skipped.
	 */
	TArray<TStrongObjectPtr<UStaticMesh>> PreloadAndCompileMeshes(const TArray<FString>& MeshPaths)
	{
		TArray<TStrongObjectPtr<UStaticMesh>> ResidentMeshes;
		TArray<UStaticMesh*> MeshesToFinishCompiling;

		for (const FString& MeshPath : MeshPaths)
		{
			if (MeshPath.IsEmpty())
			{
				continue;
			}

			if (UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *MeshPath))
			{
				ResidentMeshes.Emplace(Mesh);
				MeshesToFinishCompiling.Add(Mesh);
			}
		}

		if (!MeshesToFinishCompiling.IsEmpty())
		{
			FStaticMeshCompilingManager::Get().FinishCompilation(MeshesToFinishCompiling);
		}

		return ResidentMeshes;
	}

	/**
	 * Read the SelectedMesh attribute from a single point data as strings. The CPU spawner writes SelectedMesh as a
	 * String attribute while the GPU path uses a string-key attribute, so read through an accessor that broadcasts
	 * either representation to FString rather than assuming a concrete attribute type.
	 */
	bool ReadSelectedMeshPaths(FAutomationTestBase* Test, const UPCGData* Data, TArray<FString>& OutValues)
	{
		const FPCGAttributePropertySelector Selector = FPCGAttributePropertySelector::CreateAttributeSelector(SelectedMeshAttribute);
		const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector);
		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Data, Selector);
		if (!Test->TestTrue(TEXT("SelectedMesh accessor and keys are valid"), Accessor.IsValid() && Keys.IsValid()))
		{
			return false;
		}

		OutValues.SetNum(Keys->GetNum());
		return Test->TestTrue(TEXT("Read SelectedMesh values"),
			Accessor->GetRange<FString>(OutValues, 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible));
	}

	/**
	 * Parity validator: the GPU mesh selection (SelectedMesh path per point) must match the CPU ground truth.
	 *
	 * A full point-data comparison is too strict here: the GPU path represents the forwarded input attributes and
	 * SelectedMesh as string keys, so their attribute types differ from the CPU output even when the selection is
	 * identical. Compare the selected mesh paths as strings instead, which is the actual result under test.
	 */
	bool CompareSelectedMeshParity(FAutomationTestBase* Test, const FPCGDataCollection& CPUOutput, const FPCGDataCollection& GPUOutput)
	{
		if (!Test->TestEqual(TEXT("Tagged data count (CPU vs GPU)"), GPUOutput.TaggedData.Num(), CPUOutput.TaggedData.Num()))
		{
			return false;
		}

		bool bPassed = true;
		for (int32 DataIndex = 0; DataIndex < CPUOutput.TaggedData.Num(); ++DataIndex)
		{
			TArray<FString> CPUPaths;
			TArray<FString> GPUPaths;
			if (!ReadSelectedMeshPaths(Test, CPUOutput.TaggedData[DataIndex].Data, CPUPaths)
				|| !ReadSelectedMeshPaths(Test, GPUOutput.TaggedData[DataIndex].Data, GPUPaths))
			{
				bPassed = false;
				continue;
			}

			if (!Test->TestEqual(TEXT("SelectedMesh count (CPU vs GPU)"), GPUPaths.Num(), CPUPaths.Num()))
			{
				bPassed = false;
				continue;
			}

			for (int32 Index = 0; Index < CPUPaths.Num(); ++Index)
			{
				bPassed &= Test->TestEqual(*FString::Printf(TEXT("SelectedMesh[%d] (CPU vs GPU)"), Index), GPUPaths[Index], CPUPaths[Index]);
			}
		}

		return bPassed;
	}
}

/**
 * GPU test: by-attribute mesh selection - each point selects its own MeshPath.
 *
 *   3x (CreatePoints[1] -> AddAttribute MeshPath=Mi) -> Merge -> StaticMeshSpawner (ByAttribute) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUByAttributeTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.ByAttribute",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUByAttributeTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes({ CubePath, CylinderPath, PlanePath });

	return PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[](UPCGGraph* Graph, UWorld* /*World*/) -> PCGGPUTestCommon::FParityBuildResult
		{
			const TArray<FString> MeshPaths = { CubePath, CylinderPath, PlanePath };

			UPCGMergeSettings* MergeSettings = nullptr;
			UPCGNode* MergeNode = Graph->AddNodeOfType<UPCGMergeSettings>(MergeSettings);

			for (int32 Index = 0; Index < MeshPaths.Num(); ++Index)
			{
				const FTransform Transform(FVector(Index * 200.0, 0.0, 0.0));
				UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, MakeArrayView(&Transform, 1));
				UPCGNode* AttrNode = AddConstantPointAttribute(Graph, PointsNode, FName(TEXT("MeshPath")), FSoftObjectPath(MeshPaths[Index]));
				Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, MergeNode, PCGPinConstants::DefaultInputLabel);
			}

			UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
			UPCGNode* SpawnerNode = Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
			SpawnerSettings->SetMeshSelectorType(UPCGMeshSelectorByAttribute::StaticClass());
			CastChecked<UPCGMeshSelectorByAttribute>(SpawnerSettings->MeshSelectorParameters)->AttributeName = FName(TEXT("MeshPath"));
			SpawnerSettings->OutAttributeName = SelectedMeshAttribute;
			SpawnerSettings->bApplyMeshBoundsToPoints = false;
			SpawnerSettings->bSynchronousLoad = true;

			UPCGGatherSettings* GatherSettings = nullptr;
			UPCGNode* GatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

			Graph->AddEdge(MergeNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
			Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

			return { GatherNode, { SpawnerSettings } };
		},
		CompareSelectedMeshParity);
}

/**
 * GPU test: weighted mesh selection reproduces the CPU result.
 *
 *   CreatePoints[N] -> StaticMeshSpawner (Weighted) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUWeightedTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.Weighted",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUWeightedTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes({ CubePath, CylinderPath });

	auto BuildWeighted = [](UPCGGraph* Graph, int32 NumPoints, const TArray<FString>& Entries) -> PCGGPUTestCommon::FParityBuildResult
	{
		TArray<FTransform> Transforms;
		Transforms.Reserve(NumPoints);
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			Transforms.Emplace(FVector(Index * 50.0, 0.0, 0.0));
		}

		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, Transforms);

		UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
		UPCGNode* SpawnerNode = Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
		SpawnerSettings->SetMeshSelectorType(UPCGMeshSelectorWeighted::StaticClass());
		UPCGMeshSelectorWeighted* Selector = CastChecked<UPCGMeshSelectorWeighted>(SpawnerSettings->MeshSelectorParameters);
		for (const FString& Entry : Entries)
		{
			Selector->MeshEntries.Emplace(TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(Entry)), /*InWeight=*/1);
		}
		SpawnerSettings->OutAttributeName = SelectedMeshAttribute;
		SpawnerSettings->bApplyMeshBoundsToPoints = false;
		SpawnerSettings->bSynchronousLoad = true;

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

		Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);
		return { GatherNode, { SpawnerSettings } };
	};

	bool bPassed = true;

	// Single entry: every point selects that one mesh.
	bPassed &= PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[&](UPCGGraph* Graph, UWorld* /*World*/) { return BuildWeighted(Graph, 16, { CubePath }); },
		CompareSelectedMeshParity);

	// Two entries: the GPU weighted selection must reproduce the CPU ground truth per-point.
	bPassed &= PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[&](UPCGGraph* Graph, UWorld* /*World*/) { return BuildWeighted(Graph, 100, { CubePath, CylinderPath }); },
		CompareSelectedMeshParity);

	return bPassed;
}

/**
 * GPU test: partial spawning - points with an empty mesh path select nothing.
 *
 *   2x (CreatePoints[1] -> AddAttribute MeshPath=Cube) + 2x (CreatePoints[1] -> AddAttribute MeshPath=empty)
 *     -> Merge -> StaticMeshSpawner (ByAttribute) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUPartialSpawningTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.PartialSpawning",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUPartialSpawningTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes({ CubePath });

	return PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[](UPCGGraph* Graph, UWorld* /*World*/) -> PCGGPUTestCommon::FParityBuildResult
		{
			// Two valid mesh paths and two empty ones; empty paths spawn nothing.
			const TArray<FSoftObjectPath> MeshPaths =
			{
				FSoftObjectPath(CubePath),
				FSoftObjectPath(CubePath),
				FSoftObjectPath(),
				FSoftObjectPath()
			};

			UPCGMergeSettings* MergeSettings = nullptr;
			UPCGNode* MergeNode = Graph->AddNodeOfType<UPCGMergeSettings>(MergeSettings);

			for (int32 Index = 0; Index < MeshPaths.Num(); ++Index)
			{
				const FTransform Transform(FVector(Index * 200.0, 0.0, 0.0));
				UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, MakeArrayView(&Transform, 1));
				UPCGNode* AttrNode = AddConstantPointAttribute(Graph, PointsNode, FName(TEXT("MeshPath")), MeshPaths[Index]);
				Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, MergeNode, PCGPinConstants::DefaultInputLabel);
			}

			UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
			UPCGNode* SpawnerNode = Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
			SpawnerSettings->SetMeshSelectorType(UPCGMeshSelectorByAttribute::StaticClass());
			CastChecked<UPCGMeshSelectorByAttribute>(SpawnerSettings->MeshSelectorParameters)->AttributeName = FName(TEXT("MeshPath"));
			SpawnerSettings->OutAttributeName = SelectedMeshAttribute;
			SpawnerSettings->bApplyMeshBoundsToPoints = false;
			SpawnerSettings->bSynchronousLoad = true;

			UPCGGatherSettings* GatherSettings = nullptr;
			UPCGNode* GatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

			Graph->AddEdge(MergeNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
			Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

			return { GatherNode, { SpawnerSettings } };
		},
		CompareSelectedMeshParity);
}

/**
 * GPU test: primitive-data mesh selection indexes a multi-row primitive table by a per-point integer.
 *
 *   3x (CreatePoints[1] -> AddAttribute Mesh=Mi) -> Merge -> PointToAttributeSet   (the 3-row primitive table)
 *   3x (CreatePoints[1] -> AddAttribute PrimitiveIndex=i) -> Merge                 (the input points)
 *     -> StaticMeshSpawner (PrimitiveData; table on the PrimitiveTable pin) -> Gather
 *
 * GPU-only (not a CPU/GPU parity test): the primitive table is supplied through the PrimitiveTable pin, which the
 * GPU path consumes but the CPU mesh selector does not, so a CPU run selects nothing. The GPU output is validated
 * against the expected per-row meshes directly.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUPrimitiveDataTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.PrimitiveData",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUPrimitiveDataTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	// Row r holds mesh MeshPaths[r]; the input point with PrimitiveIndex=r must resolve to it.
	const TArray<FString> MeshPaths = { CubePath, CylinderPath, PlanePath };

	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes(MeshPaths);

	FPCGGPUGraphTestRunner Runner;

	// Build the primitive table: one point per row carrying a 'Mesh' attribute, merged then converted to an attribute set.
	UPCGMergeSettings* TableMergeSettings = nullptr;
	UPCGNode* TableMergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(TableMergeSettings);
	for (int32 Index = 0; Index < MeshPaths.Num(); ++Index)
	{
		const FTransform Transform(FVector(Index * 100.0, 0.0, 0.0));
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakeArrayView(&Transform, 1));
		UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("Mesh")), FSoftObjectPath(MeshPaths[Index]));
		Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, TableMergeNode, PCGPinConstants::DefaultInputLabel);
	}

	UPCGConvertToAttributeSetSettings* ConvertSettings = nullptr;
	UPCGNode* ConvertNode = Runner.Graph->AddNodeOfType<UPCGConvertToAttributeSetSettings>(ConvertSettings);
	Runner.Graph->AddEdge(TableMergeNode, PCGPinConstants::DefaultOutputLabel, ConvertNode, PCGPinConstants::DefaultInputLabel);

	// Build the input points: one point per row index carrying a 'PrimitiveIndex' integer.
	UPCGMergeSettings* PointsMergeSettings = nullptr;
	UPCGNode* PointsMergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(PointsMergeSettings);
	for (int32 Index = 0; Index < MeshPaths.Num(); ++Index)
	{
		const FTransform Transform(FVector(Index * 200.0, 200.0, 0.0));
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakeArrayView(&Transform, 1));
		UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("PrimitiveIndex")), static_cast<int32>(Index));
		Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, PointsMergeNode, PCGPinConstants::DefaultInputLabel);
	}

	UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = Runner.Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
	SpawnerSettings->SetMeshSelectorType(UPCGMeshSelectorPrimitiveData::StaticClass());
	UPCGMeshSelectorPrimitiveData* Selector = CastChecked<UPCGMeshSelectorPrimitiveData>(SpawnerSettings->MeshSelectorParameters);
	Selector->PrimitiveIndexAttribute = FName(TEXT("PrimitiveIndex"));
	Selector->MeshAttribute = FName(TEXT("Mesh"));
	SpawnerSettings->OutAttributeName = SelectedMeshAttribute;
	SpawnerSettings->bApplyMeshBoundsToPoints = false;
	SpawnerSettings->bSynchronousLoad = true;
	SpawnerSettings->SetExecuteOnGPU(true);

	// The PrimitiveTable input pin only exists for the primitive-data selector, so rebuild the node's pins after
	// switching the selector type (the default pins were created for the weighted selector at node creation).
	SpawnerNode->UpdateAfterSettingsChangeDuringCreation();

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(PointsMergeNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(ConvertNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGStaticMeshSpawner::PrimitiveTablePinLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	// GPU output is the ground truth here: each input point resolves its row's mesh.
	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		TArray<FString> Actual;
		if (!ReadSelectedMeshPaths(this, TaggedData.Data, Actual))
		{
			return false;
		}

		TArray<FString> Expected = MeshPaths;
		Actual.Sort();
		Expected.Sort();
		if (!TestEqual(TEXT("SelectedMesh count"), Actual.Num(), Expected.Num()))
		{
			return false;
		}

		bool bPassed = true;
		for (int32 Index = 0; Index < Expected.Num(); ++Index)
		{
			bPassed &= TestEqual(*FString::Printf(TEXT("SelectedMesh[%d] (sorted)"), Index), Actual[Index], Expected[Index]);
		}
		return bPassed;
	});
}

/**
 * GPU test: the by-attribute instance data packer packs mixed-type attributes without breaking spawning.
 *
 *   CreatePoints[N] -> AddAttribute PackA(float) -> AddAttribute PackB(vector4) -> AddAttribute PackC(float)
 *     -> StaticMeshSpawner (Weighted single entry, ByAttribute instance packer [PackA, PackB, PackC], GPU) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUInstancePackerTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.InstancePacker",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUInstancePackerTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes({ CubePath });

	constexpr int32 NumPoints = 8;
	constexpr float PackAValue = 1.5f;
	const FVector4 PackBValue(1.0, 2.0, 3.0, 4.0);
	constexpr float PackCValue = 9.0f;

	FPCGGPUGraphTestRunner Runner;

	TArray<FTransform> Transforms;
	Transforms.Reserve(NumPoints);
	for (int32 Index = 0; Index < NumPoints; ++Index)
	{
		Transforms.Emplace(FVector(Index * 50.0, 0.0, 0.0));
	}
	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);

	// Pack sources: float, then vector4, then float (differing strides exercise the packing layout).
	UPCGNode* PackANode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("PackA")), PackAValue);
	UPCGNode* PackBNode = AddConstantPointAttribute(Runner.Graph, PackANode, FName(TEXT("PackB")), PackBValue);
	UPCGNode* PackCNode = AddConstantPointAttribute(Runner.Graph, PackBNode, FName(TEXT("PackC")), PackCValue);

	UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = Runner.Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
	SpawnerSettings->SetMeshSelectorType(UPCGMeshSelectorWeighted::StaticClass());
	CastChecked<UPCGMeshSelectorWeighted>(SpawnerSettings->MeshSelectorParameters)->MeshEntries.Emplace(TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(CubePath)), /*InWeight=*/1);

	SpawnerSettings->SetInstancePackerType(UPCGInstanceDataPackerByAttribute::StaticClass());
	UPCGInstanceDataPackerByAttribute* Packer = CastChecked<UPCGInstanceDataPackerByAttribute>(SpawnerSettings->InstanceDataPackerParameters);
	for (const TCHAR* AttributeName : { TEXT("PackA"), TEXT("PackB"), TEXT("PackC") })
	{
		FPCGAttributePropertyInputSelector& Selector = Packer->AttributeSelectors.AddDefaulted_GetRef();
		Selector.SetAttributeName(FName(AttributeName));
	}

	SpawnerSettings->OutAttributeName = SelectedMeshAttribute;
	SpawnerSettings->bApplyMeshBoundsToPoints = false;
	SpawnerSettings->SetExecuteOnGPU(true);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(PackCNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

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

		if (!TestEqual(TEXT("Output point count"), OutPoints->GetNumPoints(), NumPoints))
		{
			return false;
		}

		bool bPassed = true;

		// The packed-source attributes survive on the forwarded points with their original values.
		const UPCGMetadata* Metadata = OutPoints->ConstMetadata();
		const FPCGMetadataAttribute<float>* PackA = Metadata->GetConstTypedAttribute<float>(FName(TEXT("PackA")));
		const FPCGMetadataAttribute<FVector4>* PackB = Metadata->GetConstTypedAttribute<FVector4>(FName(TEXT("PackB")));
		const FPCGMetadataAttribute<float>* PackC = Metadata->GetConstTypedAttribute<float>(FName(TEXT("PackC")));
		if (!TestNotNull(TEXT("PackA float attribute present"), PackA)
			|| !TestNotNull(TEXT("PackB vector4 attribute present"), PackB)
			|| !TestNotNull(TEXT("PackC float attribute present"), PackC))
		{
			return false;
		}

		const FConstPCGPointValueRanges Ranges(OutPoints);
		for (int32 Index = 0; Index < OutPoints->GetNumPoints(); ++Index)
		{
			const int64 Key = Ranges.MetadataEntryRange[Index];
			bPassed &= TestEqual(*FString::Printf(TEXT("PackA[%d]"), Index), PackA->GetValueFromItemKey(Key), PackAValue);
			bPassed &= TestEqual(*FString::Printf(TEXT("PackC[%d]"), Index), PackC->GetValueFromItemKey(Key), PackCValue);

			const FVector4 ActualB = PackB->GetValueFromItemKey(Key);
			bPassed &= TestTrue(*FString::Printf(TEXT("PackB[%d]"), Index), ActualB.Equals(PackBValue, 0.001));
		}

		return bPassed;
	});
}

#endif // WITH_EDITOR
