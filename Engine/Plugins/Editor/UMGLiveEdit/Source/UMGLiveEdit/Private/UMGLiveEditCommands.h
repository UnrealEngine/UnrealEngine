// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Commands/Commands.h"

/** Commands of the widget blueprint designer toolbar for live editing in PIE. */
class FUMGLiveEditCommands : public TCommands<FUMGLiveEditCommands>
{
public:
	FUMGLiveEditCommands();

	//~ Begin TCommands Interface
	virtual void RegisterCommands() override;
	//~ End TCommands Interface

	/** Turns UMG.Editor.LiveEditInPIE on or off and remembers the choice. */
	TSharedPtr<FUICommandInfo> ToggleLiveEditInPIE;
};
