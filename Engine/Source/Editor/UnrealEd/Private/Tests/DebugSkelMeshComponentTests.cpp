// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/DebugSkelMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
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

#endif // WITH_DEV_AUTOMATION_TESTS
