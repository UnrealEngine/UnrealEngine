// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && RIGLOGIC5TESTS_WITH_DNA3EDITOR

#include "RL5LocalImport.h"
#include "RL5LocalMeshCheck.h"

#include "CoreMinimal.h"
#include "Animation/AnimSequenceBase.h"
#include "DNA3Asset.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// The local mesh check on the rig as the plugin makes a DNA3 asset of its file, on content that stays
// outside the depot: RL5_TEST_MESH and RL5_TEST_ANIMATION name a skeletal mesh and an animation of the
// local project, RL5_TEST_SOURCE the rig's file (a legacy one is converted, a DNA3 one imported),
// RL5_TEST_SYSTEM the stored image's coordinate system.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5ALocalRigsDNA3AssetDrivesItsMesh,
	"RigLogic5.RL5.Import.ALocalRigsDNA3AssetDrivesItsMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRL5ALocalRigsDNA3AssetDrivesItsMesh::RunTest(const FString& Parameters)
{
	const FString MeshPath = FPlatformMisc::GetEnvironmentVariable(TEXT("RL5_TEST_MESH"));
	const FString AnimationPath = FPlatformMisc::GetEnvironmentVariable(TEXT("RL5_TEST_ANIMATION"));
	const FString SourcePath = FPlatformMisc::GetEnvironmentVariable(TEXT("RL5_TEST_SOURCE"));
	const FString System = FPlatformMisc::GetEnvironmentVariable(TEXT("RL5_TEST_SYSTEM"));
	if (MeshPath.IsEmpty() || AnimationPath.IsEmpty() || SourcePath.IsEmpty())
	{
		AddWarning(TEXT("skipped: RL5_TEST_MESH, RL5_TEST_ANIMATION and RL5_TEST_SOURCE name a skeletal mesh, an animation and the mesh's rig file"));
		return true;
	}
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
	UAnimSequenceBase* Animation = LoadObject<UAnimSequenceBase>(nullptr, *AnimationPath);
	if (Mesh == nullptr || Animation == nullptr)
	{
		AddError(TEXT("the mesh or the animation named by the environment does not load"));
		return false;
	}

	const TStrongObjectPtr<UDNA3Asset> Asset(UE::RL5Developer::Tests::ImportLocalRig(*this, SourcePath, System));
	if (!Asset.IsValid())
	{
		return false;
	}

	UE::RL5Module::Tests::CheckLocalMesh(*this, Mesh, Animation, Asset.Get());
	return true;
}

#endif
