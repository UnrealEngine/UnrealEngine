// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericPlatformProcess.h"

/**
 * Apple common  implementation of the Process OS functions
 **/
struct FApplePlatformProcess : public FGenericPlatformProcess
{
	static CORE_API const TCHAR* UserDir();
	static CORE_API const TCHAR* UserTempDir();
	static CORE_API const TCHAR* UserSettingsDir();
	static CORE_API const TCHAR* ApplicationSettingsDir();
	static CORE_API FString GetApplicationSettingsDir(const ApplicationSettingsContext& Settings);

	// Apple specific
	static CORE_API const TCHAR* UserHomeDir();
	static CORE_API const TCHAR* UserCachesDir();
};
