// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "AnimMixerBakeEvaluation.h"
#include "EntitySystem/MovieSceneSequenceInstanceHandle.h"
#include "Evaluation/MovieSceneEvaluationTemplateInstance.h"
#include "EntitySystem/MovieSceneSequenceInstance.h"
#include "ISequencer.h"
#include "Templates/SharedPointer.h"

namespace UE::Sequencer
{

/**
 * Names the sequence currently focused in Sequencer, which is the space editor bake times are taken
 * from. A focused sub-sequence has no instance while the playhead sits outside the section that plays
 * it, so it is named by ID.
 */
inline UE::MovieScene::AnimMixerBakeEvaluation::FBakeSequenceRef GetFocusedBakeSequence(
	const TSharedPtr<ISequencer>& Sequencer)
{
	UE::MovieScene::AnimMixerBakeEvaluation::FBakeSequenceRef SequenceRef;

	if (!Sequencer)
	{
		return SequenceRef;
	}

	SequenceRef.RootInstanceHandle = Sequencer->GetEvaluationTemplate().GetRootInstanceHandle();
	SequenceRef.SequenceID = Sequencer->GetFocusedTemplateID();
	return SequenceRef;
}

} // namespace UE::Sequencer
