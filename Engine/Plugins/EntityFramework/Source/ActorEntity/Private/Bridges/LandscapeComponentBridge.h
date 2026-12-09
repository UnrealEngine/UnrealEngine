// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorEntityBridge.h"
#include "MeshEntityComponent.h"
#include "TransformEntityComponent.h"

namespace verse
{
	class entity;
	class mesh_component;
}

class ULandscapeHeightfieldCollisionComponent;


class FLandscapeComponentBridge : public TActorEntityBridge<verse::mesh_component>
{
public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

private:
	TWeakObjectPtr<ULandscapeHeightfieldCollisionComponent> ActorLandscapeComponent;
	TWeakObjectPtr<verse::mesh_component> EntityLandscapeComponent;
	TWeakObjectPtr<verse::transform_component> EntityTransformComponent;
	TWeakObjectPtr<verse::entity> Entity;
};
