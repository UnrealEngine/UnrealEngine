// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGAnimBankMeshDescriptor.h"
#include "Components/AnimBankMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGAnimBankMeshDescriptor)

FPCGSoftAnimBankMeshComponentDescriptor::FPCGSoftAnimBankMeshComponentDescriptor()
: FSoftAnimBankMeshComponentDescriptor()
{
	// Override defaults from base class
	ComponentClass = UAnimBankMeshComponent::StaticClass();
	Mobility = EComponentMobility::Static;
	// GW-TODO: bGenerateOverlapEvents = 0;
	// GW-TODO: BodyInstance.SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
}

FPCGSoftAnimBankMeshComponentDescriptor::FPCGSoftAnimBankMeshComponentDescriptor(const FAnimBankMeshComponentDescriptor& Other)
	: Super(Other)
{}

void FPCGSoftAnimBankMeshComponentDescriptor::InitFrom(const UAnimBankMeshComponent* Component, bool bInitBodyInstance)
{
	ComponentTags = Component->ComponentTags;
	Super::InitFrom(Component, bInitBodyInstance);
}

void FPCGSoftAnimBankMeshComponentDescriptor::InitComponent(UAnimBankMeshComponent* ABMComponent) const
{
	ABMComponent->ComponentTags = ComponentTags;
	Super::InitComponent(ABMComponent);
}

int32 FPCGSoftAnimBankMeshComponentDescriptor::GetOrAddBankIndex(const FSoftAnimBankItem& BankItem)
{
	int32 BankIndex = INDEX_NONE;

	for (int32 ExistingBankIndex = 0; ExistingBankIndex < BankItems.Num(); ++ExistingBankIndex)
	{
		if (BankItems[ExistingBankIndex] == BankItem)
		{
			BankIndex = ExistingBankIndex;
			break;
		}
	}

	if (BankIndex == INDEX_NONE)
	{
		BankIndex = BankItems.Num();
		BankItems.Emplace(BankItem);
	}

	return BankIndex;
}
