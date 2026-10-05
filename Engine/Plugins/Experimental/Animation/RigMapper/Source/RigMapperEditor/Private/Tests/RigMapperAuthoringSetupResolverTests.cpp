// Copyright Epic Games, Inc. All Rights Reserved.

#include "CrossRig/RigMapperAuthoringSetupResolver.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrossRig/RigMapperPoseAuthoringTypes.h"
#include "Misc/AutomationTest.h"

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

#endif
