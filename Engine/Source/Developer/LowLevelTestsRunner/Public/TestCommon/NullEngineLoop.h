// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_ENGINE || WITH_EDITOR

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

#endif // WITH_ENGINE || WITH_EDITOR
