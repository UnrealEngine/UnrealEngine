// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"
#include "PrimitiveSceneProxy.h"
#include "RenderUtils.h"
#include "Rendering/NaniteInterface.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SkeletalMeshDeformerHelpers.h"
#include "SkeletalRenderNanite.h"
#include "SkeletalRenderPublic.h"
#include "SkinnedAssetCompiler.h"
#include "StateStream/StateStreamGameInterface.h"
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
		ENQUEUE_SCENE_UPDATE(GetDeformerMeshObject, Scene)([Scene, ComponentId, &bHasMeshObject](FRHICommandListImmediate& RHICmdList)
		{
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

#if RHI_RAYTRACING

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshNaniteRayTracingFallbackTest, "System.Engine.SkeletalMesh.NaniteRayTracing.SkipsFallbackResources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshNaniteRayTracingFallbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkeletalMesh::DeformerHelpersTests;

	IConsoleVariable* SkinnedMeshesCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Nanite.SkinnedMeshes"));
	const bool bNaniteSkinningAllowed = FApp::CanEverRender() && USkinnedMeshComponent::ShouldRenderNaniteSkinnedMeshes() && UseNanite(GMaxRHIShaderPlatform);
	if (!bNaniteSkinningAllowed || !IsRayTracingEnabled() || !Nanite::UsesNaniteRayTracingForSkinnedMeshes() || !SkinnedMeshesCVar)
	{
		AddInfo(TEXT("Skipped: needs ray tracing, Nanite ray tracing of skinned meshes and Nanite skinning."));
		return true;
	}

	USkeletalMesh* SourceMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SourceMesh))
	{
		return false;
	}

	USkeletalMesh* NaniteMesh = MakeNaniteCopy(*SourceMesh);

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(NaniteMesh);
	Component->RegisterComponentWithWorld(World);
	World->SendAllEndOfFrameUpdates();
	FlushRenderingCommands();

	const FSkeletalMeshObject* MeshObject = Component->GetMeshObject();
	if (!MeshObject || !Component->SceneProxy || !Component->SceneProxy->IsNaniteMesh())
	{
		AddError(TEXT("The Nanite copy of the skeletal cube doesn't render with a Nanite proxy."));
		return false;
	}

	const FSkeletalMeshRenderData* RenderData = NaniteMesh->GetResourceForRendering();
	const bool bHasFirstLODVertices = RenderData && RenderData->LODRenderData.Num() > 0 && RenderData->LODRenderData[0].GetNumVertices() > 0;
	if (!TestTrue(TEXT("The Nanite copy's first LOD has vertices"), bHasFirstLODVertices))
	{
		return false;
	}

	const FSkeletalMeshObjectNanite* NaniteMeshObject = static_cast<const FSkeletalMeshObjectNanite*>(MeshObject);
	TestFalse(TEXT("Nanite ray tracing leaves the fallback ray tracing geometry uninitialized"), NaniteMeshObject->RayTracingGeometry.IsInitialized());
	TestFalse(TEXT("Nanite ray tracing leaves the mesh without a ray tracing skinning cache eligibility"), MeshObject->SkinningSceneExtensionPrivateData.IsSkinningCacheEligible(ESkinningCacheEligibility::RayTracing));
	TestNull(TEXT("Nanite ray tracing leaves the mesh without a fallback ray tracing vertex factory"), MeshObject->GetStaticSkinVertexFactory(0, 0, ESkinVertexFactoryMode::RayTracing));
	TestNull(TEXT("Nanite ray tracing leaves the mesh without fallback vertex factories"), MeshObject->GetStaticSkinVertexFactory(0, 0, ESkinVertexFactoryMode::Default));

	const FName OverrideTag(TEXT("SkeletalMeshNaniteRayTracingFallbackTest"));
	SkinnedMeshesCVar->Set(0, ECVF_SetByTemp, OverrideTag);
	World->SendAllEndOfFrameUpdates();
	FlushRenderingCommands();

	if (SkinnedMeshesCVar->GetBool())
	{
		AddWarning(TEXT("Skipped the fallback half: r.RayTracing.Nanite.SkinnedMeshes is set with a higher priority than the test override."));
	}
	else
	{
		const FSkeletalMeshObject* FallbackMeshObject = Component->GetMeshObject();
		TestNotNull(TEXT("A ray traced fallback mesh has a ray tracing vertex factory"), FallbackMeshObject ? FallbackMeshObject->GetStaticSkinVertexFactory(0, 0, ESkinVertexFactoryMode::RayTracing) : nullptr);
	}

	SkinnedMeshesCVar->Unset(ECVF_SetByTemp, OverrideTag);
	World->SendAllEndOfFrameUpdates();
	FlushRenderingCommands();
	Component->UnregisterComponent();
	return true;
}

#endif // RHI_RAYTRACING

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
