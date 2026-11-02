// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MLDeformerAsset.h"
#include "Animation/Skeleton.h"
#include "MLDeformerMorphModel.h"
#include "MLDeformerMorphModelInstance.h"
#include "Components/ExternalMorphSet.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::MLDeformer::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerMorphRegistrationTest, "MLDeformer.Framework.MorphRegistrationLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FMLDeformerMorphRegistrationTest::RunTest(const FString& Parameters)
	{
		TStrongObjectPtr<UMLDeformerAsset> Asset(NewObject<UMLDeformerAsset>());
		UMLDeformerAsset* AssetObject = Asset.Get();
		if (!AssetObject)
		{
			AddError(TEXT("Failed to create the asset fixture."));
			return false;
		}
		UMLDeformerMorphModel* Model = NewObject<UMLDeformerMorphModel>(AssetObject);
		if (!Model)
		{
			AddError(TEXT("Failed to create the model fixture."));
			return false;
		}
		AssetObject->SetModel(Model);
		Model->Init(AssetObject);
		Model->AddMorphSets(2);
		TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
		USkeletalMesh* MeshObject = Mesh.Get();
		if (!MeshObject)
		{
			AddError(TEXT("Failed to create the mesh fixture."));
			return false;
		}
		USkeleton* Skeleton = NewObject<USkeleton>(MeshObject);
		if (!Skeleton)
		{
			AddError(TEXT("Failed to create the skeleton fixture."));
			return false;
		}
		MeshObject->SetSkeleton(Skeleton);
		MeshObject->AllocateResourceForRendering();
		FSkeletalMeshRenderData* RenderData = MeshObject->GetResourceForRendering();
		if (!RenderData)
		{
			AddError(TEXT("Failed to allocate fixture render data."));
			return false;
		}
		RenderData->LODRenderData.Add(new FSkeletalMeshLODRenderData(false));
		RenderData->LODRenderData.Add(new FSkeletalMeshLODRenderData(false));
		TStrongObjectPtr<USkeletalMeshComponent> FirstComponent(NewObject<USkeletalMeshComponent>());
		TStrongObjectPtr<USkeletalMeshComponent> SecondComponent(NewObject<USkeletalMeshComponent>());
		TStrongObjectPtr<UMLDeformerMorphModelInstance> Instance(NewObject<UMLDeformerMorphModelInstance>());
		USkeletalMeshComponent* FirstComponentObject = FirstComponent.Get();
		USkeletalMeshComponent* SecondComponentObject = SecondComponent.Get();
		UMLDeformerMorphModelInstance* InstanceObject = Instance.Get();
		if (!FirstComponentObject || !SecondComponentObject || !InstanceObject)
		{
			AddError(TEXT("Failed to create the component and instance fixtures."));
			return false;
		}
		ON_SCOPE_EXIT
		{
			UMLDeformerMorphModelInstance* RemainingInstance = Instance.Get();
			if (RemainingInstance)
			{
				RemainingInstance->Release();
				RemainingInstance->MarkAsGarbage();
				Instance.Reset();
			}
			FlushRenderingCommands();
		};
		FirstComponentObject->SetSkeletalMesh(MeshObject);
		SecondComponentObject->SetSkeletalMesh(MeshObject);
		InstanceObject->SetModel(Model);
		InstanceObject->Init(FirstComponentObject);
		InstanceObject->PostMLDeformerComponentInit();
		TestTrue(TEXT("Initial registration completes"), InstanceObject->HasPostInitialized());
		constexpr int32 UnrelatedMorphID = -2;
		FirstComponentObject->AddExternalMorphSet(0, UnrelatedMorphID, MakeShared<FExternalMorphSet>());
		FirstComponentObject->RefreshExternalMorphTargetWeights();

		for (int32 RepeatIndex = 0; RepeatIndex < 6; ++RepeatIndex)
		{
			FlushRenderingCommands();
			const int32 PreviousID = InstanceObject->GetExternalMorphSetID();
			TWeakPtr<FExternalMorphSet> PreviousMorphSets[] = {Model->GetMorphTargetSet(0), Model->GetMorphTargetSet(1)};
			Model->ClearMorphTargetSets();
			Model->AddMorphSets(2);
			InstanceObject->Init(FirstComponentObject);
			TestFalse(TEXT("Reinitialization clears post-init state"), InstanceObject->HasPostInitialized());
			for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
			{
				TestFalse(TEXT("Reinitialization removes the previous registration"), FirstComponentObject->HasExternalMorphSet(LODIndex, PreviousID));
				TestFalse(TEXT("Reinitialization releases the replaced morph set"), PreviousMorphSets[LODIndex].IsValid());
			}
			InstanceObject->PostMLDeformerComponentInit();
			for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
			{
				TestTrue(TEXT("Post-init registers the current morph set"), FirstComponentObject->HasExternalMorphSet(LODIndex, InstanceObject->GetExternalMorphSetID()));
			}
			TestEqual(TEXT("Rebuilds keep registration count bounded"), FirstComponentObject->GetExternalMorphSets(0).Num(), 2);
		}

		const int32 ReleasedID = InstanceObject->GetExternalMorphSetID();
		for (int32 ReleaseIndex = 0; ReleaseIndex < 2; ++ReleaseIndex)
		{
			InstanceObject->Release();
			TestEqual(TEXT("Release invalidates the registration ID"), InstanceObject->GetExternalMorphSetID(), INDEX_NONE);
			for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
			{
				TestFalse(TEXT("Release immediately removes the registration"), FirstComponentObject->HasExternalMorphSet(LODIndex, ReleasedID));
				TestFalse(TEXT("Release immediately removes the weight data"), FirstComponentObject->GetExternalMorphWeights(LODIndex).MorphSets.Contains(ReleasedID));
			}
			TestTrue(TEXT("Other registrations survive repeated release"), FirstComponentObject->HasExternalMorphSet(0, UnrelatedMorphID));
		}
		InstanceObject->Init(FirstComponentObject);
		InstanceObject->PostMLDeformerComponentInit();
		TestTrue(TEXT("Reinitialization after release registers the new morph set"), FirstComponentObject->HasExternalMorphSet(0, InstanceObject->GetExternalMorphSetID()));

		const int32 FirstComponentID = InstanceObject->GetExternalMorphSetID();
		InstanceObject->Init(SecondComponentObject);
		for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
		{
			TestFalse(TEXT("Switching components unregisters the old component"), FirstComponentObject->HasExternalMorphSet(LODIndex, FirstComponentID));
		}
		TestTrue(TEXT("Other registrations survive reinitialization"), FirstComponentObject->HasExternalMorphSet(0, UnrelatedMorphID));
		InstanceObject->PostMLDeformerComponentInit();
		const int32 SecondComponentID = InstanceObject->GetExternalMorphSetID();
		for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
		{
			TestTrue(TEXT("Switching components registers the new component"), SecondComponentObject->HasExternalMorphSet(LODIndex, SecondComponentID));
		}

		InstanceObject->Init(nullptr);
		for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
		{
			TestFalse(TEXT("Clearing the component removes its registration"), SecondComponentObject->HasExternalMorphSet(LODIndex, SecondComponentID));
		}
		InstanceObject->Init(SecondComponentObject);
		InstanceObject->PostMLDeformerComponentInit();
		const int32 FinalID = InstanceObject->GetExternalMorphSetID();
		InstanceObject->MarkAsGarbage();
		Instance.Reset();
		CollectGarbage(RF_NoFlags, true);
		for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
		{
			TestFalse(TEXT("Destruction removes the final registration"), SecondComponentObject->HasExternalMorphSet(LODIndex, FinalID));
			TestFalse(TEXT("Destruction removes the final weight data"), SecondComponentObject->GetExternalMorphWeights(LODIndex).MorphSets.Contains(FinalID));
		}
		TestTrue(TEXT("Other registrations survive destruction"), FirstComponentObject->HasExternalMorphSet(0, UnrelatedMorphID));
		return !HasAnyErrors();
	}
}

#endif
