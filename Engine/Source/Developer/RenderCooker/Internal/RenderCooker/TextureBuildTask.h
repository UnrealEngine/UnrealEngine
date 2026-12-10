// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/QueuedThreadPool.h"

/** The running build of a texture's platform data, as FTexturePlatformData::AsyncTask holds it. */
struct FTextureAsyncCacheDerivedDataTask
{
	virtual ~FTextureAsyncCacheDerivedDataTask() = default;
	virtual void Finalize(bool& bOutFoundInCache, uint64& OutProcessedByteCount) = 0;
	virtual EQueuedWorkPriority GetPriority() const = 0;
	virtual bool SetPriority(EQueuedWorkPriority QueuedWorkPriority) = 0;
	virtual bool Cancel() = 0;
	virtual void Wait() = 0;
	virtual bool WaitWithTimeout(float TimeLimitSeconds) = 0;
	virtual bool Poll() const = 0;
};
