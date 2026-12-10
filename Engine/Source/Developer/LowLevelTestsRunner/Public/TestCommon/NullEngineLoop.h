// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_ENGINE

#include "UnrealEngine.h"

class FNullEngineLoop : public IEngineLoop
{
public:

	virtual int32 Init() override
	{
		return 0;
	};

	virtual void Tick() override
	{
	};

	virtual void ClearPendingCleanupObjects() override
	{
	};
};

#endif // WITH_ENGINE
