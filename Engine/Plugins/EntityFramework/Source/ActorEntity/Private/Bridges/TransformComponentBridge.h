// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ActorEntityBridge.h"
#include "Components/ActorComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UpdateConnector.h"

namespace verse
{
	class entity;
}

class USceneComponent;

class FTransformComponentBridge : public TActorEntityBridge<verse::transform_component>
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

private:

	void OnEntityComponentTransformChanged();
	void OnActorComponentTransformChanged(USceneComponent* SceneComponent, EUpdateTransformFlags UpdateTransformFlags = EUpdateTransformFlags::None, ETeleportType Teleport = ETeleportType::None);

	TWeakObjectPtr<USceneComponent> SceneComponent;
	TWeakObjectPtr<verse::transform_component> TransformComponent;
	FUpdateConnector UpdateTransformConnector;
};
