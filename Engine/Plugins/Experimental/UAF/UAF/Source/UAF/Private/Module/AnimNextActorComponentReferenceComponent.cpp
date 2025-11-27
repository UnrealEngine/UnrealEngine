// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/AnimNextActorComponentReferenceComponent.h"

#include "Component/AnimNextComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFWeakSystemReference.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNextActorComponentReferenceComponent)

void FAnimNextActorComponentReferenceComponent::OnInitializeHelper(UScriptStruct* InScriptStruct)
{
	check(InScriptStruct->IsChildOf(FAnimNextActorComponentReferenceComponent::StaticStruct()));

	FAnimNextModuleInstance* ModuleInstance = GetModuleInstancePtr();
	if (ModuleInstance == nullptr)
	{
		UE_LOG(LogAnimation, Warning, TEXT("FAnimNextActorComponentReferenceComponent: Could not retrieve component reference of type [%s] - Module Instance is not valid."), *GetNameSafe(ComponentType));
		return;
	}

	UAnimNextComponent* AnimNextComponent = Cast<UAnimNextComponent>(ModuleInstance->GetObject());

	FAnimNextModuleInstance::RunTaskOnGameThread(
		[Reference = ModuleInstance->GetReference(), WeakAnimNextComponent = TWeakObjectPtr<UAnimNextComponent>(AnimNextComponent), ComponentType = ComponentType, InScriptStruct]()
		{
			UAnimNextComponent* PinnedAnimNextComponent = WeakAnimNextComponent.Get();
			if(PinnedAnimNextComponent == nullptr)
			{
				UE_LOG(LogAnimation, Warning, TEXT("FAnimNextActorComponentReferenceComponent: Could not retrieve component reference of type [%s] - UAF Component is not valid."), *GetNameSafe(ComponentType));
				return;
			}

			AActor* Owner = PinnedAnimNextComponent->GetOwner();
			if(Owner == nullptr)
			{
				UE_LOG(LogAnimation, Warning, TEXT("FAnimNextActorComponentReferenceComponent: Could not retrieve component reference of type [%s] - Owner of UAF Component is not valid."), *GetNameSafe(ComponentType));
				return;
			}

			UActorComponent* FoundComponent = Owner->FindComponentByClass(ComponentType);
			Reference.QueueTask(NAME_None, [FoundComponent, InScriptStruct](const UE::UAF::FModuleTaskContext& InContext)
			{
				InContext.TryAccessComponent(InScriptStruct, [FoundComponent](FUAFAssetInstanceComponent& InComponent)
				{
					static_cast<FAnimNextActorComponentReferenceComponent&>(InComponent).Component = FoundComponent;
				});
			});
		});
}
