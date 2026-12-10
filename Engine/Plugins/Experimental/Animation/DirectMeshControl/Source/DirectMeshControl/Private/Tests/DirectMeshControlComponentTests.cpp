// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DirectMeshControlComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectMeshControlSelectionOutlineTest, "System.Plugins.DirectMeshControl.Component.SelectionOutline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDirectMeshControlSelectionOutlineTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("The class default object draws no selection outline"), GetDefault<UDirectMeshControlComponent>()->bWantsSelectionOutline);

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	UDirectMeshControlComponent* Component = NewObject<UDirectMeshControlComponent>(World, NAME_None, RF_Transient);
	TestFalse(TEXT("A new component draws no selection outline"), Component->bWantsSelectionOutline);

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("The scene proxy check is skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh))
	{
		return false;
	}

	Component->SetSkeletalMeshAsset(SkeletalMesh);
	Component->RegisterComponentWithWorld(World);
	FlushRenderingCommands();

	if (Component->SceneProxy)
	{
		TestFalse(TEXT("The scene proxy draws no selection outline"), Component->SceneProxy->WantsSelectionOutline());
	}
	else
	{
		AddInfo(TEXT("The scene proxy check is skipped: the proxy creation is deferred."));
	}

	Component->UnregisterComponent();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
