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
	bool IsBlueprintActorWithLogic(AActor* InActor) const;
	bool CanTransformActor(AActor* InActor) const;
	bool CanRemoveActor(AActor* InActor, TSet<UActorComponent*>& InIgnoredComponents) const;
#endif

#if WITH_EDITORONLY_DATA
	/** Allowed actor classes (recursive) to convert to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<AActor>> AllowedActorClasses;

	/** Allowed actor classes (exact) to convert to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<AActor>> AllowedExactActorClasses;

	/** Allowed component classes (recursive) to convert to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<UActorComponent>> AllowedComponentClasses;

	/** Allowed component classes (exact) to convert to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<UActorComponent>> AllowedExactComponentClasses;

	/** Disallowed actor classes (recursive) to convert to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<AActor>> DisallowedActorClasses;

	/** Disallowed actor classes (exact) to convert to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<AActor>> DisallowedExactActorClasses;

	/** Disallowed component classes (recursive) to convert to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<UActorComponent>> DisallowedComponentClasses;

	/** Disallowed component classes (exact) to convert to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<UActorComponent>> DisallowedExactComponentClasses;

	/** Component classes (recursive) to ignore when deciding to destroy a converted actor to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<UActorComponent>> IgnoredRemainingComponentClasses;

	/** Component classes (exact) to ignore when deciding to destroy a converted actor to FastGeo */
	UPROPERTY(EditAnywhere, Category = FastGeo)
	TArray<TSubclassOf<UActorComponent>> IgnoredRemainingExactComponentClasses;
#endif
};