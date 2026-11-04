// Copyright Epic Games, Inc. All Rights Reserved.

#include "PawnMovementBridge.h"

#include "Components/SceneComponent.h"
#include "Entity.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"

void FPawnMovementBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);

	Pawn = Cast<APawn>(InObject);
	TransformComponent = InEntity->GetOrCreateComponentByType<verse::transform_component>();
}

void FPawnMovementBridge::Bind()
{
	FActorEntityBridge::Bind();

	if (Pawn.IsValid())
	{
		RootComponent = Pawn->GetRootComponent();
		if (RootComponent.IsValid())
		{
			// The movement component may not have picked its UpdatedComponent yet, so every root move checks again.
			RootComponent->TransformUpdated.AddSP(this, &FPawnMovementBridge::OnRootTransformChanged);
			RefreshAllowPredictsWrites();
		}
	}
}

void FPawnMovementBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (USceneComponent* Root = RootComponent.Get())
	{
		Root->TransformUpdated.RemoveAll(this);
	}

	if (verse::transform_component* Transform = TransformComponent.Get())
	{
		Transform->SetAllowPredictsWrites(true);
	}
}

void FPawnMovementBridge::OnRootTransformChanged(USceneComponent* InSceneComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport)
{
	RefreshAllowPredictsWrites();
}

void FPawnMovementBridge::RefreshAllowPredictsWrites()
{
	USceneComponent* Root = RootComponent.Get();
	verse::transform_component* Transform = TransformComponent.Get();
	if (Root && Transform)
	{
		const UPawnMovementComponent* MovementComponent = Pawn.IsValid() ? Pawn->GetMovementComponent() : nullptr;
		Transform->SetAllowPredictsWrites(!MovementComponent || MovementComponent->UpdatedComponent != Root);
	}
}
