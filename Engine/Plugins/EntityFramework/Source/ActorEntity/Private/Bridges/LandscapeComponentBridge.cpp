// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapeComponentBridge.h"
#include "Assets/AssetTypes.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Entity.h"


void FLandscapeComponentBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);

	ActorLandscapeComponent = CastChecked<ULandscapeHeightfieldCollisionComponent>(InObject);
	// FTransformComponentBridge only manages transform_components for USceneComponents that are the root component of their actor.  Create one here so the state can be managed.
	EntityTransformComponent = InEntity->GetOrCreateComponentByType<verse::transform_component>();

	EntityLandscapeComponent = InEntity->GetComponentByType<verse::mesh_component>();
	if (!EntityLandscapeComponent.IsValid())
	{
		EntityLandscapeComponent = NewObject<verse::mesh_component>(InEntity, NAME_None, RF_Transactional);
		EntityLandscapeComponent->SetWantsImplementation(true);

		InEntity->AddComponents(TArray<TNonNullPtr<verse::component>>({ EntityLandscapeComponent.Get() }));
	}
	Entity = InEntity;
}

void FLandscapeComponentBridge::Bind()
{
	FActorEntityBridge::Bind();

	if (ensure(Entity.IsValid() && ActorLandscapeComponent.IsValid()))
	{
		EntityTransformComponent->SetGlobalFTransform(ActorLandscapeComponent->GetComponentTransform());

		TNonNullPtr<verse::landscape_mesh> NewAsset = NewObject<verse::landscape_mesh>(EntityLandscapeComponent.Get(), NAME_None, RF_Transactional);
		NewAsset->SetAssetPath(ActorLandscapeComponent->GetPathName());
		EntityLandscapeComponent->Mesh.Init(NewAsset.Get(), EntityLandscapeComponent.Get());
	}
}

void FLandscapeComponentBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (ActorLandscapeComponent.IsValid())
	{
		ActorLandscapeComponent->TransformUpdated.RemoveAll(this);
	}
}