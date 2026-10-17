// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedComponent.h"
#include "ISMPartition/ISMComponentDescriptor.h"

#include "PCGManagedISMComponent.generated.h"

#define UE_API PCG_API

class UInstancedStaticMeshComponent;

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedISMComponent : public UPCGManagedInstancedMeshComponent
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

	UE_API UInstancedStaticMeshComponent* GetComponent() const;
	UE_API void SetComponent(UInstancedStaticMeshComponent* InComponent);

	UE_API void SetDescriptor(const FISMComponentDescriptor& InDescriptor);
	const FISMComponentDescriptor& GetDescriptor() const { return Descriptor; }

	UE_API void SetRootLocation(const FVector& InRootLocation);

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

#undef UE_API
