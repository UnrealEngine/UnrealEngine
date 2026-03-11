// Copyright Epic Games, Inc. All Rights Reserved.

#include "LearningAgentsTrainerEditorBase.h"
#include "LearningExternalTrainer.h"
#include "LearningLog.h"
#include "Containers/Ticker.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LearningAgentsTrainerEditorBase)

ALearningAgentsTrainerEditorBase::ALearningAgentsTrainerEditorBase()
{
	LearningAgentsManager = CreateDefaultSubobject<ULearningAgentsManager>(TEXT("LearningAgentsManager"));
}

FLearningAgentsCommunicator ALearningAgentsTrainerEditorBase::MakeFileCommunicator(FDirectoryPath EditorIntermediateRelativePath)
{
	FLearningAgentsCommunicator Communicator;
	Communicator.Trainer = MakeShared<UE::Learning::FFileTrainer>(UE::Learning::Trainer::GetIntermediatePath(EditorIntermediateRelativePath.Path));
	return Communicator;
}
