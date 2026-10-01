// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR
#include "CoreMinimal.h"
#include "Containers/Map.h"
#include "Grid/PCGGridDescriptor.h"
#include "UObject/ObjectMacros.h"
#include "WorldPartition/ActorPartition/PartitionActorDesc.h"

class FWorldPartitionActorDescInstance;

class FPCGPartitionActorDesc : public FPartitionActorDesc
{
public:
	FPCGPartitionActorDesc() = default;

	FPCGGridDescriptor GetGridDescriptor(const FWorldPartitionActorDescInstance* ActorDescInstance) const;
	FIntVector GetGridCoord() const;
protected:
	//~ Begin FWorldPartitionActorDesc interface
	virtual bool Equals(const FWorldPartitionActorDesc* Other) const override;
	virtual void TransferWorldData(const FWorldPartitionActorDesc* From) override;
	virtual void Init(const AActor* InActor) override;
	virtual uint32 GetSizeOf() const override { return sizeof(FPCGPartitionActorDesc); }
	virtual void Serialize(FArchive& Ar) override;
	//~ End FWorldPartitionActorDesc interface

private:
	friend class FPCGTrackingManager;

	FVector GridOffset = FVector::ZeroVector;
	bool bUse2DGrid = true;
	bool bRequiresUse2DGridFixup = false;
	bool bInvalid = false;
};
#endif