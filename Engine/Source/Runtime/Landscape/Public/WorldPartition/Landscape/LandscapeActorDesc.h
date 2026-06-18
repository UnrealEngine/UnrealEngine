// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR
#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "WorldPartition/ActorPartition/PartitionActorDesc.h"

/**
 * ActorDesc for LandscapeActors.
 */
class FLandscapeActorDesc : public FPartitionActorDesc
{
public:
	LANDSCAPE_API virtual void Init(const AActor* InActor) override;
	LANDSCAPE_API virtual bool Equals(const FWorldPartitionActorDesc* Other) const override;
	LANDSCAPE_API virtual const FGuid& GetSceneOutlinerParent() const override;

protected:
	virtual uint32 GetSizeOf() const override { return sizeof(FLandscapeActorDesc); }
	LANDSCAPE_API virtual void Serialize(FArchive& Ar) override;

private:
	FGuid LandscapeActorGuid;
};
#endif
