// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedComponent.h"
#include "PCGCommon.h"
#include "PCGCrc.h"
#include "Elements/PCGSplineMeshParams.h"
#include "Engine/SplineMeshComponentDescriptor.h"

#include "PCGManagedSplineMeshComponent.generated.h"

#define UE_API PCG_API

class USplineMeshComponent;

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedSplineMeshComponent : public UPCGManagedComponent
{
	GENERATED_BODY()

public:
	//~Begin UObject interface
	UE_API virtual void PostLoad() override;
	//~End UObject interface

	//~Begin UPCGManagedComponents interface
	UE_API virtual void ForgetComponent() override;
	virtual void ResetComponent() override { /* Does nothing, but implementation is required to support reuse. */ }
	virtual bool SupportsComponentReset() const override { return true; }
	//~End UPCGManagedComponents interface

	UE_API USplineMeshComponent* GetComponent() const;
	UE_API void SetComponent(USplineMeshComponent* InComponent);

	void SetDescriptor(const FSplineMeshComponentDescriptor& InDescriptor) { Descriptor = InDescriptor; }
	const FSplineMeshComponentDescriptor& GetDescriptor() const { return Descriptor; }

	void SetSplineMeshParams(const FPCGSplineMeshParams& InSplineMeshParams) { SplineMeshParams = InSplineMeshParams; }
	const FPCGSplineMeshParams& GetSplineMeshParams() const { return SplineMeshParams; }

	FPCGCrc GetSettingsCrc() const { return SettingsCrc; }
	void SetSettingsCrc(const FPCGCrc& InSettingsCrc) { SettingsCrc = InSettingsCrc; }

	UE_DEPRECATED(5.6, "Use GetSettingsCrc instead")
	uint64 GetSettingsUID() const { return -1; }

	UE_DEPRECATED(5.6, "Use SetSettingsCrc instead")
	void SetSettingsUID(uint64 InSettingsUID) { }

protected:
	UPROPERTY()
	FSplineMeshComponentDescriptor Descriptor;

	UPROPERTY()
	FPCGSplineMeshParams SplineMeshParams;

	UPROPERTY()
	FPCGCrc SettingsCrc;
	
private:
	USplineMeshComponent* CacheAndGetComponent() const;
	
	UPROPERTY(Transient)
	mutable TWeakObjectPtr<USplineMeshComponent> CachedGeneratedComponent;

	mutable PCG::FSharedLock CachedLock;
};

#undef UE_API
