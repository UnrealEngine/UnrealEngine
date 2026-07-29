// Copyright Epic Games, Inc. All Rights Reserved.

#include "TransformComponentBridge.h"
#include "Components/SceneComponent.h"
#include "Entity.h"
#include "ExecutionManager.h"
#include "GameFramework/Actor.h"
#include "TransformEntityComponent.h"
#include "TransformOffsetEvent.h"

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

		AActor* Actor = SceneComponent->GetOwner();
		if (CVar_AllowEntityToActorOnClient || (Actor && Actor->HasAuthority()))
		{
			TWeakPtr<FTransformComponentBridge> LocalWeakThis(SharedThis(this));
			FUpdateDependencies Deps;
			Deps.RunAfter.Add(TransformComponent->GetTransformChangedConnector());
			UpdateTransformConnector = FExecutionManager::Get().RegisterFunction(TEXT("TransformBridgeComponent.UpdateTransformConnector"), [LocalWeakThis](float DT)
				{
					TSharedPtr<FTransformComponentBridge> LocalSharedThis = LocalWeakThis.Pin();
					if (LocalSharedThis.IsValid())
					{
						LocalSharedThis->OnEntityComponentTransformChanged();
					}
				}, Deps);
		}
	}
}

void FTransformComponentBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (SceneComponent.IsValid())
	{
		SceneComponent->TransformUpdated.RemoveAll(this);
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

void FTransformComponentBridge::RefreshTransformOffset()
{
	TransformOffset = FVector::ZeroVector;

	USceneComponent* LocalSceneComponent = SceneComponent.Get();
	verse::transform_component* LocalTransformComponent = TransformComponent.Get();
	if (!LocalSceneComponent || !LocalTransformComponent)
	{
		return;
	}

	verse::entity* OwnerEntity = LocalTransformComponent->GetEntity();
	if (!OwnerEntity)
	{
		return;
	}

	verse::transform_offset_event* OffsetEvent = NewObject<verse::transform_offset_event>(LocalSceneComponent);
	OffsetEvent->Entity = OwnerEntity;
	OffsetEvent->Actor = LocalSceneComponent->GetOwner();
	OwnerEntity->SendDown(OffsetEvent);

	TransformOffset = OffsetEvent->Offset;
}
