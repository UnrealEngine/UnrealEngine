// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedComponent.h"
#include "Animation/AnimBank.h"

#include "PCGManagedISKMComponent.generated.h"

#define UE_API PCG_API

class UInstancedSkinnedMeshComponent;

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedISKMComponent : public UPCGManagedInstancedMeshComponent
{
	GENERATED_BODY()

public:
	//~Begin UObject interface
	UE_API virtual void PostLoad() override;
	//~End UObject interface

	//~Begin UPCGManagedResource interface
	UE_API virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	//~End UPCGManagedResource interface

	//~Begin UPCGManagedComponents interface
	UE_API virtual void ResetComponent() override;
	virtual bool SupportsComponentReset() const override{ return true; }
	UE_API virtual void MarkAsUsed() override;
	UE_API virtual void MarkAsReused() override;
	//~End UPCGManagedComponents interface

	UE_API UInstancedSkinnedMeshComponent* GetComponent() const;
	UE_API void SetComponent(UInstancedSkinnedMeshComponent* InComponent);

	UE_API void SetDescriptor(const FSkinnedMeshComponentDescriptor& InDescriptor);
	const FSkinnedMeshComponentDescriptor& GetDescriptor() const { return Descriptor; }

	UE_API void SetRootLocation(const FVector& InRootLocation);

protected:
	UPROPERTY()
	bool bHasDescriptor = false;

	UPROPERTY()
	FSkinnedMeshComponentDescriptor Descriptor;

	UPROPERTY()
	bool bHasRootLocation = false;

	UPROPERTY()
	FVector RootLocation = FVector::ZeroVector;
};

#undef UE_API
