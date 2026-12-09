// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::UMGLiveEdit
{
	/** Value of UMG.Editor.LiveEditInPIE, the single switch for live editing of widget blueprints in PIE. */
	extern bool bLiveEditInPIE;

	/** Config section and key in GEditorPerProjectIni that remember the toolbar choice per user. */
	extern const TCHAR* ConfigSection;
	extern const TCHAR* ConfigKey;

	/** Sets the switch as a console change and saves the choice for the next session. */
	void SetLiveEditInPIE(bool bEnabled);

	/** Applies the saved choice with project setting priority, so the command line and the console still override it. */
	void ApplySavedLiveEditInPIE();
}
