// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UKimodoSettings;

namespace UE::Kimodo::Scripting
{
	// Cancels every queued and running generation and stops every inference worker, which unloads the model.
	// The script tools, the settings panel and the entries of the Kimodo menu all stop the workers through this function.
	void ShutdownWorkersAndGenerations();

	// Whether a running test put this settings object in place of the user settings. Always false outside of tests.
	bool IsTestSettingsObject(const UKimodoSettings& Settings);

	// Whether a script tool is applying settings right now for which it has stopped the workers itself.
	bool IsApplyingScriptedSettings();
}
