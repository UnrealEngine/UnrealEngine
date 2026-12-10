// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/DebugSkelMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "Tests/AutomationCommon.h"

namespace UE::DebugSkelMeshTests
{
	/** A game view family with a single view of a scene. */
	class FTestSceneView
	{
	public:
		explicit FTestSceneView(FSceneInterface* InScene)
			: ViewFamily(FSceneViewFamily::ConstructionValues(nullptr, InScene, FEngineShowFlags(ESFIM_Game)))
		{
			FSceneViewInitOptions ViewInitOptions;
			ViewInitOptions.ViewFamily = &ViewFamily;
			ViewInitOptions.SetViewRectangle(FIntRect(0, 0, 64, 64));
			ViewInitOptions.ViewOrigin = FVector(-200.0, 0.0, 0.0);
			ViewInitOptions.ViewRotationMatrix = FMatrix::Identity;
			ViewInitOptions.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_HALF_PI * 0.5f, 1.0f, 1.0f, 10.0f);

			View = new FSceneView(ViewInitOptions);
			ViewFamily.Views.Add(View);
		}

		FSceneViewFamilyContext ViewFamily;

		/** Owned by ViewFamily. */
		FSceneView* View = nullptr;
	};

	static UDebugSkelMeshComponent* AddStaticComponent(UWorld& World, USkeletalMesh& SkeletalMesh, bool bShowClothPaintPreview)
	{
		UDebugSkelMeshComponent* Component = NewObject<UDebugSkelMeshComponent>(&World, NAME_None, RF_Transient);
		Component->SetSkeletalMeshAsset(&SkeletalMesh);
		Component->SetRenderStatic(true);
		if (bShowClothPaintPreview)
		{
			Component->bShowClothData = true;
			Component->SelectedClothingGuidForPainting = FGuid::NewGuid();
		}

		Component->RegisterComponentWithWorld(&World);
		return Component;
	}

	/** Sends the component's dynamic data to its proxy and copies the vertex debug data the proxy received. */
	static void GetVertexDebugData(UDebugSkelMeshComponent& Component, TArray<FFinalSkinVertex>& OutSkinnedVertices, TArray<float>& OutOverlayWeights, int32& OutSkinnedLODIndex)
	{
		Component.DoDeferredRenderUpdates_Concurrent();
		Component.MarkRenderDynamicDataDirty();
		Component.DoDeferredRenderUpdates_Concurrent();

		const FDebugSkelMeshSceneProxy* SceneProxy = static_cast<const FDebugSkelMeshSceneProxy*>(Component.SceneProxy);
		ENQUEUE_RENDER_COMMAND(GetDebugSkelMeshVertexDebugData)([SceneProxy, &OutSkinnedVertices, &OutOverlayWeights, &OutSkinnedLODIndex](FRHICommandListImmediate&)
		{
			OutSkinnedVertices.Reset();
			OutOverlayWeights.Reset();
			OutSkinnedLODIndex = INDEX_NONE;
			if (SceneProxy->DynamicData)
			{
				OutSkinnedVertices = SceneProxy->DynamicData->SkinnedVertices;
				OutOverlayWeights = SceneProxy->DynamicData->OverlayWeights;
				OutSkinnedLODIndex = SceneProxy->DynamicData->SkinnedLODIndex;
			}
		});
		FlushRenderingCommands();
	}

	static FPrimitiveViewRelevance GetViewRelevance(const UPrimitiveComponent& Component, const FSceneView& View)
	{
		const FPrimitiveSceneProxy* SceneProxy = Component.SceneProxy;
		FPrimitiveViewRelevance Relevance;
		ENQUEUE_RENDER_COMMAND(GetDebugSkelMeshViewRelevance)([SceneProxy, &View, &Relevance](FRHICommandListImmediate&)
		{
			Relevance = SceneProxy->GetViewRelevance(&View);
		});
		FlushRenderingCommands();
		return Relevance;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDebugSkelMeshClothPaintPreviewRelevanceTest, "System.Engine.SkeletalMesh.DebugSkelMesh.ClothPaintPreviewIsDynamic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDebugSkelMeshClothPaintPreviewRelevanceTest::RunTest(const FString& Parameters)
{
	using namespace UE::DebugSkelMeshTests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::EditorPreview))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	const bool bWithoutPreview = false;
	const bool bWithPreview = true;
	UDebugSkelMeshComponent* StaticComponent = AddStaticComponent(*World, *SkeletalMesh, bWithoutPreview);
	UDebugSkelMeshComponent* PreviewComponent = AddStaticComponent(*World, *SkeletalMesh, bWithPreview);
	FlushRenderingCommands();

	if (TestNotNull(TEXT("The component without preview has a scene proxy"), StaticComponent->SceneProxy)
		&& TestNotNull(TEXT("The component with the cloth paint preview has a scene proxy"), PreviewComponent->SceneProxy))
	{
		const FTestSceneView SceneView(World->Scene);
		const FPrimitiveViewRelevance StaticRelevance = GetViewRelevance(*StaticComponent, *SceneView.View);
		const FPrimitiveViewRelevance PreviewRelevance = GetViewRelevance(*PreviewComponent, *SceneView.View);

		// The preview is drawn by GetDynamicMeshElements only, so it must not be skipped for the cached static draw.
		TestTrue(TEXT("Without preview, a static render component is drawn through its static mesh batches"), StaticRelevance.bStaticRelevance);
		TestTrue(TEXT("With the cloth paint preview, the component is dynamically relevant"), PreviewRelevance.bDynamicRelevance);
		TestFalse(TEXT("With the cloth paint preview, the component is not statically relevant"), PreviewRelevance.bStaticRelevance);
	}

	StaticComponent->UnregisterComponent();
	PreviewComponent->UnregisterComponent();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDebugSkelMeshVertexDebugDataTest, "System.Engine.SkeletalMesh.DebugSkelMesh.VertexDebugData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDebugSkelMeshVertexDebugDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::DebugSkelMeshTests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EditorMeshes/SkeletalMesh/DefaultSkeletalMesh.DefaultSkeletalMesh"));
	if (!TestNotNull(TEXT("The default skeletal mesh loads"), SkeletalMesh))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::EditorPreview))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UDebugSkelMeshComponent* Component = NewObject<UDebugSkelMeshComponent>(WorldWrapper.GetTestWorld(), NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(SkeletalMesh);
	Component->RegisterComponentWithWorld(WorldWrapper.GetTestWorld());
	FlushRenderingCommands();
	if (!TestNotNull(TEXT("The component has a scene proxy"), Component->SceneProxy) || !TestFalse(TEXT("The test mesh renders without Nanite"), Component->MeshObject->IsNaniteMesh()))
	{
		Component->UnregisterComponent();
		return false;
	}

	TArray<FFinalSkinVertex> SkinnedVertices;
	TArray<float> OverlayWeights;
	int32 SkinnedLODIndex = INDEX_NONE;

	GetVertexDebugData(*Component, SkinnedVertices, OverlayWeights, SkinnedLODIndex);
	TestTrue(TEXT("Without a vertex debug view, no vertices are skinned"), SkinnedVertices.IsEmpty());

	for (int32 BoneIndex = 0; BoneIndex < SkeletalMesh->GetRefSkeleton().GetNum(); ++BoneIndex)
	{
		Component->BonesOfInterest.Add(BoneIndex);
	}

	Component->SetShowBoneWeight(true);
	GetVertexDebugData(*Component, SkinnedVertices, OverlayWeights, SkinnedLODIndex);
	if (TestTrue(TEXT("The overlay skins a LOD"), SkeletalMesh->GetResourceForRendering()->LODRenderData.IsValidIndex(SkinnedLODIndex)))
	{
		const int32 NumLODVertices = SkeletalMesh->GetResourceForRendering()->LODRenderData[SkinnedLODIndex].GetNumVertices();
		TestEqual(TEXT("The overlay skins every vertex of its LOD"), SkinnedVertices.Num(), NumLODVertices);
		TestEqual(TEXT("The overlay has one weight per skinned vertex"), OverlayWeights.Num(), NumLODVertices);

		int32 NumWrongWeights = 0;
		for (const float Weight : OverlayWeights)
		{
			NumWrongWeights += FMath::IsNearlyEqual(Weight, 1.0f, 0.01f) ? 0 : 1;
		}

		TestEqual(TEXT("With every bone of interest, each overlay weight is one"), NumWrongWeights, 0);
	}

	Component->BonesOfInterest.Reset();
	GetVertexDebugData(*Component, SkinnedVertices, OverlayWeights, SkinnedLODIndex);
	int32 NumNonZeroWeights = 0;
	for (const float Weight : OverlayWeights)
	{
		NumNonZeroWeights += Weight == 0.0f ? 0 : 1;
	}

	TestFalse(TEXT("Without bones of interest, the overlay still has weights"), OverlayWeights.IsEmpty());
	TestEqual(TEXT("Without bones of interest, each overlay weight is zero"), NumNonZeroWeights, 0);

	Component->SetShowBoneWeight(false);
	Component->bDrawNormals = true;
	GetVertexDebugData(*Component, SkinnedVertices, OverlayWeights, SkinnedLODIndex);
	TestFalse(TEXT("Normals skin the vertices"), SkinnedVertices.IsEmpty());
	TestTrue(TEXT("Normals alone have no overlay weights"), OverlayWeights.IsEmpty());

	Component->UnregisterComponent();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
