// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGSkinnedMeshDescriptor.h"

#include "Helpers/PCGHelpers.h"

#include "Components/InstancedSkinnedMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSkinnedMeshDescriptor)

FPCGSoftSkinnedMeshComponentDescriptor::FPCGSoftSkinnedMeshComponentDescriptor()
: FSoftSkinnedMeshComponentDescriptor()
{
	// Override defaults from base class
	ComponentClass = UInstancedSkinnedMeshComponent::StaticClass();
	Mobility = EComponentMobility::Static;
	BodyInstance.SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	// TODO: bGenerateOverlapEvents = 0;
}

FPCGSoftSkinnedMeshComponentDescriptor::FPCGSoftSkinnedMeshComponentDescriptor(const FSkinnedMeshComponentDescriptor& Other)
	: Super(Other)
{}

void FPCGSoftSkinnedMeshComponentDescriptor::InitFrom(const UInstancedSkinnedMeshComponent* Component, bool bInitBodyInstance)
{
	ComponentTags = Component->ComponentTags;
	Super::InitFrom(Component, bInitBodyInstance);
}

void FPCGSoftSkinnedMeshComponentDescriptor::InitComponent(UInstancedSkinnedMeshComponent* ABMComponent) const
{
	ABMComponent->ComponentTags = ComponentTags;

	const TArray<FString> AdditionalTags = PCGHelpers::GetStringArrayFromCommaSeparatedList(AdditionalCommaSeparatedTags);
	for (const FString& AdditionalTag : AdditionalTags)
	{
		ABMComponent->ComponentTags.Emplace(AdditionalTag);
	}

	Super::InitComponent(ABMComponent);
}
