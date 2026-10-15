// Copyright Epic Games, Inc. All Rights Reserved.

#include "TransformComponentBridge.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Entity.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GameFramework/Actor.h"
#include "TransformEntityComponent.h"

#include "SceneGraph.transform_bridge_offset_interface.gen.h"
#include "SceneGraph.transform_bridge_offset_interface.gen.ipp"
#include "SceneGraph.transform_bridge_origin.gen.h"
#include "SceneGraph.transform_bridge_origin.gen.ipp"

float CVar_EqualityTolerance_EntityToActor = UE_KINDA_SMALL_NUMBER;
static FAutoConsoleVariableRef CVarEqualityToleranceEntityToActor(TEXT("ActorEntity.TransformBridge.EqualityTolerance.EntityToActor"), CVar_EqualityTolerance_EntityToActor, TEXT(""), ECVF_Default);

float CVar_EqualityTolerance_ActorToEntity = UE_KINDA_SMALL_NUMBER;
static FAutoConsoleVariableRef CVarEqualityToleranceActorToEntity(TEXT("ActorEntity.TransformBridge.EqualityTolerance.ActorToEntity"), CVar_EqualityTolerance_ActorToEntity, TEXT(""), ECVF_Default);

bool CVar_AllowEntityToActorOnClient = false;
static FAutoConsoleVariableRef CVarAllowEntityToActorOnClient(TEXT("ActorEntity.TransformBridge.AllowEntityToActorOnClient"), CVar_AllowEntityToActorOnClient, TEXT(""), ECVF_Default);

void FTransformComponentBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);

	SceneComponent = Cast<USceneComponent>(InObject);

	if (!SceneComponent.IsValid())
	{
		if (AActor* Actor = Cast<AActor>(InObject))
		{
			SceneComponent = Actor->GetRootComponent();
		}
	}

	TransformComponent = InEntity->GetOrCreateComponentByType<verse::transform_component>();
}

void FTransformComponentBridge::Bind()
{
	FActorEntityBridge::Bind();

	if (ensure(TransformComponent.IsValid() && SceneComponent.IsValid()))
	{
		RefreshTransformOffset();

		OnActorComponentTransformChanged(SceneComponent.Get());

		SceneComponent->TransformUpdated.AddSP(this, &FTransformComponentBridge::OnActorComponentTransformChanged);

		// A ground origin is offset by the capsule's half height, which can change at runtime.
		if (UCapsuleComponent* CapsuleComponent = Cast<UCapsuleComponent>(SceneComponent.Get()))
		{
			CapsuleComponent->OnCapsuleSizeChanged.AddSP(this, &FTransformComponentBridge::OnCapsuleSizeChanged);
		}

		AActor* Actor = SceneComponent->GetOwner();
		if (CVar_AllowEntityToActorOnClient || (Actor && Actor->HasAuthority()))
		{
			TWeakPtr<FTransformComponentBridge> LocalWeakThis(SharedThis(this));
			TExecuteFn UpdateTransformFn = [LocalWeakThis](float DT)
				{
					TSharedPtr<FTransformComponentBridge> LocalSharedThis = LocalWeakThis.Pin();
					if (LocalSharedThis.IsValid())
					{
						LocalSharedThis->OnEntityComponentTransformChanged();
					}
				};

			// Pushes the finalized entity transform onto the bound scene component right after the TransformComputation graph
			FUpdateDependencies Deps;
			Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
			UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(SceneComponent->GetWorld()).RegisterFunction(TEXT("TransformBridgeComponent.UpdateTransformConnector"), MoveTemp(UpdateTransformFn), Deps);
		}
	}
}

void FTransformComponentBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (SceneComponent.IsValid())
	{
		SceneComponent->TransformUpdated.RemoveAll(this);

		if (UCapsuleComponent* CapsuleComponent = Cast<UCapsuleComponent>(SceneComponent.Get()))
		{
			CapsuleComponent->OnCapsuleSizeChanged.RemoveAll(this);
		}
	}

	if (UExecutionSubsystem* ExecutionSubSystem = UExecutionSubsystem::Get())
	{
		ExecutionSubSystem->GetManager().Unregister(UpdateTransformConnector);
	}
}

void FTransformComponentBridge::OnEntityComponentTransformChanged()
{
	BRIDGE_GUARD(FName("Transform"))

	if (TransformComponent.IsValid() && SceneComponent.IsValid())
	{
		FTransform NewTransform = TransformComponent->GetGlobalFTransform();
		NewTransform.AddToTranslation(-TransformOffset);
		if (!SceneComponent->GetComponentTransform().Equals(NewTransform, CVar_EqualityTolerance_EntityToActor))
		{
			SceneComponent->SetWorldTransform(NewTransform);
		}
	}
}

void FTransformComponentBridge::OnActorComponentTransformChanged(USceneComponent* InSceneComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport)
{
	BRIDGE_GUARD(FName("Transform"))

	if (TransformComponent.IsValid() && SceneComponent.IsValid())
	{
		FTransform NewTransform = SceneComponent->GetComponentTransform();
		NewTransform.AddToTranslation(TransformOffset);
		if (!TransformComponent->GetGlobalFTransform().Equals(NewTransform, CVar_EqualityTolerance_ActorToEntity))
		{
			TransformComponent->SetGlobalFTransform(NewTransform);
		}
	}
}

void FTransformComponentBridge::OnCapsuleSizeChanged(UCapsuleComponent& CapsuleComponent)
{
	RefreshTransformOffset();

	// A resize doesn't move the component, so push the new offset now rather than on the next transform update.
	OnActorComponentTransformChanged(&CapsuleComponent);
}

void FTransformComponentBridge::RefreshTransformOffset()
{
	TransformOffset = FVector::ZeroVector;

	USceneComponent* LocalSceneComponent = SceneComponent.Get();
	AActor* Actor = LocalSceneComponent ? LocalSceneComponent->GetOwner() : nullptr;
	if (!Actor)
	{
		return;
	}

	if (FindTransformOrigin() != Etransform_bridge_origin::Ground)
	{
		return;
	}

	// Read the capsule rather than AActor::GetSimpleCollisionHalfHeight(), which needs the actor's
	// components to be registered and returns 0 while the interop is set up during pre-spawn.
	double HalfHeight = 0.0;
	if (const UCapsuleComponent* CapsuleComponent = Cast<UCapsuleComponent>(LocalSceneComponent))
	{
		HalfHeight = CapsuleComponent->GetScaledCapsuleHalfHeight();
	}
	else
	{
		HalfHeight = Actor->GetSimpleCollisionHalfHeight();
	}

	TransformOffset = FVector(0.0, 0.0, -HalfHeight);
}

Etransform_bridge_origin FTransformComponentBridge::FindTransformOrigin() const
{
	TOptional<Etransform_bridge_origin> Origin;

	verse::transform_component* LocalTransformComponent = TransformComponent.Get();
	if (verse::entity* OwnerEntity = LocalTransformComponent ? LocalTransformComponent->GetEntity() : nullptr)
	{
		// The first of the entity's own components to pick an origin wins.
		FForEachEntityComponentHelper::ForEachComponent(OwnerEntity, [&Origin](verse::component* Component)
		{
			if (!Component->GetClass()->ImplementsInterface(verse::transform_bridge_offset_interface::StaticClass()))
			{
				return true;
			}

			TIfNoRuntimeError<TOptional<Etransform_bridge_origin>> FoundOrigin = TInterfaceInstance<verse::transform_bridge_offset_interface>(Component)->GetTransformOrigin(verse::FExecutionContext::GetActiveContext());

			if (FoundOrigin.IsSet() && FoundOrigin.GetValue().IsSet())
			{
				Origin = FoundOrigin.GetValue().GetValue();
				return false;
			}

			return true;
		});

		// Prefabs can supply a default origin without overriding an explicit component choice.
		if (!Origin.IsSet() && OwnerEntity->GetClass()->ImplementsInterface(verse::transform_bridge_offset_interface::StaticClass()))
		{
			TIfNoRuntimeError<TOptional<Etransform_bridge_origin>> EntityOrigin = TInterfaceInstance<verse::transform_bridge_offset_interface>(OwnerEntity)->GetTransformOrigin(verse::FExecutionContext::GetActiveContext());
			if (EntityOrigin.IsSet())
			{
				Origin = EntityOrigin.GetValue();
			}
		}
	}

	if (Origin.IsSet())
	{
		return *Origin;
	}

	return Etransform_bridge_origin::Center;
}
