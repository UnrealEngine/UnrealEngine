// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabMeshGather.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "EntityPrefab.h"
#include "Logging/LogMacros.h"
#include "Materials/MaterialInterface.h"
#include "MeshEntityComponent.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "TransformEntityComponent.h"

#include "Entity.h"

#include "EntityPrefabExportLog.h"
#include "EntityPrefabNodeContainerBuilder.h"

namespace UE::Interchange::Exporter
{
	namespace Private
	{
		// Emit the mesh carried by a verse::mesh_component. Returns the new scene node's UID, or an empty
		// string when the component carries no usable static/skeletal mesh (nothing added).
		FString AddMeshComponentNode(const verse::mesh_component* MeshComponent,
		                             const FTransform& WorldTransform,
		                             const FString& Name,
		                             const FString& ParentSceneUid,
		                             UInterchangeBaseNodeContainer& OutContainer,
		                             int32& NextIndex)
		{
			UObject* MeshAsset = MeshComponent->GetUEAsset();
			if (MeshAsset == nullptr)
			{
				return FString();
			}

			UStaticMesh* StaticMesh = Cast<UStaticMesh>(MeshAsset);
			USkeletalMesh* SkeletalMesh = (StaticMesh == nullptr) ? Cast<USkeletalMesh>(MeshAsset) : nullptr;
			if (StaticMesh == nullptr && SkeletalMesh == nullptr)
			{
				return FString();
			}

			TArray<TObjectPtr<UMaterialInterface>> Materials;
			MeshComponent->GetUEMaterials(Materials);

			return AddMeshInstanceNode(OutContainer, MeshAsset, /*bSkeletal=*/StaticMesh == nullptr,
				WorldTransform, Name, Materials, ParentSceneUid, NextIndex++);
		}
	} // namespace Private

	int32 GatherFromEntity(const verse::entity* Entity, const FTransform& ParentTransform,
	                       UInterchangeBaseNodeContainer& OutContainer, const FString& ParentSceneUid, int32& NextIndex)
	{
		if (Entity == nullptr)
		{
			return 0;
		}

		FTransform LocalTransform = FTransform::Identity;
		if (const verse::transform_component* TransformComponent =
		        Entity->GetComponentByType<verse::transform_component>())
		{
			LocalTransform = TransformComponent->GetLocalFTransform();
		}

		const FTransform WorldTransform = LocalTransform * ParentTransform;

		// Children parent to the nearest mesh-bearing ancestor. If this entity emits a mesh, that scene
		// node becomes the parent for its children; otherwise the incoming parent UID is forwarded so a
		// transform-only entity does not orphan the subtree beneath it.
		int32 Count = 0;
		FString ChildParentSceneUid = ParentSceneUid;
		if (const verse::mesh_component* MeshComponent =
		        Entity->GetComponentByType<verse::mesh_component>())
		{
			const FString AddedUid =
				Private::AddMeshComponentNode(MeshComponent, WorldTransform, Entity->GetName(), ParentSceneUid, OutContainer, NextIndex);
			if (!AddedUid.IsEmpty())
			{
				ChildParentSceneUid = AddedUid;
				++Count;
			}
		}

		for (const TNonNullPtr<verse::entity>& Child : Entity->GetEntities())
		{
			Count += GatherFromEntity(&*Child, WorldTransform, OutContainer, ChildParentSceneUid, NextIndex);
		}

		return Count;
	}

	int32 GatherFromPrefab(const UEntityPrefab* Prefab, UInterchangeBaseNodeContainer& OutContainer)
	{
		if (Prefab == nullptr || Prefab->GeneratedClass == nullptr)
		{
			return 0;
		}

		const verse::entity* Root = Cast<verse::entity>(Prefab->GeneratedClass->GetDefaultObject());
		if (Root == nullptr)
		{
			return 0;
		}

		int32 NextIndex = 0;
		return GatherFromEntity(Root, FTransform::Identity, OutContainer, FString(), NextIndex);
	}

	int32 GatherFromEntities(TArrayView<verse::entity*> Entities, UInterchangeBaseNodeContainer& OutContainer)
	{
		// Pass 1: emit each entity's own mesh (non-recursive) at its world transform.
		TMap<const verse::entity*, FString> EntityToSceneUid;
		EntityToSceneUid.Reserve(Entities.Num());
		int32 NextIndex = 0;
		int32 Count = 0;
		for (verse::entity* Entity : Entities)
		{
			if (Entity == nullptr)
			{
				continue;
			}
			const verse::mesh_component* MeshComponent = Entity->GetComponentByType<verse::mesh_component>();
			if (MeshComponent == nullptr)
			{
				continue;
			}

			const FString SceneUid = Private::AddMeshComponentNode(MeshComponent,
				UE::SceneGraphAPI::GetGlobalFTransform(Entity), Entity->GetName(), /*ParentSceneUid=*/FString(),
				OutContainer, NextIndex);
			if (!SceneUid.IsEmpty())
			{
				EntityToSceneUid.Add(Entity, SceneUid);
				++Count;
			}
		}

		// Pass 2: parent each emitted entity to the nearest ancestor that also emitted a node. Entities with
		// no emitted ancestor stay roots. When the set is a full subtree (Export All) this reproduces the
		// entity hierarchy exactly; when it is a sparse selection (Export Selected) it collapses over any
		// unselected intermediate entities.
		for (const TPair<const verse::entity*, FString>& Pair : EntityToSceneUid)
		{
			for (verse::entity* Ancestor = Pair.Key->GetParentNative();
			     Ancestor != nullptr;
			     Ancestor = Ancestor->GetParentNative())
			{
				if (const FString* ParentSceneUid = EntityToSceneUid.Find(Ancestor))
				{
					OutContainer.SetNodeParentUid(Pair.Value, *ParentSceneUid);
					break;
				}
			}
		}

		return Count;
	}

} // namespace UE::Interchange::Exporter
