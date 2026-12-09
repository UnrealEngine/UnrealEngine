// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabThumbnailRenderer.h"
#include "ShowFlags/PostProcessShowFlags.h"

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
#include "ObjectTools.h"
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

	// Finds the entity class behind Object, and the live UEntityPrefab that owns it, if any
	UClass* ResolvePrefabGeneratedClass(UObject* Object, UEntityPrefab** OutPrefab = nullptr)
	{
		// Cooked prefab asset
		if (UClass* GeneratedClass = Cast<UBlueprintGeneratedClass>(Object))
		{
			return GeneratedClass;
		}

		// Live Prefab asset. Prefab Thumbnails register on the generic verse::entity rather than UEntityPrefab directly
		if (verse::entity* Entity = Cast<verse::entity>(Object))
		{
			UClass* GeneratedClass = Entity->GetClass();
			if (OutPrefab)
			{
				*OutPrefab = Cast<UEntityPrefab>(GeneratedClass->ClassGeneratedBy);
			}
			return GeneratedClass;
		}

		return nullptr;
	}

	// A save keeps the old on-disk thumbnail of an asset it can't render, unless an empty one is cached
	void EnsureEmptyThumbnail(UObject* Object)
	{
		const FObjectThumbnail* ExistingThumbnail = ThumbnailTools::GetThumbnailForObject(Object);
		if (!ExistingThumbnail || !ExistingThumbnail->IsEmpty())
		{
			ThumbnailTools::CacheEmptyThumbnail(Object->GetFullName(), Object->GetOutermost());
		}
	}
}

UEntityPrefabThumbnailRenderer::UEntityPrefabThumbnailRenderer(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Delegate called when e.g. prefab asset is to be deleted
	FKismetEditorUtilities::OnBlueprintUnloaded.AddUObject(this, &UEntityPrefabThumbnailRenderer::OnBlueprintUnloaded);
	FKismetEditorUtilities::OnBlueprintGeneratedClassUnloaded.AddUObject(this, &UEntityPrefabThumbnailRenderer::OnBlueprintGeneratedClassUnloaded);
}

bool UEntityPrefabThumbnailRenderer::CanVisualizeAsset(UObject* Object)
{
	UClass* GeneratedClass = EntityPrefabThumbnailRendererLocals::ResolvePrefabGeneratedClass(Object);
	if (!IsValid(GeneratedClass) || !GeneratedClass->IsChildOf(verse::entity::StaticClass()))
	{
		return false;
	}

	// A delete dirties thumbnails while it is still nulling references, so the CDO of a consigned-to-oblivion
	// class can reach here with null owned entities, which the entity walks below would assert on.
	if (GeneratedClass->HasAnyClassFlags(CLASS_NewerVersionExists))
	{
		return false;
	}

	verse::entity* DefaultObject = Cast<verse::entity>(GeneratedClass->GetDefaultObject());
	if (!IsValid(DefaultObject))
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
	UEntityPrefab* Prefab = nullptr;
	UClass* GeneratedClass = EntityPrefabThumbnailRendererLocals::ResolvePrefabGeneratedClass(Object, &Prefab);

	// A live Blueprint's compile state needs checking; a cooked class is already compiled
	const bool bIsValidToRender = Prefab
		? (IsValid(Prefab)
			&& IsValid(GeneratedClass)
			&& Prefab->bHasBeenRegenerated
			//&& Blueprint->IsUpToDate() - This condition makes the thumbnail blank whenever the BP is dirty. It seems too strict.
			&& !Prefab->bBeingCompiled
			&& !Prefab->HasAnyFlags(RF_Transient))
		: IsValid(GeneratedClass);

	if (bIsValidToRender)
	{
		TSharedRef<FEntityPrefabThumbnailScene> ThumbnailScene = ThumbnailScenes.EnsureThumbnailScene(GeneratedClass);

		if (Prefab)
		{
			ThumbnailScene->SetPrefab(Prefab);
		}
		else
		{
			ThumbnailScene->SetGeneratedClass(GeneratedClass);
		}
		FSceneViewFamilyContext ViewFamily( FSceneViewFamily::ConstructionValues( RenderTarget, ThumbnailScene->GetScene(), FEngineShowFlags(ESFIM_Game) )
			.SetTime(UThumbnailRenderer::GetTime())
			.SetAdditionalViewFamily(bAdditionalViewFamily));

		ViewFamily.EngineShowFlags.DisableAdvancedFeatures();
		ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().MotionBlur = 0;

		RenderViewFamily(Canvas, &ViewFamily, ThumbnailScene->CreateView(&ViewFamily, X, Y, Width, Height));
	}
}

void UEntityPrefabThumbnailRenderer::BeginDestroy()
{
	FKismetEditorUtilities::OnBlueprintUnloaded.RemoveAll(this);
	FKismetEditorUtilities::OnBlueprintGeneratedClassUnloaded.RemoveAll(this);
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
	else
	{
		// Nothing to render (e.g. geometry deleted), so don't let a save keep the old stale thumbnail
		EntityPrefabThumbnailRendererLocals::EnsureEmptyThumbnail(Prefab);
	}
}

void UEntityPrefabThumbnailRenderer::OnBlueprintUnloaded(UBlueprint* Blueprint)
{
	if (Blueprint && Blueprint->GeneratedClass)
	{
		ThumbnailScenes.RemoveThumbnailScene(Blueprint->GeneratedClass);
	}
}

void UEntityPrefabThumbnailRenderer::OnBlueprintGeneratedClassUnloaded(UBlueprintGeneratedClass* BlueprintGeneratedClass)
{
	// Cooked prefabs have no UBlueprint, so OnBlueprintUnloaded never fires for them
	if (BlueprintGeneratedClass)
	{
		ThumbnailScenes.RemoveThumbnailScene(BlueprintGeneratedClass);
	}
}

FEntityPrefabThumbnailScene::FEntityPrefabThumbnailScene()
	: FThumbnailPreviewScene()
	, CurrentPrefab(nullptr)
	, CurrentGeneratedClass(nullptr)
	, CurrentEntity(nullptr)
{
}

void FEntityPrefabThumbnailScene::SetPrefab(UEntityPrefab* Prefab)
{
	CurrentPrefab = Prefab;

	UClass* GeneratedClass = nullptr;
	if (Prefab)
	{
		GeneratedClass = Prefab->GeneratedClass;
	}
	CurrentGeneratedClass = GeneratedClass;

	CreatePreviewEntity();
}

void FEntityPrefabThumbnailScene::SetGeneratedClass(UClass* GeneratedClass)
{
	CurrentPrefab = nullptr;
	CurrentGeneratedClass = GeneratedClass;
	CreatePreviewEntity();
}

void FEntityPrefabThumbnailScene::PrefabChanged(UEntityPrefab* Prefab)
{
	if (Prefab)
	{
		CurrentGeneratedClass = Prefab->GeneratedClass;
	}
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
		if (CurrentEntity->GetClass() == CurrentGeneratedClass.Get())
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

	UClass* ClassToCreate = CurrentGeneratedClass.Get();
	if (!ClassToCreate)
	{
		return;
	}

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
			"Entity prefab class '%ls' has unusable bounds (SphereRadius=%f). Using fallback zoom distance for thumbnail.",
			*GetNameSafe(CurrentGeneratedClass.Get()), Bounds.SphereRadius);

		constexpr double FallbackRadius = 50.0;
		Bounds = FBoxSphereBounds(FVector::ZeroVector, FVector(FallbackRadius), FallbackRadius);
	}

	const float HalfMeshSize = static_cast<float>(Bounds.SphereRadius * 1.15);
	const float BoundsZOffset = GetBoundsZOffset(Bounds);
	const float TargetDistance = HalfMeshSize / FMath::Tan(HalfFOVRadians);

	// Camera orbit/zoom is persisted on the live UEntityPrefab's ThumbnailInfo. A cooked prefab has no such
	// object to persist to, so it always falls back to the type default.
	USceneThumbnailInfo* ThumbnailInfo = nullptr;
	if (UEntityPrefab* Prefab = CurrentPrefab.Get())
	{
		ThumbnailInfo = Cast<USceneThumbnailInfo>(Prefab->ThumbnailInfo);
		if (ThumbnailInfo && TargetDistance + ThumbnailInfo->OrbitZoom < 0)
		{
			ThumbnailInfo->OrbitZoom = -TargetDistance;
		}
	}

	if (!ThumbnailInfo)
	{
		ThumbnailInfo = USceneThumbnailInfo::StaticClass()->GetDefaultObject<USceneThumbnailInfo>();
	}

	OutOrigin = FVector(0, 0, -BoundsZOffset);
	OutOrbitPitch = ThumbnailInfo->OrbitPitch;
	OutOrbitYaw = ThumbnailInfo->OrbitYaw;
	OutOrbitZoom = TargetDistance + ThumbnailInfo->OrbitZoom;
}
