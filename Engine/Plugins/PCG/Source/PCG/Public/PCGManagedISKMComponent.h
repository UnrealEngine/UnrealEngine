// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGManagedComponent.h"
#include "Animation/AnimBank.h"

#include "PCGManagedISKMComponent.generated.h"

class UInstancedSkinnedMeshComponent;

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedISKMComponent : public UPCGManagedInstancedMeshComponent
{
	GENERATED_BODY()

public:
	//~Begin UObject interface
	PCG_API virtual void PostLoad() override;
	//~End UObject interface

	//~Begin UPCGManagedResource interface
	PCG_API virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	//~End UPCGManagedResource interface

	//~Begin UPCGManagedComponents interface
	PCG_API virtual void ResetComponent() override;
	virtual bool SupportsComponentReset() const override{ return true; }
	PCG_API virtual void MarkAsUsed() override;
	PCG_API virtual void MarkAsReused() override;
	//~End UPCGManagedComponents interface

	PCG_API UInstancedSkinnedMeshComponent* GetComponent() const;
	PCG_API void SetComponent(UInstancedSkinnedMeshComponent* InComponent);

	PCG_API void SetDescriptor(const FSkinnedMeshComponentDescriptor& InDescriptor);
	const FSkinnedMeshComponentDescriptor& GetDescriptor() const { return Descriptor; }

	PCG_API void SetRootLocation(const FVector& InRootLocation);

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
