// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EnvironmentQuery/Contexts/EnvQueryContext_Querier.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_ActorBase.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_ObjectBase.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_VectorBase.h"
#include "MeshEntityComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreMiscDefines.h"
#include "SimulationEntity.h"
#include "Templates/SubclassOf.h"
#include "TransformEntityComponent.h"
#include "UObject/WeakObjectPtr.h"

/** Fixtures shared by the EntityEQS automation tests: a game world with pure entities, and EQS instance builders. */
namespace UE::EntityEQS::Tests
{
	inline constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	inline constexpr int32 WeakPtrSize = static_cast<int32>(sizeof(FWeakObjectPtr));

	/** Half extent of the engine cube mesh (100 cm, simple box collision) that SpawnEntity uses for collision. */
	inline constexpr double CubeHalfExtent = 50.0;

	/** A game world with its own world context, created for one test and destroyed with it. World is null if creation failed. */
	class FTestWorld
	{
	public:
		UE_NONCOPYABLE(FTestWorld);

		FTestWorld()
		{
			if (!GEngine)
			{
				return;
			}

			World = UWorld::CreateWorld(EWorldType::Game, false);
			if (World)
			{
				FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
				WorldContext.SetCurrentWorld(World);
				World->InitializeActorsForPlay(FURL());
				World->BeginPlay();
			}
		}

		~FTestWorld()
		{
			if (World && GEngine)
			{
				GEngine->DestroyWorldContext(World);
				World->DestroyWorld(false);
			}
		}

		/** The test's game world, valid for this object's lifetime; null if creation failed. */
		UWorld* World = nullptr;
	};

	/**
	 * Spawns an entity in World's root simulation, with ExtraComponentTypes added. With bWithTransform, the entity gets a
	 * transform_component set to Transform; otherwise Transform is unused. With bWithCollision, it also gets the engine cube
	 * mesh, whose physics body is created when the entity joins the simulation.
	 * @return The entity, or nullptr when it could not join the simulation.
	 */
	inline verse::entity* SpawnEntity(UWorld* World, const FTransform& Transform, bool bWithCollision,
		TConstArrayView<TSubclassOf<verse::component>> ExtraComponentTypes = {}, bool bWithTransform = true)
	{
		if (!World)
		{
			return nullptr;
		}

		verse::entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
		if (!RootEntity)
		{
			return nullptr;
		}

		// Components go on before the entity joins, so its lifecycle runs once with them in place
		verse::entity* Entity = NewObject<verse::entity>(RootEntity, NAME_None, RF_Transient);
		if (bWithTransform)
		{
			if (verse::transform_component* TransformComponent = Entity->GetOrCreateComponentByType<verse::transform_component>())
			{
				TransformComponent->SetGlobalFTransform(Transform);
			}
		}

		if (bWithCollision)
		{
			verse::mesh_component* MeshComponent = Entity->GetOrCreateComponentByType<verse::mesh_component>();
			if (!MeshComponent)
			{
				return nullptr;
			}
			verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
			MeshAsset->SetAssetPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
			MeshComponent->Mesh.Init(MeshAsset, MeshComponent);
		}

		for (const TSubclassOf<verse::component>& ComponentType : ExtraComponentTypes)
		{
			Entity->GetOrCreateComponentByType(ComponentType);
		}

		if (!RootEntity->AddEntitiesNative({ Entity }))
		{
			return nullptr;
		}

		// One tick so any deferred physics setup has run before the caller queries
		World->Tick(LEVELTICK_All, 1.0f / 60.0f);
		return Entity;
	}

	/** Builds an instance holding one item per object, ready to run a test on. False when ItemType is null. */
	inline bool InitInstance(FEnvQueryInstance& Instance, UObject* Owner, TSubclassOf<UEnvQueryItemType> ItemType, const TArray<UObject*>& ItemObjects)
	{
		if (!ItemType)
		{
			return false;
		}

		Instance.Owner = Owner;
		Instance.ItemType = ItemType;
		Instance.ValueSize = static_cast<uint16>(WeakPtrSize);
		Instance.RawData.SetNumZeroed(WeakPtrSize * ItemObjects.Num());
		for (int32 ItemIndex = 0; ItemIndex < ItemObjects.Num(); ItemIndex++)
		{
			const int32 DataOffset = ItemIndex * WeakPtrSize;
			*reinterpret_cast<FWeakObjectPtr*>(Instance.RawData.GetData() + DataOffset) = ItemObjects[ItemIndex];
			Instance.Items.Add(FEnvQueryItem(DataOffset));
			Instance.ItemDetails.Add(FEnvQueryItemDetails(/*NumTests=*/1, ItemIndex));
		}
		Instance.NumValidItems = ItemObjects.Num();
		Instance.CurrentTest = 0;

		Instance.ItemTypeVectorCDO = ItemType->GetDefaultObject<UEnvQueryItemType_VectorBase>();
		Instance.ItemTypeActorCDO = ItemType->IsChildOf(UEnvQueryItemType_ActorBase::StaticClass()) ? ItemType->GetDefaultObject<UEnvQueryItemType_ActorBase>() : nullptr;
		Instance.ItemTypeObjectCDO = ItemType->GetDefaultObject<UEnvQueryItemType_ObjectBase>();
		return true;
	}

	/** Fills the instance context cache so PrepareContext needs no world or query manager. */
	inline void CacheContext(FEnvQueryInstance& Instance, UClass* ContextClass, TSubclassOf<UEnvQueryItemType> ValueType, const TArray<UObject*>& Objects)
	{
		FEnvQueryContextData ContextData;
		ContextData.ValueType = ValueType;
		ContextData.NumValues = Objects.Num();
		ContextData.RawData.SetNumZeroed(WeakPtrSize * Objects.Num());
		for (int32 ValueIndex = 0; ValueIndex < Objects.Num(); ValueIndex++)
		{
			*reinterpret_cast<FWeakObjectPtr*>(ContextData.RawData.GetData() + ValueIndex * WeakPtrSize) = Objects[ValueIndex];
		}
		Instance.ContextCache.Add({ ContextClass, ContextData });
	}

	/**
	 * Caches the querier context the way UEnvQueryContext_Querier provides it for Instance.Owner, so PrepareContext
	 * goes through the querier item type registry without needing a query manager in the test world.
	 */
	inline void CacheQuerierContext(FEnvQueryInstance& Instance)
	{
		const UEnvQueryContext_Querier* QuerierContext = GetDefault<UEnvQueryContext_Querier>();
		if (!QuerierContext)
		{
			return;
		}

		FEnvQueryContextData ContextData;
		QuerierContext->ProvideContext(Instance, ContextData);
		Instance.ContextCache.Add({ UEnvQueryContext_Querier::StaticClass(), ContextData });
	}

	/** Gives every generated item one test slot, as query finalization does, so a test can run on the instance. False when the instance has no item type. */
	inline bool PrepareGeneratedItemsForTest(FEnvQueryInstance& Instance)
	{
		const TSubclassOf<UEnvQueryItemType> ItemType = Instance.ItemType;
		if (!ItemType)
		{
			return false;
		}

		Instance.ItemDetails.Reset();
		for (int32 ItemIndex = 0; ItemIndex < Instance.Items.Num(); ItemIndex++)
		{
			Instance.ItemDetails.Add(FEnvQueryItemDetails(/*NumTests=*/1, ItemIndex));
		}
		Instance.NumValidItems = Instance.Items.Num();
		Instance.CurrentTest = 0;

		// Generators also produce point items, so every CDO is looked up only for the item types it applies to
		Instance.ItemTypeVectorCDO = ItemType->IsChildOf(UEnvQueryItemType_VectorBase::StaticClass()) ? ItemType->GetDefaultObject<UEnvQueryItemType_VectorBase>() : nullptr;
		Instance.ItemTypeActorCDO = ItemType->IsChildOf(UEnvQueryItemType_ActorBase::StaticClass()) ? ItemType->GetDefaultObject<UEnvQueryItemType_ActorBase>() : nullptr;
		Instance.ItemTypeObjectCDO = ItemType->IsChildOf(UEnvQueryItemType_ObjectBase::StaticClass()) ? ItemType->GetDefaultObject<UEnvQueryItemType_ObjectBase>() : nullptr;
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
