// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPipInstall.h"

#define UE_API PYTHONSCRIPTPLUGIN_API

// PipInstall dialog responses
enum EPipInstallDialogResult
{
	BackgroundInstall,
	Finished,
	Canceled,
	Error,
};

/**
 * Simplified UI helper for creating a modal dialog and running (background) installs
 */
class FPipInstallHelper
{
public:
	// Check if pip install is required
	static UE_API int32 GetNumPackagesToInstall();
	
	// Show notification that pip install is required
	static UE_API EPipInstallDialogResult ShowPipInstallDialog(bool bAllowBackgroundInstall = true);

	// Run a headless pip install (for commandlets/build machines)
	static UE_API bool LaunchHeadlessPipInstall();
};

#undef UE_API
