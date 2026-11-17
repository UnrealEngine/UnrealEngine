// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedComponent.h"
#include "ISMPartition/ISMComponentDescriptor.h"

#include "PCGManagedISMComponent.generated.h"

class UInstancedStaticMeshComponent;

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedISMComponent : public UPCGManagedInstancedMeshComponent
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

	PCG_API UInstancedStaticMeshComponent* GetComponent() const;
	PCG_API void SetComponent(UInstancedStaticMeshComponent* InComponent);

	PCG_API void SetDescriptor(const FISMComponentDescriptor& InDescriptor);
	const FISMComponentDescriptor& GetDescriptor() const { return Descriptor; }

	PCG_API void SetRootLocation(const FVector& InRootLocation);

	UE_DEPRECATED(5.6, "Use GetSettingsCrc instead")
	uint64 GetSettingsUID() const { return -1; }
	
	UE_DEPRECATED(5.6, "Use SetSettingsCrc instead")
	void SetSettingsUID(uint64 InSettingsUID) { }

protected:
	UPROPERTY()
	bool bHasDescriptor = false;

	UPROPERTY()
	FISMComponentDescriptor Descriptor;

	UPROPERTY()
	bool bHasRootLocation = false;

	UPROPERTY()
	FVector RootLocation = FVector::ZeroVector;
};
