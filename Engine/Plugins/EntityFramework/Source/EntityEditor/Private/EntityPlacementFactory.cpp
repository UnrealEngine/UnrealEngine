// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPlacementFactory.h"

#include "ActorFactories/ActorFactoryBasicShape.h"
#include "AssetRegistry/AssetData.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementAssetDataInterface.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityProxyActor.h"
#include "EntityTypedElementSupport.h"
#include "LevelEntity.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Subsystems/PlacementSubsystem.h" // FAssetPlacementInfo
#include "Components/AssetComponentHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPlacementFactory)

namespace EntityPlacementFactoryLocals
{
	bool PlaceEntity(UClass* ClassToPlace, const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions,  TArray<FTypedElementHandle>& HandlesOut, verse::entity** EntityOut = nullptr)
	{
		if (!ensure(ClassToPlace))
		{
			return false;
		}

		ULevel* Level = InPlacementInfo.PreferredLevel.Get();
		if (!ensure(Level))
		{
			return false;
		}

		UWorld* World = InPlacementInfo.PreferredLevel->GetWorld();
		if (!ensure(World))
		{
			return false;
		}

		constexpr bool bAllowCreate = true;

		// Note that aside from creating the entity, this function adds a transform component
		// to it if it doesn't have one.
		const FName EntityName = InPlacementOptions.bIsCreatingPreviewElements ? FName(*(ClassToPlace->GetName() + TEXT("_preview")))
			: InPlacementInfo.NameOverride;
		const EObjectFlags EntityFlags = InPlacementOptions.bIsCreatingPreviewElements ? RF_Transient : RF_NoFlags;

		const UE::SceneGraphUtil::FCreateEntityParams CreateEntityParams = 
			UE::SceneGraphUtil::FCreateEntityParams(Level, ClassToPlace)
				.SetInitialTransform(InPlacementInfo.FinalizedTransform)
				.SetTransformedElements(ETransformElements::Translation | GetChangedTransformElements(InPlacementInfo.FinalizedTransform, FTransform::Identity))
				.SetEntityName(EntityName)
				.SetEntityFlags(EntityFlags);

		TNotNull<verse::entity*> Entity = UE::SceneGraphUtil::CreateEntity(CreateEntityParams);
		ensure(Entity->GetClass() == ClassToPlace);

		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			ALevelEntity* LevelEntity = ALevelEntity::GetLevelEntityActor(Entity);
			if (!LevelEntity)
			{
				return false;
			}
			AEntityProxyActor* Proxy = LevelEntity->GetEntityProxyFromEntity(Entity);
			if (!Proxy)
			{
				return false;
			}
			FTypedElementHandle Handle = UEngineElementsLibrary::AcquireEditorActorElementHandle(Proxy, bAllowCreate);
			if (!Handle.IsSet())
			{
				return false;
			}

			HandlesOut.Add(Handle);
		}
		else
		{
			FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, bAllowCreate);
			if (Handle.IsSet())
			{
				HandlesOut.Add(Handle);
			}
		}
		
		if (EntityOut)
		{
			*EntityOut = Entity;
		}

		return true;
	}
}

FAssetData UEntityPlacementFactory::GetAssetDataFromElementHandle(const FTypedElementHandle& InHandle)
{
	// This function doesn't seem to be used anywhere, and it's not clear what it's for, if there
	// is a TEv1 interface for it. For now we just forward to the TEv1 interface if that is implemented,
	// like UActorFactory does at the end of its version of the function.
	// 
	// TODO: Does this need overriding in the basic shape factory to look at the static mesh component, or in
	// a prefab factory to give some asset data that points back to the prefab? Probably only worth pursuing
	// once we find a place that we need to use this function.

	if (!InHandle.IsSet())
	{
		return FAssetData();
	}

	// Check if any of the referenced content is created by this factory.
	if (TTypedElement<ITypedElementAssetDataInterface> AssetDataInterface = UTypedElementRegistry::GetInstance()->GetElement<ITypedElementAssetDataInterface>(InHandle))
	{
		TArray<FAssetData> ContentAssetDatas = AssetDataInterface.GetAllReferencedAssetDatas();
		for (FAssetData& AssetData : ContentAssetDatas)
		{
			if (CanPlaceElementsFromAssetData(AssetData))
			{
				return MoveTemp(AssetData);
			}
		}
	}

	return FAssetData();
}

// Note: Do not call AssetData.GetAsset() from any CanPlaceElementsFromAssetData methods
// because that will trigger an asset load on the asset from context menus.

bool UBlueprintPrefabEntityPlacementFactory::CanPlaceElementsFromAssetData(const FAssetData& AssetData)
{
	// We require valid asset data because not doing so causes this factory to show up in the placement 
	// panel (where it would place whatever prefab happens to be selected in the content browser).
	if (!AssetData.IsValid())
	{
		return false;
	}
	FAssetData other;
	other = AssetData;
	UClass* Class = AssetData.GetClass(EResolveClass::Yes);

	// It would be nice to also check that the blueprint generates a core_entity subclass,
	// but that should not happen, and adding an ensure here is not worth triggering an asset
	// load even if we restrict it to UEntityPrefab assets, because it is generally
	// bad practice to load from CanPlaceElementsFromAssetData.
	return Class && Class->IsChildOf(UEntityPrefab::StaticClass());
}

TArray<FTypedElementHandle> UBlueprintPrefabEntityPlacementFactory::PlaceAsset(const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions)
{
	UClass* EntityClass = nullptr;
	const FString& AssetPath = InPlacementInfo.AssetToPlace.GetObjectPathString();
	if (const UEntityPrefab* AssetBP = LoadObject<UEntityPrefab>(nullptr, *AssetPath))
	{
		if (AssetBP->GeneratedClass && AssetBP->GeneratedClass->IsChildOf(verse::entity::StaticClass()))
		{
			EntityClass = AssetBP->GeneratedClass;
		}
	}

	TArray<FTypedElementHandle> Handles;
	if (ensureMsgf(EntityClass, TEXT("Blueprint prefab must generate a verse::entity subclass.")))
	{
		EntityPlacementFactoryLocals::PlaceEntity(
			EntityClass,
			InPlacementInfo, 
			InPlacementOptions,
			Handles);
	}

	return Handles;
}

bool UVersePrefabEntityPlacementFactory::CanPlaceElementsFromAssetData(const FAssetData& AssetData)
{
	if (!AssetData.IsValid())
	{
		return false;
	}

	// Guard the LoadObject call behind a check that the asset actually represents a UClass,
	// so that we don't inadvertantly load other assets when calling CanPlaceElementsFromAssetData
	// on them.
	UClass* AssetClass = AssetData.GetClass(EResolveClass::Yes);
	if (AssetClass && AssetClass->IsChildOf(UClass::StaticClass()))
	{
		const FString& AssetPath = AssetData.GetObjectPathString();

		// Note: we cannot use LoadClass and check for null because that function happens to spam warnings to
		// the log when returning null.
		UClass* Class = LoadObject<UClass>(nullptr, *AssetPath);
		return Class && Class->IsChildOf(verse::entity::StaticClass());
	}

	return false;
}

TArray<FTypedElementHandle> UVersePrefabEntityPlacementFactory::PlaceAsset(const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions)
{
	TArray<FTypedElementHandle> Handles;
	EntityPlacementFactoryLocals::PlaceEntity(
		Cast<UClass>(InPlacementInfo.AssetToPlace.GetAsset()),
		InPlacementInfo, InPlacementOptions, Handles);

	return Handles;
}

const FSoftObjectPath UBasicShapeEntityPlacementFactory::BasicCube(FTopLevelAssetPath("/VerseEngineAssets/Cube", "Cube"));
const FSoftObjectPath UBasicShapeEntityPlacementFactory::BasicSphere(FTopLevelAssetPath("/VerseEngineAssets/Sphere", "Sphere"));
// TODO: These might end up being duplicated into VerseEngineAssets like the above, but that has not yet been necessary
const FSoftObjectPath UBasicShapeEntityPlacementFactory::BasicCylinder(FTopLevelAssetPath("/Engine/BasicShapes/Cylinder", "Cylinder"));
const FSoftObjectPath UBasicShapeEntityPlacementFactory::BasicCone(FTopLevelAssetPath("/Engine/BasicShapes/Cone", "Cone"));
const FSoftObjectPath UBasicShapeEntityPlacementFactory::BasicPlane(FTopLevelAssetPath("/Engine/BasicShapes/Plane", "Plane"));

bool UBasicShapeEntityPlacementFactory::CanPlaceElementsFromAssetData(const FAssetData& AssetData)
{
	// Same conditions as UActorFactoryBasicShape

	FSoftObjectPath AssetPath = AssetData.GetSoftObjectPath();
	if (AssetData.IsValid() &&
		(AssetPath == UBasicShapeEntityPlacementFactory::BasicCube
			|| AssetPath == UBasicShapeEntityPlacementFactory::BasicSphere
			|| AssetPath == UBasicShapeEntityPlacementFactory::BasicCone
			|| AssetPath == UBasicShapeEntityPlacementFactory::BasicCylinder
			|| AssetPath == UBasicShapeEntityPlacementFactory::BasicPlane))
	{
		return true;
	}

	return false;
}

bool UBasicShapeEntityPlacementFactory::PrePlaceAsset(FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions)
{
	InPlacementInfo.NameOverride = InPlacementInfo.AssetToPlace.AssetName;
	return true;
}

TArray<FTypedElementHandle> UBasicShapeEntityPlacementFactory::PlaceAsset(const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions)
{
	UStaticMesh* StaticMesh = Cast<UStaticMesh>(InPlacementInfo.AssetToPlace.GetAsset());
	if (!ensure(StaticMesh))
	{
		return TArray<FTypedElementHandle>();
	}

	TSubclassOf<verse::component> MeshComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(FAssetData(StaticMesh));
	if (!ensure(MeshComponentClass))
	{
		return TArray<FTypedElementHandle>();
	}

	TArray<FTypedElementHandle> Handles;
	verse::entity* Entity = nullptr;
	bool bSuccess = EntityPlacementFactoryLocals::PlaceEntity(
		verse::entity::StaticClass(),
		InPlacementInfo, InPlacementOptions, Handles, &Entity);

	if (ensure(Entity))
	{
		UE::SceneGraphAPI::GetOrCreateComponentByType(Entity, MeshComponentClass);
	}

	return Handles;
}
