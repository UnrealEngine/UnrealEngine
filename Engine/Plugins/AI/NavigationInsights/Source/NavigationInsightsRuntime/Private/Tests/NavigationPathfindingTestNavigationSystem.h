// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavigationSystem.h"
#include "NavigationPathfindingTestNavigationSystem.generated.h"

/** Isolates asynchronous pathfinding fixture progress from other worlds. */
UCLASS(Transient)
class UNavigationPathfindingTestNavigationSystem : public UNavigationSystemV1
{
	GENERATED_BODY()

public:
	void WaitForAsyncQueriesForTests()
	{
		PostponeAsyncQueries();
	}
};
