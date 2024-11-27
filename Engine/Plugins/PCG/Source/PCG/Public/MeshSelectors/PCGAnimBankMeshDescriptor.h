// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/CollisionProfile.h"
#include "Engine/DataTable.h"
#include "Animation/AnimBank.h"

#include "PCGAnimBankMeshDescriptor.generated.h"

USTRUCT()
struct FPCGAnimBankDataRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=AnimBank)
	TObjectPtr<USkeletalMesh> Mesh = nullptr;

	UPROPERTY(EditAnywhere, Category=AnimBank)
	TObjectPtr<UAnimBank> Bank = nullptr;

	UPROPERTY(EditAnywhere, Category=AnimBank)
	uint32 SequenceIndex = 0;
};

/** Convenience PCG-side component descriptor so we can adjust defaults to the most common use cases. */
// Implementation note: the tags don't really need to contribute to the hash, so we will retain the base class !=, == and ComputeHash implementations
USTRUCT()
struct FPCGSoftAnimBankMeshComponentDescriptor : public FSoftAnimBankMeshComponentDescriptor
{
	GENERATED_BODY()

	PCG_API FPCGSoftAnimBankMeshComponentDescriptor();
	PCG_API explicit FPCGSoftAnimBankMeshComponentDescriptor(const FAnimBankMeshComponentDescriptor& Other);
	PCG_API virtual void InitFrom(const UAnimBankMeshComponent* Component, bool bInitBodyInstance = true) override;
	PCG_API virtual void InitComponent(UAnimBankMeshComponent* Component) const override;

	PCG_API int32 GetOrAddBankIndex(const FSoftAnimBankItem& BankItem);

public:
	UPROPERTY(EditAnywhere, Category="Component Settings|Tags", meta = (DisplayAfter = "ComponentClass"))
	TArray<FName> ComponentTags;
};
