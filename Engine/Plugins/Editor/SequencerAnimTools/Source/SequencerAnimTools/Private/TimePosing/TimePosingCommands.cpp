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
	}
}

#undef LOCTEXT_NAMESPACE
