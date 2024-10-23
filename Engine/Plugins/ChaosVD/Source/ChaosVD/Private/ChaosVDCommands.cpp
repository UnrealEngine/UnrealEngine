// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosVDCommands.h"

#include "ChaosVDStyle.h"

#define LOCTEXT_NAMESPACE "ChaosVisualDebugger"

FChaosVDCommands::FChaosVDCommands() : TCommands<FChaosVDCommands>(TEXT("ChaosVDEditor"), LOCTEXT("ChaosVisualDebuggerEditor", "Chaos Visual Debugger Editor"), NAME_None, FChaosVDStyle::GetStyleSetName())
{
}

void FChaosVDCommands::RegisterCommands()
{
	UI_COMMAND(ToggleFollowSelectedObject, "Follow Selected Object", "Start or Stop following the selected object", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::F8));
	UI_COMMAND(OverridePlaybackFrameRate, "Override Recorded Framerate", "When enabled, allows to playback the recording at a fixed framerate", EUserInterfaceActionType::ToggleButton, FInputChord(EModifierKey::Control, EKeys::R));
	UI_COMMAND(AllowTranslucentSelection, "Allow Translucent Selection", "Allows translucent objects to be selected", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::T));
	
	// Playback Controls commands
    UI_COMMAND(PlayPauseTrack, "Play/Pause", "Plays or pauses the playback for the current active track", EUserInterfaceActionType::Button, FInputChord(FInputChord(EModifierKey::Control, EKeys::SpaceBar)));
    UI_COMMAND(StopTrack, "Stop", "Stops the playback for the current active track", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::SpaceBar));

    UI_COMMAND(NextFrame, "Next Frame", "Plays the next frame of the current track", EUserInterfaceActionType::Button, FInputChord(EKeys::Period));
    UI_COMMAND(PrevFrame, "Prev Frame", "Plays the previous frame of the current track", EUserInterfaceActionType::Button, FInputChord(EKeys::Comma));

    UI_COMMAND(NextStage, "Next Stage", "Plays the next solver stage of the current track", EUserInterfaceActionType::Button, FInputChord(FInputChord(EModifierKey::Shift, EKeys::Period)));
    UI_COMMAND(PrevStage, "Prev Stage", "Plays the previous solver stage of the current track", EUserInterfaceActionType::Button, FInputChord(FInputChord(EModifierKey::Shift, EKeys::EKeys::Comma)));
}

#undef LOCTEXT_NAMESPACE
