// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGManagedResource.h"

#include "InstancedActorsIndex.h"

#include "PCGInstancedActorsResource.generated.h"

UCLASS(MinimalAPI, BlueprintType)
class UPCGInstancedActorsManagedResource : public UPCGManagedResource
{
	GENERATED_BODY()

public:
	//~Begin UObject interface
	PCGINSTANCEDACTORSINTEROP_API virtual void PostEditImport() override;
	//~End UObject interface

	//~Begin UPCGManagedResource interface
	PCGINSTANCEDACTORSINTEROP_API virtual bool Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	PCGINSTANCEDACTORSINTEROP_API virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	PCGINSTANCEDACTORSINTEROP_API virtual bool MoveResource(const FPCGMoveResourceParams& Params) override;
	PCGINSTANCEDACTORSINTEROP_API virtual void MarkAsUsed() override;

#if WITH_EDITOR
	PCGINSTANCEDACTORSINTEROP_API virtual void ChangeTransientState(EPCGEditorDirtyMode NewEditingMode) override;
	PCGINSTANCEDACTORSINTEROP_API virtual void MarkTransientOnLoad() override;
#endif
	//~End UPCGManagedResource interface

public:
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = GeneratedData)
	TArray<FInstancedActorsInstanceHandle> Handles;
};
