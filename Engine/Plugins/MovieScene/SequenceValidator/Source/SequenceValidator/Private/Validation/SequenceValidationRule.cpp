// Copyright Epic Games, Inc. All Rights Reserved.

#include "Validation/SequenceValidationRule.h"

namespace UE::Sequencer
{

void FSequenceValidationRule::Run(const UMovieSceneSequence* InSequence, FSequenceValidationResults& OutResults) const
{
	OnRun(InSequence, OutResults);
}

}  // namespace UE::Sequencer

