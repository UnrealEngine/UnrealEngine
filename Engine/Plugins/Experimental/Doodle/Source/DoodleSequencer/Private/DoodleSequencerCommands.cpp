// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSequencerCommands.h"
#include "DoodleSequencerStyle.h"

#define LOCTEXT_NAMESPACE "DoodleSequencerCommands"

namespace UE::Doodle
{

FSequencerCommands::FSequencerCommands()
	: TCommands(TEXT("DoodleSequencerCommands")
	, LOCTEXT("ContextDescription", "Doodle Sequencer")
	, NAME_None
	, FSequencerStyle::Get().GetStyleSetName())
{
}

void FSequencerCommands::RegisterCommands()
{
	UI_COMMAND(AddToLevelSequence
		, "Add to Level Sequence"
		, "Adds the drawing to the currently opened level sequence"
		, EUserInterfaceActionType::Button
		, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::Q));
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
