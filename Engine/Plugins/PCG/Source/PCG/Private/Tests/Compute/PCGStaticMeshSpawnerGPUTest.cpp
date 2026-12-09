// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Containers/Set.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGConvertToAttributeSet.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGMergeElement.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "InstanceDataPackers/PCGInstanceDataPackerByAttribute.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"
#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "Components/PCGProceduralISMComponent.h"

#include "StaticMeshCompiler.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopedCVar.h"
#include "InstanceDataSceneProxy.h"
#include "PrimitiveSceneProxy.h"
#include "RenderTransform.h"
#include "SceneDefinitions.h"
#include "RenderingThread.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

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
		else if constexpr (std::is_same_v<T, FString>)         { Attr.Type = EPCGMetadataTypes::String;         Attr.StringValue = Value; }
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

	/** Uses the engine's temporary override so both value and priority are restored, and reports overrides blocked by console priority. */
	struct FScopedCVarInt
	{
		FScopedCVarInt(FAutomationTestBase& Test, const TCHAR* InName, int32 InValue)
			: Override(InName, InValue)
		{
			IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(InName);
			if (CVar == nullptr)
			{
				Test.AddError(FString::Printf(TEXT("Console variable %s not found."), InName));
				return;
			}

			Test.TestEqual(FString::Printf(TEXT("%s test override took effect (check for a higher-priority console override)"), InName),
				CVar->GetFloat(), static_cast<float>(InValue));
		}

		FScopedCVar<int32> Override;
	};

	/** Enables culling cells on the spawner. The properties are edit-only, so set them through reflection. */
	void EnableCullingCells(UPCGStaticMeshSpawnerSettings* InSettings, int32 InCellSize)
	{
		FBoolProperty* SetupProperty = FindFProperty<FBoolProperty>(UPCGStaticMeshSpawnerSettings::StaticClass(), TEXT("bSetupCullingCells"));
		FIntProperty* CellSizeProperty = FindFProperty<FIntProperty>(UPCGStaticMeshSpawnerSettings::StaticClass(), TEXT("CullingCellSize"));
		if (ensureMsgf(SetupProperty && CellSizeProperty, TEXT("Culling cell properties not found, test would silently run without culling cells.")))
		{
			SetupProperty->SetPropertyValue_InContainer(InSettings, true);
			CellSizeProperty->SetPropertyValue_InContainer(InSettings, InCellSize);
		}
	}

	/** Census of spawned procedural ISM components in the given world: mesh path to total allocated instance count. */
	TMap<FString, int32> CountSpawnedInstancesByMesh(const UWorld* InWorld)
	{
		TMap<FString, int32> Census;

		for (TObjectIterator<UPCGProceduralISMComponent> It; It; ++It)
		{
			if (IsValid(*It) && It->GetWorld() == InWorld)
			{
				const UStaticMesh* Mesh = It->GetStaticMesh();
				Census.FindOrAdd(Mesh ? Mesh->GetPathName() : FString()) += It->GetNumInstances();
			}
		}

		return Census;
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
			SpawnerSettings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName(TEXT("MeshPath")));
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
		FPCGMeshSelectorWeightedStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorWeightedStruct>();
		for (const FString& Entry : Entries)
		{
			FPCGMeshSelectorWeightedStructEntry& MeshEntry = Selector.MeshEntries.Emplace_GetRef();
			MeshEntry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
			MeshEntry.Descriptor.GetMutable<FPCGStaticMeshDescriptorWrapper>().Descriptor.StaticMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(Entry));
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
 * GPU test: simple mesh selection reproduces the CPU result.
 *
 *   CreatePoints[N] -> StaticMeshSpawner (Simple) -> Gather
 *
 * The Simple selector shares the weighted GPU path, entering it with one unit of weight per mesh, so the
 * interesting property is that a uniform draw still lands on the same mesh per point as it does on the CPU.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUSimpleTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.Simple",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUSimpleTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes({ CubePath, CylinderPath, PlanePath });

	auto BuildSimple = [](UPCGGraph* Graph, int32 NumPoints, const TArray<FString>& Meshes, bool bSetTemplate) -> PCGGPUTestCommon::FParityBuildResult
	{
		check(!bSetTemplate || Meshes.Num() == 1);

		TArray<FTransform> Transforms;
		Transforms.Reserve(NumPoints);
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			Transforms.Emplace(FVector(Index * 50.0, 0.0, 0.0));
		}

		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, Transforms);

		UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
		UPCGNode* SpawnerNode = Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);

		// SetMeshSelector seeds TemplateDescriptor with the spawner's wrapper type, which the selector needs to spawn anything.
		FPCGMeshSelectorSimpleStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorSimpleStruct>();
		if (bSetTemplate)
		{
			Selector.TemplateDescriptor->SetMeshPath(Meshes[0]);
		}
		else
		{
			for (const FString& Mesh : Meshes)
			{
				Selector.Meshes.Add(FSoftObjectPath(Mesh));
			}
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

	// No entry, single mesh on template descriptor: every point selects that one mesh.
	bPassed &= PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[&](UPCGGraph* Graph, UWorld* /*World*/) { return BuildSimple(Graph, 16, { CubePath }, /*bSetTemplate=*/true); },
		CompareSelectedMeshParity);

	// Single mesh: every point selects that one mesh.
	bPassed &= PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[&](UPCGGraph* Graph, UWorld* /*World*/) { return BuildSimple(Graph, 16, { CubePath }, /*bSetTemplate=*/false); },
		CompareSelectedMeshParity);

	// Three equally likely meshes: the GPU uniform selection must reproduce the CPU ground truth per-point.
	bPassed &= PCGGPUTestCommon::RunCPUGPUParityTest(this,
		[&](UPCGGraph* Graph, UWorld* /*World*/) { return BuildSimple(Graph, 100, { CubePath, CylinderPath, PlanePath }, /*bSetTemplate=*/false); },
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
			SpawnerSettings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName(TEXT("MeshPath")));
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
IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUPrimitiveDataTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.PrimitiveData",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

void FPCGStaticMeshSpawnerGPUPrimitiveDataTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutTestCommands = { TEXT("DistinctAttributeNames"), TEXT("SharedAttributeName"), TEXT("RejectStringSelector") };
	OutBeautifiedNames = OutTestCommands;
}

bool FPCGStaticMeshSpawnerGPUPrimitiveDataTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const bool bRejectStringSelector = Parameters == TEXT("RejectStringSelector");

	// The points' integer index may share its name with the primitive table's mesh-path attribute.
	const FName IndexAttributeName = Parameters == TEXT("SharedAttributeName") ? FName("Mesh") : FName("PrimitiveIndex");
	FScopedCVarInt ComponentlessScope(*this, TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"), 0);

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

	// Build the input points: one point per row index carrying the integer selector attribute.
	UPCGMergeSettings* PointsMergeSettings = nullptr;
	UPCGNode* PointsMergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(PointsMergeSettings);
	for (int32 Index = 0; Index < MeshPaths.Num(); ++Index)
	{
		const FTransform Transform(FVector(Index * 200.0, 200.0, 0.0));
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakeArrayView(&Transform, 1));
		// Empty strings have key zero, so the pre-fix failure stays within the primitive table bounds.
		UPCGNode* AttrNode = bRejectStringSelector
			? AddConstantPointAttribute(Runner.Graph, PointsNode, IndexAttributeName, FString())
			: AddConstantPointAttribute(Runner.Graph, PointsNode, IndexAttributeName, static_cast<int32>(Index));
		Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, PointsMergeNode, PCGPinConstants::DefaultInputLabel);
	}

	UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = Runner.Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
	FPCGMeshSelectorPrimitiveDataStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorPrimitiveDataStruct>();
	Selector.PrimitiveIndexAttribute = IndexAttributeName;
	Selector.MeshAttribute = FName(TEXT("Mesh"));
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
	Runner.Graph->AddEdge(ConvertNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGMeshSpawner::PrimitiveTablePinLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (bRejectStringSelector)
	{
		AddExpectedError(TEXT("Primitive Data selector attribute 'PrimitiveIndex' must contain integer table-row indices."), EAutomationExpectedErrorFlags::Contains, 1);
		// The spawning provider independently rejects the selector's unsupported type.
		AddExpectedError(TEXT("Mesh selector attribute 'PrimitiveIndex' not found."), EAutomationExpectedErrorFlags::Contains, 1);
		if (!Runner.Execute({ .Test = this, .bReadbackGPUData = false }, OutNodeData))
		{
			return false;
		}

		return TestTrue(TEXT("Invalid selector does not spawn instances"), CountSpawnedInstancesByMesh(Runner.TestWorld).IsEmpty());
	}

	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	// Count-table errors can lose instances even when the SelectedMesh output is correct.
	const TMap<FString, int32> Census = CountSpawnedInstancesByMesh(Runner.TestWorld);
	for (const FString& MeshPath : MeshPaths)
	{
		TestEqual(*FString::Printf(TEXT("One instance of %s"), *MeshPath), Census.FindRef(MeshPath), 1);
	}

	// GPU output is the ground truth here: each input point resolves its row's mesh.
	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [this, &MeshPaths, IndexAttributeName](const FPCGTaggedData& TaggedData)
	{
		TArray<FString> Actual;
		if (!ReadSelectedMeshPaths(this, TaggedData.Data, Actual))
		{
			return false;
		}

		if (!TestEqual(TEXT("SelectedMesh count"), Actual.Num(), MeshPaths.Num()))
		{
			return false;
		}

		// Match each mesh to its point's primitive-table row, independent of output point order.
		const FPCGAttributePropertySelector Selector = FPCGAttributePropertySelector::CreateAttributeSelector(IndexAttributeName);
		const TUniquePtr<const IPCGAttributeAccessor> IndexAccessor = PCGAttributeAccessorHelpers::CreateConstAccessor(TaggedData.Data, Selector);
		const TUniquePtr<const IPCGAttributeAccessorKeys> IndexKeys = PCGAttributeAccessorHelpers::CreateConstKeys(TaggedData.Data, Selector);
		TestTrue(TEXT("Primitive index accessor and keys are valid"), IndexAccessor.IsValid() && IndexKeys.IsValid());
		if (IndexAccessor == nullptr || IndexKeys == nullptr)
		{
			return false;
		}

		TArray<int32> PrimitiveIndices;
		PrimitiveIndices.SetNum(IndexKeys->GetNum());
		if (!TestEqual(TEXT("Primitive index count"), PrimitiveIndices.Num(), Actual.Num())
			|| !TestTrue(TEXT("Read primitive indices"), IndexAccessor->GetRange<int32>(PrimitiveIndices, 0, *IndexKeys)))
		{
			return false;
		}

		bool bPassed = true;
		for (int32 Index = 0; Index < Actual.Num(); ++Index)
		{
			const int32 PrimitiveIndex = PrimitiveIndices[Index];
			if (!TestTrue(TEXT("Primitive table row is valid"), MeshPaths.IsValidIndex(PrimitiveIndex)))
			{
				bPassed = false;
				continue;
			}

			bPassed &= TestEqual(*FString::Printf(TEXT("SelectedMesh[%d] matches primitive row %d"), Index, PrimitiveIndex), Actual[Index], MeshPaths[PrimitiveIndex]);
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
	FPCGMeshSelectorWeightedStruct& MeshSelector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorWeightedStruct>();
	FPCGMeshSelectorWeightedStructEntry& MeshEntry = MeshSelector.MeshEntries.Emplace_GetRef();
	MeshEntry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
	MeshEntry.Descriptor.GetMutable<FPCGStaticMeshDescriptorWrapper>().Descriptor.StaticMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(CubePath));

	SpawnerSettings->SetInstancePackerType(UPCGInstanceDataPackerByAttribute::StaticClass());
	UPCGInstanceDataPackerByAttribute* Packer = CastChecked<UPCGInstanceDataPackerByAttribute>(SpawnerSettings->InstancePackerParameters);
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

/**
 * GPU test: culling cells with by-attribute selection, dense grid vs sparse hash table storage.
 *
 *   3x (CreatePoints[7] -> AddAttribute MeshPath=Mi) -> Merge -> StaticMeshSpawner (ByAttribute, culling cells, GPU) -> Gather
 *
 * The same graph runs once with pcg.RuntimeGeneration.ISM.CullingCellStorage forced dense and once forced hashed. Both runs must produce
 * the same SelectedMesh output and the same per-mesh instance allocations (which come from the analysis cell counters),
 * and every spawned component's world bounds (from the min/max readback) must contain its instance positions.
 * By-attribute selection uses the attribute-set analysis output, so this covers the non-raw counter layout.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUCullingCellsByAttributeTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.CullingCellsByAttribute",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUCullingCellsByAttributeTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const TArray<FString> MeshPaths = { CubePath, CylinderPath, PlanePath };
	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes(MeshPaths);

	constexpr int32 NumUniquePositionsPerMesh = 6;
	constexpr int32 CullingCellSize = 256;

	// Positions spread across X, Y and Z so instances occupy many distinct culling cells, plus one duplicated
	// position per mesh so at least one (mesh, cell) slot counts two instances.
	auto MakePositions = [](int32 MeshIndex)
	{
		TArray<FTransform> Transforms;
		Transforms.Reserve(NumUniquePositionsPerMesh + 1);
		for (int32 Index = 0; Index < NumUniquePositionsPerMesh; ++Index)
		{
			Transforms.Emplace(FVector(Index * 300.0, MeshIndex * 300.0, (Index % 3) * 300.0));
		}

		// Copy first: TArray::Add asserts if the source element aliases the array being modified.
		const FTransform DuplicatedPosition = Transforms[0];
		Transforms.Add(DuplicatedPosition);
		return Transforms;
	};

	auto RunWithStorageMode = [&](int32 InStorageMode, TMap<FString, int32>& OutCensus, TArray<FString>& OutSelectedPaths) -> bool
	{
		FScopedCVarInt StorageScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellStorage"), InStorageMode);

		// The census counts PISM components, so force the component-based factory (project config may enable the componentless FastGeo path).
		FScopedCVarInt ComponentlessScope(*this, TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"), 0);

		FPCGGPUGraphTestRunner Runner;

		UPCGMergeSettings* MergeSettings = nullptr;
		UPCGNode* MergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(MergeSettings);

		for (int32 MeshIndex = 0; MeshIndex < MeshPaths.Num(); ++MeshIndex)
		{
			UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakePositions(MeshIndex));
			UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("MeshPath")), FSoftObjectPath(MeshPaths[MeshIndex]));
			Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, MergeNode, PCGPinConstants::DefaultInputLabel);
		}

		UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
		UPCGNode* SpawnerNode = Runner.Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
		SpawnerSettings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName(TEXT("MeshPath")));
		SpawnerSettings->OutAttributeName = SelectedMeshAttribute;
		SpawnerSettings->bApplyMeshBoundsToPoints = false;
		SpawnerSettings->bSynchronousLoad = true;
		SpawnerSettings->SetExecuteOnGPU(true);
		EnableCullingCells(SpawnerSettings, CullingCellSize);

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

		Runner.Graph->AddEdge(MergeNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

		TArray<FPCGDataCollection> OutNodeData;
		if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
		{
			return false;
		}

		bool bPassed = PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
		{
			return ReadSelectedMeshPaths(this, TaggedData.Data, OutSelectedPaths);
		});
		OutSelectedPaths.Sort();

		OutCensus = CountSpawnedInstancesByMesh(Runner.TestWorld);

		// The world bounds read back per culling cell must cover the instance positions of each spawned mesh.
		for (TObjectIterator<UPCGProceduralISMComponent> It; It; ++It)
		{
			if (!IsValid(*It) || It->GetWorld() != Runner.TestWorld || !It->GetStaticMesh())
			{
				continue;
			}

			const int32 MeshIndex = MeshPaths.IndexOfByKey(It->GetStaticMesh()->GetPathName());
			if (!TestTrue(TEXT("Spawned component mesh is one of the test meshes"), MeshIndex != INDEX_NONE))
			{
				bPassed = false;
				continue;
			}

			FBox WorldBounds(EForceInit::ForceInit);
			It->GetBounds(WorldBounds);
			bPassed &= TestTrue(*FString::Printf(TEXT("Component world bounds valid (mesh %d, storage %d)"), MeshIndex, InStorageMode), WorldBounds.IsValid != 0);

			// Small tolerance for the normalized fixed-point encoding of the min/max readback.
			const FBox ExpandedBounds = WorldBounds.ExpandBy(50.0);
			for (const FTransform& Transform : MakePositions(MeshIndex))
			{
				bPassed &= TestTrue(*FString::Printf(TEXT("Instance position inside component bounds (mesh %d, storage %d)"), MeshIndex, InStorageMode),
					ExpandedBounds.IsInsideOrOn(Transform.GetLocation()));
			}
		}

		return bPassed;
	};

	TMap<FString, int32> DenseCensus, HashedCensus;
	TArray<FString> DenseSelected, HashedSelected;

	bool bPassed = RunWithStorageMode(/*Dense*/1, DenseCensus, DenseSelected);
	bPassed &= RunWithStorageMode(/*Hashed*/2, HashedCensus, HashedSelected);

	if (!bPassed)
	{
		return false;
	}

	// Absolute counts: the analysis counters allocate exactly one instance per input point of each mesh.
	for (const FString& MeshPath : MeshPaths)
	{
		bPassed &= TestEqual(*FString::Printf(TEXT("Dense instance count for %s"), *MeshPath), DenseCensus.FindRef(MeshPath), NumUniquePositionsPerMesh + 1);
		bPassed &= TestEqual(*FString::Printf(TEXT("Hashed instance count for %s"), *MeshPath), HashedCensus.FindRef(MeshPath), NumUniquePositionsPerMesh + 1);
	}

	// Dense vs hashed parity on the selection output.
	bPassed &= TestEqual(TEXT("SelectedMesh count (dense vs hashed)"), HashedSelected.Num(), DenseSelected.Num());
	for (int32 Index = 0; Index < FMath::Min(DenseSelected.Num(), HashedSelected.Num()); ++Index)
	{
		bPassed &= TestEqual(*FString::Printf(TEXT("SelectedMesh[%d] (dense vs hashed)"), Index), HashedSelected[Index], DenseSelected[Index]);
	}

	return bPassed;
}

/**
 * GPU test: culling cells with primitive-data selection, dense grid vs sparse hash table storage.
 *
 *   3x (CreatePoints[Ni] -> AddAttribute PrimitiveIndex=i) -> Merge -> StaticMeshSpawner (PrimitiveData, culling cells, GPU) -> Gather
 *   3x (CreatePoints[1] -> AddAttribute Mesh=Mi) -> Merge -> PointToAttributeSet -> (PrimitiveTable pin)
 *
 * Same dense-vs-hashed comparison as the by-attribute test, but the primitive-data selector uses the raw buffer
 * analysis output, so this covers the raw (value, cell id, count) triplet layout. Rows get different point counts
 * (3, 0, 2) so a bookkeeping error shows up as a per-row count mismatch, and the empty middle row exercises the
 * packed custom primitive data row alignment. Each row carries a distinct custom primitive data value, fetched by
 * table row id, so a scrambled or shifted readback shows up as a component carrying another row's value.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUCullingCellsPrimitiveDataTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.CullingCellsPrimitiveData",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUCullingCellsPrimitiveDataTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const TArray<FString> MeshPaths = { CubePath, CylinderPath, PlanePath };
	const TArray<int32> PointsPerRow = { 3, 0, 2 };
	constexpr int32 CullingCellSize = 256;

	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes(MeshPaths);

	auto RunWithStorageMode = [&](int32 InStorageMode, TMap<FString, int32>& OutCensus, TArray<FString>& OutSelectedPaths) -> bool
	{
		FScopedCVarInt StorageScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellStorage"), InStorageMode);

		// The census counts PISM components, so force the component-based factory (project config may enable the componentless FastGeo path).
		FScopedCVarInt ComponentlessScope(*this, TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"), 0);

		FPCGGPUGraphTestRunner Runner;

		// Primitive table: one row per mesh.
		UPCGMergeSettings* TableMergeSettings = nullptr;
		UPCGNode* TableMergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(TableMergeSettings);
		for (int32 Index = 0; Index < MeshPaths.Num(); ++Index)
		{
			const FTransform Transform(FVector(Index * 100.0, 0.0, 0.0));
			UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakeArrayView(&Transform, 1));
			UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("Mesh")), FSoftObjectPath(MeshPaths[Index]));
			UPCGNode* CustomValNode = AddConstantPointAttribute(Runner.Graph, AttrNode, FName(TEXT("CustomVal")), 10.0f * (Index + 1));
			Runner.Graph->AddEdge(CustomValNode, PCGPinConstants::DefaultOutputLabel, TableMergeNode, PCGPinConstants::DefaultInputLabel);
		}

		UPCGConvertToAttributeSetSettings* ConvertSettings = nullptr;
		UPCGNode* ConvertNode = Runner.Graph->AddNodeOfType<UPCGConvertToAttributeSetSettings>(ConvertSettings);
		Runner.Graph->AddEdge(TableMergeNode, PCGPinConstants::DefaultOutputLabel, ConvertNode, PCGPinConstants::DefaultInputLabel);

		// Input points: PointsPerRow[i] points carrying PrimitiveIndex=i, spread over multiple culling cells.
		UPCGMergeSettings* PointsMergeSettings = nullptr;
		UPCGNode* PointsMergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(PointsMergeSettings);
		for (int32 RowIndex = 0; RowIndex < MeshPaths.Num(); ++RowIndex)
		{
			TArray<FTransform> Transforms;
			for (int32 PointIndex = 0; PointIndex < PointsPerRow[RowIndex]; ++PointIndex)
			{
				Transforms.Emplace(FVector(PointIndex * 300.0, RowIndex * 300.0, PointIndex * 300.0));
			}

			UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);
			UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("PrimitiveIndex")), RowIndex);
			Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, PointsMergeNode, PCGPinConstants::DefaultInputLabel);
		}

		UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
		UPCGNode* SpawnerNode = Runner.Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
		FPCGMeshSelectorPrimitiveDataStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorPrimitiveDataStruct>();
		Selector.PrimitiveIndexAttribute = FName(TEXT("PrimitiveIndex"));
		Selector.MeshAttribute = FName(TEXT("Mesh"));
		Selector.CustomPrimitiveDataAttributes.Add(FPCGAttributePropertyInputSelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(FName(TEXT("CustomVal"))));
		SpawnerSettings->OutAttributeName = SelectedMeshAttribute;
		SpawnerSettings->bApplyMeshBoundsToPoints = false;
		SpawnerSettings->bSynchronousLoad = true;
		SpawnerSettings->SetExecuteOnGPU(true);
		EnableCullingCells(SpawnerSettings, CullingCellSize);

		// The PrimitiveTable input pin only exists for the primitive-data selector, so rebuild the node's pins after
		// switching the selector type (the default pins were created for the weighted selector at node creation).
		SpawnerNode->UpdateAfterSettingsChangeDuringCreation();

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

		Runner.Graph->AddEdge(PointsMergeNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(ConvertNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGMeshSpawner::PrimitiveTablePinLabel);
		Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

		TArray<FPCGDataCollection> OutNodeData;
		if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
		{
			return false;
		}

		bool bPassed = PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
		{
			return ReadSelectedMeshPaths(this, TaggedData.Data, OutSelectedPaths);
		});
		OutSelectedPaths.Sort();

		OutCensus = CountSpawnedInstancesByMesh(Runner.TestWorld);

		// Each component's custom primitive data must come from its own table row, regardless of the hash-slot order the readback saw.
		for (TObjectIterator<UPCGProceduralISMComponent> It; It; ++It)
		{
			if (!IsValid(*It) || It->GetWorld() != Runner.TestWorld || !It->GetStaticMesh())
			{
				continue;
			}

			const int32 RowIndex = MeshPaths.IndexOfByKey(It->GetStaticMesh()->GetPathName());
			const TArray<float>& CustomData = It->GetCustomPrimitiveData().Data;
			bPassed &= TestTrue(TEXT("Component has a test mesh and custom primitive data"), RowIndex != INDEX_NONE && CustomData.Num() >= 1);
			if (RowIndex != INDEX_NONE && CustomData.Num() >= 1)
			{
				bPassed &= TestEqual(*FString::Printf(TEXT("Custom primitive data for row %d (storage %d)"), RowIndex, InStorageMode), CustomData[0], 10.0f * (RowIndex + 1));
			}
		}

		return bPassed;
	};

	TMap<FString, int32> DenseCensus, HashedCensus;
	TArray<FString> DenseSelected, HashedSelected;

	bool bPassed = RunWithStorageMode(/*Dense*/1, DenseCensus, DenseSelected);
	bPassed &= RunWithStorageMode(/*Hashed*/2, HashedCensus, HashedSelected);

	if (!bPassed)
	{
		return false;
	}

	// Absolute per-row counts from the analysis cell counters.
	for (int32 RowIndex = 0; RowIndex < MeshPaths.Num(); ++RowIndex)
	{
		bPassed &= TestEqual(*FString::Printf(TEXT("Dense instance count for row %d"), RowIndex), DenseCensus.FindRef(MeshPaths[RowIndex]), PointsPerRow[RowIndex]);
		bPassed &= TestEqual(*FString::Printf(TEXT("Hashed instance count for row %d"), RowIndex), HashedCensus.FindRef(MeshPaths[RowIndex]), PointsPerRow[RowIndex]);
	}

	// Dense vs hashed parity on the selection output.
	bPassed &= TestEqual(TEXT("SelectedMesh count (dense vs hashed)"), HashedSelected.Num(), DenseSelected.Num());
	for (int32 Index = 0; Index < FMath::Min(DenseSelected.Num(), HashedSelected.Num()); ++Index)
	{
		bPassed &= TestEqual(*FString::Printf(TEXT("SelectedMesh[%d] (dense vs hashed)"), Index), HashedSelected[Index], DenseSelected[Index]);
	}

	return bPassed;
}

/**
 * Shared graph for the hash-table occupancy tests: one point per distinct culling cell, single-row primitive table (Cube).
 * The caller forces hashed storage with the cells-per-column cvar at 1; bounds extent 160 with cell size 64 pins the table size to 6*6 * 1 * 1 * 2 = 72 slots.
 * Returns the number of spawned cube instances, or INDEX_NONE if the graph failed to execute.
 */
static int32 RunHashTableOccupancyGraph(FPCGTestBaseClass* InTest, int32 InNumCellsX, int32 InNumCellsY, int32 InNumCellsZ)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes({ CubePath });

	constexpr int32 CullingCellSize = 64;

	FPCGGPUGraphTestRunnerConfig Config;
	Config.BoundsExtent = FVector(160.0);
	FPCGGPUGraphTestRunner Runner(Config);

	// Primitive table: a single row so the table sizing value count is exactly 1.
	UPCGNode* TablePointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakeArrayView(&FTransform::Identity, 1));
	UPCGNode* TableAttrNode = AddConstantPointAttribute(Runner.Graph, TablePointsNode, FName(TEXT("Mesh")), FSoftObjectPath(CubePath));

	UPCGConvertToAttributeSetSettings* ConvertSettings = nullptr;
	UPCGNode* ConvertNode = Runner.Graph->AddNodeOfType<UPCGConvertToAttributeSetSettings>(ConvertSettings);
	Runner.Graph->AddEdge(TableAttrNode, PCGPinConstants::DefaultOutputLabel, ConvertNode, PCGPinConstants::DefaultInputLabel);

	// One point per distinct culling cell: spacing 60 from -150 keeps every point in a unique 64cm cell inside the bounds.
	TArray<FTransform> Transforms;
	Transforms.Reserve(InNumCellsX * InNumCellsY * InNumCellsZ);
	for (int32 IndexX = 0; IndexX < InNumCellsX; ++IndexX)
	{
		for (int32 IndexY = 0; IndexY < InNumCellsY; ++IndexY)
		{
			for (int32 IndexZ = 0; IndexZ < InNumCellsZ; ++IndexZ)
			{
				Transforms.Emplace(FVector(-150.0 + IndexX * 60.0, -150.0 + IndexY * 60.0, -150.0 + IndexZ * 60.0));
			}
		}
	}

	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);
	UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("PrimitiveIndex")), 0);

	UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = Runner.Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
	FPCGMeshSelectorPrimitiveDataStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorPrimitiveDataStruct>();
	Selector.PrimitiveIndexAttribute = FName(TEXT("PrimitiveIndex"));
	Selector.MeshAttribute = FName(TEXT("Mesh"));
	SpawnerSettings->OutAttributeName = SelectedMeshAttribute;
	SpawnerSettings->bApplyMeshBoundsToPoints = false;
	SpawnerSettings->bSynchronousLoad = true;
	SpawnerSettings->SetExecuteOnGPU(true);
	EnableCullingCells(SpawnerSettings, CullingCellSize);

	// The PrimitiveTable input pin only exists for the primitive-data selector, so rebuild the node's pins after
	// switching the selector type (the default pins were created for the weighted selector at node creation).
	SpawnerNode->UpdateAfterSettingsChangeDuringCreation();

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(ConvertNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGMeshSpawner::PrimitiveTablePinLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = InTest, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return INDEX_NONE;
	}

	return CountSpawnedInstancesByMesh(Runner.TestWorld).FindRef(CubePath);
}

/**
 * GPU test: culling cell hash table saturation - more distinct (value, cell) keys than table slots.
 *
 * 6x6x4 = 144 distinct cells go into the 72-slot table. The linear probe insert only fails once every slot is
 * filled and occupied slots never empty, so the run must complete without hanging, spawn exactly 72 instances
 * (the overflow keys drop) regardless of thread timing, and raise the saturation validation error.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUCullingCellsSaturationTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.CullingCellsSaturation",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUCullingCellsSaturationTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	constexpr int32 ExpectedHashTableSize = 6 * 6 * 1 * 1 * 2; // XY cells x cells-per-column x values x 1/loadfactor = 72

	FScopedCVarInt StorageScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellStorage"), /*Force hashed*/2);
	FScopedCVarInt CellsPerColumnScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellsExpectedCellsPerColumn"), 1);

	// The census counts PISM components, so force the component-based factory (project config may enable the componentless FastGeo path).
	FScopedCVarInt ComponentlessScope(*this, TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"), 0);

	// The saturation validation error must fire exactly once (the test fails if it does not occur).
	AddExpectedError(TEXT("Culling cell hash table saturated"), EAutomationExpectedErrorFlags::Contains, /*Occurrences=*/1);

	return TestEqual(TEXT("Spawned instances equal the hash table capacity"), RunHashTableOccupancyGraph(this, 6, 6, 4), ExpectedHashTableSize);
}

/**
 * GPU test: culling cell hash table at a high load factor - table mostly full but not saturated.
 *
 * 6x5x2 = 60 distinct cells go into the 72-slot table (83% occupancy). Nothing drops, so all 60 instances must
 * spawn, and the >= 70% load factor validation error must fire exactly once.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUCullingCellsLoadFactorTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.CullingCellsLoadFactor",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUCullingCellsLoadFactorTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	constexpr int32 NumPoints = 6 * 5 * 2; // 60 occupied slots of 72 = 83% load factor

	FScopedCVarInt StorageScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellStorage"), /*Force hashed*/2);
	FScopedCVarInt CellsPerColumnScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellsExpectedCellsPerColumn"), 1);

	// The census counts PISM components, so force the component-based factory (project config may enable the componentless FastGeo path).
	FScopedCVarInt ComponentlessScope(*this, TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"), 0);

	// The unsafe load factor validation error must fire exactly once (the test fails if it does not occur).
	AddExpectedError(TEXT("reached an unsafe load factor"), EAutomationExpectedErrorFlags::Contains, /*Occurrences=*/1);

	return TestEqual(TEXT("All instances spawned at high load factor"), RunHashTableOccupancyGraph(this, 6, 5, 2), NumPoints);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSpawnerGPUScaleRangesTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.ScaleRanges",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerGPUScaleRangesTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;

	struct FScaleCase
	{
		const TCHAR* Name;
		TArray<FVector> Scales;
		FVector2f ExpectedRange;
		FRotator Rotation = FRotator::ZeroRotator;
		float Tolerance = 0.00001f;
	};
	constexpr float ScaleEpsilon = INSTANCE_CULLING_SCALE_EPSILON;
	const TArray<FScaleCase> Cases = {
		{ TEXT("Unit"), { FVector(1.0) }, FVector2f(1.0f - ScaleEpsilon, 1.0f + ScaleEpsilon) },
		{ TEXT("Mixed"), { FVector(4.0), FVector(0.5), FVector(2.0) }, FVector2f(0.5f - 0.5f * ScaleEpsilon, 4.0f + 4.0f * ScaleEpsilon) },
		{ TEXT("Mirrored"), { FVector(-0.25, 2.0, -4.0) }, FVector2f(0.25f - 4.0f * ScaleEpsilon, 4.0f + 4.0f * ScaleEpsilon) },
		{ TEXT("ZeroAxis"), { FVector(0.0, -2.0, 3.0) }, FVector2f(0.0f, 3.0f + 3.0f * ScaleEpsilon) },
		{ TEXT("Zero"), { FVector::ZeroVector }, FVector2f::ZeroVector },
		{ TEXT("Nonuniform"), { FVector(0.000001, 1024.0, -1.0) }, FVector2f(0.0f, 1024.0f + 1024.0f * ScaleEpsilon), FRotator::ZeroRotator, 0.001f },
		{ TEXT("ExponentBoundary"), { FVector(1.99999) }, FVector2f(1.99999f - 1.99999f * ScaleEpsilon, 1.99999f + 1.99999f * ScaleEpsilon) },
		// GetPointTransform uses half-precision rotation; allow that small difference in the expected endpoints.
		{ TEXT("RotatedMirrored"), { FVector(-0.5, 2.0, 4.0) }, FVector2f(0.5f - 4.0f * ScaleEpsilon, 4.0f + 4.0f * ScaleEpsilon), FRotator(17.0, 43.0, 11.0), 0.002f }
	};
	const TArray<TStrongObjectPtr<UStaticMesh>> KeepMeshesResident = PreloadAndCompileMeshes({ CubePath });
	FScopedCVarInt ComponentlessScope(*this, TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"), 0);
	bool bPassed = true;

	for (int32 StorageMode : { 1, 2 })
	{
		FScopedCVarInt StorageScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellStorage"), StorageMode);
		FPCGGPUGraphTestRunner Runner;
		TArray<FTransform> Transforms;
		for (int32 CaseIndex = 0; CaseIndex < Cases.Num(); ++CaseIndex)
		{
			const FScaleCase& ScaleCase = Cases[CaseIndex];
			// Distinct counts identify each cell independently of hash order. Cross thread-group boundaries
			// to exercise the atomic reduction, and leave gaps between cells to exercise empty slots.
			for (int32 InstanceIndex = 0; InstanceIndex < 65 + CaseIndex; ++InstanceIndex)
			{
				Transforms.Emplace(ScaleCase.Rotation.Quaternion(), FVector(-1800.0 + CaseIndex * 512.0, 20.0, 20.0),
					ScaleCase.Scales[InstanceIndex % ScaleCase.Scales.Num()]);
			}
		}

		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);
		UPCGNode* AttributeNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName("MeshPath"), FSoftObjectPath(CubePath));
		UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
		UPCGNode* SpawnerNode = Runner.Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
		SpawnerSettings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName("MeshPath"));
		SpawnerSettings->bApplyMeshBoundsToPoints = false;
		SpawnerSettings->bSynchronousLoad = true;
		SpawnerSettings->SetExecuteOnGPU(true);
		EnableCullingCells(SpawnerSettings, 256);

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
		Runner.Graph->AddEdge(AttributeNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

		TArray<FPCGDataCollection> Output;
		if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, Output))
		{
			return false;
		}

		Runner.TestWorld->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		int32 NumComponents = 0;
		for (TObjectIterator<UPCGProceduralISMComponent> It; It; ++It)
		{
			if (!IsValid(*It) || It->GetWorld() != Runner.TestWorld)
			{
				continue;
			}

			++NumComponents;
			FPrimitiveSceneProxy* SceneProxy = It->GetSceneProxy();
			if (!TestNotNull(TEXT("Scale test scene proxy"), SceneProxy))
			{
				bPassed = false;
				continue;
			}

			TSharedPtr<FInstanceSceneDataImmutable, ESPMode::ThreadSafe> ImmutableData;
			ENQUEUE_RENDER_COMMAND(PCGReadAnalyzedScaleRanges)([SceneProxy, &ImmutableData](FRHICommandListImmediate& RHICmdList)
			{
				if (const FInstanceSceneDataBuffers* Buffers = SceneProxy->GetInstanceSceneDataBuffers())
				{
					ImmutableData = Buffers->GetImmutable();
				}
			});
			FlushRenderingCommands();

			if (!TestTrue(TEXT("Analyzed scale metadata available"), ImmutableData.IsValid()))
			{
				bPassed = false;
				continue;
			}

			const TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>& Hashes = ImmutableData->GetCompressedInstanceSpatialHashes();
			bPassed &= TestEqual(TEXT("Only occupied cells emitted"), Hashes.Num(), Cases.Num());
			TSet<int32> SeenCases;
			for (int32 ItemIndex = 0; ItemIndex < Hashes.Num(); ++ItemIndex)
			{
				const int32 CaseIndex = static_cast<int32>(Hashes[ItemIndex].NumInstances) - 65;
				if (!TestTrue(TEXT("Cell count identifies a unique scale case"), Cases.IsValidIndex(CaseIndex) && !SeenCases.Contains(CaseIndex)))
				{
					bPassed = false;
					continue;
				}
				SeenCases.Add(CaseIndex);

				const FScaleCase& ScaleCase = Cases[CaseIndex];
				const FString Label = FString::Printf(TEXT("%s (storage %d)"), ScaleCase.Name, StorageMode);
				const FVector2f Range = ImmutableData->GetCompressedInstanceSpatialHashes()[ItemIndex].MinMaxInstanceScale;
				bPassed &= TestEqual(Label + TEXT(" minimum"), Range.X, ScaleCase.ExpectedRange.X, ScaleCase.Tolerance);
				bPassed &= TestEqual(Label + TEXT(" maximum"), Range.Y, ScaleCase.ExpectedRange.Y, ScaleCase.Tolerance);

				for (const FVector& Scale : ScaleCase.Scales)
				{
					const FRenderTransform Uncompressed(FTransform(ScaleCase.Rotation.Quaternion(), FVector::ZeroVector, Scale).ToMatrixWithScale());
					const FRenderTransform Compressed = FCompressedTransform(Uncompressed).ToRenderTransform();
					for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
					{
						const float UncompressedScale = Uncompressed.TransformRows[AxisIndex].Length();
						const float CompressedScale = Compressed.TransformRows[AxisIndex].Length();
						bPassed &= TestTrue(Label + TEXT(" encloses uncompressed axis"), Range.X <= UncompressedScale && UncompressedScale <= Range.Y);
						bPassed &= TestTrue(Label + TEXT(" encloses compressed axis"), Range.X <= CompressedScale && CompressedScale <= Range.Y);
					}
				}
			}
			bPassed &= TestEqual(TEXT("Every scale case observed"), SeenCases.Num(), Cases.Num());
		}
		bPassed &= TestEqual(TEXT("One component for the test mesh"), NumComponents, 1);
	}

	return bPassed;
}

// Separate GPU producers retain different string-table orders. Joining the spawning branches groups their analysis
// kernels, which must count remapped mesh keys while reusing both producer buffers.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGStaticMeshSpawnerRemappedStringKeysTest, FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSpawner.RemappedStringKeys", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSpawnerRemappedStringKeysTest::RunTest(const FString& Parameters)
{
	using namespace PCGStaticMeshSpawnerGPUTest;
	const TArray<TStrongObjectPtr<UStaticMesh>> ResidentMeshes = PreloadAndCompileMeshes({ CubePath, CylinderPath });

	// The census inspects PISM components; FastGeo does not create those components.
	FScopedCVarInt ComponentlessScope(*this, TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"), 0);

	for (int32 StorageMode : { 0, 1, 2 })
	{
		// Cover unculled, dense and hashed spawning with the same remapped inputs.
		FScopedCVarInt StorageScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellStorage"), StorageMode);
		FPCGGPUGraphTestRunner Runner;
		TArray<UPCGNode*> Spawners;
		TArray<UPCGNode*> Captures;
		for (int32 Branch = 0; Branch < 2; ++Branch)
		{
			UPCGNode* Unused = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName("Unused"), Branch == 0 ? CylinderPath : CubePath);
			UPCGAddAttributeSettings* PathSettings = nullptr;
			UPCGNode* Path = Runner.Graph->AddNodeOfType<UPCGAddAttributeSettings>(PathSettings);
			PathSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
			PathSettings->AttributeTypes.StringValue = Branch == 0 ? CubePath : CylinderPath;
			PathSettings->OutputTarget.SetAttributeName(FName("MeshPath"));
			Runner.Graph->AddEdge(Unused, PCGPinConstants::DefaultOutputLabel, Path, PCGPinConstants::DefaultInputLabel);

			UPCGCustomHLSLSettings* GeneratorSettings = nullptr;
			UPCGNode* Generator = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GeneratorSettings);
			GeneratorSettings->SetKernelType(EPCGKernelType::PointGenerator);
			GeneratorSettings->NumElements = Branch == 0 ? 2 : 3;
			GeneratorSettings->InputPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Param);
			GeneratorSettings->SetSourceText(TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'MeshPath', In_GetStringKey(0, 0, 'MeshPath'));\n"
				"Out_SetPosition(Out_DataIndex, ElementIndex, float3(ElementIndex * 300, 0, 0));"));
			Runner.Graph->AddEdge(Path, PCGPinConstants::DefaultOutputLabel, Generator, PCGPinConstants::DefaultInputLabel);

			UPCGGatherSettings* InputSettings = nullptr;
			UPCGNode* Input = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(InputSettings);
			Runner.Graph->AddEdge(Generator, PCGPinConstants::DefaultOutputLabel, Input, PCGPinConstants::DefaultInputLabel);
			UPCGStaticMeshSpawnerSettings* Settings = nullptr;
			UPCGNode* Spawner = Runner.Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(Settings);
			Settings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName("MeshPath"));
			Settings->OutAttributeName = SelectedMeshAttribute;
			Settings->bApplyMeshBoundsToPoints = false;
			Settings->bSynchronousLoad = true;
			Settings->SetExecuteOnGPU(true);

			if (StorageMode != 0)
			{
				EnableCullingCells(Settings, 256);
			}

			Runner.Graph->AddEdge(Input, PCGPinConstants::DefaultOutputLabel, Spawner, PCGPinConstants::DefaultInputLabel);
			Spawners.Add(Spawner);
			UPCGGatherSettings* CaptureSettings = nullptr;
			UPCGNode* Capture = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(CaptureSettings);
			Runner.Graph->AddEdge(Spawner, PCGPinConstants::DefaultOutputLabel, Capture, PCGPinConstants::DefaultInputLabel);
			Captures.Add(Capture);
		}

		UPCGCustomHLSLSettings* JoinSettings = nullptr;
		UPCGNode* Join = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(JoinSettings);
		JoinSettings->SetKernelType(EPCGKernelType::PointProcessor);
		JoinSettings->InputPins.Emplace(FName("Other"), EPCGDataType::Point);
		JoinSettings->SetSourceText(TEXT("Out_SetDensity(Out_DataIndex, ElementIndex, Other_GetDensity(0, 0));"));
		Join->UpdateAfterSettingsChangeDuringCreation();
		Runner.Graph->AddEdge(Spawners[0], PCGPinConstants::DefaultOutputLabel, Join, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(Spawners[1], PCGPinConstants::DefaultOutputLabel, Join, FName("Other"));
		UPCGGatherSettings* OutputSettings = nullptr;
		UPCGNode* Output = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(OutputSettings);
		Runner.Graph->AddEdge(Join, PCGPinConstants::DefaultOutputLabel, Output, PCGPinConstants::DefaultInputLabel);

		TArray<FPCGDataCollection> Results;
		if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = Captures }, Results))
		{
			return false;
		}

		const TMap<FString, int32> Census = CountSpawnedInstancesByMesh(Runner.TestWorld);
		TestEqual(TEXT("Cube instance count"), Census.FindRef(CubePath), 2);
		TestEqual(TEXT("Cylinder instance count"), Census.FindRef(CylinderPath), 3);
		if (!TestEqual(TEXT("Both branches captured"), Results.Num(), 2))
		{
			return false;
		}

		for (int32 Branch = 0; Branch < 2; ++Branch)
		{
			if (!TestEqual(TEXT("One output per spawner"), Results[Branch].TaggedData.Num(), 1))
			{
				return false;
			}

			TArray<FString> SelectedPaths;
			if (!ReadSelectedMeshPaths(this, Results[Branch].TaggedData[0].Data, SelectedPaths))
			{
				return false;
			}

			TestEqual(TEXT("Selected mesh count"), SelectedPaths.Num(), Branch == 0 ? 2 : 3);
			for (const FString& SelectedPath : SelectedPaths)
			{
				TestEqual(TEXT("Correct mesh selected"), SelectedPath, Branch == 0 ? CubePath : CylinderPath);
			}
		}
	}

	return !HasAnyErrors();
}

#endif // WITH_EDITOR
