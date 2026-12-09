// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	virtual bool IsManagingAny(TConstArrayView<const UObject*> InObjects) const override;
	virtual void GetManagedMask(TConstArrayView<const UObject*> InObjects, TBitArray<>& InOutManaged) const override;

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