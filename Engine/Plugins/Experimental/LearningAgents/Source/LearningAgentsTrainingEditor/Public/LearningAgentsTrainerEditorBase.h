// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LearningAgentsManager.h"
#include "LearningAgentsCommunicator.h"
#include "LearningAgentsRecording.h"
#include "LearningAgentsTrainer.h"
#include "LearningAgentsTrainerEditorBase.generated.h"

#define UE_API LEARNINGAGENTSTRAININGEDITOR_API

/** Editor callable imitation learning trainer. */
UCLASS(Abstract)
class ALearningAgentsTrainerEditorBase : public AActor
{
	GENERATED_BODY()

public:
	ALearningAgentsTrainerEditorBase();

	/** Setup the imitation trainer with necessary components in blueprints. */
	UFUNCTION(BlueprintImplementableEvent, Category = "LearningAgents", meta = (ReturnDisplayName = "Trainer"))
	ULearningAgentsManagerListener* SetupTraining();

	/** Start training. */
	virtual void StartTraining() PURE_VIRTUAL(ALearningAgentsTrainerEditorBase::StartTraining);

	/** Stop training. */
	virtual void StopTraining() PURE_VIRTUAL(ALearningAgentsTrainerEditorBase::StopTraining);

	/** Is training. */
	virtual bool IsTraining() const PURE_VIRTUAL(ALearningAgentsTrainerEditorBase::IsTraining, return false;);

	/** Make File communicator to file training materials for external training. */
	UFUNCTION(BlueprintCallable, Category = "LearningAgents")
	FLearningAgentsCommunicator MakeFileCommunicator(FDirectoryPath EditorIntermediateRelativePath);

	float TrainingTickInterval = 0.0f;
	
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "LearningAgents")
    TObjectPtr<ULearningAgentsManager> LearningAgentsManager;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "LearningAgents")
	TObjectPtr<ULearningAgentsRecording> Recording;
};

#undef UE_API
