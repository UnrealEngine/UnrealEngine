// Copyright Epic Games, Inc. All Rights Reserved.

#include "CrossRig/RigMapperAuthoringSetupResolver.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/PoseAsset.h"
#include "Animation/PreviewAssetAttachComponent.h"
#include "Animation/Skeleton.h"
#include "CrossRig/RigMapperPoseAuthoringTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/TransactionObjectEvent.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAuthoringSetupPreflightTest,
	"RigMapper.CrossRig.PoseAuthoring.SetupPreflight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAuthoringSetupPreflightTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::PoseAuthoring;
	FRigMapperAuthoringRigSettings Settings;
	FString Error;
	TestFalse(TEXT("A missing mesh is rejected"), PreflightProvider(Settings, Error));
	TestTrue(TEXT("The missing-mesh failure names a mesh"), Error.Contains(TEXT("skeletal mesh")));

	Settings.Mesh = FSoftObjectPath(TEXT("/Game/Test/Mesh.Mesh"));
	Settings.Provider = ERigMapperAuthoringProvider::AnimationFrame;
	TestFalse(TEXT("Animation Frame without a sequence is rejected"), PreflightProvider(Settings, Error));
	TestTrue(TEXT("The sequence failure names Animation Sequence"), Error.Contains(TEXT("Animation Sequence")));

	Settings.PoseAsset = FSoftObjectPath(TEXT("/Game/Test/Pose.Pose"));
	Settings.Animation = FSoftObjectPath(TEXT("/Game/Test/Anim.Anim"));
	TestFalse(TEXT("Animation Frame plus PoseAsset is rejected"), PreflightProvider(Settings, Error));
	TestTrue(TEXT("The PoseAsset conflict names PoseAsset"), Error.Contains(TEXT("PoseAsset")));

	Settings.PoseAsset.Reset();
	TestTrue(TEXT("Animation Frame with a sequence and no PoseAsset is accepted"), PreflightProvider(Settings, Error));
	TestTrue(TEXT("A successful preflight clears a stale error"), Error.IsEmpty());

	Settings.Provider = ERigMapperAuthoringProvider::ControlCurves;
	TestFalse(TEXT("Control Curves without a Control Rig or mesh default is rejected"), PreflightProvider(Settings, Error));
	TestTrue(TEXT("The Control Curves failure names Control Rig"), Error.Contains(TEXT("Control Rig")));

	Settings.ControlRig = FSoftObjectPath(TEXT("/Game/Test/Rig.Rig"));
	TestTrue(TEXT("Control Curves with an explicit Control Rig is accepted"), PreflightProvider(Settings, Error));

	Settings.Provider = ERigMapperAuthoringProvider::RawCurves;
	Settings.PostProcessAnimBlueprint = FSoftObjectPath(TEXT("/Game/Test/Post.Post"));
	Settings.PoseAsset = FSoftObjectPath(TEXT("/Game/Test/Pose.Pose"));
	TestFalse(TEXT("PoseAsset plus post-process override is rejected"), PreflightProvider(Settings, Error));
	TestTrue(TEXT("The double-deform failure names both options"), Error.Contains(TEXT("PoseAsset")) && Error.Contains(TEXT("post-process")));

	Settings.PostProcessAnimBlueprint.Reset();
	TestTrue(TEXT("Raw Curves with a PoseAsset and no post-process override is accepted"), PreflightProvider(Settings, Error));

	FRigMapperAuthoringRigSettings Inherited = Settings;
	Inherited.Provider = ERigMapperAuthoringProvider::ControlCurves;
	Inherited.Mesh = FSoftObjectPath(TEXT("/Game/Test/Other.Other"));
	Inherited.ControlRig = FSoftObjectPath(TEXT("/Game/Test/OldDefault.OldDefault"));
	RefreshInheritedAssets(Inherited, FSoftObjectPath(TEXT("/Game/Missing/Mesh.Mesh")));
	TestEqual(TEXT("An explicit Control Rig survives a mesh change with no previous defaults"),
		Inherited.ControlRig.ToString(), FString(TEXT("/Game/Test/OldDefault.OldDefault")));

	Inherited.Provider = ERigMapperAuthoringProvider::RawCurves;
	RefreshInheritedAssets(Inherited, Inherited.Mesh);
	TestTrue(TEXT("Raw Curves does not keep a hidden Control Rig from mesh defaults"), Inherited.ControlRig.IsNull());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAuthoringSetupMeshDefaultsCacheTest,
	"RigMapper.CrossRig.PoseAuthoring.MeshDefaultsCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAuthoringSetupMeshDefaultsCacheTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::PoseAuthoring;

	USkeleton* Skeleton = NewObject<USkeleton>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	UPoseAsset* PoseA = NewObject<UPoseAsset>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	UPoseAsset* PoseB = NewObject<UPoseAsset>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("Transient skeleton"), Skeleton)
		|| !TestNotNull(TEXT("Transient mesh"), Mesh)
		|| !TestNotNull(TEXT("Transient PoseA"), PoseA)
		|| !TestNotNull(TEXT("Transient PoseB"), PoseB))
	{
		return false;
	}

	Mesh->SetSkeleton(Skeleton);
	PoseA->SetSkeleton(Skeleton);
	PoseB->SetSkeleton(Skeleton);

	FPreviewAssetAttachContainer& Attached = Mesh->GetPreviewAttachedAssetContainer();
	Attached.AddAttachedObject(PoseA, TEXT("face"));

	const FSoftObjectPath MeshPath(Mesh);
	// The cache is process-wide; never leave an entry for a transient mesh behind.
	ON_SCOPE_EXIT
	{
		InvalidateMeshDefaults(MeshPath);
	};
	const FRigMapperAuthoringMeshDefaults First = DiscoverMeshDefaults(MeshPath);
	TestEqual(TEXT("Exactly one attached PoseAsset is inherited"), First.AttachedPoseAssetCount, 1);
	TestEqual(TEXT("The inherited PoseAsset is PoseA"), First.PoseAsset.ToString(), FSoftObjectPath(PoseA).ToString());

	Attached.RemoveAttachedObject(PoseA, TEXT("face"));
	Attached.AddAttachedObject(PoseB, TEXT("face"));

	FPropertyChangedEvent PropertyEvent(nullptr);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Mesh, PropertyEvent);

	const FRigMapperAuthoringMeshDefaults AfterSwap = DiscoverMeshDefaults(MeshPath);
	TestEqual(TEXT("Same-socket PoseAsset swap still reports one attached asset"), AfterSwap.AttachedPoseAssetCount, 1);
	TestEqual(TEXT("Property-change invalidation picks up PoseB at the same socket"), AfterSwap.PoseAsset.ToString(), FSoftObjectPath(PoseB).ToString());

	// Undo/redo restores objects without OnObjectPropertyChanged; the transaction hook must cover it.
	Attached.RemoveAttachedObject(PoseB, TEXT("face"));
	Attached.AddAttachedObject(PoseA, TEXT("face"));
	FCoreUObjectDelegates::OnObjectTransacted.Broadcast(Mesh, FTransactionObjectEvent());
	const FRigMapperAuthoringMeshDefaults AfterUndo = DiscoverMeshDefaults(MeshPath);
	TestEqual(TEXT("Transaction invalidation picks up PoseA back at the same socket"),
		AfterUndo.PoseAsset.ToString(), FSoftObjectPath(PoseA).ToString());

	// Compatibility is read from the PoseAsset's skeleton, so an edit to the PoseAsset alone must invalidate.
	USkeleton* OtherSkeleton = NewObject<USkeleton>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	PoseA->SetSkeleton(OtherSkeleton);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(PoseA, PropertyEvent);
	const FRigMapperAuthoringMeshDefaults AfterPoseEdit = DiscoverMeshDefaults(MeshPath);
	TestEqual(TEXT("A PoseAsset moved to an incompatible skeleton is no longer inherited"), AfterPoseEdit.AttachedPoseAssetCount, 0);
	TestTrue(TEXT("No PoseAsset is inherited after the incompatible edit"), AfterPoseEdit.PoseAsset.IsNull());
	return true;
}

#endif
