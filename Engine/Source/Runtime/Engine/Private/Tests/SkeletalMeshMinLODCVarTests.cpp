// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentRecreateRenderStateContext.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneProxy.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// Defined in SkinnedMeshComponent.cpp.
extern FDelegateHandle GSkeletalMeshMinLodQualityLevelBinding;
void InitSkeletalMeshQualityLevelCVarBinding();
void ShutdownSkeletalMeshQualityLevelCVarBinding();

// The console variable has no callback of its own; the engine binds the one that recreates the components' render state. Other listeners can
// bind it too, so the test looks for the engine's own handle in the delegate rather than calling IsBound().
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshMinLODCVarCallbackTest, "System.Engine.SkeletalMesh.MinLODCVarCallback",
	EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)

bool FSkeletalMeshMinLODCVarCallbackTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* MinLodQualityLevel = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkeletalMesh.MinLodQualityLevel"));
	TestNotNull(TEXT("r.SkeletalMesh.MinLodQualityLevel is registered"), MinLodQualityLevel);

	// Remove reports whether the handle was in the delegate; the binding is restored right after.
	const bool bBound = MinLodQualityLevel && GSkeletalMeshMinLodQualityLevelBinding.IsValid() && MinLodQualityLevel->OnChangedDelegate().Remove(GSkeletalMeshMinLodQualityLevelBinding);
	if (bBound)
	{
		ShutdownSkeletalMeshQualityLevelCVarBinding();
		InitSkeletalMeshQualityLevelCVarBinding();
	}

	// Catches: a scalability change of the min-LOD quality level that leaves the components on their old LOD
	TestTrue(TEXT("r.SkeletalMesh.MinLodQualityLevel has the engine's change callback"), bBound);
	return true;
}

#if WITH_EDITOR

// A proxy copies the component's settings when it is made, so a setting that is changed directly only shows in a new proxy.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshMinLODCVarRecreateTest, "System.Engine.SkeletalMesh.MinLODCVarRecreatesComponents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshMinLODCVarRecreateTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render, so components have no render state."));
		return true;
	}

	USkeletalMesh* Meshes[] =
	{
		LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube")),
		LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EditorMeshes/SkeletalMesh/DefaultSkeletalMesh.DefaultSkeletalMesh"))
	};
	FTestWorldWrapper WorldWrapper;
	if (!GEngine || !Meshes[0] || !Meshes[1] || !WorldWrapper.CreateTestWorld(EWorldType::EditorPreview))
	{
		AddError(TEXT("The meshes and the test world are needed."));
		return false;
	}

	// Only the first mesh has a min LOD per quality level
	const FPerQualityLevelInt OldMinLods[] = { Meshes[0]->GetQualityLevelMinLod(), Meshes[1]->GetQualityLevelMinLod() };
	FPerQualityLevelInt MinLod = OldMinLods[0];
	MinLod.PerQuality.Add(0, 0);
	Meshes[0]->SetQualityLevelMinLod(MinLod);
	MinLod = OldMinLods[1];
	MinLod.PerQuality.Empty();
	Meshes[1]->SetQualityLevelMinLod(MinLod);

	USkeletalMeshComponent* Components[2];
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Components[Index] = NewObject<USkeletalMeshComponent>(WorldWrapper.GetTestWorld(), NAME_None, RF_Transient);
		Components[Index]->SetSkeletalMeshAsset(Meshes[Index]);
		Components[Index]->RegisterComponentWithWorld(WorldWrapper.GetTestWorld());
	}
	ON_SCOPE_EXIT
	{
		for (int32 Index = 0; Index < 2; ++Index)
		{
			Components[Index]->DestroyComponent();
			Meshes[Index]->SetQualityLevelMinLod(OldMinLods[Index]);
		}
	};

	if (!Components[0]->GetSceneProxy() || !Components[1]->GetSceneProxy())
	{
		AddError(TEXT("The components need a scene proxy."));
		return false;
	}
	Components[0]->bOwnerNoSee = true;
	Components[1]->bOwnerNoSee = true;

	IConsoleVariable* MinLodQualityLevel = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkeletalMesh.MinLodQualityLevel"));
	{
		TGuardValue<bool> Guard(GEngine->UseSkeletalMeshMinLODPerQualityLevels, false);
		USkinnedMeshComponent::OnLodStrippingQualityLevelChanged(MinLodQualityLevel);
		TestFalse(TEXT("Nothing is recreated when the project has no min LODs per quality level"), Components[0]->GetSceneProxy()->IsOwnerNoSee());
	}

	// Catches: components that keep drawing the min LOD of the old quality level, and a hitch from recreating every other component too
	{
		TGuardValue<bool> Guard(GEngine->UseSkeletalMeshMinLODPerQualityLevels, true);
		USkinnedMeshComponent::OnLodStrippingQualityLevelChanged(MinLodQualityLevel);
		const FPrimitiveSceneProxy* Proxy = Components[0]->GetSceneProxy();
		TestTrue(TEXT("The component whose mesh has min LODs per quality level is recreated"), Proxy && Proxy->IsOwnerNoSee());
		Proxy = Components[1]->GetSceneProxy();
		TestTrue(TEXT("The component of the other mesh isn't recreated"), Proxy && !Proxy->IsOwnerNoSee());
	}

	// Components of other loaded meshes were recreated with the setting of the test
	FGlobalComponentRecreateRenderStateContext RecreateWithOldSetting;
	return true;
}

#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS
