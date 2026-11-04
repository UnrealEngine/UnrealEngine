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

class AActor;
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
	 * Uses the origin selected by the entity through transform_bridge_offset_interface.
	 * If the entity doesn't select one, uses UActorEntitySubsystem::GetDefaultTransformOrigin.
	 */
	Etransform_bridge_origin FindTransformOrigin(const AActor& Actor) const;

	// The entity transform was written since the bridge last synced the two sides, and the bound push hasn't applied it yet.
	bool HasPendingEntityWrite() const;
	uint64 GetEntitySignalSerial() const;

	TWeakObjectPtr<USceneComponent> SceneComponent;
	TWeakObjectPtr<verse::transform_component> TransformComponent;
	FUpdateConnector UpdateTransformConnector;

	uint64 SyncedEntitySignalSerial = 0;

	/** World space translation added to the actor transform to produce the entity transform. */
	FVector TransformOffset = FVector::ZeroVector;
};
