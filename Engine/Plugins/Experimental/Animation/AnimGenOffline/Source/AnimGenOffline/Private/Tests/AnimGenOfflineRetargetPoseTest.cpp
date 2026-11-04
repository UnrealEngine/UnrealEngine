// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AnimGenOfflineRetargeting.h"
#include "AnimGenOfflineRetargetPose.h"
#include "Containers/Array.h"
#include "Engine/SkeletalMesh.h"
#include "Math/Quat.h"
#include "Misc/AutomationTest.h"
#include "Retargeter/IKRetargetChainMapping.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/IKRetargetProfile.h"
#include "Retargeter/RetargetOps/FKChainsOp.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "Rig/IKRigDefinition.h"
#include "RigEditor/IKRigController.h"
#include "Tests/AnimGenOfflineTestFixtures.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// 1. Build a Manny to UEFN automatic retarget pair and verify both directions use the shared generation retarget pose.
// 2. Give the clavicle chains distinct names, map them explicitly, and seed test bone and head rotation offsets.
// 3. Align single bone chains and verify the pelvis remains unchanged.
// 4. Mapped aligns the child and descendant directions. Excluded, UnmappedChild, and ambiguous Branch retain the seed offset.
// 5. Repeat alignment and verify the resulting rotation does not accumulate another offset.
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FAnimGenOfflineSingleBonePoseTest,
	"Animation.AnimGenOffline.Core.Retarget.SingleBonePose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FAnimGenOfflineSingleBonePoseTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	Names = {TEXT("Mapped"), TEXT("Excluded"), TEXT("UnmappedChild"), TEXT("Branch")};
	Commands = Names;
}

bool FAnimGenOfflineSingleBonePoseTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimGenOffline;
	TStrongObjectPtr<USkeletalMesh> GenerationMesh(LoadObject<USkeletalMesh>(nullptr, Tests::TestAssetPaths::MannyMesh));
	TStrongObjectPtr<USkeletalMesh> CharacterMesh(LoadObject<USkeletalMesh>(nullptr, Tests::TestAssetPaths::UEFNMannequinMesh));
	if (!TestNotNull(TEXT("Generation mesh"), GenerationMesh.Get()) ||
		!TestNotNull(TEXT("Character mesh"), CharacterMesh.Get()))
	{
		return false;
	}

	FAnimGenOfflineRetargetCache Cache;
	const FAnimGenOfflineRetargetPair* Pair = Cache.GetOrBuild(GenerationMesh.Get(), CharacterMesh.Get(), {});
	if (Pair == nullptr)
	{
		AddError(TEXT("Automatic pair builds"));
		return false;
	}
	if (!TestTrue(TEXT("Automatic pair builds"), Pair->bIsValid))
	{
		return false;
	}

	const UIKRetargeterController* Controller = UIKRetargeterController::GetController(Pair->ReverseRetargeter);
	const UIKRetargeterController* ForwardController = UIKRetargeterController::GetController(Pair->ForwardRetargeter);
	for (const FName BoneName : Pair->GenerationIKRig->GetSkeleton().BoneNames)
	{
		TestTrue(TEXT("Both directions share the generation retarget pose"),
			Controller->GetRotationOffsetForRetargetPoseBone(BoneName, ERetargetSourceOrTarget::Target).Equals(
				ForwardController->GetRotationOffsetForRetargetPoseBone(BoneName, ERetargetSourceOrTarget::Source), 1.e-6));
	}

	const UIKRigController* SourceRigController = UIKRigController::GetController(Pair->CharacterIKRig);
	const UIKRigController* TargetRigController = UIKRigController::GetController(Pair->GenerationIKRig);
	SourceRigController->RenameRetargetChain(FName("LeftClavicle"), FName("SourceConnector"));
	TargetRigController->RenameRetargetChain(FName("LeftClavicle"), FName("TargetConnector"));
	FName TestBone("clavicle_l");
	if (Parameters == TEXT("Branch"))
	{
		TestBone = FName("spine_05");
		SourceRigController->AddRetargetChain(FName("Junction"), TestBone, TestBone, NAME_None);
		TargetRigController->AddRetargetChain(FName("Junction"), TestBone, TestBone, NAME_None);
	}

	FIKRetargetFKChainsOp* FKChainsOp = Controller->GetFirstRetargetOpOfType<FIKRetargetFKChainsOp>();
	if (!TestNotNull(TEXT("FK chain mapping"), FKChainsOp))
	{
		return false;
	}
	FKChainsOp->Settings.ChainMapping.ReinitializeWithIKRigs(Pair->CharacterIKRig, Pair->GenerationIKRig);
	FKChainsOp->Settings.ChainMapping.AutoMapChains(EAutoMapChainType::Exact, true);
	FKChainsOp->Settings.ChainMapping.SetChainMapping(FName("TargetConnector"), FName("SourceConnector"));
	if (Parameters == TEXT("UnmappedChild"))
	{
		FKChainsOp->Settings.ChainMapping.SetChainMapping(FName("LeftArm"), NAME_None);
	}

	const FQuat SeedOffset(FVector(1.0, 2.0, 3.0).GetSafeNormal(), 0.5);
	Controller->SetRotationOffsetForRetargetPoseBone(TestBone, SeedOffset, ERetargetSourceOrTarget::Target);
	Controller->SetRotationOffsetForRetargetPoseBone(FName("head"), SeedOffset, ERetargetSourceOrTarget::Target);
	const FQuat PelvisOffset = Controller->GetRotationOffsetForRetargetPoseBone(FName("pelvis"), ERetargetSourceOrTarget::Target);
	TArray<FName> ExcludedBones;
	if (Parameters == TEXT("Excluded"))
	{
		ExcludedBones.Add(TestBone);
	}
	AlignSingleBoneRetargetChains(*Pair->ReverseRetargeter, *Controller, ExcludedBones);

	TestTrue(TEXT("Leaf chain retains its authored rotation offset"),
		Controller->GetRotationOffsetForRetargetPoseBone(FName("head"), ERetargetSourceOrTarget::Target).Equals(SeedOffset, 1.e-6));
	TestTrue(TEXT("Pelvis alignment is preserved"),
		Controller->GetRotationOffsetForRetargetPoseBone(FName("pelvis"), ERetargetSourceOrTarget::Target).Equals(PelvisOffset, 1.e-6));

	if (Parameters != TEXT("Mapped"))
	{
		TestTrue(TEXT("A chain without an allowed unambiguous direction keeps its offset"),
			Controller->GetRotationOffsetForRetargetPoseBone(TestBone, ERetargetSourceOrTarget::Target).Equals(SeedOffset, 1.e-6));
		return true;
	}

	FRetargetProfile Profile;
	Profile.FillProfileWithAssetSettings(Pair->ReverseRetargeter);
	FRetargetInitParameters Init;
	Init.SourceSkeletalMesh = CharacterMesh.Get();
	Init.TargetSkeletalMesh = GenerationMesh.Get();
	Init.RetargeterAsset = Pair->ReverseRetargeter;
	Init.CustomProfile = &Profile;
	Init.bSuppressWarnings = true;
	FIKRetargetProcessor Processor;
	Processor.Initialize(Init);
	if (!TestTrue(TEXT("Aligned processor initializes"), Processor.IsInitialized()))
	{
		return false;
	}

	const auto GetDirection = [&Processor](FName StartBone, FName EndBone, ERetargetSourceOrTarget Side)
	{
		return (Processor.GetRetargetPoseBoneTransform(EndBone, Side, ERetargetBoneSpace::Global).GetLocation() -
			Processor.GetRetargetPoseBoneTransform(StartBone, Side, ERetargetBoneSpace::Global).GetLocation()).GetSafeNormal();
	};
	TestTrue(TEXT("Differently named mapped single chains align their child direction"),
		GetDirection(TestBone, FName("upperarm_l"), ERetargetSourceOrTarget::Source).Equals(
			GetDirection(TestBone, FName("upperarm_l"), ERetargetSourceOrTarget::Target), 1.e-4));
	TestTrue(TEXT("Arm descendants retain their chain alignment"),
		GetDirection(FName("upperarm_l"), FName("lowerarm_l"), ERetargetSourceOrTarget::Source).Equals(
			GetDirection(FName("upperarm_l"), FName("lowerarm_l"), ERetargetSourceOrTarget::Target), 1.e-3));

	const FQuat AlignedOffset = Controller->GetRotationOffsetForRetargetPoseBone(TestBone, ERetargetSourceOrTarget::Target);
	AlignSingleBoneRetargetChains(*Pair->ReverseRetargeter, *Controller, {});
	TestTrue(TEXT("Repeated alignment does not accumulate shoulder rotation"),
		Controller->GetRotationOffsetForRetargetPoseBone(TestBone, ERetargetSourceOrTarget::Target).Equals(AlignedOffset, 1.e-5));
	return true;
}

#endif

