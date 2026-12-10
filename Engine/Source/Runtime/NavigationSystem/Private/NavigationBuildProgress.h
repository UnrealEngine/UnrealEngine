// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"

namespace UE::Navigation::Private
{
	/**
	 * Called once per iteration of the loop a generator blocks in during EnsureBuildCompletion. Only
	 * UNavigationSystemV1::Build sets it, so the RebuildAll callers on level load cannot report into an open slow task.
	 */
	extern TFunction<void()> GOnBlockingBuildIteration;
}
