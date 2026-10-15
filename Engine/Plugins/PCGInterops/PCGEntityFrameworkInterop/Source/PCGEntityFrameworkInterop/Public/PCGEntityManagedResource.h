// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedResource.h"

#include "Entity.h"

#include "PCGEntityManagedResource.generated.h"

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedEntities : public UPCGManagedResource
{
	GENERATED_BODY()

public:
	//~Begin UPCGManagedResource interface
	virtual bool Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	virtual bool MoveResource(const FPCGMoveResourceParams& Params) override;
	virtual void MarkAsUsed() override;
	virtual bool IsManaging(const UObject* InObject) const override;

#if WITH_EDITOR
	virtual void ChangeTransientState(EPCGEditorDirtyMode NewEditingMode) override;
	virtual void MarkTransientOnLoad() override;
#endif
	//~End UPCGManagedResource interface

public:
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = GeneratedData)
	TArray<TSoftObjectPtr<UObject>> GeneratedEntities; // change to verse::entity when that's possible

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = GeneratedData)
	TSoftObjectPtr<UObject> RootEntity; // change to verse::entity when that's possible
};