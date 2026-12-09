// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorEntityPrefabComponent.h"
#include "GameFramework/Actor.h"
#include "Entity.h"
#include "SceneGraphUtil.h"

UActorEntityPrefabComponent::UActorEntityPrefabComponent()
{
	SetIsReplicatedByDefault(false);
}

verse::entity* UActorEntityPrefabComponent::CreateEntity(UObject* Outer, FName Name, bool bEnableEntityReplication)
{
	AActor* OwnerActor = GetOwner();
	check(OwnerActor);
	ULevel* Level = OwnerActor->GetLevel();
	const FTransform& ActorToWorld = OwnerActor->GetTransform();

	TSubclassOf<verse::entity> EntitySubclass = EntityClass.Get();
	UClass* ClassToSpawn = EntitySubclass != nullptr ? EntitySubclass.Get() : verse::entity::StaticClass();
	const EObjectFlags EntityFlags = RF_NoFlags; // RF_Public | RF_Transactional are added by the UE::SceneGraphUtil::CreateEntity call
	const FName EntityName = MakeUniqueObjectName(Outer, ClassToSpawn, Name);

	// Note that aside from creating the entity, this function adds a transform component
	// to it if it doesn't have one.
	const UE::SceneGraphUtil::FCreateEntityParams CreateEntityParams = 
		UE::SceneGraphUtil::FCreateEntityParams(Level, ClassToSpawn)
			.SetInitialTransform(ActorToWorld)
			.SetEntityName(EntityName)
			.SetEntityFlags(EntityFlags)
			.SetReplicates(bEnableEntityReplication);

	TNotNull<verse::entity*> Entity = UE::SceneGraphUtil::CreateEntity(CreateEntityParams);
	return Entity;
}
