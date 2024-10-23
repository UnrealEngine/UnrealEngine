// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"
#include "Templates/SharedPointer.h"

class FChaosVDCommands : public TCommands<FChaosVDCommands>
{
public:

	FChaosVDCommands();

	// TCommands<> interface
	virtual void RegisterCommands() override;

public:
	TSharedPtr<FUICommandInfo> ToggleFollowSelectedObject;
	TSharedPtr<FUICommandInfo> OverridePlaybackFrameRate;
	TSharedPtr<FUICommandInfo> AllowTranslucentSelection;

	// Playback Controls commands
	TSharedPtr<FUICommandInfo> PlayPauseTrack;
	TSharedPtr<FUICommandInfo> StopTrack;
	TSharedPtr<FUICommandInfo> NextFrame;
	TSharedPtr<FUICommandInfo> PrevFrame;
	TSharedPtr<FUICommandInfo> NextStage;
	TSharedPtr<FUICommandInfo> PrevStage;
};