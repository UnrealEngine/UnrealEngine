// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetThumbnailRenderer.h"

#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothComponent.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ThumbnailRendering/SceneThumbnailInfo.h"
#include "SceneView.h"
#include "ShowFlags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetThumbnailRenderer)

AChaosClothPreviewActor_Internal::AChaosClothPreviewActor_Internal()
{
	ClothComponent = CreateDefaultSubobject<UChaosClothComponent>(TEXT("ClothComponent0"));
	RootComponent = ClothComponent;
}

namespace UE::Chaos::ClothAsset
{
	namespace Private
	{
		static TAutoConsoleVariable<bool> CVarThumbnailEnable(TEXT("p.ChaosClothAsset.Thumbnail.Enable"), true, TEXT("Enable Cloth Asset and Outfit Asset thumbnail generation.\n Default: True."));
	}

	FThumbnailScene_Internal::FThumbnailScene_Internal() : FThumbnailPreviewScene()
	{
		bForceAllUsedMipsResident = false;

		if (GetWorld())
		{
			FActorSpawnParameters SpawnInfo;
			SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			SpawnInfo.bNoFail = true;
			SpawnInfo.ObjectFlags = RF_Transient;

			PreviewActor = GetWorld()->SpawnActor<AChaosClothPreviewActor_Internal>(SpawnInfo);
			PreviewActor->SetActorEnableCollision(false);
		}
	}

	void FThumbnailScene_Internal::SetClothAsset(UChaosClothAssetBase* InClothAsset)
	{
		if (UChaosClothComponent* const ClothComponent = PreviewActor ? PreviewActor->GetClothComponent() : nullptr;
			ensure(ClothComponent))
		{
			ClothComponent->SetAsset(InClothAsset);
		}
	}

	void FThumbnailScene_Internal::GetViewMatrixParameters(
		const float InFOVDegrees,
		FVector& OutOrigin,
		float& OutOrbitPitch,
		float& OutOrbitYaw,
		float& OutOrbitZoom) const
	{	
		if (UChaosClothComponent* const ClothComponent = PreviewActor ? PreviewActor->GetClothComponent() : nullptr;
			ensure(ClothComponent))
		{
			FBoxSphereBounds Bounds = ClothComponent->Bounds;
			Bounds = Bounds.ExpandBy(2.0f);
		
			const float HalfFOVRadians = FMath::DegreesToRadians<float>(InFOVDegrees) * 0.5f;
			const float HalfMeshSize = static_cast<float>(Bounds.SphereRadius); 
			const float TargetDistance = HalfMeshSize / FMath::Tan(HalfFOVRadians);

			USceneThumbnailInfo* ThumbnailInfo = Cast<USceneThumbnailInfo>(ClothComponent->GetThumbnailInfo());
			if (ThumbnailInfo)
			{
				if (TargetDistance + ThumbnailInfo->OrbitZoom < 0 )
				{
					ThumbnailInfo->OrbitZoom = -TargetDistance;
				}
			}
			else
			{
				ThumbnailInfo = USceneThumbnailInfo::StaticClass()->GetDefaultObject<USceneThumbnailInfo>();
			}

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
			OutOrbitZoom =0.f;
		}
	}
}

void UChaosClothAssetThumbnailRenderer_Internal::Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height, FRenderTarget* Viewport, FCanvas* Canvas, bool bAdditionalViewFamily)
{
	UChaosClothAssetBase* const ClothAsset = Cast<UChaosClothAssetBase>(Object);
	if (!ClothAsset)
	{
		return;
	}
	
	const TSharedRef<UE::Chaos::ClothAsset::FThumbnailScene_Internal> ThumbnailScene = ClothThumbnailSceneCache.EnsureThumbnailScene(Object);

	// Check if the cloth asset has render data, if not render the sim mesh instead
	FSkeletalMeshRenderData* const RenderData = ClothAsset->GetResourceForRendering();
	const bool bHasRenderData = RenderData && RenderData->LODRenderData.Num() && RenderData->LODRenderData[0].GetTotalFaces();

	if (!bHasRenderData && ClothAsset->HasValidClothSimulationModels() && ClothAsset->GetCollections(0).Num())
	{
		// Render sim mesh
		const FSoftObjectPath RenderMaterialPathName(TEXT("/Engine/EditorMaterials/Cloth/CameraLitDoubleSided.CameraLitDoubleSided"));

		const TSharedRef<const FManagedArrayCollection>& Collection = ClothAsset->GetCollections(0)[0];
		UChaosClothAsset* const ClothAssetCopy = NewObject<UChaosClothAsset>(this, UChaosClothAsset::StaticClass());

		TSharedRef<FManagedArrayCollection> CollectionCopy = MakeShared<FManagedArrayCollection>(*Collection);

		// Reverse mesh normals to keep the same render look as inverted sim mesh in flat shaded visualization
		constexpr bool bReverseSimMeshNormals = true;
		constexpr bool bReverseSimMeshWindingOrder = false;
		constexpr bool bReverseRenderMeshNormals = false;
		constexpr bool bReverseRenderMeshWindingOrder = false;
		const TArray<int32> EmptySelection;

		UE::Chaos::ClothAsset::FClothGeometryTools::ReverseMesh(
			CollectionCopy,
			bReverseSimMeshNormals,
			bReverseSimMeshWindingOrder,
			bReverseRenderMeshNormals,
			bReverseRenderMeshWindingOrder,
			EmptySelection,
			EmptySelection);

		constexpr bool bSingleRenderPattern = true;
		UE::Chaos::ClothAsset::FClothGeometryTools::CopySimMeshToRenderMesh(CollectionCopy, RenderMaterialPathName, bSingleRenderPattern);

		const TArray<TSharedRef<const FManagedArrayCollection>> ClothCollectionsCopy = { MoveTemp(CollectionCopy) };

		ClothAssetCopy->Build(ClothCollectionsCopy);
		ThumbnailScene->SetClothAsset(ClothAssetCopy);
	}
	else
	{
		// Render render mesh
		ThumbnailScene->SetClothAsset(ClothAsset);
	}

	FSceneViewFamilyContext ViewFamily( FSceneViewFamily::ConstructionValues( Viewport, ThumbnailScene->GetScene(), FEngineShowFlags(ESFIM_Game) )
		.SetTime(UThumbnailRenderer::GetTime())
		.SetAdditionalViewFamily(bAdditionalViewFamily));

	ViewFamily.EngineShowFlags.DisableAdvancedFeatures();
	ViewFamily.EngineShowFlags.MotionBlur = 0;
	ViewFamily.EngineShowFlags.LOD = 0;

	RenderViewFamily(Canvas, &ViewFamily, ThumbnailScene->CreateView(&ViewFamily, X, Y, Width, Height));
	ThumbnailScene->SetClothAsset(nullptr);
}

bool UChaosClothAssetThumbnailRenderer_Internal::CanVisualizeAsset(UObject* Object)
{
	return
		UE::Chaos::ClothAsset::Private::CVarThumbnailEnable.GetValueOnAnyThread() &&
		Cast<UChaosClothAssetBase>(Object) != nullptr;
}

EThumbnailRenderFrequency UChaosClothAssetThumbnailRenderer_Internal::GetThumbnailRenderFrequency(UObject* Object) const
{
	UChaosClothAssetBase* const AsClothAsset = Cast<UChaosClothAssetBase>(Object);
	return AsClothAsset && AsClothAsset->GetResourceForRendering() ? EThumbnailRenderFrequency::Realtime : EThumbnailRenderFrequency::OnPropertyChange;
}

void UChaosClothAssetThumbnailRenderer_Internal::BeginDestroy()
{
	ClothThumbnailSceneCache.Clear();
	Super::BeginDestroy();
}
