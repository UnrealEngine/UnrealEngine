// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationToolMiscUtils.h"
#include "ISequencer.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "UObject/Package.h"

namespace UE::Sequencer::NavigationTool
{

FSourceControlStatePtr GetSourceControlState(UPackage* const InPackage)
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

	return SourceControlProvider.GetState({ InPackage }, EStateCacheUsage::Use);
}

const FSlateBrush* GetSourceControlStatusBrush(UPackage* const InPackage)
{
	if (const FSourceControlStatePtr SourceControlState = GetSourceControlState(InPackage))
	{
		const FSlateIcon Icon = SourceControlState->GetIcon();
		if (Icon.IsSet())
		{
			return Icon.GetIcon();
		}
	}
	return nullptr;
}

FText GetSourceControlStatusText(UPackage* const InPackage)
{
	if (const FSourceControlStatePtr SourceControlState = GetSourceControlState(InPackage))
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

	const FMovieSceneSequenceIDRef SequenceID = EvaluationState->FindSequenceId(&InSequence);

	UMovieSceneSubSection* const SubSection = Sequencer->FindSubSection(SequenceID);
	if (IsValid(SubSection))
	{
		Sequencer->FocusSequenceInstance(*SubSection);
	}
}

}
