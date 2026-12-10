// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Commands/Commands.h"

UE_DECLARE_TCOMMANDS(class FViewportNavigationCommands, EDITORVIEWPORT_API)

/**
* Unreal level editor actions
*/
class FViewportNavigationCommands : public TCommands<FViewportNavigationCommands>
{

public:
	EDITORVIEWPORT_API FViewportNavigationCommands();

	/**
	* Initialize commands
	*/
	EDITORVIEWPORT_API virtual void RegisterCommands() override;


	TSharedPtr< FUICommandInfo > Forward;
	TSharedPtr< FUICommandInfo > Backward;
	TSharedPtr< FUICommandInfo > Left;
	TSharedPtr< FUICommandInfo > Right;

	TSharedPtr< FUICommandInfo > WorldUp;
	TSharedPtr< FUICommandInfo > WorldDown;
	TSharedPtr< FUICommandInfo > LocalUp;
	TSharedPtr< FUICommandInfo > LocalDown;

	TSharedPtr< FUICommandInfo > FovZoomIn;
	TSharedPtr< FUICommandInfo > FovZoomOut;

	TSharedPtr< FUICommandInfo > RotateUp;
	TSharedPtr< FUICommandInfo > RotateDown;
	TSharedPtr< FUICommandInfo > RotateLeft;
	TSharedPtr< FUICommandInfo > RotateRight;
};
