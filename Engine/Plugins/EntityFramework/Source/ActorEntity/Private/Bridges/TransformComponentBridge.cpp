// Copyright Epic Games, Inc. All Rights Reserved.

#include "TransformComponentBridge.h"
#include "ActorEntitySubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Entity.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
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

static bool CVar_PreservePendingEntityWrites = true;
static FAutoConsoleVariableRef CVarPreservePendingEntityWrites(TEXT("ActorEntity.TransformBridge.PreservePendingEntityWrites"), CVar_PreservePendingEntityWrites,
	TEXT("Where the entity->actor push is bound (authority by default), actor movement doesn't overwrite an entity transform write the push hasn't applied yet, ")
	TEXT("and a push that moves an externally driven transform farther than its velocity and bounds explain lands as a teleport."),
	ECVF_Default);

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
			SyncedEntitySignalSerial = GetEntitySignalSerial();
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
		// Read before the push, so an entity write made by something reacting to the actor's move still counts as pending.
		SyncedEntitySignalSerial = GetEntitySignalSerial();

		FTransform NewTransform = TransformComponent->GetGlobalFTransform();
		NewTransform.AddToTranslation(-TransformOffset);
		if (!SceneComponent->GetComponentTransform().Equals(NewTransform, CVar_EqualityTolerance_EntityToActor))
		{
			// A jump farther than the component's own movement can carry it in a frame is applied as a teleport.
			AActor* Actor = SceneComponent->GetOwner();
			const UWorld* World = SceneComponent->GetWorld();
			const bool bCanTeleport = CVar_PreservePendingEntityWrites && Actor && World && !TransformComponent->AllowsPredictsWrites();
			const double ExplainedDistance = bCanTeleport ? SceneComponent->GetComponentVelocity().Size() * World->GetDeltaSeconds() + SceneComponent->Bounds.SphereRadius : 0.0;
			if (bCanTeleport && FVector::Distance(SceneComponent->GetComponentLocation(), NewTransform.GetLocation()) > ExplainedDistance)
			{
				SceneComponent->SetWorldTransform(NewTransform, false, nullptr, ETeleportType::TeleportPhysics);
				Actor->TeleportSucceeded(false);

				// Turn a teleported pawn's view to its new rotation. ClientSetRotation must only be sent from the authority.
				const APawn* Pawn = Cast<APawn>(Actor);
				AController* Controller = Pawn ? Pawn->GetController() : nullptr;
				if (Controller && Controller->GetLocalRole() == ROLE_Authority && Actor->GetRootComponent() == SceneComponent)
				{
					Controller->ClientSetRotation(NewTransform.Rotator());
				}
			}
			else
			{
				SceneComponent->SetWorldTransform(NewTransform);
			}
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
			// The entity write wins, and the push it signaled applies it to the actor.
			if (CVar_PreservePendingEntityWrites && HasPendingEntityWrite())
			{
				return;
			}

			TransformComponent->SetGlobalFTransform(NewTransform);
		}

		if (UpdateTransformConnector.IsConnected())
		{
			SyncedEntitySignalSerial = GetEntitySignalSerial();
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

	if (FindTransformOrigin(*Actor) != Etransform_bridge_origin::Ground)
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

bool FTransformComponentBridge::HasPendingEntityWrite() const
{
	return UpdateTransformConnector.IsConnected() && GetEntitySignalSerial() != SyncedEntitySignalSerial;
}

uint64 FTransformComponentBridge::GetEntitySignalSerial() const
{
	return FExecutionManager::Get().GetSignalSerial(TransformComponent->GetTransformChangedConnector());
}

Etransform_bridge_origin FTransformComponentBridge::FindTransformOrigin(const AActor& Actor) const
{
	verse::transform_component* LocalTransformComponent = TransformComponent.Get();
	if (verse::entity* OwnerEntity = LocalTransformComponent ? LocalTransformComponent->GetEntity() : nullptr)
	{
		// Prefabs can supply a default origin without overriding an explicit component choice.
		if (OwnerEntity->GetClass()->ImplementsInterface(verse::transform_bridge_offset_interface::StaticClass()))
		{
			TIfNoRuntimeError<TOptional<Etransform_bridge_origin>> EntityOrigin = TInterfaceInstance<verse::transform_bridge_offset_interface>(OwnerEntity)->GetTransformOrigin(verse::FExecutionContext::GetActiveContext());
			if (EntityOrigin.IsSet())
			{
				TOptional<Etransform_bridge_origin> Origin = EntityOrigin.GetValue();
				if (Origin.IsSet())
				{
					return *Origin;
				}
			}
		}
	}

	if (const UActorEntitySubsystem* ActorEntitySubsystem = UActorEntitySubsystem::Get(&Actor))
	{
		return ActorEntitySubsystem->GetDefaultTransformOrigin(&Actor);
	}

	return Etransform_bridge_origin::Center;
}
