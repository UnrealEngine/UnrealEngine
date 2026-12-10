// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBaseTools/DeformableAssetThumbnailRendererBase.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#include "ChaosDeformableBase/DeformableAssetBase.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/World.h"
#include "SceneView.h"
#include "ShowFlags.h"
#include "ThumbnailRendering/SceneThumbnailInfo.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableAssetThumbnailRendererBase)

USkinnedMeshComponent* AChaosDeformablePreviewActor::GetOrCreatePreviewComponent(TSubclassOf<USkinnedMeshComponent> ComponentClass)
{
	if (!PreviewComponent && ComponentClass)
	{
		PreviewComponent = NewObject<USkinnedMeshComponent>(this, ComponentClass, NAME_None, RF_Transient);
		SetRootComponent(PreviewComponent);
		PreviewComponent->RegisterComponent();
	}
	return PreviewComponent;
}

namespace UE::Chaos::DeformableAssetBase
{
	FThumbnailScene::FThumbnailScene() : FThumbnailPreviewScene()
	{
		bForceAllUsedMipsResident = false;

		if (GetWorld())
		{
			FActorSpawnParameters SpawnInfo;
			SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			SpawnInfo.bNoFail = true;
			SpawnInfo.ObjectFlags = RF_Transient;

			PreviewActor = GetWorld()->SpawnActor<AChaosDeformablePreviewActor>(SpawnInfo);
			PreviewActor->SetActorEnableCollision(false);
		}
	}

	void FThumbnailScene::SetAsset(UChaosDeformableAssetBase* Asset, TSubclassOf<USkinnedMeshComponent> ComponentClass)
	{
		if (USkinnedMeshComponent* const PreviewComponent = PreviewActor ? PreviewActor->GetOrCreatePreviewComponent(ComponentClass) : nullptr;
			ensure(PreviewComponent))
		{
			PreviewComponent->SetSkinnedAssetAndUpdate(Asset);
		}
	}

	void FThumbnailScene::GetViewMatrixParameters(
		const float InFOVDegrees,
		FVector& OutOrigin,
		float& OutOrbitPitch,
		float& OutOrbitYaw,
		float& OutOrbitZoom) const
	{
		if (const USkinnedMeshComponent* const PreviewComponent = PreviewActor ? PreviewActor->GetPreviewComponent() : nullptr;
			ensure(PreviewComponent))
		{
			const FBoxSphereBounds Bounds = PreviewComponent->Bounds.ExpandBy(2.0f);

			const float HalfFOVRadians = FMath::DegreesToRadians<float>(InFOVDegrees) * 0.5f;
			const float HalfMeshSize = static_cast<float>(Bounds.SphereRadius);
			const float TargetDistance = HalfMeshSize / FMath::Tan(HalfFOVRadians);

			// The preview component never holds a thumbnail info, so the default orbit is always used
			const USceneThumbnailInfo* const ThumbnailInfo = USceneThumbnailInfo::StaticClass()->GetDefaultObject<USceneThumbnailInfo>();

			OutOrigin = -Bounds.Origin;
			OutOrbitPitch = ThumbnailInfo->OrbitPitch;
			OutOrbitYaw = ThumbnailInfo->OrbitYaw;
			OutOrbitZoom = TargetDistance + ThumbnailInfo->OrbitZoom;
		}
		else
		{
			OutOrigin = FVector::ZeroVector;
			OutOrbitPitch = 0.f;
			OutOrbitYaw = 0.f;
			OutOrbitZoom = 0.f;
		}
	}
}

void UChaosDeformableAssetThumbnailRendererBase::Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height, FRenderTarget* Viewport, FCanvas* Canvas, bool bAdditionalViewFamily)
{
	// Draw can be called without a prior CanVisualizeAsset check, and the derived guards (e.g. no render data) must still hold
	UChaosDeformableAssetBase* const Asset = Cast<UChaosDeformableAssetBase>(Object);
	if (!Asset || !CanVisualizeAsset(Object))
	{
		return;
	}

	const TSharedRef<UE::Chaos::DeformableAssetBase::FThumbnailScene> ThumbnailScene = ThumbnailSceneCache.EnsureThumbnailScene(Object);

	// Create a preview copy for assets that need special handling (sim-mesh-only cloth assets, multi-size outfits, etc.)
	UChaosDeformableAssetBase* const PreviewCopy = Asset->CreatePreviewAssetCopy(GetTransientPackage(), RF_Transient | RF_TextExportTransient | RF_DuplicateTransient);

	const TSubclassOf<USkinnedMeshComponent> PreviewComponentClass = GetPreviewComponentClass();
	ThumbnailScene->SetAsset(PreviewCopy ? PreviewCopy : Asset, PreviewComponentClass);

	FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(Viewport, ThumbnailScene->GetScene(), FEngineShowFlags(ESFIM_Game))
		.SetTime(UThumbnailRenderer::GetTime())
		.SetAdditionalViewFamily(bAdditionalViewFamily));

	ViewFamily.EngineShowFlags.DisableAdvancedFeatures();
	ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().MotionBlur = 0;
	ViewFamily.EngineShowFlags.AsMutable<FPrimitiveShowFlags>().LOD = 0;

	RenderViewFamily(Canvas, &ViewFamily, ThumbnailScene->CreateView(&ViewFamily, X, Y, Width, Height));
	ThumbnailScene->SetAsset(nullptr, PreviewComponentClass);
}

bool UChaosDeformableAssetThumbnailRendererBase::CanVisualizeAsset(UObject* Object)
{
	return Cast<UChaosDeformableAssetBase>(Object) != nullptr;
}

EThumbnailRenderFrequency UChaosDeformableAssetThumbnailRendererBase::GetThumbnailRenderFrequency(UObject* Object) const
{
	// OnAssetSave caches the thumbnail in the package and re-renders when the user saves
	return EThumbnailRenderFrequency::OnAssetSave;
}

void UChaosDeformableAssetThumbnailRendererBase::BeginDestroy()
{
	ThumbnailSceneCache.Clear();
	Super::BeginDestroy();
}
