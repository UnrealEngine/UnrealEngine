// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGDefaultExecutionSource.h"
#include "PCGManagedResourceContainer.h"

#include "PCGDefaultActorExecutionSource.generated.h"

class FPCGDefaultActorExecutionState;

struct FPCGDefaultActorExecutionSourceParams : public FPCGDefaultExecutionSourceParams
{
	AActor* Actor = nullptr;
};

UCLASS(MinimalAPI)
class UPCGDefaultActorExecutionSource : public UPCGDefaultExecutionSource
{
	friend FPCGDefaultActorExecutionState;

	GENERATED_BODY()

public:
	PCG_API UPCGDefaultActorExecutionSource();
	PCG_API void Initialize(const FPCGDefaultActorExecutionSourceParams& InParams);
	PCG_API AActor* GetActor();
	PCG_API void SetActor(AActor* InActor);

private:
	TWeakObjectPtr<AActor> Actor = nullptr;
};

class FPCGDefaultActorExecutionState : public FPCGDefaultExecutionState
{
public:
	FPCGDefaultActorExecutionState() = default;
	explicit FPCGDefaultActorExecutionState(UPCGDefaultActorExecutionSource* InSource);

	PCG_API virtual FString GetDebugName() const override;
	PCG_API virtual UPCGData* GetSelfData() const override;
	PCG_API virtual FTransform GetTransform() const override;
	PCG_API virtual UObject* GetTarget() const override;
	PCG_API virtual UWorld* GetWorld() const override;
	PCG_API virtual bool HasAuthority() const override;
	PCG_API virtual FBox GetBounds() const override;
	PCG_API virtual FBox GetLocalSpaceBounds() const override;

	PCG_API virtual FPCGManagedResourceContainer* GetManagedResourceContainer() override { return &ManagedResourceContainer; }
	PCG_API virtual FTransactionallySafeCriticalSection* GetManagedResourceContainerLock() override { return &ManagedResourcesLock; }
	PCG_API virtual void ExecutePreGraph(FPCGContext* InContext) override;

protected:
	UPCGDefaultActorExecutionSource* GetTypedSource() const { return CastChecked<UPCGDefaultActorExecutionSource>(GetSource()); }

private:
	AActor* GetActor() const { return GetTypedSource()->GetActor(); }

	FPCGManagedResourceContainer ManagedResourceContainer;
	mutable FTransactionallySafeCriticalSection ManagedResourcesLock;
};