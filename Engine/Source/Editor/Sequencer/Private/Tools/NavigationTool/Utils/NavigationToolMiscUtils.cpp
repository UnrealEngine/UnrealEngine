// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationToolMiscUtils.h"
#include "ISequencer.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Evaluation/MovieSceneEvaluationTemplateInstance.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "UObject/Package.h"

namespace UE::Sequencer::NavigationTool
{

FSourceControlStatePtr FindSourceControlState(UPackage* const InPackage)
{
	if (!IsValid(InPackage))
	{
		return nullptr;
	}

	ISourceControlModule& SourceControlModule = ISourceControlModule::Get();
	if (!SourceControlModule.IsEnabled())
	{
		return nullptr;
	}

	ISourceControlProvider& SourceControlProvider = SourceControlModule.GetProvider();
	if (!SourceControlProvider.IsAvailable())
	{
		return nullptr;
	}

	return SourceControlProvider.GetState(InPackage, EStateCacheUsage::Use);
}

const FSlateBrush* FindSourceControlStatusBrush(UPackage* const InPackage)
{
	if (const FSourceControlStatePtr SourceControlState = FindSourceControlState(InPackage))
	{
		const FSlateIcon Icon = SourceControlState->GetIcon();
		if (Icon.IsSet())
		{
			return Icon.GetIcon();
		}
	}
	return nullptr;
}

FText FindSourceControlStatusText(UPackage* const InPackage)
{
	if (const FSourceControlStatePtr SourceControlState = FindSourceControlState(InPackage))
	{
		return SourceControlState->GetDisplayTooltip();
	}
	return FText::GetEmpty();
}

void FocusSequence(const INavigationTool& InTool, UMovieSceneSequence& InSequence)
{
	const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	FMovieSceneEvaluationState* const EvaluationState = Sequencer->GetEvaluationState();
	if (!EvaluationState)
	{
		return;
	}

	FMovieSceneSequenceIDRef SequenceID = EvaluationState->FindSequenceId(&InSequence);

	UMovieSceneSubSection* const SubSection = Sequencer->FindSubSection(SequenceID);
	if (IsValid(SubSection))
	{
		Sequencer->FocusSequenceInstance(*SubSection);
	}
}

FMovieSceneSequenceID ResolveSequenceID(ISequencer& InSequencer, UMovieSceneSequence* const InSequence)
{
	if (FMovieSceneEvaluationState* const EvaluationState = InSequencer.GetSharedPlaybackState()->FindCapability<FMovieSceneEvaluationState>())
	{
		return EvaluationState->FindSequenceId(InSequence);
	}
	return FMovieSceneSequenceID();
}

TArrayView<TWeakObjectPtr<>> ResolveBoundObjects(ISequencer& InSequencer
	, UMovieSceneSequence* const InSequence, const FGuid& InBindingId)
{
	if (FMovieSceneEvaluationState* const EvaluationState = InSequencer.GetSharedPlaybackState()->FindCapability<FMovieSceneEvaluationState>())
	{
		const FMovieSceneSequenceIDRef SequenceID = EvaluationState->FindSequenceId(InSequence);
		return InSequencer.FindBoundObjects(InBindingId, SequenceID);
	}
	return TArrayView<TWeakObjectPtr<>>();
}

}
