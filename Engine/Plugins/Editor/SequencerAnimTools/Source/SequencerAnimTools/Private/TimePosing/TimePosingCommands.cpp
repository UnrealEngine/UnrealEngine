// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimePosing/TimePosingCommands.h"

#define LOCTEXT_NAMESPACE "TimePosingCommands"

namespace UE::AIE::TimePosing
{
	void FTimePosingCommands::RegisterCommands()
	{
		UI_COMMAND(ActivateTimePosingTool,
			"Time Posing",
			"Apply transforms to a falloff-weighted range of keys instead of a single key.",
			EUserInterfaceActionType::RadioButton,
			FInputChord());

		UI_COMMAND(ToggleCenterOnCurrentFrame,
			"Link Time Posing to Current Frame",
			"Slide the four Time Posing anchors with the current time, preserving the gaps between them.",
			EUserInterfaceActionType::ToggleButton,
			FInputChord());
	}
}

#undef LOCTEXT_NAMESPACE
