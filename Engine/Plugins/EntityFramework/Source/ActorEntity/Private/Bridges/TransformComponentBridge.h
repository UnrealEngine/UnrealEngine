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

class UCapsuleComponent;
class USceneComponent;

enum class Etransform_bridge_origin : uint8;

class FTransformComponentBridge : public TActorEntityBridge<verse::transform_component>
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

private:

	void OnEntityComponentTransformChanged();
	void OnActorComponentTransformChanged(USceneComponent* SceneComponent, EUpdateTransformFlags UpdateTransformFlags = EUpdateTransformFlags::None, ETeleportType Teleport = ETeleportType::None);
	void OnCapsuleSizeChanged(UCapsuleComponent& CapsuleComponent);

	/** Recomputes how far the entity transform sits from the actor transform, from the origin picked by FindTransformOrigin. */
	void RefreshTransformOffset();

	/**
	 * Uses the first origin selected by the entity's own components through transform_bridge_offset_interface.
	 * If no component selects an origin, asks the entity itself, then defaults to the actor's transform.
	 */
	Etransform_bridge_origin FindTransformOrigin() const;

	TWeakObjectPtr<USceneComponent> SceneComponent;
	TWeakObjectPtr<verse::transform_component> TransformComponent;
	FUpdateConnector UpdateTransformConnector;

	/** World space translation added to the actor transform to produce the entity transform. */
	FVector TransformOffset = FVector::ZeroVector;
};
