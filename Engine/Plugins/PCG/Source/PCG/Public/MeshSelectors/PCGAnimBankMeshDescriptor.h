// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/CollisionProfile.h"
#include "Animation/AnimBank.h"

#include "PCGAnimBankMeshDescriptor.generated.h"

/** Convenience PCG-side component descriptor so we can adjust defaults to the most common use cases. */
// Implementation note: the tags don't really need to contribute to the hash, so we will retain the base class !=, == and ComputeHash implementations
USTRUCT()
struct FPCGSoftAnimBankMeshComponentDescriptor : public FSoftAnimBankMeshComponentDescriptor
{
	GENERATED_BODY()

	PCG_API FPCGSoftAnimBankMeshComponentDescriptor();
	PCG_API explicit FPCGSoftAnimBankMeshComponentDescriptor(const FAnimBankMeshComponentDescriptor& Other);
	PCG_API virtual void InitFrom(const UAnimBankMeshComponent* Component, bool bInitBodyInstance = true) override;
	PCG_API virtual void InitComponent(UAnimBankMeshComponent* ISMComponent) const override;

public:
	UPROPERTY(EditAnywhere, Category="Component Settings|Tags", meta = (DisplayAfter = "ComponentClass"))
	TArray<FName> ComponentTags;
};
