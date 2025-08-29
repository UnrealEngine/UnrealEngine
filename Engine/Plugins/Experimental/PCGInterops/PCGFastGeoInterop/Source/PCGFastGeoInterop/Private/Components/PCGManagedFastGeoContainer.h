// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedResource.h"

#include "FastGeoContainer.h"

#include "PCGManagedFastGeoContainer.generated.h"

UCLASS()
class UPCGManagedFastGeoContainer : public UPCGManagedResource
{
	GENERATED_BODY()

public:
	//~Begin UPCGManagedResource interface
	virtual bool Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	virtual bool ReleaseOnTeardown() const override { return true; }
	//~End UPCGManagedResource interface

	UPROPERTY(Transient)
	TObjectPtr<UFastGeoContainer> FastGeo;
};
