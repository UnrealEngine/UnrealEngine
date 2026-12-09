// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/PCGTestsCommon.h"

#if WITH_EDITOR

#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGCrc.h"
#include "PCGData.h"
#include "PCGElement.h"
#include "PCGManagedResource.h"
#include "PCGManagedComponent.h"
#include "PCGManagedISKMComponent.h"
#include "PCGManagedISMComponent.h"
#include "PCGManagedResourceContainer.h"
#include "PCGParamData.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Elements/PCGSkinnedMeshSpawner.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "InstanceDataPackers/PCGInstanceDataPackerByAttribute.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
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
#include "Components/SceneComponent.h"
#include "Containers/ArrayView.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Math/Box.h"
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
		TArray<FBox> OutputBounds;
	};

	UPCGBasePointData* CreatePoints(const TArray<FVector>& Positions)
	{
		UPCGBasePointData* Points = PCGTestsCommon::CreateEmptyBasePointData();
		Points->SetNumPoints(Positions.Num());
		Points->SetDensity(1.0f);
		Points->Metadata->CreateAttribute<int32>("SequenceIndex", 7, false, false);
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
		bool bAnimationIndicesValid = true;
		for (int32 Step = 0; Step < 256; ++Step)
		{
			if (!bCapturedReuse && Context->CurrentPhase == EPCGExecutionPhase::Execute)
			{
				OutResult.bFullReuse = SpawnerContext->bSkippedDueToReuse;
				for (const FPCGMeshSpawnerContextBase::FPackedInstanceListData& Input : SpawnerContext->MeshInstancesData)
				{
					OutResult.InputReuse.Add(Input.bSkippedDueToReuse);
					OutResult.InputCrcs.Add(Input.DataCrc);
					if (TestData.Settings->IsA<UPCGSkinnedMeshSpawnerSettings>() && !Input.bSkippedDueToReuse)
					{
						for (const FPCGMeshInstanceList& Instances : Input.MeshInstances)
						{
							bAnimationIndicesValid &= Test.TestEqual(TEXT("Animation selection survives preparation yields"), Instances.AnimationIndices.Num(), Instances.Instances.Num());
							for (int32 AnimationIndex : Instances.AnimationIndices)
							{
								bAnimationIndicesValid &= Test.TestEqual(TEXT("Sequence attribute reaches selected instances"), AnimationIndex, 7);
							}
						}
					}
				}
				bCapturedReuse = true;
			}

			if (Element->Execute(Context.Get()))
			{
				OutResult.NumTouchedResources = SpawnerContext->TouchedResources.Num();
				for (const FPCGTaggedData& Output : Context->OutputData.TaggedData)
				{
					const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Output.Data);
					if (!Test.TestNotNull(TEXT("Spawner output is point data"), Points))
					{
						return false;
					}
					const TConstPCGValueRange<FVector> BoundsMin = Points->GetConstBoundsMinValueRange();
					const TConstPCGValueRange<FVector> BoundsMax = Points->GetConstBoundsMaxValueRange();
					for (int32 Index = 0; Index < Points->GetNumPoints(); ++Index)
					{
						OutResult.OutputBounds.Emplace(BoundsMin[Index], BoundsMax[Index]);
					}
				}
				FPCGManagedResourceContainerHelper(TestData.TestPCGComponent).CleanupUnusedManagedResources();
				return Test.TestTrue(TEXT("Spawner reached the execution phase"), bCapturedReuse) && bAnimationIndicesValid;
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

			bPassed &= Test.TestTrue(TEXT("Spawned component inherits actor mobility"), Component->Mobility == EComponentMobility::Movable);
			if (UInstancedStaticMeshComponent* StaticComponent = Cast<UInstancedStaticMeshComponent>(Component))
			{
				bPassed &= Test.TestEqual(TEXT("Static custom data stride"), StaticComponent->NumCustomDataFloats, 1);
				for (int32 Index = 0; Index < StaticComponent->GetInstanceCount(); ++Index)
				{
					FTransform Transform;
					bPassed &= Test.TestTrue(TEXT("Read static instance transform"), StaticComponent->GetInstanceTransform(Index, Transform, /*bWorldSpace=*/true));
					if (Test.TestTrue(TEXT("Static custom data is allocated"), StaticComponent->PerInstanceSMCustomData.IsValidIndex(Index)))
					{
						bPassed &= Test.TestEqual(TEXT("Static instance receives packed attribute"), StaticComponent->PerInstanceSMCustomData[Index], 7.0f);
					}
					else
					{
						bPassed = false;
					}
					Transforms.Add(Transform);
				}
			}
			else
			{
				UInstancedSkinnedMeshComponent* SkinnedComponent = CastChecked<UInstancedSkinnedMeshComponent>(Component);
				bPassed &= Test.TestEqual(TEXT("Skinned custom data stride"), SkinnedComponent->GetNumCustomDataFloats(), 1);
				for (int32 Index = 0; Index < SkinnedComponent->GetInstanceCount(); ++Index)
				{
					FTransform Transform;
					bPassed &= Test.TestTrue(TEXT("Read skinned instance transform"), SkinnedComponent->GetInstanceTransform(SkinnedComponent->GetInstanceId(Index), Transform, /*bWorldSpace=*/true));
					float CustomData = 0.0f;
					bPassed &= Test.TestTrue(TEXT("Read skinned custom data"), SkinnedComponent->GetCustomData(SkinnedComponent->GetInstanceId(Index), MakeArrayView(&CustomData, 1)));
					bPassed &= Test.TestEqual(TEXT("Skinned instance receives packed attribute"), CustomData, 7.0f);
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

	bool ValidateOutputBounds(FAutomationTestBase& Test, const FExecutionResult& Result, const FBox& ExpectedBounds, int32 ExpectedPointCount)
	{
		bool bPassed = Test.TestEqual(TEXT("Output point count"), Result.OutputBounds.Num(), ExpectedPointCount);
		for (const FBox& Bounds : Result.OutputBounds)
		{
			bPassed &= Test.TestTrue(TEXT("Output point bounds match the spawned mesh"), Bounds.Min.Equals(ExpectedBounds.Min) && Bounds.Max.Equals(ExpectedBounds.Max));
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

	const FBox ExpectedBounds = bSkinned
		? CastChecked<USkeletalMesh>(Mesh.Get())->GetBounds().GetBox()
		: CastChecked<UStaticMesh>(Mesh.Get())->GetBoundingBox();

	PCGTestsCommon::FTestData TestData;
	UPCGMeshSpawnerSettingsBase* Settings = nullptr;
	if (bSkinned)
	{
		UPCGSkinnedMeshSpawnerSettings* SkinnedSettings = PCGTestsCommon::GenerateSettings<UPCGSkinnedMeshSpawnerSettings>(TestData);
		SkinnedSettings->TargetActor = TestData.TestActor;
		Settings = SkinnedSettings;
	}
	else
	{
		UPCGStaticMeshSpawnerSettings* StaticSettings = PCGTestsCommon::GenerateSettings<UPCGStaticMeshSpawnerSettings>(TestData);
		StaticSettings->TargetActor = TestData.TestActor;
		Settings = StaticSettings;
	}
	Settings->SetExecuteOnGPU(false);
	Settings->bSynchronousLoad = true;
	Settings->bApplyMeshBoundsToPoints = true;
	Settings->bAllowMergeDifferentDataInSameInstancedComponents = bMergeInputs;
	TestData.TestActor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
	Settings->SetInstancePackerType(UPCGInstanceDataPackerByAttribute::StaticClass());
	CastChecked<UPCGInstanceDataPackerByAttribute>(Settings->InstancePackerParameters)->AttributeSelectors.Add(FPCGAttributePropertyInputSelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>("SequenceIndex"));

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
	bPassed &= ValidateOutputBounds(*this, InitialResult, ExpectedBounds, ExpectedPositions.Num());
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
	bPassed &= ValidateOutputBounds(*this, RegeneratedResult, ExpectedBounds, ExpectedPositions.Num());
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
