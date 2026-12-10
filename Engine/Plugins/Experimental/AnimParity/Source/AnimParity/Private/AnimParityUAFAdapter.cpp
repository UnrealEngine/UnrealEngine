// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityUAFAdapter.h"

#include "AnimParityLog.h"
#include "Component/AnimNextComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/EngineTypes.h"
#include "Misc/AssertionMacros.h"
#include "GameFramework/Actor.h"
#include "Module/UAFSystemAssetData.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimParityUAFAdapter)

namespace
{
	// These write UUAFComponent properties through reflection. The ensures catch a rename at the first comparison.

	FComponentReference* FindUAFOutputReference(UUAFComponent& InComponent)
	{
		static const FName OutputComponentName("OutputComponent");

		const FStructProperty* const OutputProperty = FindFProperty<FStructProperty>(UUAFComponent::StaticClass(), OutputComponentName);
		const bool bFoundProperty = OutputProperty && OutputProperty->Struct == FComponentReference::StaticStruct();
		return ensureMsgf(bFoundProperty, TEXT("UUAFComponent output reference property was not found."))
			? OutputProperty->ContainerPtrToValuePtr<FComponentReference>(&InComponent)
			: nullptr;
	}

	// The running system writes to the cached pointer. The reference is read when the component registers again.
	bool SetUAFOutput(UUAFComponent& InComponent, USkeletalMeshComponent* InMesh, const FComponentReference& InReference)
	{
		static const FName CachedMeshName("CachedSkeletalMeshComponent");

		const FObjectPropertyBase* const CachedMeshProperty = FindFProperty<FObjectPropertyBase>(UUAFComponent::StaticClass(), CachedMeshName);
		FComponentReference* const OutputReference = FindUAFOutputReference(InComponent);
		if (!ensureMsgf(CachedMeshProperty && OutputReference, TEXT("UUAFComponent output mesh properties were not found.")))
		{
			return false;
		}

		*OutputReference = InReference;
		CachedMeshProperty->SetObjectPropertyValue_InContainer(&InComponent, InMesh);
		return true;
	}

	bool SetUAFOutputMesh(UUAFComponent& InComponent, USkeletalMeshComponent* InMesh)
	{
		FComponentReference Reference;
		Reference.OverrideComponent = InMesh;
		return SetUAFOutput(InComponent, InMesh, Reference);
	}

	bool SetUAFSystem(UUAFComponent& InComponent, const UUAFSystem* InSystem)
	{
		static const FName AssetDataName("AssetData");

		const FStructProperty* const AssetDataProperty = FindFProperty<FStructProperty>(UUAFComponent::StaticClass(), AssetDataName);
		const bool bFoundProperty = AssetDataProperty && AssetDataProperty->Struct == FInstancedStruct::StaticStruct();
		if (!ensureMsgf(bFoundProperty, TEXT("UUAFComponent asset data property was not found.")))
		{
			return false;
		}

		AssetDataProperty->ContainerPtrToValuePtr<TInstancedStruct<FUAFSystemFactoryAsset>>(&InComponent)->InitializeAs<FUAFSystemFactoryAsset_System>(InSystem);
		return true;
	}
}

bool UAnimParityUAFAdapter::Setup(const FAnimParitySetupContext& InContext)
{
	if (InContext.Mesh == nullptr || InContext.OwnerMesh == nullptr)
	{
		return false;
	}

	Mesh = InContext.Mesh;
	if (InContext.Mesh->bEnableAnimation)
	{
		bDisabledMeshAnimation = true;
		InContext.Mesh->SetEnableAnimation(false);
	}

	return bUseOwnerComponents ? TakeOverOwnerComponents(InContext) : CreateComponent(InContext);
}

bool UAnimParityUAFAdapter::TakeOverOwnerComponents(const FAnimParitySetupContext& InContext)
{
	AActor* const Owner = InContext.OwnerMesh->GetOwner();
	TInlineComponentArray<UUAFComponent*> OwnerComponents(Owner);
	for (UUAFComponent* const Component : OwnerComponents)
	{
		// An inactive component keeps its output reference and stays idle.
		USkeletalMeshComponent* const OutputMesh = Component->GetOutputSkeletalMeshComponent();
		if (!Component->IsActive() || OutputMesh != InContext.OwnerMesh)
		{
			continue;
		}

		if (InContext.Role == EAnimParityMeshRole::Shadow)
		{
			const FComponentReference* const PreviousReference = FindUAFOutputReference(*Component);
			if (PreviousReference == nullptr)
			{
				return false;
			}
			const FComponentReference SavedReference = *PreviousReference;
			if (!SetUAFOutputMesh(*Component, InContext.Mesh))
			{
				return false;
			}
			RetargetedComponents.Add({ Component, OutputMesh, SavedReference });
		}
		else
		{
			RetargetedComponents.Add({ Component, nullptr, FComponentReference() });
		}
	}

	if (RetargetedComponents.IsEmpty())
	{
		UE_LOGF(LogAnimParity, Warning, "%ls found no UAF component animating %ls.", *GetPathName(), *InContext.OwnerMesh->GetPathName());
		return false;
	}

	return true;
}

bool UAnimParityUAFAdapter::CreateComponent(const FAnimParitySetupContext& InContext)
{
	if (System == nullptr)
	{
		UE_LOGF(LogAnimParity, Warning, "%ls needs a System to create a UAF component.", *GetPathName());
		return false;
	}

	AActor* const Owner = InContext.OwnerMesh->GetOwner();
	static const FName ComponentBaseName("AnimParityUAF");
	const FName ComponentName = MakeUniqueObjectName(Owner, UUAFComponent::StaticClass(), ComponentBaseName);
	UUAFComponent* const Component = NewObject<UUAFComponent>(Owner, ComponentName);
	if (!SetUAFSystem(*Component, System))
	{
		return false;
	}

	// Registering against the owner mesh gives the component the tick dependencies of a UAF component that animates
	// the character, such as waiting for character movement. The output then moves to the adapter's mesh.
	if (!SetUAFOutputMesh(*Component, InContext.OwnerMesh))
	{
		return false;
	}
	Component->RegisterComponent();
	CreatedComponent = Component;

	return SetUAFOutputMesh(*Component, InContext.Mesh);
}

void UAnimParityUAFAdapter::Teardown()
{
	for (const FRetargetedComponent& Retargeted : RetargetedComponents)
	{
		UUAFComponent* const Component = Retargeted.Component.Get();
		USkeletalMeshComponent* const PreviousMesh = Retargeted.PreviousMesh.Get();
		if (Component && PreviousMesh)
		{
			SetUAFOutput(*Component, PreviousMesh, Retargeted.PreviousOutputReference);
		}
	}
	RetargetedComponents.Reset();

	if (CreatedComponent)
	{
		CreatedComponent->DestroyComponent();
		CreatedComponent = nullptr;
	}

	if (bDisabledMeshAnimation)
	{
		if (USkeletalMeshComponent* const TargetMesh = Mesh.Get())
		{
			TargetMesh->SetEnableAnimation(true);
		}
		bDisabledMeshAnimation = false;
	}

	Mesh.Reset();
}

const UObject* UAnimParityUAFAdapter::GetInstance() const
{
	if (CreatedComponent)
	{
		return CreatedComponent;
	}
	return RetargetedComponents.IsEmpty() ? nullptr : RetargetedComponents[0].Component.Get();
}
