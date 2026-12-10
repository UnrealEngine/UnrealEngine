// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/HotReloadInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

bool IHotReloadInterface::IsHotReloadSupportedForThisRun()
{
#if WITH_HOT_RELOAD
	static const bool bSupported = GIsEditor && !IsRunningCommandlet() && !FApp::IsUnattended() && !FParse::Param(FCommandLine::Get(), TEXT("NoHotReload"));
	return bSupported;
#else
	return false;
#endif
}
