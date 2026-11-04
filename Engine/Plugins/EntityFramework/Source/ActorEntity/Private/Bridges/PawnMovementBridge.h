// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ActorEntityBridge.h"
#include "Components/ActorComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"

class APawn;
class USceneComponent;

// Disallows <predicts> writes to a pawn's entity transform while the pawn's movement component moves its root.
class FPawnMovementBridge : public TActorEntityBridge<verse::transform_component>
{
public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

private:
	void OnRootTransformChanged(USceneComponent* InSceneComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport);
	void RefreshAllowPredictsWrites();

	TWeakObjectPtr<APawn> Pawn;
	TWeakObjectPtr<USceneComponent> RootComponent;
	TWeakObjectPtr<verse::transform_component> TransformComponent;
};
