// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreGlobals.h"

/** Producer type the test streams are declared in and produced on. Produced like the game producer, from the
 *  test's main thread (tagged as the game thread) or work tagged EParallelGameThread. */
struct FTestProducerType
{
	static bool IsProducerThread()
	{
		return IsInGameThread() || IsInParallelGameThread();
	}
};

/** Consumer type of the test consumers. Consumers constructed in turn with it take over each other's proxies,
 *  like the renderer's across a scene recreate. */
struct FTestConsumerType
{
};

/** A second consumer type, reading the same lanes as FTestConsumerType through proxies of its own. */
struct FTestSecondConsumerType
{
};
