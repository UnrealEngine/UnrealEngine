// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSequencerBinding.h"
#include "DoodleScene.h"
#include "DoodleSequencerFunctions.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "Styling/SlateIconFinder.h"

#define LOCTEXT_NAMESPACE "DoodleSequencerBinding"

namespace UE::Doodle
{

FSequencerBinding::FSequencerBinding(TWeakPtr<ISequencer> InSequencerWeak)
	: SequencerWeak(InSequencerWeak)
{
}

FText FSequencerBinding::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Doodle");
}

void FSequencerBinding::BuildSequencerAddMenu(FMenuBuilder& MenuBuilder)
{
	const TSharedPtr<ISequencer> Sequencer = SequencerWeak.Pin();
	if (!Sequencer.IsValid() || !IsDoodleBindingAllowed())
	{
		return;
	}

	MenuBuilder.AddMenuEntry(LOCTEXT("AddDoodle_Label", "Add Doodle")
		, LOCTEXT("AddDoodle_ToolTip", "Adds a new doodle to the sequence")
		, FSlateIconFinder::FindIconForClass(UDoodleSceneObject::StaticClass())
		, FExecuteAction::CreateLambda(
			[SequencerWeak=SequencerWeak]()
			{
				CreateDoodleBinding(SequencerWeak.Pin());
			})
	);
}

bool FSequencerBinding::SupportsSequence(UMovieSceneSequence* InSequence) const
{
	return InSequence && InSequence->IsA<ULevelSequence>();
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
