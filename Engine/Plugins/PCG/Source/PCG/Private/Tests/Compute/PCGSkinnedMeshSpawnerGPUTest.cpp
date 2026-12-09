// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Components/PCGProceduralISKMComponent.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGConvertToAttributeSet.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGMergeElement.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Elements/PCGSkinnedMeshSpawner.h"
#include "InstanceDataPackers/PCGInstanceDataPackerByAttribute.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"
#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "SkinnedAssetCompiler.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopedCVar.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

// -----------------------------------------------------------------------------------------
// GPU tests for the Skinned Mesh Spawner. They mirror PCGStaticMeshSpawnerGPUTest.cpp.
// -----------------------------------------------------------------------------------------

namespace PCGSkinnedMeshSpawnerGPUTest
{
	/** Engine-shipped skeletal mesh, so the spawner has a real USkinnedAsset to instance. */
	const FString SkeletalCubePath = TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube");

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

	/** Synchronously load the skeletal mesh and finish its async compilation. */
	TStrongObjectPtr<USkinnedAsset> PreloadAndCompileMesh()
	{
		USkinnedAsset* Mesh = LoadObject<USkeletalMesh>(nullptr, *SkeletalCubePath);
		if (Mesh)
		{
			FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
		}

		return TStrongObjectPtr<USkinnedAsset>(Mesh);
	}

	/**
	 * Read the SelectedMesh attribute from a single point data as strings. The GPU path writes SelectedMesh as a
	 * string-key attribute, so read through an accessor that broadcasts it to FString rather than assuming a type.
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
	void EnableCullingCells(UPCGSkinnedMeshSpawnerSettings* InSettings, int32 InCellSize)
	{
		FBoolProperty* SetupProperty = FindFProperty<FBoolProperty>(UPCGSkinnedMeshSpawnerSettings::StaticClass(), TEXT("bSetupCullingCells"));
		FIntProperty* CellSizeProperty = FindFProperty<FIntProperty>(UPCGSkinnedMeshSpawnerSettings::StaticClass(), TEXT("CullingCellSize"));
		if (ensureMsgf(SetupProperty && CellSizeProperty, TEXT("Culling cell properties not found, test would silently run without culling cells.")))
		{
			SetupProperty->SetPropertyValue_InContainer(InSettings, true);
			CellSizeProperty->SetPropertyValue_InContainer(InSettings, InCellSize);
		}
	}

	/** Every procedural skinned component the spawner created in the given world. */
	TArray<UPCGProceduralISKMComponent*> CollectSpawnedComponents(const UWorld* InWorld)
	{
		TArray<UPCGProceduralISKMComponent*> Components;

		for (TObjectIterator<UPCGProceduralISKMComponent> It; It; ++It)
		{
			if (IsValid(*It) && It->GetWorld() == InWorld)
			{
				Components.Add(*It);
			}
		}

		return Components;
	}

	/** Total instances allocated across every spawned component in the given world. */
	int32 CountSpawnedInstances(const UWorld* InWorld)
	{
		int32 Total = 0;
		for (const UPCGProceduralISKMComponent* Component : CollectSpawnedComponents(InWorld))
		{
			Total += Component->GetNumInstances();
		}

		return Total;
	}

	/** Adds a GPU skinned spawner node that writes SelectedMesh and does not touch point bounds. */
	UPCGNode* AddSpawnerNode(FPCGGPUGraphTestRunner& Runner, UPCGSkinnedMeshSpawnerSettings*& OutSettings)
	{
		UPCGNode* Node = Runner.Graph->AddNodeOfType<UPCGSkinnedMeshSpawnerSettings>(OutSettings);
		OutSettings->OutAttributeName = SelectedMeshAttribute;
		OutSettings->bApplyMeshBoundsToPoints = false;
		OutSettings->bSynchronousLoad = true;
		OutSettings->TargetActor = Runner.TestActor;
		OutSettings->SetExecuteOnGPU(true);

		return Node;
	}

	/** Asserts every output point selected the skeletal cube, and that exactly ExpectedInstances instances were allocated. */
	bool ValidateAllSelectedCube(FAutomationTestBase* Test, const FPCGDataCollection& OutData, const UWorld* InWorld, int32 ExpectedInstances)
	{
		bool bPassed = PCGTestsCommon::ValidateSingleTaggedData(Test, OutData, [Test](const FPCGTaggedData& TaggedData)
		{
			TArray<FString> SelectedPaths;
			if (!ReadSelectedMeshPaths(Test, TaggedData.Data, SelectedPaths))
			{
				return false;
			}

			bool bAllMatch = true;
			for (int32 Index = 0; Index < SelectedPaths.Num(); ++Index)
			{
				bAllMatch &= Test->TestEqual(*FString::Printf(TEXT("SelectedMesh[%d]"), Index), SelectedPaths[Index], SkeletalCubePath);
			}

			return bAllMatch;
		});

		bPassed &= Test->TestEqual(TEXT("Allocated instance count"), CountSpawnedInstances(InWorld), ExpectedInstances);

		return bPassed;
	}
}

/**
 * GPU test: by-attribute mesh selection on the skinned spawner.
 *
 *   CreatePoints[N] -> AddAttribute MeshPath=SkeletalCube -> SkinnedMeshSpawner (ByAttribute, GPU) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSkinnedMeshSpawnerGPUByAttributeTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.SkinnedMeshSpawner.ByAttribute",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSkinnedMeshSpawnerGPUByAttributeTest::RunTest(const FString& Parameters)
{
	using namespace PCGSkinnedMeshSpawnerGPUTest;

	const TStrongObjectPtr<USkinnedAsset> KeepMeshResident = PreloadAndCompileMesh();
	if (!TestTrue(TEXT("Skeletal cube loaded"), KeepMeshResident.IsValid()))
	{
		return false;
	}

	constexpr int32 NumPoints = 6;

	FPCGGPUGraphTestRunner Runner;

	TArray<FTransform> Transforms;
	Transforms.Reserve(NumPoints);
	for (int32 Index = 0; Index < NumPoints; ++Index)
	{
		Transforms.Emplace(FVector(Index * 200.0, 0.0, 0.0));
	}

	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);
	UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("MeshPath")), FSoftObjectPath(SkeletalCubePath));

	UPCGSkinnedMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = AddSpawnerNode(Runner, SpawnerSettings);
	SpawnerSettings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName(TEXT("MeshPath")));

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidateAllSelectedCube(this, OutNodeData[0], Runner.TestWorld, NumPoints);
}

/**
 * GPU test: weighted mesh selection on the skinned spawner.
 *
 *   CreatePoints[N] -> SkinnedMeshSpawner (Weighted single entry, GPU) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSkinnedMeshSpawnerGPUWeightedTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.SkinnedMeshSpawner.Weighted",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSkinnedMeshSpawnerGPUWeightedTest::RunTest(const FString& Parameters)
{
	using namespace PCGSkinnedMeshSpawnerGPUTest;

	const TStrongObjectPtr<USkinnedAsset> KeepMeshResident = PreloadAndCompileMesh();
	if (!TestTrue(TEXT("Skeletal cube loaded"), KeepMeshResident.IsValid()))
	{
		return false;
	}

	constexpr int32 NumPoints = 8;

	FPCGGPUGraphTestRunner Runner;

	TArray<FTransform> Transforms;
	Transforms.Reserve(NumPoints);
	for (int32 Index = 0; Index < NumPoints; ++Index)
	{
		Transforms.Emplace(FVector(Index * 100.0, 0.0, 0.0));
	}

	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);

	UPCGSkinnedMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = AddSpawnerNode(Runner, SpawnerSettings);
	FPCGMeshSelectorWeightedStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorWeightedStruct>();
	FPCGMeshSelectorWeightedStructEntry& MeshEntry = Selector.MeshEntries.Emplace_GetRef();
	MeshEntry.Descriptor.InitializeAs<FPCGSkinnedMeshDescriptorWrapper>();
	MeshEntry.Descriptor.GetMutable<FPCGMeshDescriptorWrapperBase>().SetMeshPath(FSoftObjectPath(SkeletalCubePath));

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidateAllSelectedCube(this, OutNodeData[0], Runner.TestWorld, NumPoints);
}

/**
 * GPU test: simple mesh selection on the skinned spawner.
 *
 *   CreatePoints[N] -> SkinnedMeshSpawner (Simple, GPU) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSkinnedMeshSpawnerGPUSimpleTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.SkinnedMeshSpawner.Simple",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSkinnedMeshSpawnerGPUSimpleTest::RunTest(const FString& Parameters)
{
	using namespace PCGSkinnedMeshSpawnerGPUTest;

	const TStrongObjectPtr<USkinnedAsset> KeepMeshResident = PreloadAndCompileMesh();
	if (!TestTrue(TEXT("Skeletal cube loaded"), KeepMeshResident.IsValid()))
	{
		return false;
	}

	constexpr int32 NumPoints = 8;

	FPCGGPUGraphTestRunner Runner;

	TArray<FTransform> Transforms;
	Transforms.Reserve(NumPoints);
	for (int32 Index = 0; Index < NumPoints; ++Index)
	{
		Transforms.Emplace(FVector(Index * 100.0, 0.0, 0.0));
	}

	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);

	UPCGSkinnedMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = AddSpawnerNode(Runner, SpawnerSettings);

	// SetMeshSelector seeds TemplateDescriptor with the skinned wrapper, which the selector needs to spawn anything.
	FPCGMeshSelectorSimpleStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorSimpleStruct>();
	Selector.Meshes.Add(FSoftObjectPath(SkeletalCubePath));

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidateAllSelectedCube(this, OutNodeData[0], Runner.TestWorld, NumPoints);
}

/**
 * GPU test: partial spawning - points with an empty mesh path select nothing.
 *
 *   2x (CreatePoints[1] -> AddAttribute MeshPath=SkeletalCube) + 2x (CreatePoints[1] -> AddAttribute MeshPath=empty)
 *     -> Merge -> SkinnedMeshSpawner (ByAttribute, GPU) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSkinnedMeshSpawnerGPUPartialSpawningTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.SkinnedMeshSpawner.PartialSpawning",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSkinnedMeshSpawnerGPUPartialSpawningTest::RunTest(const FString& Parameters)
{
	using namespace PCGSkinnedMeshSpawnerGPUTest;

	const TStrongObjectPtr<USkinnedAsset> KeepMeshResident = PreloadAndCompileMesh();
	if (!TestTrue(TEXT("Skeletal cube loaded"), KeepMeshResident.IsValid()))
	{
		return false;
	}

	const TArray<FSoftObjectPath> MeshPaths =
	{
		FSoftObjectPath(SkeletalCubePath),
		FSoftObjectPath(SkeletalCubePath),
		FSoftObjectPath(),
		FSoftObjectPath()
	};

	FPCGGPUGraphTestRunner Runner;

	UPCGMergeSettings* MergeSettings = nullptr;
	UPCGNode* MergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(MergeSettings);

	for (int32 Index = 0; Index < MeshPaths.Num(); ++Index)
	{
		const FTransform Transform(FVector(Index * 200.0, 0.0, 0.0));
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakeArrayView(&Transform, 1));
		UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("MeshPath")), MeshPaths[Index]);
		Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, MergeNode, PCGPinConstants::DefaultInputLabel);
	}

	UPCGSkinnedMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = AddSpawnerNode(Runner, SpawnerSettings);
	SpawnerSettings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName(TEXT("MeshPath")));

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(MergeNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	bool bPassed = PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [this](const FPCGTaggedData& TaggedData)
	{
		TArray<FString> SelectedPaths;
		if (!ReadSelectedMeshPaths(this, TaggedData.Data, SelectedPaths))
		{
			return false;
		}

		int32 NumSelected = 0;
		for (const FString& SelectedPath : SelectedPaths)
		{
			NumSelected += (SelectedPath == SkeletalCubePath) ? 1 : 0;
		}

		return TestEqual(TEXT("Points that selected the mesh"), NumSelected, 2);
	});

	// The two points with an empty path allocate nothing.
	bPassed &= TestEqual(TEXT("Allocated instance count"), CountSpawnedInstances(Runner.TestWorld), 2);

	return bPassed;
}

/**
 * GPU test: primitive-data mesh selection indexes a multi-row primitive table by a per-point integer.
 *
 *   3x (CreatePoints[1] -> AddAttribute Mesh=SkeletalCube -> AddAttribute CustomVal=v) -> Merge -> PointToAttributeSet
 *   3x (CreatePoints[Ni] -> AddAttribute PrimitiveIndex=i) -> Merge
 *     -> SkinnedMeshSpawner (PrimitiveData; table on the PrimitiveTable pin, GPU) -> Gather
 *
 * Every row carries the same mesh (only one skeletal mesh ships), so the rows are told apart by their custom primitive
 * data instead. Row point counts differ (3, 0, 2) so a bookkeeping error shows up as a per-row count mismatch, and the
 * empty middle row exercises the packed custom primitive data row alignment.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSkinnedMeshSpawnerGPUPrimitiveDataTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.SkinnedMeshSpawner.PrimitiveData",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSkinnedMeshSpawnerGPUPrimitiveDataTest::RunTest(const FString& Parameters)
{
	using namespace PCGSkinnedMeshSpawnerGPUTest;

	const TStrongObjectPtr<USkinnedAsset> KeepMeshResident = PreloadAndCompileMesh();
	if (!TestTrue(TEXT("Skeletal cube loaded"), KeepMeshResident.IsValid()))
	{
		return false;
	}

	const TArray<int32> PointsPerRow = { 3, 0, 2 };
	constexpr int32 NumRows = 3;

	FPCGGPUGraphTestRunner Runner;

	// Primitive table: one row per entry, each with a distinct custom primitive data value.
	UPCGMergeSettings* TableMergeSettings = nullptr;
	UPCGNode* TableMergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(TableMergeSettings);
	for (int32 RowIndex = 0; RowIndex < NumRows; ++RowIndex)
	{
		const FTransform Transform(FVector(RowIndex * 100.0, 0.0, 0.0));
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakeArrayView(&Transform, 1));
		UPCGNode* MeshNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("Mesh")), FSoftObjectPath(SkeletalCubePath));
		UPCGNode* CustomValNode = AddConstantPointAttribute(Runner.Graph, MeshNode, FName(TEXT("CustomVal")), 10.0f * (RowIndex + 1));
		Runner.Graph->AddEdge(CustomValNode, PCGPinConstants::DefaultOutputLabel, TableMergeNode, PCGPinConstants::DefaultInputLabel);
	}

	UPCGConvertToAttributeSetSettings* ConvertSettings = nullptr;
	UPCGNode* ConvertNode = Runner.Graph->AddNodeOfType<UPCGConvertToAttributeSetSettings>(ConvertSettings);
	Runner.Graph->AddEdge(TableMergeNode, PCGPinConstants::DefaultOutputLabel, ConvertNode, PCGPinConstants::DefaultInputLabel);

	// Input points: PointsPerRow[i] points carrying PrimitiveIndex=i.
	UPCGMergeSettings* PointsMergeSettings = nullptr;
	UPCGNode* PointsMergeNode = Runner.Graph->AddNodeOfType<UPCGMergeSettings>(PointsMergeSettings);
	int32 TotalPoints = 0;
	for (int32 RowIndex = 0; RowIndex < NumRows; ++RowIndex)
	{
		TArray<FTransform> Transforms;
		for (int32 PointIndex = 0; PointIndex < PointsPerRow[RowIndex]; ++PointIndex)
		{
			Transforms.Emplace(FVector(PointIndex * 300.0, RowIndex * 300.0, 0.0));
		}

		TotalPoints += PointsPerRow[RowIndex];

		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);
		UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("PrimitiveIndex")), RowIndex);
		Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, PointsMergeNode, PCGPinConstants::DefaultInputLabel);
	}

	UPCGSkinnedMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = AddSpawnerNode(Runner, SpawnerSettings);
	FPCGMeshSelectorPrimitiveDataStruct& Selector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorPrimitiveDataStruct>();
	Selector.PrimitiveIndexAttribute = FName(TEXT("PrimitiveIndex"));
	Selector.MeshAttribute = FName(TEXT("Mesh"));
	Selector.CustomPrimitiveDataAttributes.Add(FPCGAttributePropertyInputSelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(FName(TEXT("CustomVal"))));

	// The PrimitiveTable input pin only exists for the primitive-data selector, so rebuild the node's pins after
	// switching the selector type (the default pins were created for the by-attribute selector at node creation).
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

	bool bPassed = ValidateAllSelectedCube(this, OutNodeData[0], Runner.TestWorld, TotalPoints);

	// One component per populated row, each carrying its own row's custom primitive data.
	TArray<float> CustomValues;
	for (const UPCGProceduralISKMComponent* Component : CollectSpawnedComponents(Runner.TestWorld))
	{
		const TArray<float>& CustomData = Component->GetCustomPrimitiveData().Data;
		if (TestTrue(TEXT("Component carries custom primitive data"), CustomData.Num() >= 1))
		{
			CustomValues.Add(CustomData[0]);
		}
	}

	CustomValues.Sort();
	bPassed &= TestEqual(TEXT("Populated row count"), CustomValues.Num(), 2);
	if (CustomValues.Num() == 2)
	{
		// Rows 0 and 2 spawn; row 1 has no points.
		bPassed &= TestEqual(TEXT("Custom primitive data of the first populated row"), CustomValues[0], 10.0f);
		bPassed &= TestEqual(TEXT("Custom primitive data of the second populated row"), CustomValues[1], 30.0f);
	}

	return bPassed;
}

/**
 * GPU test: the by-attribute instance data packer packs mixed-type attributes without breaking skinned spawning.
 *
 *   CreatePoints[N] -> AddAttribute MeshPath -> AddAttribute PackA(float) -> AddAttribute PackB(vector4) -> AddAttribute PackC(float)
 *     -> SkinnedMeshSpawner (ByAttribute, ByAttribute instance packer [PackA, PackB, PackC], GPU) -> Gather
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSkinnedMeshSpawnerGPUInstancePackerTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.SkinnedMeshSpawner.InstancePacker",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSkinnedMeshSpawnerGPUInstancePackerTest::RunTest(const FString& Parameters)
{
	using namespace PCGSkinnedMeshSpawnerGPUTest;

	const TStrongObjectPtr<USkinnedAsset> KeepMeshResident = PreloadAndCompileMesh();
	if (!TestTrue(TEXT("Skeletal cube loaded"), KeepMeshResident.IsValid()))
	{
		return false;
	}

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

	UPCGNode* MeshNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("MeshPath")), FSoftObjectPath(SkeletalCubePath));

	// Pack sources: float, then vector4, then float (differing strides exercise the packing layout).
	UPCGNode* PackANode = AddConstantPointAttribute(Runner.Graph, MeshNode, FName(TEXT("PackA")), PackAValue);
	UPCGNode* PackBNode = AddConstantPointAttribute(Runner.Graph, PackANode, FName(TEXT("PackB")), PackBValue);
	UPCGNode* PackCNode = AddConstantPointAttribute(Runner.Graph, PackBNode, FName(TEXT("PackC")), PackCValue);

	UPCGSkinnedMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = AddSpawnerNode(Runner, SpawnerSettings);
	SpawnerSettings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName(TEXT("MeshPath")));

	SpawnerSettings->SetInstancePackerType(UPCGInstanceDataPackerByAttribute::StaticClass());
	UPCGInstanceDataPackerByAttribute* Packer = CastChecked<UPCGInstanceDataPackerByAttribute>(SpawnerSettings->InstancePackerParameters);
	for (const TCHAR* AttributeName : { TEXT("PackA"), TEXT("PackB"), TEXT("PackC") })
	{
		FPCGAttributePropertyInputSelector& Selector = Packer->AttributeSelectors.AddDefaulted_GetRef();
		Selector.SetAttributeName(FName(AttributeName));
	}

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(PackCNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	bool bPassed = ValidateAllSelectedCube(this, OutNodeData[0], Runner.TestWorld, NumPoints);

	// Six custom floats per instance: 1 + 4 + 1.
	for (const UPCGProceduralISKMComponent* Component : CollectSpawnedComponents(Runner.TestWorld))
	{
		bPassed &= TestEqual(TEXT("Custom data floats per instance"), Component->GetNumCustomDataFloats(), 6);
	}

	bPassed &= PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [this, PackAValue, &PackBValue, PackCValue](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}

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

		bool bAttributesMatch = true;

		const FConstPCGPointValueRanges Ranges(OutPoints);
		for (int32 Index = 0; Index < OutPoints->GetNumPoints(); ++Index)
		{
			const int64 Key = Ranges.MetadataEntryRange[Index];
			bAttributesMatch &= TestEqual(*FString::Printf(TEXT("PackA[%d]"), Index), PackA->GetValueFromItemKey(Key), PackAValue);
			bAttributesMatch &= TestEqual(*FString::Printf(TEXT("PackC[%d]"), Index), PackC->GetValueFromItemKey(Key), PackCValue);
			bAttributesMatch &= TestTrue(*FString::Printf(TEXT("PackB[%d]"), Index), PackB->GetValueFromItemKey(Key).Equals(PackBValue, 0.001));
		}

		return bAttributesMatch;
	});

	return bPassed;
}

/**
 * GPU test: culling cells on the skinned spawner, dense grid vs sparse hash table storage.
 *
 *   CreatePoints[N] -> AddAttribute MeshPath -> SkinnedMeshSpawner (ByAttribute, culling cells, GPU) -> Gather
 *
 * The same graph runs once with pcg.RuntimeGeneration.ISM.CullingCellStorage forced dense and once forced hashed; both must allocate the same instances and produce component bounds containing every instance.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGSkinnedMeshSpawnerGPUCullingCellsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.SkinnedMeshSpawner.CullingCells",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGSkinnedMeshSpawnerGPUCullingCellsTest::RunTest(const FString& Parameters)
{
	using namespace PCGSkinnedMeshSpawnerGPUTest;

	const TStrongObjectPtr<USkinnedAsset> KeepMeshResident = PreloadAndCompileMesh();
	if (!TestTrue(TEXT("Skeletal cube loaded"), KeepMeshResident.IsValid()))
	{
		return false;
	}

	constexpr int32 NumUniquePositions = 6;
	constexpr int32 CullingCellSize = 256;

	// Positions spread across X, Y and Z so instances occupy many distinct culling cells, plus one duplicated
	// position so at least one cell counts two instances.
	auto MakePositions = []()
	{
		TArray<FTransform> Transforms;
		Transforms.Reserve(NumUniquePositions + 1);
		for (int32 Index = 0; Index < NumUniquePositions; ++Index)
		{
			Transforms.Emplace(FVector(Index * 300.0, 0.0, (Index % 3) * 300.0));
		}

		// Copy first: TArray::Add asserts if the source element aliases the array being modified.
		const FTransform DuplicatedPosition = Transforms[0];
		Transforms.Add(DuplicatedPosition);
		return Transforms;
	};

	auto RunWithStorageMode = [this, &MakePositions](int32 InStorageMode, int32& OutInstanceCount) -> bool
	{
		FScopedCVarInt StorageScope(*this, TEXT("pcg.RuntimeGeneration.ISM.CullingCellStorage"), InStorageMode);

		FPCGGPUGraphTestRunner Runner;

		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, MakePositions());
		UPCGNode* AttrNode = AddConstantPointAttribute(Runner.Graph, PointsNode, FName(TEXT("MeshPath")), FSoftObjectPath(SkeletalCubePath));

		UPCGSkinnedMeshSpawnerSettings* SpawnerSettings = nullptr;
		UPCGNode* SpawnerNode = AddSpawnerNode(Runner, SpawnerSettings);
		SpawnerSettings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName(TEXT("MeshPath")));
		EnableCullingCells(SpawnerSettings, CullingCellSize);

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

		Runner.Graph->AddEdge(AttrNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

		TArray<FPCGDataCollection> OutNodeData;
		if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
		{
			return false;
		}

		bool bPassed = PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [this](const FPCGTaggedData& TaggedData)
		{
			TArray<FString> SelectedPaths;
			return ReadSelectedMeshPaths(this, TaggedData.Data, SelectedPaths);
		});

		OutInstanceCount = CountSpawnedInstances(Runner.TestWorld);

		// The world bounds read back per culling cell must cover the instance positions.
		for (const UPCGProceduralISKMComponent* Component : CollectSpawnedComponents(Runner.TestWorld))
		{
			FBox WorldBounds(EForceInit::ForceInit);
			Component->GetBounds(WorldBounds);
			bPassed &= TestTrue(*FString::Printf(TEXT("Component world bounds valid (storage %d)"), InStorageMode), WorldBounds.IsValid != 0);

			// Small tolerance for the normalized fixed-point encoding of the min/max readback.
			const FBox ExpandedBounds = WorldBounds.ExpandBy(50.0);
			for (const FTransform& Transform : MakePositions())
			{
				bPassed &= TestTrue(*FString::Printf(TEXT("Instance position inside component bounds (storage %d)"), InStorageMode),
					ExpandedBounds.IsInsideOrOn(Transform.GetLocation()));
			}
		}

		return bPassed;
	};

	int32 DenseInstanceCount = 0;
	int32 HashedInstanceCount = 0;

	bool bPassed = RunWithStorageMode(/*Dense*/1, DenseInstanceCount);
	bPassed &= RunWithStorageMode(/*Hashed*/2, HashedInstanceCount);

	// The analysis counters allocate exactly one instance per input point.
	bPassed &= TestEqual(TEXT("Dense instance count"), DenseInstanceCount, NumUniquePositions + 1);
	bPassed &= TestEqual(TEXT("Hashed instance count"), HashedInstanceCount, NumUniquePositions + 1);

	return bPassed;
}

#endif // WITH_EDITOR
