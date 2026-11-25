// Copyright Epic Games, Inc. All Rights Reserved.

#include "UMGLiveEditCommands.h"

#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "UMGLiveEditCommands"

FUMGLiveEditCommands::FUMGLiveEditCommands()
	: TCommands<FUMGLiveEditCommands>(TEXT("UMGLiveEdit"), LOCTEXT("UMGLiveEditCommands", "UMG Live Edit"), NAME_None, FAppStyle::GetAppStyleSetName())
{
}

void FUMGLiveEditCommands::RegisterCommands()
{
	UI_COMMAND(ToggleLiveEditInPIE, "Live Edit in PIE",
		"Applies designer edits to the running PIE widgets. After a tree edit, handlers bound in On Initialized wait for Compile.",
		EUserInterfaceActionType::ToggleButton, FInputChord());
}

#undef LOCTEXT_NAMESPACE
