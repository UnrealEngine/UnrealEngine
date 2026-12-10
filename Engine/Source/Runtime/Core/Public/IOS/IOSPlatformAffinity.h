// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Apple/ApplePlatformAffinity.h"

class FIOSPlatformAffinity : public FApplePlatformAffinity
{
public:
	static CORE_API const uint64 GetMainGameMask();
	static CORE_API const uint64 GetRenderingThreadMask();
	static CORE_API const uint64 GetRTHeartBeatMask();
	static CORE_API const uint64 GetPoolThreadMask();
	static CORE_API const uint64 GetTaskGraphThreadMask();
	static CORE_API const uint64 GetNoAffinityMask();
};

typedef FIOSPlatformAffinity FPlatformAffinityBase;
