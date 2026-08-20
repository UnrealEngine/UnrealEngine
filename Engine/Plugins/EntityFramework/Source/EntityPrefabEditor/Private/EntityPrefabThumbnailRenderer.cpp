// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabThumbnailRenderer.h"

#include "Entity.h"
#include "EntityPrefab.h"
#include "LevelEntity.h"
#include "TransformEntityComponent.h"

#include "SceneGraphUtil.h"

#include "EngineDefines.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ShowFlags.h"
#include "SceneView.h"
#include "Misc/App.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"

#include "ThumbnailRendering/ThumbnailManager.h"
#include "ThumbnailRendering/SceneThumbnailInfo.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabThumbnailRenderer)

DEFINE_LOG_CATEGORY_STATIC(LogEntityPrefabThumbnailRenderer, Log, All);

namespace EntityPrefabThumbnailRendererLocals
{
	bool AreBoundsUsableForThumbnail(const FBoxSphereBounds& Bounds)
	{
		return FMath::IsFinite(Bounds.SphereRadius)
			&& Bounds.SphereRadius > 0.0
			&& Bounds.SphereRadius <= HALF_WORLD_MAX;
	}
}

UEntityPrefabThumbnailRenderer::UEntityPrefabThumbnailRenderer(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Delegate called when e.g. prefab asset is to be deleted
	FKismetEditorUtilities::OnBlueprintUnloaded.AddUObject(this, &UEntityPrefabThumbnailRenderer::OnBlueprintUnloaded);
}

bool UEntityPrefabThumbnailRenderer::CanVisualizeAsset(UObject* Object)
{
	UEntityPrefab* Prefab = Cast<UEntityPrefab>(Object);
	if (!Prefab || !Prefab->GeneratedClass || !Prefab->GeneratedClass->IsChildOf(verse::entity::StaticClass()))
	{
		return false;
	}

	verse::entity* DefaultObject = Cast<verse::entity>(Prefab->GeneratedClass->GetDefaultObject());
	if (!DefaultObject)
	{
		return false;
	}

	// Unfortunately one thing we have to guard against is the possibility that our prefab would crash our
	//  attempted preview instantiation due to having a CDO nested directly underneath it during a nested 
	//  edit-in-place. Someday if/when edit-in-place is changed to not do that, we can remove this check.
	bool bFoundAnotherCDO = false;
	FForEachEntityHelper::ForEachEntityAndDescendants(DefaultObject, [&bFoundAnotherCDO](TNotNull<verse::entity*> SubEntity)
	{
		if (SubEntity->HasAnyFlags(RF_ClassDefaultObject))
		{
			bFoundAnotherCDO = true;
		}
		// continue iterating unless we find one
		return !bFoundAnotherCDO;
	}, /*bIncludeStartingEntity*/ false);
	if (bFoundAnotherCDO)
	{
		return false;
	}

	// Check whether the prefab has renderable geometry (including child entities) by querying
	// bounds on the class default object. If bounds are degenerate the engine will fall back to
	// the class icon rather than attempting a 3D render that would crash in CreateView.
	FBoxSphereBounds Bounds(ForceInitToZero);
	const bool bHasGeometry = UE::SceneGraphUtil::GetEntityBounds(DefaultObject, Bounds);
	return bHasGeometry && EntityPrefabThumbnailRendererLocals::AreBoundsUsableForThumbnail(Bounds);
}

void UEntityPrefabThumbnailRenderer::Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height, FRenderTarget* RenderTarget, FCanvas* Canvas, bool bAdditionalViewFamily)
{
	UEntityPrefab* Prefab = Cast<UEntityPrefab>(Object);

	const bool bIsBlueprintValid = IsValid(Prefab)
		&& IsValid(Prefab->GeneratedClass)
		&& Prefab->bHasBeenRegenerated
		//&& Blueprint->IsUpToDate() - This condition makes the thumbnail blank whenever the BP is dirty. It seems too strict.
		&& !Prefab->bBeingCompiled
		&& !Prefab->HasAnyFlags(RF_Transient);
	if (bIsBlueprintValid)
	{
		TSharedRef<FEntityPrefabThumbnailScene> ThumbnailScene = ThumbnailScenes.EnsureThumbnailScene(Prefab->GeneratedClass);

		ThumbnailScene->SetPrefab(Prefab);
		FSceneViewFamilyContext ViewFamily( FSceneViewFamily::ConstructionValues( RenderTarget, ThumbnailScene->GetScene(), FEngineShowFlags(ESFIM_Game) )
			.SetTime(UThumbnailRenderer::GetTime())
			.SetAdditionalViewFamily(bAdditionalViewFamily));

		ViewFamily.EngineShowFlags.DisableAdvancedFeatures();
		ViewFamily.EngineShowFlags.MotionBlur = 0;

		RenderViewFamily(Canvas, &ViewFamily, ThumbnailScene->CreateView(&ViewFamily, X, Y, Width, Height));
	}
}

void UEntityPrefabThumbnailRenderer::BeginDestroy()
{
	FKismetEditorUtilities::OnBlueprintUnloaded.RemoveAll(this);
	ThumbnailScenes.Clear();

	Super::BeginDestroy();
}

void UEntityPrefabThumbnailRenderer::PrefabChanged(UEntityPrefab* Prefab)
{
	if (!ensureMsgf(Prefab && Prefab->GeneratedClass, TEXT("Expecting a valid entity prefab")))
	{
		return;
	}

	if (FThumbnailRenderingInfo* RenderInfo = GUnrealEd->GetThumbnailManager()->GetRenderingInfo(Prefab))
	{
		if (UEntityPrefabThumbnailRenderer* ThumbnailRenderer = Cast<UEntityPrefabThumbnailRenderer>(RenderInfo->Renderer))
		{
			TSharedPtr<FEntityPrefabThumbnailScene> ThumbnailScene = ThumbnailRenderer->ThumbnailScenes.FindThumbnailScene(Prefab->GeneratedClass);
			if (ThumbnailScene.IsValid())
			{
				ThumbnailScene->PrefabChanged(Prefab);
			}
		}
	}
}

void UEntityPrefabThumbnailRenderer::OnBlueprintUnloaded(UBlueprint* Blueprint)
{
	if (Blueprint && Blueprint->GeneratedClass)
	{
		ThumbnailScenes.RemoveThumbnailScene(Blueprint->GeneratedClass);
	}
}


FEntityPrefabThumbnailScene::FEntityPrefabThumbnailScene()
	: FThumbnailPreviewScene()
	, CurrentPrefab(nullptr)
	, CurrentEntity(nullptr)
{
}

void FEntityPrefabThumbnailScene::SetPrefab(UEntityPrefab* Prefab)
{
	CurrentPrefab = Prefab;
	CreatePreviewEntity();
}

void FEntityPrefabThumbnailScene::PrefabChanged(UEntityPrefab* Prefab)
{
	CreatePreviewEntity();
}

void FEntityPrefabThumbnailScene::CreatePreviewEntity()
{
	if (CurrentEntity.IsStale())
	{

		CurrentEntity = nullptr;

		// Clear world of entities when our stored entity pointer becomes stale
		UWorld* World = GetWorld();
		if (!ensureMsgf(World, TEXT("Expected world to be set")))
		{
			return;
		}
		ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel)->DestroyAllEntities();
	}

	if (CurrentEntity.IsValid())
	{
		if (CurrentEntity->GetClass() == CurrentPrefab->GeneratedClass)
		{
			return;
		}

		TNotNull<verse::entity*> Entity = CurrentEntity.Get();
		UWorld* World = Entity->GetWorld();
		if (ensureMsgf(World, TEXT("Preview entity has no world, unexpectedly")))
		{
			ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel)->DestroyEntity(Entity);
		}
		CurrentEntity = nullptr;
	}

	UWorld* World = GetWorld();
	if (!ensureMsgf(World, TEXT("Expected world to be set")))
	{
		return;
	}

	if (!CurrentPrefab.IsValid())
	{
		return;
	}

	UClass* ClassToCreate = CurrentPrefab->GeneratedClass;

	const UE::SceneGraphUtil::FCreateEntityParams CreateEntityParams(World, ClassToCreate);
	TNotNull<verse::entity*> Entity = UE::SceneGraphUtil::CreateEntity(CreateEntityParams);
	CurrentEntity = Entity;

	if (verse::transform_component* TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<verse::transform_component>(Entity))
	{
		FBoxSphereBounds Bounds(ForceInitToZero);
		if (UE::SceneGraphUtil::GetEntityBounds(Entity, Bounds)
			&& EntityPrefabThumbnailRendererLocals::AreBoundsUsableForThumbnail(Bounds))
		{
			const float BoundsZOffset = GetBoundsZOffset(Bounds);
			const FVector Delta = FVector(0, 0, BoundsZOffset) - Bounds.Origin;
			FTransform NewGlobalTransform = TransformComponent->GetGlobalFTransform();
			NewGlobalTransform.SetTranslation(NewGlobalTransform.GetTranslation() + Delta);
			UE::SceneGraphAPI::SetGlobalTransformOnComponent(TransformComponent, NewGlobalTransform);
		}
	}
}

void FEntityPrefabThumbnailScene::GetViewMatrixParameters(const float InFOVDegrees, FVector& OutOrigin, float& OutOrbitPitch, float& OutOrbitYaw, float& OutOrbitZoom) const
{
	const float HalfFOVRadians = FMath::DegreesToRadians<float>(InFOVDegrees) * 0.5f;

	FBoxSphereBounds Bounds(ForceInitToZero);
	bool bValidBounds = false;
	if (ensureMsgf(CurrentEntity.IsValid(), TEXT("Entity invalid, FEntityPrefabThumbnailScene::SetPrefab was expected to be called prior to GetViewMatrixParameters")))
	{
		bValidBounds = UE::SceneGraphUtil::GetEntityBounds(CurrentEntity.Get(), Bounds);
	}

	if (!bValidBounds || !EntityPrefabThumbnailRendererLocals::AreBoundsUsableForThumbnail(Bounds))
	{
		UE_LOGF(LogEntityPrefabThumbnailRenderer, Warning,
			"Entity prefab '%ls' has unusable bounds (SphereRadius=%f). Using fallback zoom distance for thumbnail.",
			*GetNameSafe(CurrentPrefab.Get()), Bounds.SphereRadius);

		constexpr double FallbackRadius = 50.0;
		Bounds = FBoxSphereBounds(FVector::ZeroVector, FVector(FallbackRadius), FallbackRadius);
	}

	const float HalfMeshSize = static_cast<float>(Bounds.SphereRadius * 1.15);
	const float BoundsZOffset = GetBoundsZOffset(Bounds);
	const float TargetDistance = HalfMeshSize / FMath::Tan(HalfFOVRadians);

	UEntityPrefab* Prefab = CurrentPrefab.Get();
	if (!ensureMsgf(Prefab, TEXT("FEntityPrefabThumbnailScene::GetViewMatrixParameters called when CurrentPrefab was Invalid")))
	{
		return;
	}

	USceneThumbnailInfo* ThumbnailInfo = Cast<USceneThumbnailInfo>(Prefab->ThumbnailInfo);
	if ( ThumbnailInfo )
	{
		if ( TargetDistance + ThumbnailInfo->OrbitZoom < 0 )
		{
			ThumbnailInfo->OrbitZoom = -TargetDistance;
		}
	}
	else
	{
		ThumbnailInfo = USceneThumbnailInfo::StaticClass()->GetDefaultObject<USceneThumbnailInfo>();
	}

	OutOrigin = FVector(0, 0, -BoundsZOffset);
	OutOrbitPitch = ThumbnailInfo->OrbitPitch;
	OutOrbitYaw = ThumbnailInfo->OrbitYaw;
	OutOrbitZoom = TargetDistance + ThumbnailInfo->OrbitZoom;
}
