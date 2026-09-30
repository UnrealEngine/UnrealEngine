// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/PCGTestsCommon.h"

#if WITH_EDITOR

#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGCrc.h"
#include "PCGData.h"
#include "PCGElement.h"
#include "PCGManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "PCGParamData.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Elements/PCGSkinnedMeshSpawner.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Utils/PCGValueRange.h"

#include "CoreTypes.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "SkinnedAssetCompiler.h"
#include "StaticMeshCompiler.h"
#include "Templates/UniquePtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace PCGMeshSpawnerReuseTest
{
	struct FExecutionResult
	{
		bool bFullReuse = false;
		TArray<bool> InputReuse;
		TArray<FPCGCrc> InputCrcs;
		int32 NumTouchedResources = 0;
	};

	UPCGBasePointData* CreatePoints(const TArray<FVector>& Positions)
	{
		UPCGBasePointData* Points = PCGTestsCommon::CreateEmptyBasePointData();
		Points->SetNumPoints(Positions.Num());
		Points->SetDensity(1.0f);
		TPCGValueRange<FTransform> Transforms = Points->GetTransformValueRange();
		TPCGValueRange<int32> Seeds = Points->GetSeedValueRange();
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			Transforms[Index] = FTransform(Positions[Index]);
			Seeds[Index] = Index;
		}
		return Points;
	}

	UPCGParamData* CreatePrimitiveTable(const FSoftObjectPath& MeshPath, float CustomValue)
	{
		UPCGParamData* Table = NewObject<UPCGParamData>();
		FPCGMetadataAttribute<FSoftObjectPath>* Mesh = Table->Metadata->CreateAttribute<FSoftObjectPath>("Mesh", FSoftObjectPath(), false, false);
		FPCGMetadataAttribute<float>* CustomData = Table->Metadata->CreateAttribute<float>("CustomValue", 0.0f, false, false);
		const PCGMetadataEntryKey Entry = Table->Metadata->AddEntry();
		Mesh->SetValue(Entry, MeshPath);
		CustomData->SetValue(Entry, CustomValue);
		return Table;
	}

	TArray<UPCGManagedInstancedMeshComponent*> GetResources(const PCGTestsCommon::FTestData& TestData)
	{
		TArray<UPCGManagedInstancedMeshComponent*> Resources;
		TestData.TestPCGComponent->ForEachManagedResource([&Resources](UPCGManagedResource* Resource)
		{
			if (UPCGManagedInstancedMeshComponent* MeshResource = Cast<UPCGManagedInstancedMeshComponent>(Resource))
			{
				Resources.Add(MeshResource);
			}
		});
		return Resources;
	}

	UPrimitiveComponent* GetComponent(UPCGManagedInstancedMeshComponent* Resource)
	{
		if (UPCGManagedISMComponent* StaticResource = Cast<UPCGManagedISMComponent>(Resource))
		{
			return StaticResource->GetComponent();
		}
		return CastChecked<UPCGManagedISKMComponent>(Resource)->GetComponent();
	}

	bool ExecuteSpawner(FAutomationTestBase& Test, PCGTestsCommon::FTestData& TestData, FExecutionResult& OutResult)
	{
		TestData.TestPCGComponent->ForEachManagedResource([](UPCGManagedResource* Resource)
		{
			TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
			Resource->Release(/*bHardRelease=*/false, ActorsToDelete);
		});

		TestData.InputData.ComputeCrcs(/*bFullDataCrc=*/false);
		FPCGElementPtr Element = TestData.Settings->GetElement();
		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		FPCGMeshSpawnerContextBase* SpawnerContext = static_cast<FPCGMeshSpawnerContextBase*>(Context.Get());
		// Yield between phases so the prepared reuse flags can be inspected before Execute consumes the lists.
		Context->AsyncState.EndTime = 0.0;
		bool bCapturedReuse = false;
		for (int32 Step = 0; Step < 256; ++Step)
		{
			if (!bCapturedReuse && Context->CurrentPhase == EPCGExecutionPhase::Execute)
			{
				OutResult.bFullReuse = SpawnerContext->bSkippedDueToReuse;
				for (const FPCGMeshSpawnerContextBase::FPackedInstanceListData& Input : SpawnerContext->MeshInstancesData)
				{
					OutResult.InputReuse.Add(Input.bSkippedDueToReuse);
					OutResult.InputCrcs.Add(Input.DataCrc);
				}
				bCapturedReuse = true;
			}

			if (Element->Execute(Context.Get()))
			{
				OutResult.NumTouchedResources = SpawnerContext->TouchedResources.Num();
				FPCGManagedResourceContainerHelper(TestData.TestPCGComponent).CleanupUnusedManagedResources();
				return Test.TestTrue(TEXT("Spawner reached the execution phase"), bCapturedReuse);
			}
		}

		Element->Abort(Context.Get());
		Test.AddError(TEXT("Synchronous mesh spawner did not finish within 256 execution steps"));
		return false;
	}

	bool ValidateInstances(
		FAutomationTestBase& Test,
		const PCGTestsCommon::FTestData& TestData,
		const TArray<FVector>& ExpectedPositions,
		int32 ExpectedComponents)
	{
		const TArray<UPCGManagedInstancedMeshComponent*> Resources = GetResources(TestData);
		bool bPassed = Test.TestEqual(TEXT("Managed component count"), Resources.Num(), ExpectedComponents);
		TArray<FTransform> Transforms;
		for (UPCGManagedInstancedMeshComponent* Resource : Resources)
		{
			bPassed &= Test.TestFalse(TEXT("Resource is in use after generation"), Resource->IsMarkedUnused());
			UPrimitiveComponent* Component = GetComponent(Resource);
			if (!Test.TestNotNull(TEXT("Managed resource has a component"), Component))
			{
				return false;
			}

			if (UInstancedStaticMeshComponent* StaticComponent = Cast<UInstancedStaticMeshComponent>(Component))
			{
				for (int32 Index = 0; Index < StaticComponent->GetInstanceCount(); ++Index)
				{
					FTransform Transform;
					bPassed &= Test.TestTrue(TEXT("Read static instance transform"), StaticComponent->GetInstanceTransform(Index, Transform, /*bWorldSpace=*/true));
					Transforms.Add(Transform);
				}
			}
			else
			{
				UInstancedSkinnedMeshComponent* SkinnedComponent = CastChecked<UInstancedSkinnedMeshComponent>(Component);
				for (int32 Index = 0; Index < SkinnedComponent->GetInstanceCount(); ++Index)
				{
					FTransform Transform;
					bPassed &= Test.TestTrue(TEXT("Read skinned instance transform"), SkinnedComponent->GetInstanceTransform(SkinnedComponent->GetInstanceId(Index), Transform, /*bWorldSpace=*/true));
					Transforms.Add(Transform);
				}
			}
		}

		Transforms.Sort([](const FTransform& Left, const FTransform& Right)
		{
			return Left.GetLocation().X < Right.GetLocation().X;
		});
		if (!Test.TestEqual(TEXT("Instance count after regeneration"), Transforms.Num(), ExpectedPositions.Num()))
		{
			return false;
		}
		for (int32 Index = 0; Index < Transforms.Num(); ++Index)
		{
			bPassed &= Test.TestTrue(FString::Printf(TEXT("Instance %d has the expected transform"), Index), Transforms[Index].Equals(FTransform(ExpectedPositions[Index])));
		}
		return bPassed;
	}

	bool ValidateReuse(
		FAutomationTestBase& Test,
		const FExecutionResult& Result,
		bool bExpectedFullReuse,
		const TArray<bool>& ExpectedInputReuse)
	{
		bool bPassed = Test.TestEqual(TEXT("Whole-execution reuse"), Result.bFullReuse, bExpectedFullReuse);
		if (!Test.TestEqual(TEXT("Prepared input count"), Result.InputReuse.Num(), ExpectedInputReuse.Num()))
		{
			return false;
		}
		for (int32 Index = 0; Index < ExpectedInputReuse.Num(); ++Index)
		{
			bPassed &= Test.TestEqual(FString::Printf(TEXT("Input %d reuse"), Index), Result.InputReuse[Index], ExpectedInputReuse[Index]);
		}
		return bPassed;
	}
}

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FPCGMeshSpawnerReuseTest, FPCGTestBaseClass, "Plugins.PCG.MeshSpawner.Reuse", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

void FPCGMeshSpawnerReuseTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutTestCommands = { TEXT("Static.Unchanged"), TEXT("Static.Partial"), TEXT("Static.Merged"), TEXT("Skinned.Unchanged"), TEXT("Skinned.Partial"), TEXT("Skinned.Merged"), TEXT("Skinned.PrimitiveTable") };
	OutBeautifiedNames = OutTestCommands;
}

bool FPCGMeshSpawnerReuseTest::RunTest(const FString& Parameters)
{
	using namespace PCGMeshSpawnerReuseTest;
	const bool bSkinned = Parameters.StartsWith(TEXT("Skinned."));
	const bool bUnchanged = Parameters.EndsWith(TEXT(".Unchanged"));
	const bool bMergeInputs = Parameters.EndsWith(TEXT(".Merged"));
	const bool bPrimitiveTable = Parameters.EndsWith(TEXT(".PrimitiveTable"));
	FScopedCVar<bool> AllowReuse(TEXT("pcg.MeshSpawner.AllowReuse"), true);
	const FSoftObjectPath MeshPath(bSkinned ? TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube") : TEXT("/Engine/BasicShapes/Cube.Cube"));
	TStrongObjectPtr<UObject> Mesh(MeshPath.TryLoad());
	if (!TestNotNull(TEXT("Engine test mesh is available"), Mesh.Get()))
	{
		return false;
	}
	if (bSkinned)
	{
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ CastChecked<USkeletalMesh>(Mesh.Get()) });
	}
	else
	{
		FStaticMeshCompilingManager::Get().FinishCompilation({ CastChecked<UStaticMesh>(Mesh.Get()) });
	}

	PCGTestsCommon::FTestData TestData;
	UPCGMeshSpawnerSettingsBase* Settings = bSkinned
		? static_cast<UPCGMeshSpawnerSettingsBase*>(PCGTestsCommon::GenerateSettings<UPCGSkinnedMeshSpawnerSettings>(TestData))
		: static_cast<UPCGMeshSpawnerSettingsBase*>(PCGTestsCommon::GenerateSettings<UPCGStaticMeshSpawnerSettings>(TestData));
	Settings->SetExecuteOnGPU(false);
	Settings->bSynchronousLoad = true;
	Settings->bApplyMeshBoundsToPoints = false;
	Settings->bAllowMergeDifferentDataInSameInstancedComponents = bMergeInputs;
	Settings->TargetActor = TestData.TestActor;

	const TArray<FVector> FirstPositions = { FVector(10.0, 0.0, 0.0), FVector(20.0, 0.0, 0.0) };
	const TArray<FVector> SecondPositions = { FVector(110.0, 0.0, 0.0), FVector(120.0, 0.0, 0.0) };
	const TArray<FVector> ChangedPositions = { FVector(210.0, 0.0, 0.0), FVector(220.0, 0.0, 0.0), FVector(230.0, 0.0, 0.0) };
	UPCGBasePointData* FirstPoints = CreatePoints(FirstPositions);
	FPCGTaggedData& FirstInput = TestData.InputData.TaggedData.Emplace_GetRef();
	FirstInput.Data = FirstPoints;
	FirstInput.Pin = PCGPinConstants::DefaultInputLabel;
	const int32 MutableInputIndex = TestData.InputData.TaggedData.Num();
	FPCGTaggedData& MutableInput = TestData.InputData.TaggedData.Emplace_GetRef();
	if (bPrimitiveTable)
	{
		FPCGMeshSelectorPrimitiveDataStruct& Selector = Settings->SetMeshSelector<FPCGMeshSelectorPrimitiveDataStruct>();
		Selector.PrimitiveIndexAttribute = "PrimitiveIndex";
		Selector.MeshAttribute = "Mesh";
		Selector.CustomPrimitiveDataAttributes.Add(FPCGAttributePropertyInputSelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>("CustomValue"));
		FirstPoints->Metadata->CreateAttribute<int32>("PrimitiveIndex", 0, false, false);
		MutableInput.Pin = PCGMeshSpawner::PrimitiveTablePinLabel;
		MutableInput.Data = CreatePrimitiveTable(MeshPath, 1.0f);
	}
	else
	{
		FPCGMeshSelectorWeightedStruct& Selector = Settings->SetMeshSelector<FPCGMeshSelectorWeightedStruct>();
		FPCGMeshSelectorWeightedStructEntry& Entry = Selector.MeshEntries.Emplace_GetRef();
		if (bSkinned)
		{
			Entry.Descriptor.InitializeAs<FPCGSkinnedMeshDescriptorWrapper>();
		}
		else
		{
			Entry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
		}
		Entry.Descriptor.GetMutable<FPCGMeshDescriptorWrapperBase>().SetMeshPath(MeshPath);
		MutableInput.Pin = PCGPinConstants::DefaultInputLabel;
		MutableInput.Data = CreatePoints(SecondPositions);
	}

	FExecutionResult InitialResult;
	if (!ExecuteSpawner(*this, TestData, InitialResult))
	{
		return false;
	}
	const TArray<bool> NoReuse = bPrimitiveTable ? TArray<bool>{ false } : TArray<bool>{ false, false };
	bool bPassed = ValidateReuse(*this, InitialResult, false, NoReuse);
	TArray<FVector> ExpectedPositions = FirstPositions;
	if (!bPrimitiveTable)
	{
		ExpectedPositions.Append(SecondPositions);
	}
	const int32 ExpectedComponents = bPrimitiveTable || bMergeInputs ? 1 : 2;
	if (!ValidateInstances(*this, TestData, ExpectedPositions, ExpectedComponents) || !bPassed)
	{
		return false;
	}

	TArray<TWeakObjectPtr<UPrimitiveComponent>> InitialComponents;
	TWeakObjectPtr<UPrimitiveComponent> FirstInputComponent;
	for (UPCGManagedInstancedMeshComponent* Resource : GetResources(TestData))
	{
		InitialComponents.Add(GetComponent(Resource));
		if (Resource->GetDataCrc() == InitialResult.InputCrcs[0])
		{
			FirstInputComponent = GetComponent(Resource);
		}
	}

	if (bPrimitiveTable)
	{
		TestData.InputData.TaggedData[MutableInputIndex].Data = CreatePrimitiveTable(MeshPath, 2.0f);
	}
	else if (!bUnchanged)
	{
		// Replace the input object rather than mutate data with an already cached CRC.
		TestData.InputData.TaggedData[MutableInputIndex].Data = CreatePoints(ChangedPositions);
		ExpectedPositions = FirstPositions;
		ExpectedPositions.Append(ChangedPositions);
	}

	FExecutionResult RegeneratedResult;
	if (!ExecuteSpawner(*this, TestData, RegeneratedResult))
	{
		return false;
	}
	const TArray<bool> ExpectedReuse = bPrimitiveTable ? TArray<bool>{ false } : TArray<bool>{ bUnchanged || !bMergeInputs, bUnchanged };
	if (!ValidateReuse(*this, RegeneratedResult, bUnchanged, ExpectedReuse) || !ValidateInstances(*this, TestData, ExpectedPositions, ExpectedComponents))
	{
		return false;
	}
	bPassed &= TestEqual(TEXT("Only rebuilt resources were touched"), RegeneratedResult.NumTouchedResources, bUnchanged ? 0 : 1);
	const TArray<UPCGManagedInstancedMeshComponent*> RegeneratedResources = GetResources(TestData);
	if (bUnchanged || bMergeInputs)
	{
		for (UPCGManagedInstancedMeshComponent* Resource : RegeneratedResources)
		{
			bPassed &= TestTrue(TEXT("Existing component identity is preserved"), InitialComponents.Contains(GetComponent(Resource)));
		}
	}
	else if (!bPrimitiveTable)
	{
		bPassed &= TestTrue(TEXT("Unchanged input component remains valid"), FirstInputComponent.IsValid());
		bPassed &= TestTrue(TEXT("Unchanged input retains its component"), RegeneratedResources.ContainsByPredicate([&FirstInputComponent](UPCGManagedInstancedMeshComponent* Resource)
		{
			return GetComponent(Resource) == FirstInputComponent.Get();
		}));
	}
	else if (RegeneratedResources.Num() == 1)
	{
		bPassed &= TestTrue(TEXT("Primitive table change invalidates the input CRC"), InitialResult.InputCrcs[0] != RegeneratedResult.InputCrcs[0]);
		const TArray<float>& CustomData = GetComponent(RegeneratedResources[0])->GetCustomPrimitiveData().Data;
		if (TestEqual(TEXT("Custom primitive data size"), CustomData.Num(), 1))
		{
			bPassed &= TestEqual(TEXT("Updated primitive table value reaches the component"), CustomData[0], 2.0f);
		}
		else
		{
			bPassed = false;
		}
	}
	return bPassed;
}

#endif // WITH_EDITOR
