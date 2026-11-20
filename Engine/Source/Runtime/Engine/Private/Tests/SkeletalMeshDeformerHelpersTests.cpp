// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "PrimitiveSceneProxy.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SkeletalMeshDeformerHelpers.h"
#include "SkinnedAssetCompiler.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"

namespace UE::SkeletalMesh::DeformerHelpersTests
{
	/** Whether the deformer helpers find a mesh object for the component, asked on the render thread. */
	static bool HasDeformerMeshObject(const USkeletalMeshComponent& Component)
	{
		FSceneInterface* Scene = Component.GetScene();
		const FPrimitiveComponentId ComponentId = Component.GetPrimitiveSceneId();

		bool bHasMeshObject = false;
		ENQUEUE_RENDER_COMMAND(GetDeformerMeshObject)([Scene, ComponentId, &bHasMeshObject](FRHICommandListImmediate& RHICmdList)
		{
			// Primitives added this frame reach the component id lookup only once the scene updates; no frame renders in between.
			Scene->UpdateAllPrimitiveSceneInfos(RHICmdList);
			bHasMeshObject = FSkeletalMeshDeformerHelpers::GetSkeletalMeshObject(Scene, ComponentId) != nullptr;
		});
		FlushRenderingCommands();

		return bHasMeshObject;
	}

	/** A transient copy of the mesh rebuilt with Nanite enabled. */
	static USkeletalMesh* MakeNaniteCopy(USkeletalMesh& SourceMesh)
	{
		USkeletalMesh* NaniteMesh = DuplicateObject<USkeletalMesh>(&SourceMesh, GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), USkeletalMesh::StaticClass(), TEXT("NaniteSkeletalCube")));
		NaniteMesh->SetFlags(RF_Transient);

		FMeshNaniteSettings NaniteSettings = NaniteMesh->GetNaniteSettings();
		NaniteSettings.bEnabled = true;
		NaniteMesh->SetNaniteSettings(NaniteSettings);
		NaniteMesh->NotifyNaniteSettingsChanged();

		USkinnedAsset* const CompiledAssets[] = { NaniteMesh };
		FSkinnedAssetCompilingManager::Get().FinishCompilation(CompiledAssets);
		return NaniteMesh;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDeformerHelpersNaniteTest, "System.Engine.SkeletalMesh.DeformerHelpers.NaniteProxyHasNoMeshObject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshDeformerHelpersNaniteTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkeletalMesh::DeformerHelpersTests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* GPUSkinnedMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), GPUSkinnedMesh))
	{
		return false;
	}

	USkeletalMesh* NaniteMesh = MakeNaniteCopy(*GPUSkinnedMesh);

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	USkeletalMeshComponent* GPUSkinnedComponent = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
	GPUSkinnedComponent->SetSkeletalMeshAsset(GPUSkinnedMesh);
	GPUSkinnedComponent->RegisterComponentWithWorld(World);

	USkeletalMeshComponent* NaniteComponent = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
	NaniteComponent->SetSkeletalMeshAsset(NaniteMesh);
	NaniteComponent->RegisterComponentWithWorld(World);

	World->SendAllEndOfFrameUpdates();
	FlushRenderingCommands();

	TestTrue(TEXT("A GPU skinned component has a deformer mesh object"), HasDeformerMeshObject(*GPUSkinnedComponent));

	const bool bNaniteSkinningAllowed = USkinnedMeshComponent::ShouldRenderNaniteSkinnedMeshes() && UseNanite(World->Scene->GetShaderPlatform());
	if (!bNaniteSkinningAllowed)
	{
		AddInfo(TEXT("Skipped the Nanite case: this platform or project doesn't render skinned meshes with Nanite."));
	}
	else if (TestTrue(TEXT("The Nanite copy of the skeletal cube has Nanite data"), NaniteComponent->HasValidNaniteData())
		&& TestTrue(TEXT("The Nanite copy of the skeletal cube renders with a Nanite proxy"), NaniteComponent->SceneProxy && NaniteComponent->SceneProxy->IsNaniteMesh()))
	{
		TestFalse(TEXT("A Nanite skinned component has no deformer mesh object"), HasDeformerMeshObject(*NaniteComponent));
	}

	GPUSkinnedComponent->UnregisterComponent();
	NaniteComponent->UnregisterComponent();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
