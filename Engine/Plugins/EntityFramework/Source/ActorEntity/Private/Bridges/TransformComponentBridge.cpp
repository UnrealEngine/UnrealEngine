// Copyright Epic Games, Inc. All Rights Reserved.

#include "TransformComponentBridge.h"
#include "Components/SceneComponent.h"
#include "Entity.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GameFramework/Actor.h"
#include "SpatialMath/Vector3.h"
#include "TransformBridgeOffsetInfo.h"
#include "TransformEntityComponent.h"

#include "SceneGraph.transform_bridge_offset_interface.gen.h"
#include "SceneGraph.transform_bridge_offset_interface.gen.ipp"
#include "SceneGraph.transform_bridge_offset_info.gen.ipp"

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

	verse::transform_component* LocalTransformComponent = TransformComponent.Get();
	if (!LocalTransformComponent)
	{
		return;
	}

	verse::entity* OwnerEntity = LocalTransformComponent->GetEntity();
	if (!OwnerEntity)
	{
		return;
	}

	// Ask each of the entity's own components, via transform_bridge_offset_interface, how far the entity
	// transform should sit from the actor transform. The first component to provide an offset wins.
	FForEachEntityComponentHelper::ForEachComponent(OwnerEntity, [this](verse::component* Component)
	{
		if (!Component->GetClass()->ImplementsInterface(verse::transform_bridge_offset_interface::StaticClass()))
		{
			return true;
		}
		
		verse::transform_bridge_offset_info Info;
		Info.Actor = SceneComponent->GetOwner();

		TOptional<FVVector3> FoundOffset;
		EVerseNativeCallResult CallResult = TInterfaceInstance<verse::transform_bridge_offset_interface>(Component)->GetTransformOffset(verse::FExecutionContext::GetActiveContext(), Info, FoundOffset);

		if (CallResult == EVerseNativeCallResult::Valid && FoundOffset.IsSet())
		{
			TransformOffset = VerseSpatialMath::ToFVector(*FoundOffset);
			return false;
		}

		return true;
	});
}
