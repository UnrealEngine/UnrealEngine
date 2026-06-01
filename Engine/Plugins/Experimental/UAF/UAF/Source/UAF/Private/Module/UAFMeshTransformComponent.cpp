// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/UAFMeshTransformComponent.h"

#include "Component/AnimNextComponent.h"
#include "Components/SceneComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "RigVMCore/RigVMWorldTransformDataSource.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFMeshTransformComponent)

void FUAFMeshTransformComponent::SetMeshTransform(const FTransform& InMeshTransform)
{
	MeshTransform = InMeshTransform;
	if (WorldTransformDataSource)
	{
		WorldTransformDataSource->SetWorldTransform(MeshTransform);
	}
}

URigVMWorldTransformDataSource* FUAFMeshTransformComponent::GetWorldTransformDataSource()
{
	if (WorldTransformDataSource == nullptr)
	{
		UObject* HostObject = GetModuleInstance().GetObject();
		UObject* Outer = HostObject ? HostObject : (UObject*)GetTransientPackage();
		WorldTransformDataSource = NewObject<URigVMWorldTransformDataSource>(Outer);
		WorldTransformDataSource->SetWorldTransform(MeshTransform);
	}
	return WorldTransformDataSource;
}

void FUAFMeshTransformComponent::BindToMeshComponent(USceneComponent* InMeshComponent)
{
	if (USceneComponent* Previous = BoundMeshComponent.Get())
	{
		if (TransformUpdatedHandle.IsValid())
		{
			Previous->TransformUpdated.Remove(TransformUpdatedHandle);
		}
	}
	TransformUpdatedHandle.Reset();
	BoundMeshComponent = InMeshComponent;

	if (InMeshComponent == nullptr)
	{
		return;
	}

	SetMeshTransform(InMeshComponent->GetComponentToWorld());

	// Anchor the delegate to the UUAFComponent so its lifetime guards us; look up the module
	// component by type inside the task to avoid capturing a raw `this` that could dangle.
	UUAFComponent* AnimNextComponent = Cast<UUAFComponent>(GetModuleInstance().GetObject());
	if (AnimNextComponent == nullptr)
	{
		return;
	}

	TransformUpdatedHandle = InMeshComponent->TransformUpdated.AddWeakLambda(InMeshComponent,
		[WeakAnimNextComponent = TWeakObjectPtr<UUAFComponent>(AnimNextComponent)](USceneComponent* UpdatedComponent, EUpdateTransformFlags, ETeleportType)
		{
			UUAFComponent* Component = WeakAnimNextComponent.Get();
			if (Component == nullptr || UpdatedComponent == nullptr)
			{
				return;
			}

			const FTransform Transform = UpdatedComponent->GetComponentToWorld();
			Component->QueueTask(NAME_None, [Transform](const UE::UAF::FModuleTaskContext& InContext)
			{
				FAnimNextModuleInstance* ModuleInstance = InContext.GetModuleInstance();
				if (ModuleInstance == nullptr)
				{
					return;
				}
				if (FUAFMeshTransformComponent* MeshTransformComponent = ModuleInstance->TryGetComponent<FUAFMeshTransformComponent>())
				{
					MeshTransformComponent->SetMeshTransform(Transform);
				}
			});
		});
}
