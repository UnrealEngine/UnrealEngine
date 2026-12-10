// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "AnimCustomInstanceHelper.h"
#include "AnimationEditorViewportClient.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/UnrealString.h"
#include "ControlRig.h"
#include "Editor/ControlRigSkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "Sequencer/ControlRigLayerInstance.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::ControlRigEditor::Tests::ViewportBoneNames
{
	/** A multi-bone engine mesh, so mesh bone indices and rig bone indices can disagree. */
	USkeletalMesh* LoadTestMesh()
	{
		return LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP"));
	}

	/** Every bone of the component's draw skeleton marked visible, as the "All Hierarchy" bone draw mode does. */
	TBitArray<> MakeAllBonesVisible(const UDebugSkelMeshComponent* MeshComponent)
	{
		return TBitArray<>(true, MeshComponent->GetReferenceSkeleton().GetNum());
	}

	TArray<FName> GetBoneNames(const FReferenceSkeleton& ReferenceSkeleton, TConstArrayView<int32> BoneIndices)
	{
		TArray<FName> BoneNames;
		for (const int32 BoneIndex : BoneIndices)
		{
			BoneNames.Add(ReferenceSkeleton.GetBoneName(BoneIndex));
		}
		return BoneNames;
	}

	FString JoinBoneIndices(TConstArrayView<int32> BoneIndices)
	{
		return FString::JoinBy(BoneIndices, TEXT(", "), [](const int32 BoneIndex) { return FString::FromInt(BoneIndex); });
	}

	FString JoinBoneNames(const FReferenceSkeleton& ReferenceSkeleton, TConstArrayView<int32> BoneIndices)
	{
		return FString::JoinBy(GetBoneNames(ReferenceSkeleton, BoneIndices), TEXT(", "), [](const FName& Name) { return Name.ToString(); });
	}

	/**
	 * The preview component of the Control Rig editor, driven by a transient rig, in its own preview world.
	 * The rig's hierarchy is filled by the caller before Bind() so the debug draw skeleton is built from it.
	 */
	struct FControlRigPreviewFixture
	{
		FControlRigPreviewFixture()
			: PreviewScene(FPreviewScene::ConstructionValues())
			, ControlRig(NewObject<UControlRig>(GetTransientPackage(), NAME_None, RF_Transient))
		{
			if (ControlRig->GetHierarchy() == nullptr)
			{
				ControlRig->SetDynamicHierarchy(NewObject<URigHierarchy>(ControlRig.Get(), TEXT("DynamicHierarchy"), RF_Transient));
			}
		}

		URigHierarchyController* GetController() const
		{
			URigHierarchy* Hierarchy = ControlRig->GetHierarchy();
			return Hierarchy ? Hierarchy->GetController(true) : nullptr;
		}

		/** Creates the preview component the way FControlRigBaseEditor does and points it at the rig. */
		UControlRigSkeletalMeshComponent* Bind(USkeletalMesh* Mesh)
		{
			UControlRigSkeletalMeshComponent* MeshComponent = NewObject<UControlRigSkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			MeshComponent->SetSkeletalMesh(Mesh);
			bool bWasCreated = false;
			FAnimCustomInstanceHelper::BindToSkeletalMeshComponent<UControlRigLayerInstance>(MeshComponent, bWasCreated);
			PreviewScene.AddComponent(MeshComponent, FTransform::Identity);

			if (UControlRigLayerInstance* AnimInstance = Cast<UControlRigLayerInstance>(MeshComponent->GetAnimInstance()))
			{
				AnimInstance->ResetControlRigTracks();
				AnimInstance->AddControlRigTrack(0, ControlRig.Get());
			}
			MeshComponent->SetControlRigBeingDebugged(ControlRig.Get());
			return MeshComponent;
		}

		FPreviewScene PreviewScene;
		TStrongObjectPtr<UControlRig> ControlRig;
	};

	/** Checks that the labelled bones are exactly the bones the viewport draws for the component. */
	void TestLabelsMatchDrawnBones(FAutomationTestBase& Test, const UDebugSkelMeshComponent* MeshComponent)
	{
		TArray<int32> DrawnBoneIndices;
		for (const FBoneIndexType BoneIndex : MeshComponent->GetDrawBoneIndices())
		{
			DrawnBoneIndices.Add(BoneIndex);
		}

		TArray<int32> LabelledBoneIndices;
		FAnimationViewportClient::GetBoneIndicesToLabel(MeshComponent, MakeAllBonesVisible(MeshComponent), INDEX_NONE, LabelledBoneIndices);

		const FReferenceSkeleton& DrawSkeleton = MeshComponent->GetReferenceSkeleton();
		Test.TestEqual(TEXT("Every drawn bone is labelled, and nothing else"),
			JoinBoneNames(DrawSkeleton, LabelledBoneIndices), JoinBoneNames(DrawSkeleton, DrawnBoneIndices));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorViewportBoneNamesRigOnlyBonesTest,
	"AI.ControlRigEditor.ViewportBoneNames.RigOnlyBones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorViewportBoneNamesRigOnlyBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::ViewportBoneNames;

	USkeletalMesh* Mesh = LoadTestMesh();
	if (!TestNotNull(TEXT("Test mesh loads"), Mesh))
	{
		return false;
	}

	// A rig that imports the mesh's bones and adds its own, as Control Rig Blueprints commonly do.
	FControlRigPreviewFixture Fixture;
	URigHierarchyController* Controller = Fixture.GetController();
	if (!TestNotNull(TEXT("Hierarchy controller"), Controller))
	{
		return false;
	}
	const TArray<FRigElementKey> ImportedBones = Controller->ImportBones(Mesh->GetRefSkeleton(), NAME_None, true, true, false, false);
	if (!TestTrue(TEXT("Mesh bones imported"), ImportedBones.Num() > 1))
	{
		return false;
	}
	const FName RigOnlyBoneName(TEXT("RigOnlyBone"));
	Controller->AddBone(RigOnlyBoneName, ImportedBones[0], FTransform(FVector(0.0, 0.0, 50.0)), true, ERigBoneType::User, false, false);

	const UControlRigSkeletalMeshComponent* MeshComponent = Fixture.Bind(Mesh);
	if (!TestEqual(TEXT("Draw skeleton holds every rig bone"), MeshComponent->GetReferenceSkeleton().GetNum(), ImportedBones.Num() + 1))
	{
		return false;
	}

	TestLabelsMatchDrawnBones(*this, MeshComponent);

	TArray<int32> LabelledBoneIndices;
	FAnimationViewportClient::GetBoneIndicesToLabel(MeshComponent, MakeAllBonesVisible(MeshComponent), INDEX_NONE, LabelledBoneIndices);
	TestTrue(TEXT("The rig-only bone is labelled"),
		GetBoneNames(MeshComponent->GetReferenceSkeleton(), LabelledBoneIndices).Contains(RigOnlyBoneName));

	// Bones hidden by the bone draw mode stay unlabelled.
	const int32 HiddenBoneIndex = MeshComponent->GetReferenceSkeleton().FindBoneIndex(RigOnlyBoneName);
	if (!TestNotEqual(TEXT("The rig-only bone is in the draw skeleton"), HiddenBoneIndex, static_cast<int32>(INDEX_NONE)))
	{
		return false;
	}
	TBitArray<> VisibleBones = MakeAllBonesVisible(MeshComponent);
	VisibleBones[HiddenBoneIndex] = false;
	FAnimationViewportClient::GetBoneIndicesToLabel(MeshComponent, VisibleBones, INDEX_NONE, LabelledBoneIndices);
	TestFalse(TEXT("A bone hidden by the draw mode is not labelled"), LabelledBoneIndices.Contains(HiddenBoneIndex));
	TestEqual(TEXT("Only the hidden bone is dropped"), LabelledBoneIndices.Num(), MeshComponent->GetDrawBoneIndices().Num() - 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorViewportBoneNamesFewerRigBonesTest,
	"AI.ControlRigEditor.ViewportBoneNames.FewerRigBonesThanMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorViewportBoneNamesFewerRigBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::ViewportBoneNames;

	USkeletalMesh* Mesh = LoadTestMesh();
	if (!TestNotNull(TEXT("Test mesh loads"), Mesh))
	{
		return false;
	}

	// A rig with a short chain of its own bones, fewer than the preview mesh has.
	FControlRigPreviewFixture Fixture;
	URigHierarchyController* Controller = Fixture.GetController();
	if (!TestNotNull(TEXT("Hierarchy controller"), Controller))
	{
		return false;
	}
	FRigElementKey ParentKey;
	for (const TCHAR* BoneName : { TEXT("ChainRoot"), TEXT("ChainMid"), TEXT("ChainTip") })
	{
		ParentKey = Controller->AddBone(FName(BoneName), ParentKey, FTransform(FVector(0.0, 0.0, 20.0)), false, ERigBoneType::User, false, false);
	}

	const UControlRigSkeletalMeshComponent* MeshComponent = Fixture.Bind(Mesh);
	if (!TestEqual(TEXT("Draw skeleton holds the rig's bones"), MeshComponent->GetReferenceSkeleton().GetNum(), 3))
	{
		return false;
	}
	TestTrue(TEXT("The mesh has more bones than the rig"), Mesh->GetRefSkeleton().GetNum() > 3);

	TestLabelsMatchDrawnBones(*this, MeshComponent);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorViewportBoneNamesMeshComponentTest,
	"AI.ControlRigEditor.ViewportBoneNames.PersonaMeshComponentUnchanged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorViewportBoneNamesMeshComponentTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::ViewportBoneNames;

	USkeletalMesh* Mesh = LoadTestMesh();
	if (!TestNotNull(TEXT("Test mesh loads"), Mesh))
	{
		return false;
	}

	// The Skeleton and Animation editors' preview component: bone indices are mesh bone indices.
	FPreviewScene PreviewScene{FPreviewScene::ConstructionValues()};
	UDebugSkelMeshComponent* MeshComponent = NewObject<UDebugSkelMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	MeshComponent->SetSkeletalMesh(Mesh);
	PreviewScene.AddComponent(MeshComponent, FTransform::Identity);

	const FSkeletalMeshRenderData* RenderData = MeshComponent->GetSkeletalMeshRenderData();
	if (!TestNotNull(TEXT("Mesh has render data"), RenderData))
	{
		return false;
	}
	if (!TestFalse(TEXT("Mesh render data has LODs"), RenderData->LODRenderData.IsEmpty()))
	{
		return false;
	}
	const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[0];

	// Labels follow the LOD's required bones, minus the selected bone the skeleton selection mode labels itself.
	const int32 SelectedBoneIndex = LODData.RequiredBones.Num() > 1 ? LODData.RequiredBones[1] : INDEX_NONE;
	TArray<int32> ExpectedBoneIndices;
	for (const FBoneIndexType BoneIndex : LODData.RequiredBones)
	{
		if (BoneIndex != SelectedBoneIndex)
		{
			ExpectedBoneIndices.Add(BoneIndex);
		}
	}

	TArray<int32> LabelledBoneIndices;
	FAnimationViewportClient::GetBoneIndicesToLabel(MeshComponent, MakeAllBonesVisible(MeshComponent), SelectedBoneIndex, LabelledBoneIndices);
	TestEqual(TEXT("Required bones except the selected one are labelled"), JoinBoneIndices(LabelledBoneIndices), JoinBoneIndices(ExpectedBoneIndices));

	// Section preview keeps limiting the labels to the bones that section is skinned to.
	MeshComponent->SetSectionPreview(0);
	ExpectedBoneIndices.Reset();
	for (const FBoneIndexType BoneIndex : LODData.RequiredBones)
	{
		if (LODData.RenderSections[0].BoneMap.Contains(BoneIndex))
		{
			ExpectedBoneIndices.Add(BoneIndex);
		}
	}
	FAnimationViewportClient::GetBoneIndicesToLabel(MeshComponent, MakeAllBonesVisible(MeshComponent), INDEX_NONE, LabelledBoneIndices);
	TestEqual(TEXT("Section preview limits the labels to the section's bones"), JoinBoneIndices(LabelledBoneIndices), JoinBoneIndices(ExpectedBoneIndices));
	MeshComponent->SetSectionPreview(INDEX_NONE);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
