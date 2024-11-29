// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LearningAgentsGym.h"
#include "LearningAgentsEntityInterface.generated.h"

/**
* Classes that implement the Entity Training Interface need to provide definitions for how to initialize an object for training and resetting the 
* object after a training episode ends.
*/
UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint), BlueprintType)
class ULearningAgentsEntityTrainingInterface : public UInterface
{
	GENERATED_BODY()
};

/** Completion modes for episodes. */
class LEARNINGAGENTSTRAINING_API ILearningAgentsEntityTrainingInterface
{
	GENERATED_BODY()

public:
	/** Initialize an entity at the start of training. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents")
	virtual	void InitializeEntity(ALearningAgentsGymBase* InGym) = 0;

	/** Resets an entity for a new training episode. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents")
	virtual void ResetEntity(ALearningAgentsGymBase* InGym) = 0;

	/** Resets an entity for a new training episode. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents")
	virtual ALearningAgentsGymBase* GetGym() const = 0;
};

/**
* Classes that implement the Entity Interface need to provide definitions for enabling and disabling an entity during training.
*
* If using the LearningAgentsGym, this interface should be implemented by any actor that is spawned during training.
*/
UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint), BlueprintType)
class ULearningAgentsEntityInterface : public ULearningAgentsEntityTrainingInterface
{
	GENERATED_BODY()
};

class LEARNINGAGENTSTRAINING_API ILearningAgentsEntityInterface: public ILearningAgentsEntityTrainingInterface
{
	GENERATED_BODY()

public:
	/** Enables an entity to be used for training. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents")
	virtual void Enable() = 0;

	/** Disables an entity used for training. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents")
	virtual void Disable() = 0;

	/** Checks whether an entity is eligible to be used for training. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents")
	virtual bool IsEnabled() const = 0;
};
