// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LearningAgentsLearningComponentInterface.h"
#include "LearningAgentsEntitiesManagerComponent.generated.h"

class ILearningAgentsEntityInterface;

/**
 * FEntityInfo holds spawn information of a single entity type.
 */
USTRUCT(BlueprintType)
struct FEntityInfo
{
	GENERATED_BODY()

	/** Specify the entity class to spawn. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "LearningAgents")
	TSubclassOf<AActor> EntityClass;

	/** Specify the Z offset to apply to spawn locations. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "LearningAgents")
	float EntitySpawnZOffset = 0.0f;

	/** The number of entities to spawn at the start of an episode. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "LearningAgents")
	int32 EpisodeStartEntitySpawnCount = 0;
};

/**
 * FSpawnedEntitiesInfo holds references to spawned entities.
 */
USTRUCT(BlueprintType)
struct FSpawnedEntitiesInfo
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "LearningAgents")
	FEntityInfo EntityInfo;

	UPROPERTY(VisibleAnywhere, Category = "LearningAgents")
	TArray<TScriptInterface<ILearningAgentsEntityInterface>> SpawnedEntities;
};

/**
 * ULearningAgentsEntitiesManagerComponent handles the spawn and reset of multiple entity types during training.
 */
UCLASS(ClassGroup=(LearningAgents), meta=(BlueprintSpawnableComponent))
class LEARNINGAGENTSTRAINING_API ULearningAgentsEntitiesManagerComponent : public UActorComponent, public ILearningAgentsLearningComponentInterface
{
	GENERATED_BODY()

public:
	/** Specify the entity types to spawn. */
	UPROPERTY(EditDefaultsOnly, Category = "LearningAgents")
	TArray<FEntityInfo> Entities;

	/** Initializes the entities that the component manages. */
	virtual void InitializeLearningComponent();

	/** Resets entities that the component manages. */
	virtual void ResetLearningComponent();

	/** Spawns a single pooled entity. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents")
	TScriptInterface<ILearningAgentsEntityInterface> SpawnEntity(const FEntityInfo& EntityInfo, const FTransform& Transform);

	/** Spawns multiple pooled entities. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents", meta = (ClampMin = "0", UIMin = "0"))
	TArray<TScriptInterface<ILearningAgentsEntityInterface>> SpawnEntities(const FEntityInfo& EntityInfo, int32 SpawnCount, bool bRandomizeTransformInGym = true, const FTransform& Transform = FTransform());

protected:
	virtual void BeginPlay() override;

private:
	UPROPERTY(VisibleAnywhere, Category = "LearningAgents")
	TMap<FName, FSpawnedEntitiesInfo> EntitiesPool;

	void ProjectTransform(FTransform& Transform) const;

	void RandomizeTransform(FTransform& OutTransform, float LocationZOffset) const;
	
	bool CheckEntityClasses() const;
};
