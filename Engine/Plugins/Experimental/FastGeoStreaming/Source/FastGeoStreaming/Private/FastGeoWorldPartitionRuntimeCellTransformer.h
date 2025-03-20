// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorldPartition/WorldPartitionRuntimeCellTransformer.h"
#include "Templates/SubclassOf.h"
#include "FastGeoWorldPartitionRuntimeCellTransformer.generated.h"

class UActorComponent;

UCLASS()
class UFastGeoWorldPartitionRuntimeCellTransformer : public UWorldPartitionRuntimeCellTransformer
{
	GENERATED_UCLASS_BODY()

#if WITH_EDITOR
public:
	virtual void Transform(ULevel* InLevel) override;

private:
	bool CanTransformActor(AActor* InActor) const;
	bool CanRemoveActor(AActor* InActor) const;
#endif

#if WITH_EDITORONLY_DATA
	/** Allowed classes (recursive) to convert to instances */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<AActor>> AllowedClasses;

	/** Disallowed classes (non-recursive) to convert to instances */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<AActor>> DisallowedClasses;

	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<UActorComponent>> IgnoredComponentClasses;
#endif
};