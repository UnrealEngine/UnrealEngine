// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnabledPreviewPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeRWLock.h"

#if WITH_EDITOR
static FRWLock GEnabledPreviewPlatformInfoRWLock;
static FEnabledPreviewPlatformInfo GEnabledPreviewPlatformInfo;
#endif

void SetEnabledPreviewPlatformInfo(const FEnabledPreviewPlatformInfo& Info)
{
#if WITH_EDITOR
	FWriteScopeLock Lock(GEnabledPreviewPlatformInfoRWLock);

	const FEnabledPreviewPlatformInfo NewInfo = Info.bValid ? Info : FEnabledPreviewPlatformInfo();

	if (NewInfo != GEnabledPreviewPlatformInfo)
	{
		GEnabledPreviewPlatformInfo = NewInfo;
#if ALLOW_OTHER_PLATFORM_CONFIG
		ConsoleVariablePlatformMapping::BumpOtherPlatformCVarGeneration();
#endif
	}
#endif
}

bool GetEnabledPreviewPlatformInfo(FEnabledPreviewPlatformInfo& OutInfo)
{
#if WITH_EDITOR
	FReadScopeLock Lock(GEnabledPreviewPlatformInfoRWLock);
	OutInfo = GEnabledPreviewPlatformInfo;
	return OutInfo.bValid;
#else
	OutInfo = FEnabledPreviewPlatformInfo();
	return false;
#endif
}
