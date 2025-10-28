// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_GetActorTransform.h"

#include "Component/AnimNextComponent.h"
#include "Module/AnimNextModuleInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_GetActorTransform)

void FAnimNextActorTransformComponent::OnBindToInstance()
{
	FUAFAssetInstance& AssetInstance = GetAssetInstance();
	if (AssetInstance.GetRootInstance() == nullptr)
	{
		return;
	}

	UAnimNextComponent* AnimNextComponent = Cast<UAnimNextComponent>(AssetInstance.GetRootInstance()->GetObject());

	FAnimNextModuleInstance::RunTaskOnGameThread(
		[this, WeakAnimNextComponent = TWeakObjectPtr<UAnimNextComponent>(AnimNextComponent)]()
		{
			UAnimNextComponent* Component = WeakAnimNextComponent.Get();
			if(Component == nullptr)
			{
				return;
			}

			AActor* Owner = Component->GetOwner();
			if(Owner == nullptr)
			{
				return;
			}

			USceneComponent* SceneComponent = Owner->GetRootComponent();
			if(SceneComponent == nullptr)
			{
				return;
			}

			// Sync to current value
			// Note here we assume its safe to capture 'this' since the lifetime of this lambda should be tied to the existence of the module component
			// Components live until the system dies, so that implies that tasks queued on a system can access components on that system by raw ptr
			ActorTransform = Owner->GetActorTransform();

			SceneComponent->TransformUpdated.AddWeakLambda(Component, [Component](USceneComponent* UpdatedComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport)
			{
				AActor* UpdatedComponentOwner = UpdatedComponent->GetOwner();
				if(UpdatedComponentOwner == nullptr)
				{
					return;
				}

				Component->QueueTask(NAME_None, [Transform = UpdatedComponentOwner->GetActorTransform()](const UE::UAF::FModuleTaskContext& InContext)
				{
					FAnimNextModuleInstance* ModuleInstance = InContext.GetModuleInstance();
					if (FAnimNextActorTransformComponent* ActorTransformComponent = ModuleInstance->TryGetComponent<FAnimNextActorTransformComponent>())
					{
						ActorTransformComponent->ActorTransform = Transform;
					}
				});
			});
		});
}

FRigUnit_GetActorTransform_Execute()
{
	using namespace UE::UAF;
	const FUAFAssetContextData& AssetContextData = ExecuteContext.GetContextData<FUAFAssetContextData>();
	FUAFAssetInstance& AssetInstance = AssetContextData.GetInstance();
	if (AssetInstance.GetRootInstance() == nullptr)
        {
		return;
        }
	const FAnimNextActorTransformComponent& TransformComponent = AssetInstance.GetRootInstance()->GetComponent<FAnimNextActorTransformComponent>();
	Transform = TransformComponent.GetActorTransform();
}
